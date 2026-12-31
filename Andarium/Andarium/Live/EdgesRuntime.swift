// SPDX-License-Identifier: GPL-2.0-or-later

import AndariumCore
import Foundation
import Observation

/// Tells Android the parts of the screen it does not show, and says what Android was told, so that the
/// layout lets the guest take more than the safe area only then. The rules are `EdgesLink`'s: this runs the
/// one exchange it hands out over the guest's adb shell, and hands it what the scene needs.
///
/// - The triggers are Android finishing its boot, a return to the foreground, and a settled change of what
///   the scene needs (`AppModel.edgesNeed`) or of the window's size: the scene's inputs are read again after
///   `settleDelay` without a further change, since a fold or a turn changes the window first and the rest
///   after.
/// - A change of the scene while an exchange is in flight overtakes it at once (the exchange was sent for the
///   scene as it was), and the settle that follows states the new shape.
/// - A start (a launch, a restart in the process, the end of a run) cancels the exchange that runs; what it
///   brings back later carries the old boot and is ignored. A start can tell Android the shape at its boot
///   (`begin(told:)`): the link then holds it from the start, and the exchange after boot is the check and the
///   repair as any other.
/// - What Android is taken to hold is handed on whenever it changes (`heldChanged`), so that a restart in place
///   begins with it told.
/// - Once Android has begun to power off or restart (`androidGoingDown`), nothing more is sent in the boot, and the
///   reply to the exchange that runs changes nothing. A boot that Android completes again after that, which only a
///   restart of its userspace that the guest survives is, starts clean as a new boot does.
/// - A release whose image carries no helper (`SystemInfo.displayEdges`) is asked nothing.
@MainActor
final class EdgesRuntime {
    /// One command in the guest's shell, with its limit.
    typealias Shell = @MainActor (_ command: String, _ limit: Duration) async throws -> ShellResult

    private weak var model: AppModel?
    private let shell: Shell
    private let makeID: () -> String
    private(set) var link = EdgesLink()
    /// A guest of this run exists, so the scene's changes are the layout's to state.
    private var running = false
    private var exchange: Task<Void, Never>?
    private var settling: Task<Void, Never>?
    private var observing = false
    /// How many changes of the scene's need were seen: a wait for quiet is over only if none came during it.
    private var changes = 0
    /// The runtime is writing the model's last settled need, which is no change of the scene.
    private var applying = false
    /// What the link last sent in this boot: the need and the window it was for. Only a request that went out
    /// counts, never a shape that was merely seen or queued behind an exchange (which can come to nothing), so a
    /// settle on such a shape is not a duplicate.
    private var lastTold: (need: EdgesPayload, window: CGSize?)?
    /// How long the scene's inputs stay unchanged before they are read.
    var settleDelay = GuestEdges.settleDelay
    /// A test replaces the wait.
    var sleep: @MainActor (Duration) async -> Void = { try? await Task.sleep(for: $0) }
    /// The runtime's log line, without its prefix.
    var log: @MainActor (String) -> Void = { print("Andarium: \($0)") }
    /// What Android is taken to hold changed (nil: unknown, forgotten or failed), for the guest's next boot in this
    /// run to be told it (`LiveRuntime`). Not called for a boot's own start: what it was told is the launch's.
    var heldChanged: @MainActor (EdgesPayload?) -> Void = { _ in }
    /// The held shape `heldChanged` was last told of, or the boot's own.
    private var announcedHeld: EdgesPayload?
    /// Runs a look at an exchange in flight in a turn of its own; a test holds it, to put an answer before it.
    var scheduleLook: @MainActor (@escaping @MainActor () -> Void) -> Void = { look in
        Task { @MainActor in look() }
    }

    init(model: AppModel, makeID: @escaping () -> String = EdgesRequest.randomID, shell: @escaping Shell) {
        self.model = model
        self.makeID = makeID
        self.shell = shell
    }

    // MARK: Events

    /// A guest starts, or restarts inside the process: nothing of an earlier boot stands, and the scene is
    /// read at once. The person's dismissal of the notice was for the boot that ended. `told` is the shape the
    /// start tells Android at its boot (`EdgesBootValue`), which the link then holds: the guest has its area from the
    /// first frame, and the first exchange after boot is its check.
    func begin(told: EdgesPayload? = nil) {
        exchange?.cancel()
        if let told {
            link.startTold(told)
            if link.outcome == .boot { log("Android is told the screen's shape at boot (\(told.digest))") }
        } else {
            link.guestStarted()
        }
        announcedHeld = link.held
        lastTold = nil
        running = true
        model?.lastSettledNeed = nil
        model?.edgesNoticeDismissed = false
        publish()
        settleNow()
        observe()
    }

    /// Android finished booting: state what the scene needs. One that completes again after it began to go down is a
    /// new boot of Android's userspace in the guest that survived: what the boot before sent and the person's
    /// dismissal of its notice are not this boot's, as for a start (`begin`), and what Android held is handed on as it
    /// changes.
    func androidIsUp() {
        guard running, let model, model.displayEdges >= 1 else { return }
        if link.goingDown {
            lastTold = nil
            model.edgesNoticeDismissed = false
        }
        run(link.androidIsUp(model.edgesNeed?.payload, makeID: makeID))
    }

    /// The application is in the foreground again: state it once more.
    func foreground() {
        guard running, let model, model.displayEdges >= 1 else { return }
        trigger(model.edgesNeed?.payload)
    }

    /// Hands a trigger to the link; every trigger goes through here. One that sent nothing (no need while the
    /// readings disagree, or an exchange already running) leaves nothing counted as told: a return still owes its
    /// recheck, and a trigger queued behind an exchange makes its answer overtaken, which raises nothing, and can
    /// make the link forget what it held. The settle that follows then states its shape, even when it is the
    /// shape sent before.
    private func trigger(_ need: EdgesPayload?) {
        let ticket = link.trigger(need, makeID: makeID)
        if ticket == nil { lastTold = nil }
        run(ticket)
    }

    /// Android has begun to power off or restart (init's record on the console that it accepted the request): the
    /// exchange that runs is let go and nothing more is sent until the guest starts again (`begin`) or Android
    /// completes its boot again (`androidIsUp`), so that the guest going away is no failure (`EdgesLink`). The scene is
    /// still watched and settled, which states nothing.
    func androidGoingDown() {
        guard running, !link.goingDown else { return }
        if link.sending != nil { log("EDGES: Android is going down; the exchange in flight is let go") }
        exchange?.cancel()
        link.androidGoingDown()
        publish()
    }

    /// The run ended: nothing of it stands.
    func end() {
        running = false
        settling?.cancel()
        settling = nil
        exchange?.cancel()
        link.guestStarted()
        lastTold = nil
        model?.lastSettledNeed = nil
        publish()
    }

    // MARK: The scene's changes

    private func observe() {
        guard running, !observing, let model, model.displayEdges >= 1 else { return }
        observing = true
        withObservationTracking {
            _ = model.edgesNeed
        } onChange: { [weak self] in
            MainActor.assumeIsolated {
                guard let self else { return }
                self.observing = false
                if !self.applying { self.sceneChanged() }
            }
        }
    }

    /// Something the layout reads changed: wait for it to stop changing, then read it once. Every change starts the
    /// wait again, so a change and its undo are no quiet: the watch stays armed through the wait.
    private func sceneChanged() {
        guard running else { return }
        changes += 1
        observe()
        // An exchange in flight, and a shape held, are looked at three times. The observation reports a change before
        // the model has it, so a look now sees the scene as it was, which an earlier change of the same turn has
        // already moved: a change and its undo in one turn leave no other trace. The look in the next turn sees the
        // change, and an answer can resume before it, so the answer is looked at too, just before it is judged (`run`).
        if link.sending != nil || link.held != nil {
            overtakeExchange()
            scheduleLook { [weak self] in self?.overtakeExchange() }
        }
        guard settling == nil else { return }
        settling = Task { @MainActor [weak self] in
            while let self, !Task.isCancelled {
                let seen = changes
                await sleep(settleDelay)
                if Task.isCancelled { return }
                if changes == seen { break }
            }
            guard let self, !Task.isCancelled else { return }
            settling = nil
            settleNow()
            observe()
        }
    }

    /// A look at the scene. A shape Android is taken to hold that the scene no longer needs, or needs no longer for the
    /// display it is on, is forgotten at once, with nothing in flight too, so that a change and its undo inside the
    /// settle do not raise the area over a shape Android may have lost, and the settle that follows states the shape
    /// again (`lastTold` is no record of what was sent for it). An exchange in flight was sent for the scene as it
    /// was: where the scene needs another shape, or the window is another, it is overtaken at once, as a trigger
    /// does, so that its answer, which can come before the settle ends, raises nothing and is no failure of the scene
    /// that replaced it. The settle that follows states the new shape.
    private func overtakeExchange() {
        guard running, let model, model.displayEdges >= 1 else { return }
        if link.sceneNeeds(model.needForArea?.payload) {
            lastTold = nil
            publish()
        }
        guard let flight = link.sending else { return }
        if model.edgesNeed?.payload != flight.request.payload || model.screen?.window.size != lastTold?.window {
            trigger(model.edgesNeed?.payload)
        }
    }

    /// Reads what the scene needs now and states it when it, or the window's size, is not what the link was last
    /// told. While the readings disagree there is no need, and the settle that follows is the trigger.
    func settleNow() {
        guard running, let model, model.displayEdges >= 1 else { return }
        let need = model.edgesNeed
        // A radius that moved by a point keeps its last value (`GuestEdges.need`).
        if let need, model.lastSettledNeed != need {
            applying = true
            model.lastSettledNeed = need
            applying = false
        }
        let window = model.screen?.window.size
        guard let payload = need?.payload else {
            trigger(nil)
            return
        }
        if let lastTold, lastTold.need == payload, lastTold.window == window { return }
        trigger(payload)
    }

    // MARK: The exchange

    /// Runs the exchange the link handed out: one adb shell, whose answer is the link's to judge.
    private func run(_ ticket: EdgesLink.Ticket?) {
        publish()
        guard let ticket else { return }
        lastTold = (ticket.request.payload, model?.screen?.window.size)
        #if HYPARIUM_PANDORA && !HYPARIUM_PIANO
        let scale = model.flatMap { $0.resolution.resolved(nativeScale: $0.screenNativeScale) } ?? 1
        let command = PandoraDisplay.command(ticket.request, scale: scale)
        #else
        let command = EdgesShell.command(for: ticket.request)
        #endif
        exchange = Task { @MainActor [weak self] in
            // A start or the end of the run that came before this task began cancelled it: nothing reaches the
            // shell for a boot that is over.
            guard let self, !Task.isCancelled else { return }
            let reply: EdgesLink.Reply
            do {
                let result = try await shell(command, EdgesShell.shellLimit)
                reply = .shell(status: result.exitCode, stdout: result.stdout)
            } catch {
                reply = .unreachable
            }
            // The reply can resume before the look that a change queued: the exchange it answers is looked at once
            // more, here, so that no answer is judged as current for a scene that has changed under it. A start
            // since sent it makes the reply another boot's, which the link ignores, and nothing is looked at for it.
            if link.sending == ticket { overtakeExchange() }
            // While the scene settles nothing is needed yet, so an overtaken answer sends no follow-up: the settle
            // states the shape.
            let done = link.finished(
                ticket, reply, need: settling == nil ? model?.edgesNeed?.payload : nil, makeID: makeID)
            if let failure = done.failure { log("EDGES: \(failure.logText)") }
            run(done.next)
        }
    }

    /// Hands what the link stands for to the model.
    private func publish() {
        if let model, model.edgesLink != link { model.edgesLink = link }
        if link.held != announcedHeld {
            announcedHeld = link.held
            heldChanged(link.held)
        }
    }
}

#if HYPARIUM_PANDORA && !HYPARIUM_PIANO
// The phone proof provides system_ext resource packages instead of the
// platform-signed Lineage helper. Use the same scene, foreground and settle
// lifecycle. Only this proof's own overlay category can be changed.
enum PandoraDisplay {
    struct Profile {
        let width, y, height: Int
        let scale: Double
        var package: String { "local.hyparium.panel.p\(width)y\(y)h\(height)" }
        var bar: Int { y == 0 ? max(height, Int(44 * scale)) : 2 * y + height }
    }
    static let profiles: [Profile] = [
        Profile(width: 125, y: 14, height: 37, scale: 1),
        Profile(width: 126, y: 11, height: 37, scale: 1),
        Profile(width: 95, y: 14, height: 37, scale: 1),
        Profile(width: 126, y: 20, height: 37, scale: 1),
        Profile(width: 210, y: 0, height: 32, scale: 1),
        Profile(width: 230, y: 0, height: 33, scale: 1),
        Profile(width: 227, y: 0, height: 35, scale: 1),
        Profile(width: 175, y: 0, height: 38, scale: 1),
        Profile(width: 162, y: 0, height: 34, scale: 1),
        Profile(width: 251, y: 28, height: 73, scale: 2),
        Profile(width: 251, y: 23, height: 73, scale: 2),
        Profile(width: 190, y: 28, height: 73, scale: 2),
        Profile(width: 251, y: 40, height: 73, scale: 2),
        Profile(width: 420, y: 0, height: 64, scale: 2),
        Profile(width: 460, y: 0, height: 66, scale: 2),
        Profile(width: 454, y: 0, height: 70, scale: 2),
        Profile(width: 350, y: 0, height: 76, scale: 2),
        Profile(width: 324, y: 0, height: 68, scale: 2),
        Profile(width: 188, y: 21, height: 55, scale: 1.5),
        Profile(width: 188, y: 17, height: 55, scale: 1.5),
        Profile(width: 142, y: 21, height: 55, scale: 1.5),
        Profile(width: 188, y: 30, height: 55, scale: 1.5),
        Profile(width: 315, y: 0, height: 48, scale: 1.5),
        Profile(width: 345, y: 0, height: 50, scale: 1.5),
        Profile(width: 341, y: 0, height: 53, scale: 1.5),
        Profile(width: 263, y: 0, height: 57, scale: 1.5),
        Profile(width: 243, y: 0, height: 51, scale: 1.5),
        Profile(width: 314, y: 35, height: 92, scale: 2.5),
        Profile(width: 314, y: 28, height: 92, scale: 2.5),
        Profile(width: 237, y: 35, height: 92, scale: 2.5),
        Profile(width: 314, y: 50, height: 92, scale: 2.5),
        Profile(width: 525, y: 0, height: 80, scale: 2.5),
        Profile(width: 575, y: 0, height: 83, scale: 2.5),
        Profile(width: 568, y: 0, height: 88, scale: 2.5),
        Profile(width: 438, y: 0, height: 95, scale: 2.5),
        Profile(width: 405, y: 0, height: 85, scale: 2.5),
        Profile(width: 376, y: 42, height: 110, scale: 3.0),
        Profile(width: 376, y: 34, height: 110, scale: 3.0),
        Profile(width: 284, y: 42, height: 110, scale: 3.0),
        Profile(width: 376, y: 60, height: 110, scale: 3.0),
        Profile(width: 630, y: 0, height: 96, scale: 3.0),
        Profile(width: 690, y: 0, height: 99, scale: 3.0),
        Profile(width: 681, y: 0, height: 105, scale: 3.0),
        Profile(width: 525, y: 0, height: 114, scale: 3.0),
        Profile(width: 486, y: 0, height: 102, scale: 3.0),
    ]
    static func profile(_ top: EdgesBody.Top, scale: Double) -> Profile? {
        guard top.anchor == .centre, abs(top.x) <= 2 else { return nil }
        let wantWidth = top.width + max(0, 2 * abs(top.x) - 1)
        let eligible = profiles.filter {
            $0.scale == scale && ($0.y == 0) == (top.y == 0) &&
            $0.width + $0.width % 2 >= wantWidth && $0.width - top.width <= Int(26 * scale) &&
            abs($0.y - top.y) <= 1 && $0.y + $0.height >= top.y + top.height &&
            $0.y + $0.height - top.y - top.height <= Int(6 * scale)
        }
        return eligible.min { $0.width < $1.width }
    }

    static func command(_ request: EdgesRequest, scale: Double) -> String {
        let panel: Profile?
        if let top = request.payload.body?.top {
            guard let found = profile(top, scale: scale) else { return "echo unrecognized; exit 14" }
            panel = found
        } else { panel = nil }
        let desired = panel?.package ?? ""
        let spacing = "local.hyparium.panel.spacing"
        let islandProfile = panel.flatMap { shape in
            shape.y > 0 ? "p\(shape.width)y\(shape.y)h\(shape.height)" : nil
        } ?? ""
        let expected = EdgesAnswer(subject: .request(request.id), generation: request.generation,
            digest: request.payload == .off ? .off : .value(request.payload.digest),
            state: request.payload == .off ? .off : .applied)
        let apply = request.mode == .apply ? "1" : "0"
        let path = panel.map {
            let x = ($0.width+1)/2
            return "M -\(x),\($0.y) H \(x) V \($0.y+$0.height) H -\(x) Z"
        } ?? ""
        return """
        [ "$(getprop ro.product.device)" = pandora ] && [ "$(am get-current-user)" = 0 ] || exit 15
        wanted='\(desired)'
        current() { cmd overlay list --user 0 android | awk '$1=="[x]" && $2 ~ /^local[.]hyparium[.]panel[.]p[0-9]+y[0-9]+h[0-9]+$/ {print $2}'; }
        spacing() { cmd overlay list --user 0 com.android.systemui | grep -Fq '[x] \(spacing)'; }
        before=$(current)
        if [ '\(apply)' = 1 ]; then
          if ! spacing; then
            cmd overlay enable --user 0 \(spacing) >/dev/null || exit 16
            cmd overlay set-priority --user 0 \(spacing) highest >/dev/null || exit 17
          fi
          if [ "$before" != "$wanted" ]; then
            if [ -n "$wanted" ]; then
              cmd overlay enable-exclusive --user 0 --category "$wanted" >/dev/null || exit 18
              cmd overlay set-priority --user 0 "$wanted" highest >/dev/null || exit 19
            else
              for item in $before; do cmd overlay disable --user 0 "$item" >/dev/null || exit 20; done
            fi
          fi
        fi
        profile='\(islandProfile)'
        pair() {
          target="$1"
          group="$2"
          active=$(cmd overlay list --user 0 "$target" | awk -v prefix="local.hyparium.island.$group." '$1=="[x]" && index($2,prefix)==1 {print $2}')
          if [ -n "$profile" ]; then
            pkg="local.hyparium.island.$group.$profile"
            if [ "$active" != "$pkg" ]; then
              cmd overlay enable-exclusive --user 0 --category "$pkg" >/dev/null || return 1
              cmd overlay set-priority --user 0 "$pkg" highest >/dev/null || return 1
            fi
          else
            for item in $active; do cmd overlay disable --user 0 "$item" >/dev/null || return 1; done
          fi
        }
        if [ '\(apply)' = 1 ]; then
          pair com.android.systemui system || exit 25
          pair miui.systemui.plugin plugin || exit 26
        fi
        spacing || exit 21
        [ "$(current)" = "$wanted" ] || exit 22
        if [ -n "$wanted" ]; then
          cmd overlay lookup --user 0 android android:string/config_mainBuiltInDisplayCutout | grep -Fq '\(path)' || exit 23
          if [ "$(getprop sys.boot_completed)" != 1 ]; then exit 24; fi
        fi
        echo '\(expected.line)'
        """
    }
}
#endif

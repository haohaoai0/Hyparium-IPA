# Performance tools

This directory owns manual benchmark runners, focused assembly probes and
host-side microbenchmarks. Performance campaigns are opt-in and are not unit
or integration correctness gates. Each runner's `--help` and the docstring of
its script own its options and its output.

[`check_jit_zero_gate.py`](check_jit_zero_gate.py) checks that A64 execution reached
the requested modes without insertion refusals. For baseline logs that report
legacy handovers, require the baseline counter layout and zero handovers.

## Benchmark policy

- Use matched builds and record the revision and dirty state, relevant
  configuration, host and power state, engine, guest topology, command,
  repeated result, and exit and shutdown status. Diagnostic profiler runs are
  not score evidence.
- Every runner's report line or JSON record carries the vCPU count. Do not
  compare results taken at different counts, and keep one count for a whole
  series. A runner's default count is not a host requirement.
- Run one guest per measurement, alternate the arms of a comparison (ABBA), and
  compare arms round by round.
- Geekbench uses the payload installed in the image (or attached with a
  digest-checked `--payload`) and always runs with `--no-upload --iterations 1`
  ([`guest/geekbench.sh`](guest/geekbench.sh)). A Geekbench payload and every
  image that carries one stay local; `make_geekbench_images.py` refuses to
  write one into the repository outside `.build`.
- Device runs never uninstall the application, never restart the automation
  host, never write into the application container, and never pass
  `--remove-existing-content`. Hold exclusive use of the device for the whole
  run and settle about 45 s between runs, because iOS releases the previous
  guest's wired window asynchronously. Every device runner first counts the
  free diagnostic-report slots on the device and refuses a short store
  ([testing](../../docs/testing.md)).
  Device-run artifacts omit device identifiers and display names.
  Attached Instruments or other sampling turns a run into a diagnostic
  capture.
- Summarize an accepted or rejected trial in
  [`../../docs/optimization-history.md`](../../docs/optimization-history.md).
  Do not add raw profiles, temporary paths, or a separate investigation
  document to the repository.

## Runners

```sh
python3 tests/perf/run_guest_geekbench.py --help
python3 tests/perf/run_ios_device_android.py --device DEVICE-UDID \
  --app Andarium.app --launch-app settings \
  --setting ANDARIUM_GUEST_INSTANCE=NAME
```

Linux device workloads run through `run_ios_device_workload.py`
([Kernarium](../../Kernarium/README.md#automation-runs)), Android device
workloads through `run_ios_device_android.py`
([Andarium](../../Andarium/README.md#automation)).

For x86 dispatch qualification, `inspect_x86_dispatch.py` prints selector
instruction ranges and dynamic imports from digest-pinned guest ELF files
without running them. Check the branch predicates and their target before
choosing a timed workload. Instruction presence alone is not selector proof.

## Native graphics benchmarks

- **RGB32 texel buffers.** `uml-kosmickrisp-rgb32-texel-bench` (manual target,
  `macos-unit-gpu`) links only the verified KosmicKrisp provider. Its
  `vulkan-queries` and `metal-whole-submit` timing domains must not be compared,
  and repeated-resource figures are not physical bandwidth or guest performance.
  Regenerate its shaders offline with
  `python3 -B tests/perf/generate_rgb32_texel.py --glslc /path/to/glslc`
  (`--verify` checks freshness).
- **Whole-submit timing.** `MESA_KK_DEBUG=submit_timing` enables raw Metal
  commit-feedback stderr diagnostics for the whole committed batch (absent from
  the disabled path; not comparable with render-only Vulkan timestamp queries).
  No speed ratio is a correctness threshold.

## Gadget profilers

- **Execution histogram.** `UML_GADGET_EXECUTION_HISTOGRAM=ON` writes gadget
  pair and round-trip counts to `DARWIN_UML_GADGET_EXECUTION_HISTOGRAM`. It
  changes executor layout, so structure tests fail in that build.
- **Host sampling of the x86-64 gadget engine.** The bank publishes one symbol
  per gadget (`x29` holds retired instructions, so there is no frame chain and
  the deepest frame is the real PC).
- **Guest code sampling.** Every arm64 gadgets build samples translated code
  into `DARWIN_UML_GUEST_SAMPLES` (`PATH` or `PATH:HZ`, `--execution-engine=gadgets`);
  `symbolize_guest_samples.py` resolves blocks against guest ELF files.
- **x86-64 guest code sampling.** The x86-64 gadget engine samples the same
  way (`DARWIN_UML_X86_GUEST_SAMPLES`, `PATH` or `PATH:HZ`), and the x86-64 JIT
  records the entry blocks it compiles (`DARWIN_UML_X86_JIT_CODE_MAP`, a file).
  Neither names a file of the guest: code is known by the content digest of its
  4 KiB pages. `symbolize_x86_guest_samples.py` finds those pages in the ELF
  and PE files of an image tree or data-disk directory and ranks the files by
  share of samples (a JIT run, by compiled entry blocks); it checks every input
  before using it and reports a malformed one as an error line and a non-zero
  exit.

## Cache census

A separate `UML_GADGET_CACHE_CENSUS=ON` build reports executor cache holdings
and churn to `DARWIN_UML_GADGET_CACHE_CENSUS` (`analyze_gadget_cache_census.py`
summarizes it; `check-unit-census` checks the build,
[testing](../../docs/testing.md)). Census timings are diagnostics, not scores.

## Focused assembly probes

[`probes.tsv`](probes.tsv) is the complete inventory of freestanding A64 and
x86-64 `guest_*.S` probes; [`CMakeLists.txt`](CMakeLists.txt) builds every row
in `performance-probe-binaries` (keep one row per source). Probes are
self-checking, not CTest registrations, and run through the runner `probes.tsv`
names (`macos-x86_64` with an x86-64 `--rootfs` for `x86-64` rows).

## Gadget ceilings

`gadget-ceiling-binaries` builds `uml-gadget-ceiling-bench` (native vs ideal
production-Builder streams, sharing `.inc` bodies with the matching guest
probes); every ratio is a workload ceiling, not an application estimate.

```sh
cmake --build .build/presets/macos-unit \
  --target gadget-ceiling-binaries performance-probe-binaries
.build/presets/macos-unit/bin/uml-gadget-ceiling-bench \
  --workload scalar-mix --repetitions 7
```

## iOS transition diagnostics

An isolated device build with `UML_TRANSITION_TRACE` defined for Objective-C++
can record bounded presentation windows under the local foreground harness.
Correlate submission and actual presentation by content generation. The
change flag compares three interior scanlines, so it can miss local motion.
The optional scheduler window records per-carrier CPU time, sampled run state
and the host wait word. A runnable state alone does not establish CPU denial.
Keep these measurements separate from uninstrumented scores.

With the foreground harness, the optional A64 fetch trial selects a read width
for new scans. Wait for the scanner to acknowledge it after warm-up. Compare
differences in the same width's cumulative counters across a measured block.
Keep the original unit length throughout. Run GPU fence polling and display
refresh trials separately with single-word fetches and verify the return to
direct presentation after each trial.

[`gesture_profiles.py`](gesture_profiles.py) derives two diagnostic variants
from the pinned launcher swipe loop. Both directions use matching foreground
guards. The spaced variant pauses before the guard at every reversal. Compare
each pair in both orders, separately from scores. Shell timestamps locate
commands only. Verify actual input delivery before attributing a gap to touch.

[`guest_load.py`](guest_load.py) samples a fixed set of foreground, system and
compositor roles on the guest. Compare snapshots within a single boot and
keep missing counters unknown. A main thread's scheduling time overlaps its
process totals. Report guest tick shares separately from host carrier use.

[`guest_input.py`](guest_input.py) records each command return in a diagnostic
swipe loop. A separate short stroke can report event timestamps when the
dispatcher exposes a complete, ordered touchscreen sequence. Neither an event
timestamp nor a command boundary establishes when an application handled input.

[`HostLoadCommand.swift.inc`](HostLoadCommand.swift.inc) samples cumulative
process and carrier CPU times at the boundaries of a foreground diagnostic.
Difference readings from one boot with the same processor count. The process
total includes the carriers. Performance-core time is residency, not frequency.
Use the clock span to check alignment and keep unavailable counters unknown.
[`host_load.py`](host_load.py) checks the sample boundaries and thermal
history before the next workload. Resume after serious heat only at nominal,
respect the guest cap's hold after critical heat, and report pauses separately.

[`ThreadLoadCommand.swift.inc`](ThreadLoadCommand.swift.inc) extends the
foreground sample with process events and CPU totals by thread category.
[`thread_load.py`](thread_load.py) rejects incomplete or changing groups for
the affected deltas. Equal counts can hide replacement of a worker. Group
times overlap process counters. Use endpoint states as snapshots only.

[`GateEntryTrial.inc`](GateEntryTrial.inc) is an isolated admission experiment.
Both arms sample interrupts before entering the execution gate and leave
the gate's retirement checks intact. Only the second arm defers the outer
retirement check to admission. Compare entry counts, failures, CPU cost
and presentation times. Never combine it with the direct mapping trial.

`GpuChainTrial.hpp.inc` collects aggregate control-queue costs inside explicit
foreground windows. Observe direct delivery with preallocation disabled first.
Count completed descriptor chains and vector capacity changes separately.
Deferred fence lifetime includes time between polls. It can overlap other work
and must not be added to synchronous command time or interpreted as GPU time.

`GpuChainReserve.inc` isolates initial vector capacity on the GPU control
queue. Both arms count growth under the same window token. Include the
initial reserve in allocation counts and timing. Keep descriptor validation,
chain limits, cursor queues, fence polling and rendering unchanged. Require
both orders to improve frame delivery before using a capacity hint by default.

`MetalPhaseTrial.hpp.inc` observes a display-link target only during sustained
capture. Measure actual presentation relative to the target. Keep missing
presentation times out of the denominator and retain both signed and absolute
errors. Compare the same eligibility rules in both arms. A targeted window
with zero timed presentations is observational. Inspect short gestures,
large misses and warm launches separately before changing direct delivery.

`BatchEligibility.inc` recognizes page-aligned, ordered, disjoint ranges.
Only a multi-page plan satisfying all three conditions may omit the temporary
index. Preserve insertion order, fault behavior and sparse scans. In a warm
launch window, primary counts successful batches, secondary counts eligible
batches and slow counts planned page nodes in eligible batches. Include
successful no-op batches. These are system-wide counts. Pair launches by
position and compare first-frame intervals before attributing a change.

`IrqWindow.inc` and `IrqConsole.inc` pair a foreground observation with an
isolated experimental guest. Serialize management requests off the UI thread.
The guest owns expiry and restores its original takeover budget independently.
Keep direct presentation active. Accept only a matching start and numbered
stop receipt. Count notification to next dispatch separately from notification
to next GPU queue read. These observations can straddle different events.
An observer finishing after close may be omitted. Neither series identifies
individual fences. Require evidence of delayed dispatch and graphics overlap
before reducing the threshold in any window.

`MetalSlots.hpp.inc` keeps direct presentation in both observation windows.
Sample the command buffer commit separately from submission. Confirm a
display-link target against the next callback timestamp, then compare actual
presentation times against observed slots. Break the segment on clock gaps
and report unmatched frames. A match identifies temporal alignment only.
Count consecutive generations whose arrivals are less than 20 ms apart
separately from all adjacent presentations. Use a fresh capture for every
window and reject stale callbacks.

`presentation_pairs.py` measures the frequency of an observed long interval
with a short neighbor on either side. Pass the measured callback period and
an explicit tolerance. Report sensitivity to the tolerance and exclude centers
without both neighbors from the paired denominator. Keep matches separate
from direct timestamp joins. Intervals alone do not identify display slots.

`PresentationFloor.hpp` tests a single minimum duration during sustained
direct presentation at a guest rate of 60 Hz. Both selectors use the same
predictor, with a two-frame cooldown. The display floor is requested only
in the treatment. Each stop receipt includes the corresponding generations
as a bit map, four frames per hexadecimal digit, earliest generation in the
low bit. Keep these separate from the legacy duration flag in the trace.

Build `PresentationFloorCheck.cpp` as a standalone C++20 replay with assertions
enabled. Run without arguments for ticket and lifecycle checks. With
`--replay`, feed submission and presentation callback events in chronological
order for one capture. Each line has the event letter, generation, arrival
and submission timestamps for S or presented timestamp and zero for P, in
nanoseconds. It prints selected generations. Callback timing approximates
when the predictor received the presentation. Report counts per capture,
including missing timestamps and later intervals, at fixed vCPU count.

The absolute-time variant retains the same detector. Request a single target
16.45 ms after the previous presentation. When that callback is outstanding,
estimate the previous timestamp from the earlier generation plus 20.8415 ms.
Reject incompatible media and host clocks. Neither measured nor estimated
anchors advance a chain of scheduled frames. Compare against a fresh direct
control, including subsequent intervals and arrival-to-presentation latency.

The compensated variant advances that one request by one measured callback
period. This is a device-specific test constant. Validate the actual pair of
presentation intervals, the following interval and the arrival latency.
A lower rate of one pair shape alone is insufficient evidence of smoothing.

`turn_capture.py` builds three fixed foreground commands. Stop after the
second left stroke to read the launcher frame history before it rolls over.
The opposite stroke restores the original trajectory after inspection.
Compare the same guarded sequence with and without a bounded scheduler
trace. Keep both out of performance scores. Compare the last command with
the layer clock and the host arrival interval, including clock uncertainty.
A command boundary does not identify touch dispatch. Zero denotes an
unavailable render thread. Keep raw scheduler traces private.

`NativeStroke.swift` and `NativeStrokeCommand.swift.inc` implement an opt-in
foreground diagnostic through the existing virtual touchscreen. Check the
launcher before every stroke. Keep the same 850 ms path, absolute deadlines,
endpoints and final release. Compare forwarding a logical 120 Hz stream
with retaining one position per pair. On a missed deadline advance to the
newest eligible position. Cancel an incomplete contact on interruption.
No runtime coordinates, general touch API or persistent setting are exposed.
Compile the trajectory with `NativeStrokeCheck.swift` to check the replay.

`native_input.py` reports actual forwarded samples and counts skipped ticks.
Pair whole blocks in both orders. Include only adjacent generations within
each active stroke. The first sampled scanline change after contact is a
proxy, not a dispatch timestamp or a guarantee of visual response. Report
missing changes. Never compare the native sweep score directly with the
guest shell benchmark or attribute an unrelated launch to this selector.

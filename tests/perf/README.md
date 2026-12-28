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
  ([testing](../../docs/testing.md)); the Android runner also stops for a
  system alert and for a device that is not on this Mac's USB cable.
  Device-run artifacts omit device identifiers and display names.
  Attached Instruments or other sampling turns a run into a diagnostic
  capture.
- Summarize an accepted or rejected trial in
  [`../../docs/optimization-history.md`](../../docs/optimization-history.md).
  Do not add raw profiles, temporary paths, or a separate investigation
  document to the repository.

## Release qualification

[`qualify_judge.py`](qualify_judge.py) turns a release's performance runs into
verdicts by the workloads, margins and floors in
[`qualification.json`](qualification.json), a local baseline and the runs' result
files, in the formats [`qualify_inputs.py`](qualify_inputs.py) documents;
margins and floors are provisional until an A against A calibration, and
measured numbers stay outside the repository. Its `receipt` command binds the
verdicts to a clean commit, its accepted artifacts, the measured build and the
published baseline, and `verify-receipt` clears an archive only against that
baseline and the archive step's record of the same build. Nothing calls it
yet: it belongs before an application archive, beside
[`check-embedded-artifacts.py`](../../scripts/check-embedded-artifacts.py).

Its memory rows hold a release as its timed rows do. They score the
application's whole footprint and the memory the guest has in use, after boot,
at a workload's steady point and after it closes, and the footprint's peak over
a session, from captures that the runs record; no runner records them yet. A
memory row is WORSE only when the difference is also large enough in absolute
terms, which the manifest's `memory.worseAtLeastMiB` sets.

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
([Andarium](../../Andarium/README.md#automation)). A device on another Mac runs
through the [device route](../../docs/testing.md); a routed summary says which
wall-clock rows include the route's latency, and they are not comparable with
earlier rows.

For x86 dispatch qualification, `inspect_x86_dispatch.py` prints selector
instruction ranges and dynamic imports from digest-pinned guest ELF files
without running them. Check the branch predicates and their target before
choosing a timed workload. Instruction presence alone is not selector proof.

## x86-64 phone pairs

[`x86_phone_pairs.py`](x86_phone_pairs.py) measures a changed x86-64 engine
against its control on a connected iPhone, on the JIT or on the gadgets. Its
inputs are two x86_64 automation runtimes that
`package-ios-frameworks.sh --automation --runtimes x86_64` packaged and the
carrier application that
[`x86_phone_carrier.py`](x86_phone_carrier.py) builds. No guest image is
needed: the boot payload brings its own `/init` and the programs of
[`x86-phone-pairs.json`](x86-phone-pairs.json), or of the list `--programs`
names.

A program prints `bench KERNEL ARM batch=N ns_per_call=T` lines; each
program, kernel and arm is one row, and a `control` kernel's rows show the
machine's drift without being judged. Blocks boot control, new, new, control,
and the verdict (BETTER, WORSE or UNDECIDED) is
[`qualify_judge.py`](qualify_judge.py)'s paired interval at 4, 8 or 20 blocks.
A boot counts only when the carrier names the runtime it loaded, the engine
that ran and the phone. The two arms are different runtimes, except with
`--calibration`, which measures the harness itself. A run stops at a boot that
fails, at a refusal of the phone's tools and at any guest illegal instruction;
the same `--out` goes on from the complete blocks with the same arms and
settings on the same phone, except after an illegal instruction. `--dry` runs
it all against a scripted phone.

The JIT needs a debugger:
[`ios_jit_debugger.py`](../integration/support/ios_jit_debugger.py) for a phone
on this Mac's cable, or the site's device kit, named by `--device-kit`, for
one the [device route](../../docs/testing.md) reaches.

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

`presentation_pairs.py` measures the frequency of an observed long interval
with a short neighbor on either side. Pass the measured callback period and
an explicit tolerance. Report sensitivity to the tolerance and exclude centers
without both neighbors from the paired denominator. Keep matches separate
from direct timestamp joins. Intervals alone do not identify display slots.

`turn_capture.py` builds three fixed foreground commands. Stop after the
second left stroke to read the launcher frame history before it rolls over.
The opposite stroke restores the original trajectory after inspection.
For a within-sequence comparison, start recording before the first stroke
and keep the same foreground guard at both reversals. To vary order, use
the reverse sequence with its single left positioning stroke before the
measurement. Skip the extra return in this case. This keeps the four
strokes identical while changing which three are timed. A direction can
still correspond to a particular page. Check coverage for each interval.
Compare the same guarded sequence with and without a bounded scheduler
trace. Keep both out of performance scores. Compare the last command with
the layer clock and the host arrival interval, including clock uncertainty.
A command boundary does not identify touch dispatch. Zero denotes an
unavailable render thread. Keep raw scheduler traces private.

For archived fixed trajectories, `native_input.py` reports forwarded samples
and counts skipped ticks.
Pair whole blocks in both orders. Include only adjacent generations within
each active stroke. The first sampled scanline change after contact is a
proxy, not a dispatch timestamp or a guarantee of visual response. Report
missing changes. Never compare the native sweep score directly with the
guest shell benchmark or associate unrelated launches with it.

`CarrierWindow.swift.inc` is a bounded diagnostic for traced reversals.
Read the thread CPU clocks before and after each interval of interest.
Check virtual CPU count, counter continuity, clock alignment and sampling
coverage. A guest scheduled interval may include a host scheduling gap.
A carrier can also run unrelated work. Report overlap bounds whenever a
sample straddles a switch. No thread names or port numbers leave the task.

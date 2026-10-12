# Foreground heavy-work lane candidate (2026-10-12)

## Scope

The process-wide heavy-work budget keeps its historical behavior by default. A new `HeavyWorkLane` enum and overload on `CancelableHeavyWorkPermit` add an opt-in foreground lane without changing the existing one-argument ABI or cancellation contract.

`HeavyWorkQueue` keeps FIFO order within each lane. When a background waiter exists, no more than two foreground waiters are admitted consecutively; the next admission is the oldest background waiter. Cancelled waiters are removed before admission and never consume a permit. The queue remains bounded by `heavyWorkLimit()` and same-thread nesting still bypasses a second outer admission.

`ImageLoadCoordinator::Options::foregroundPrimary` defaults to `false`. When enabled, only primary image jobs pass `Foreground`; neighbors remain `Background`. Slideshow and dual-page loaders expose the candidate behind `JANUS_EXPERIMENTAL_FOREGROUND_LANE=1`; the default process path keeps the historical background FIFO until the end-to-end gate is met. Other coordinators, including CompareWindow, retain the default.

`TracedImageWorkPermit` forwards the selected lane while retaining the existing diagnostic wait/hold spans. Diagnostics-enabled traces also receive `scheduler.permit_lane_foreground` or `scheduler.permit_lane_background` instant events on the operation context; diagnostics-disabled construction still avoids event-name allocation.

## Validation

- Release build targets `tThreadPoolTuning`, `janus-base`, and `janus-ui`: passed.
- `tThreadPoolTuning`: 14 passed, 0 failed, 287 ms (`build/perf-next-foreground-lane-test-v2.txt`). Coverage includes same-lane FIFO, bounded foreground priority, background anti-starvation, and cancellation without quota consumption.
- Final affected regression: 6/6 CTest targets passed (`ThreadPoolTuning`, `SlideshowRequestE2E`, `SlideshowWindow`, `CompareWindow`, `DualPageWindow`, `SlideshowImageLoader`); the queue test reports 16/16.

These runs occurred while unrelated projects had background work active, so the comparison is not an exclusive-machine acceptance run. A paired current-source capture used the same Release binaries and 50 measured turns per arm:

| Scene / metric | lane off | lane on | change |
|---|---:|---:|---:|
| slideshow fast turn P50 | 37.20 ms | 36.62 ms | −1.6% |
| slideshow fast turn P95 | 78.86 ms | 73.30 ms | −7.0% |
| slideshow dwell turn P50 | 51.92 ms | 52.95 ms | +2.0% |
| slideshow dwell turn P95 | 62.16 ms | 62.72 ms | +0.9% |
| dual-page first paint P50 | 124.86 ms | 116.00 ms | −7.1% |
| dual-page turn P50 | 123.21 ms | 116.60 ms | −5.4% |
| dual-page close return P50 | 8.78 ms | 8.37 ms | −4.7% |

The lane improves the measured dual-page sample but does not meet the 20% end-to-end gate, and dwell slightly regresses. It therefore remains an opt-in experiment; no product speedup is claimed. Raw outputs and traces are retained under `build/perf-next-lane-off-*` and `build/perf-next-lane-on-*`.

## Risk and rollback

The lane is an admission hint, not a thread-priority change. Existing callers that use the one-argument permit and all options with the default remain background FIFO. The environment switch is explicit and defaults off; setting `foregroundPrimary` to `false` disables the policy without changing code paths. If later exclusive captures do not clear the gate, remove the opt-in wiring while retaining the tested base API for a later experiment.

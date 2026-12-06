# T9 benchmark regression checkpoint (2026-12-06)

## Attempt on wp/t9b `f8816fb` (NO RESULT)

**Command.** `benchmarks/run_all.sh --compositor headless-niri --egl-pair product-mesa build/bench/t9-product-mesa`. This is the Phase 3 gate command. The Release build succeeded with JGT SHA-256 `c9b01a8f…`. The run went from 09:50 to 10:36 UTC.

**Outcome.** The harness invalidated all 36 attempts, both JGT and QML, as `contaminated`. That is three attempts for each of the twelve slots. Its reason was "device-wide dGPU runtime-active counter changed". In each attempt, the discrete GPU's runtime-active time grew by the whole attempt length: for example, 75,601 ms over a 75.6 s attempt. As a result, `gate.py` reports no qualifying pair, and `regress.py` refuses the comparison: "no successful runs for jgt-product".

**Cause (VERIFIED at 10:36 UTC).**

- The discrete GPU's PCI runtime status was `active`. Its runtime-active time grew by 2,010 ms in 2 s.
- Two processes held `/dev/nvidia*` descriptors: the live niri session and a system monitor with GPU monitoring that the user had started.
- In the Phase 3 gate runs of 2026-12-05, the device stayed suspended, `idle.dgpu_runtime_active_ms` was 0 in every run, and the gate passed.
- The contamination comes from the host state, not from either target. The private compositor uses the boot-VGA Intel render node, as the recorded policy shows (`drm_driver=i915`, `boot_vga_matched=True`).
- The harness refusal works as designed.

**Next run.** Repeat on the final Task 3 revision, once the discrete GPU stays suspended with no GPU monitor holding the NVIDIA device. Run `regress.py` against [the Phase 3 baseline](../../../../../benchmarks/baselines/phase3-e12bdbe-product-mesa.json). Benchmark regression stays OPEN until then.

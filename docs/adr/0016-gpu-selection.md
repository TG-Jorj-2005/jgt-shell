# ADR-0016 GPU selection

**Status** Proposed  
**Date** 2026-12-04

## Context

Niri advertises dmabuf main device `226:128` (`renderD128`). EGL selected Mesa on the Intel device.
Default GLVND discovery also mapped NVIDIA libraries. The memory probe kept only the Intel render node open.
Niri holds NVIDIA device descriptors, yet the dGPU runtime-suspends: at 22:29 it had been active 111 s and suspended 3,532 s since boot. The D0 state captured at 21:45 was transient.
Pinning the glvnd vendor to Mesa saved 40.0 MiB RSS, 6.9 MiB anon and 12.4 MiB PSS at the probe's final stage. `eglInitialize` took 17.0–33.5 ms pinned against 30.9–34.2 ms by default. Rendering stayed on Mesa iris, and the dGPU stayed suspended.  
Evidence: `wayland-globals.txt`, `egl-gles-probe.txt`, `memory-floor.txt`, `glvnd-pinning-floor.txt`, `render-path-floor.txt`, `gpu-power-and-processes.txt`.

## Decision

- Follow compositor and platform GPU selection. Use dmabuf feedback to identify the compositor main device.
- When `EGL_EXT_device_query` and DRM node information are available, compare EGL and Wayland device identities.
- Emit `JGT-GPU-004` for a confirmed mismatch. Report unknown when either identity is unavailable.
- Avoid forced dGPU selection and NVIDIA telemetry tools such as NVML and `nvidia-smi`. Never read `/proc/driver/nvidia`.
- Keep vendor choice at the system default in normal startup.
- Offer `graphics.eglVendor` = `system` (default) or `mesa`. `mesa` sets `__EGL_VENDOR_LIBRARY_FILENAMES` to the Mesa vendor file before the first EGL call (or in the unit file).
- Allow `mesa` only when the main device's kernel driver is Mesa-served (for example i915, xe, amdgpu, radeon, nouveau or virtio_gpu). Refuse it with `JGT-GPU-006` when the driver is `nvidia`.
- Remove the variable from every child environment, so applications launched from the shell keep the system vendor order and PRIME offload keeps working.
- Decide default-on in Phase 3, after tests with outputs on both GPUs (here eDP-1 is on Intel; HDMI-A-3 and eDP-2 are NVIDIA connectors), across runtime power states, and on NVIDIA-only and AMD machines when available.

## Test-harness exception (pending owner acceptance, 2026-12-05)

The rule "never set `__EGL_VENDOR_LIBRARY_FILENAMES` in a child environment" binds product code: `apps/`, `libs/`, `modules/` and `backends/`. Product code complies. The shell spawns no processes, `jgtctl` removes the variable from the `jgt-gpu-probe` environment, and `jgt-gpu-probe` unsets it before its first EGL call.

Test and benchmark harnesses set it in two narrowly scoped cases:

- **Private test compositors.** `benchmarks/bench.py` pins the private headless Sway to Mesa. The compositor already renders on a Mesa-served boot-VGA node. Under the default vendor order, wlroots' EGL device enumeration kept the discrete GPU runtime-active for 7.3 s of 8 s. With the pin, it stayed at 0 ms.
- **The process under test, as the labelled variable of a measurement or fixture.** Examples are the `--egl-vendor mesa` what-if variant, which ADR-0016's Phase 3 gate requires, and the llvmpipe and init-failure fixtures in `tests/integration/`.

Every such run records the requested policy. The harness never sets the variable on the host session, the user's QML shell or any process outside its private runtime directory. Until the owner accepts this exception, AGENTS.md keeps its unqualified wording, and `docs/reports/evidence/task-02/AUDIT.md` lists the exception as an open decision.

## Alternatives considered

- Force Mesa by default to reduce resident mappings. This would override user or system choices and can fail on NVIDIA-backed sessions.
- Select an explicit DRM device in every setup. This adds cross-driver assumptions and can disagree with compositor rendering topology.

## Tradeoffs

Default selection preserves desktop graphics policy. Hybrid vendor discovery can incur resident mappings even when rendering stays on the iGPU.

## Consequences

- **Positive.** Doctor can distinguish a verified device mismatch from unavailable identity information.
- **Negative.** Driver-specific visibility and vendor override behaviour vary across installations.

## Verification

- Phase 1 gate. Report device match, mismatch and unknown from capability fixtures.
- Phase 3 gate. Compare default and Mesa-pinned runs for renderer identity, surfaces, RSS/PSS, device fds and child environments.
- Phase 10 gate. Validate supported hybrid and dedicated configurations, include external monitors, and separate existing compositor activity from shell behaviour.
- Require measured benefit and user review before considering broader override adoption.

## Review (v2, 2026-12-04)

The red-team review raised two points. First, dmabuf feedback describes import preferences, so pinning could break working paths. Verdict: ACCEPTED (device-identity check, guarded opt-in only). Second, it suggested deferring pinning until measured. Verdict: PARTIAL. The benefit is now measured, so pinning stays as a guarded opt-in. Source: `DECISIONS.md` v2 §7.

## Related requirements

`source-03.md` §§3–4, 9. `source-01.md` §3. `source-02.md` §9. `source-00.md` §§16, 24.

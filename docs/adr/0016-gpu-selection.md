# ADR-0016 GPU selection

**Status** Accepted for Phase 3 (2026-12-05). The `auto` default remains subject to the Phase 3 go/no-go review and the Phase 10 hardware matrix.  
**Date** 2026-12-04, updated 2026-12-05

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
- **Decision (2026-12-05)**. Default to `graphics.eglVendor = auto` subject to Phase 3 review. The implementation is in `apps/shell/egl_vendor.cpp`. The Mesa-driven kernel driver allowlist is i915, xe, amdgpu, radeon, nouveau, virtio_gpu, vmwgfx, msm, panfrost, v3d, vc4, etnaviv, lima, asahi and panthor. Resolve the compositor's default linux-dmabuf v4+ feedback device through sysfs. `auto` pins Mesa for explicitly allowlisted kernel drivers. `mesa` also permits identified drivers outside the allowlist, with both policies refusing the NVIDIA proprietary drivers. Missing feedback, unresolved drivers, unavailable Mesa manifests and any explicit override in `__EGL_VENDOR_LIBRARY_FILENAMES`, `__EGL_VENDOR_LIBRARY_DIRS`, `__NV_PRIME_RENDER_OFFLOAD` or `DRI_PRIME` leave selection to EGL. `system` always leaves selection to EGL.
- Find the Mesa vendor manifest in GLVND's standard directories and pass its path to the OpenGL ES backend. Apply the pin in the shell process just before the backend's first EGL call. Clear the backend-managed variable right after display discovery and before `eglInitialize`. GLVND reads the vendor list once at the first EGL call, and `eglInitialize` starts driver threads that may call `getenv` concurrently. Strip the variable from every product child environment.
- Record policy, main device driver, selected vendor mode and reason in status, Doctor and the startup log. Report `JGT-GPU-006` when an explicit Mesa request fails a guard, with explicit user environment overrides treated as intentional.

Challenge: Keep `system` as the default if paired isolated runs on hybrid, NVIDIA-only or AMD configurations show a renderer or output regression with `auto`. Include external outputs and runtime power states in the comparison.

## Test-harness exception (accepted by the owner with conditions, 2026-12-05)

The rule "never set `__EGL_VENDOR_LIBRARY_FILENAMES` in a child environment" binds product code: `apps/`, `libs/`, `modules/` and `backends/`. Product code complies. The shell spawns no processes, `jgtctl` removes the variable from the `jgt-gpu-probe` environment, and `jgt-gpu-probe` unsets it before its first EGL call.

Test and benchmark harnesses set it in two narrowly scoped cases:

- **Private test compositors.** `benchmarks/bench.py` pins the private headless Sway to Mesa. In `headless-niri` matrices it also pins the nested niri (`niri_egl_vendor=mesa`, recorded in every row's compositor policy). The compositor already renders on a Mesa-served boot-VGA node. Under the default vendor order, wlroots' EGL device enumeration kept the discrete GPU runtime-active for 7.3 s of 8 s. With the pin, it stayed at 0 ms.
- **The process under test, as the labelled variable of a measurement or fixture.** Examples are the `--egl-vendor mesa` what-if variant, which ADR-0016's Phase 3 gate requires, and the llvmpipe and init-failure fixtures in `tests/integration/`.

Every such run records the requested policy. The harness never sets the variable on the host session, the user's QML shell or any process outside its private runtime directory.

The owner accepted the exception on 2026-12-05 on four conditions. Each is backed by evidence:

- **Isolated.** The variable is set only on processes the harness starts inside its private runtime directory: the headless compositor, the reference QML fixture and labelled fixtures. Product code never sets it on a child. `benchmarks/bench.py` strips inherited copies.
  - The eight `gles_*` tests in `tests/integration/CMakeLists.txt` run under `cmake -E env --unset=__EGL_VENDOR_LIBRARY_FILENAMES`.
  - `shell_smoke_*` and the `shell_e2e.py` modes pin the shell under test to the Mesa vendor file as their labelled llvmpipe fixture. `gpu-failure` points it at a nonexistent file. `shell_e2e.py` removes inherited copies first.
  - `jgtctl_offline`, `jgtctl_link_isolation` and `wayland_smoke` neither unset nor set it. `jgtctl` does not load EGL.
  - The `niri_real` parity fixture runs its nested niri and the shell under the default vendor order, with no pin.
  - Checks: `tests/integration/gles_smoke.cpp` asserts that the backend applied its pin and cleared it after initialization. `tests/unit/gles/vendor_pin.cpp` covers the pin's override handling, and `tests/integration/jgtctl.cmake` asserts that `jgt-gpu-probe` starts without the variable.
- **Documented.** This section, AGENTS.md and the benchmark README describe every case. Every benchmark row records the target policy, compositor policy, EGL vendor, GL renderer and selection reason (`summary.md`, "Actual run order").
- **Reproducible.** `benchmarks/run_all.sh --compositor headless-niri --egl-pair product-mesa|product-system OUT` performs a fresh, clean release build. It records Git HEAD, dirty state and the SHA-256 of both executables, and fails if any of them changes during the matrix.
- **Does not conceal production compatibility problems.** Product pairs run the JGT target with no injection (`product` policy, scope "no target injection"), so the shell selects its vendor itself, as in production. The `product-system` pair compares that shell with the QML shell under the system's default vendor order. Any regression of `auto` therefore shows up without a harness override. Configurations where `auto` falls back to EGL (NVIDIA driver, unknown driver, missing feedback, user override) are covered by unit tests of the policy (`tests/unit/shell/egl_vendor.cpp`), and they run exactly as `system`. OPEN (OPEN-6): that fallback has been exercised only by unit tests. It is untested on physical AMD, NVIDIA-primary and other hybrid hardware.

AGENTS.md states the product rule and refers to this exception.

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

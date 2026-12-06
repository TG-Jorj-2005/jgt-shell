# T9b resource soak evidence (2026-12-06)

## Environment

- **Host.** Fedora 45, kernel 7.3.6-300.fc45, 13th Gen Intel Core i7-13650HX with 20 logical CPUs. Development laptop, not a controlled benchmark host.
- **Compositor.** Private headless Sway 1.12 started by `tests/integration/headless-sway.sh`, with a private runtime directory, a private fake niri socket and the shell's own IPC socket.
- **Renderer.** Mesa 26.2.8 llvmpipe through the Mesa glvnd vendor file, with `LP_NUM_THREADS=2`. Unsanitized runs set `GLIBC_TUNABLES=glibc.malloc.mmap_threshold=1048576`, as `shell_e2e.py` does.
- **Isolation.** Nothing touched the live session, its niri socket, its D-Bus or its PipeWire.

The test is described in [TESTING.md](../../../../../TESTING.md#resource-soak-task-3-t9). Each cycle reconnects niri with new app ids and runs eleven IPC cases. The connection-limit check runs every ten cycles.

## Runs (MEASURED)

FDs, threads and RSS were taken from `/proc/<pid>` after two warm-up cycles (baseline) and after a settle of up to 3 s (final).

| Run | Build | Cycles | IPC rounds | Time | FDs | Threads | RSS KiB | Result |
|---|---|---:|---:|---:|---|---|---|---|
| `ctest -R '^shell_soak$'` | debug | 40 | 462 | 5.0 s | 20 → 20 | 7 → 7 | 137,912 → 138,008 (+96) | pass |
| Probe | debug | 500 | 5,522 | 61.3 s | 20 → 20 | 7 → 7 | 138,096 → 139,208 (+1,112) | pass on resources |
| Probe | debug | 1,000 | 11,022 | 122.5 s | 20 → 20 | 7 → 7 | 138,032 → 140,208 (+2,176) | exceeds 2 MiB, see below |
| Probe | debug | 1,500 | 16,522 | 185.9 s | 20 → 20 | 7 → 7 | 137,600 → 139,744 (+2,144) | exceeds 2 MiB, see below |
| Probe, LeakSanitizer | asan-ubsan | 100 | 1,122 | 12.9 s | 20 → 20 | 7 → 7 | not checked (ASan quarantine) | pass, exit status 0 with `detect_leaks=1` |
| `ctest -R '^shell_soak_asan_ubsan$'` | asan-ubsan, `JGT_ENABLE_ASAN_UBSAN_E2E=ON` | 40 | 462 | 5.3 s | 20 → 20 | 7 → 7 | not checked (ASan quarantine) | pass, exit status 0 with `detect_leaks=1` |

**Diagnostics rate.** Over the 40-cycle run, the shell logged 11 `JGT-IPC-003`, 5 `JGT-IPC-004`, 5 `JGT-IPC-005` and 11 `JGT-NIRI-001` lines. The 1,500-cycle probe logged about one line per second per code, each with a `suppressed` count. The per-(module, code) limit holds: a burst of 8, then one per second. An uninterrupted stream of bad requests can therefore still add about 1 KiB of log per second per code.

## RSS growth in the long probes

**RSS series.** RSS moved in two steps and then stayed flat. These are 1,500-cycle probe samples, in KiB:

| Cycle | 50–350 | 400–750 | 800–1,500 |
|---|---:|---:|---:|
| RSS | 137,688 | 138,716 | 139,744 |

The 1,000-cycle probe showed the same shape:

| Cycle | 50–150 | 300 | 400 | 800–1,000 |
|---|---:|---:|---:|---:|
| RSS | about 137,940 | 138,040 | 139,068 | 140,096 |

**Mappings.** Compared with `/proc/<pid>/smaps` at the baseline of the 1,000-cycle probe, the final state had:

- two new anonymous mappings of 1,032 KiB each, both fully resident;
- `[heap]` RSS up by 120 KiB;
- one 10,244 KiB anonymous mapping replaced by another of the same size;
- no other change.

**Source of the mappings.** For one 1,000-cycle run, gdb was attached to the test shell from its start, with a breakpoint on `mmap64` for lengths of 1–1.125 MiB. It caught three 1,056,768-byte allocations. All three had this stack:

```
posix_memalign
llvmpipe_resource_create_all          (libgallium-26.2.8.so)
u_upload_alloc
st_upload_constants
st_prepare_draw
_mesa_DrawElementsBaseVertex
jgt::gles::Renderer::draw             (backends/rendering/opengles/src/renderer.cpp:1067)
```

These are Mesa's 1 MiB constant-upload buffers on llvmpipe, not JGT allocations. JGT's own heap grew by 120 KiB over 1,000 cycles.

**Conclusion.**

- The growth is a bounded set of driver upload buffers. No further step occurred from cycle 800 to cycle 1,500.
- The debug test keeps the 2 MiB limit at 40 cycles, about 96 KiB from its baseline.
- In the sanitized run, LeakSanitizer reports unreachable leaks.

**Limitations.**

- Reachable growth that is smaller than the limit over 40 cycles is visible only in the long probes.
- The measurements are on llvmpipe. Hardware drivers use other upload paths. They are not measured here.

## Mutation check (MEASURED)

The T9a IPC fix was reverted in the shell: `readFrames()` returned false again on end-of-stream inside a frame. The debug soak then failed after 1.0 s, in its first round of IPC cases during warm-up, with `IPC case truncated-header: []`. The case expected two replies and got none. With the fix restored, the test passed.

## Open

- **Sanitized soak in CI.** `shell_soak_asan_ubsan` is registered only with `-DJGT_ENABLE_ASAN_UBSAN_E2E=ON`, like `shell_e2e_asan_ubsan`, so the default `asan-ubsan` suite does not run it. Both passed in a separate build with the option on (table above; `shell_e2e_asan_ubsan` took 7.5 s).
- **Hardware drivers.** Long probes on Intel, AMD and NVIDIA hardware drivers are part of the hardware matrix in [COMPATIBILITY.md](../../../../../COMPATIBILITY.md). They are not run here.

## Tier 2 checkpoint (MEASURED)

On this branch (main `3f27df5` plus T9a and T9b, debug build), the Tier 2 checks passed on 2026-12-06. Raw output is in [tier2.txt](tier2.txt).

| Check | Fixture | Result |
|---|---|---|
| Adapter wire contract | niri 26.04 nested in private headless Sway | 15/15 |
| `parity_checks.py` | Fake niri on llvmpipe | PASS |
| `parity_checks.py` | niri 26.04 nested in private headless Sway, Mesa i915 | PASS |

This is an intermediate checkpoint. T5b, T6b, T6c, T8b and the shell-side T7 work are not in it. Repeat the run on the final Task 3 revision.

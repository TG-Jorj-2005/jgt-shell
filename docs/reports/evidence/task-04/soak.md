# Task 4 resource soak (R9, 2026-12-07)

The test is the Task 3 resource soak, [tests/integration/shell_soak.py](../../../../tests/integration/shell_soak.py), described in [TESTING.md](../../../../TESTING.md#resource-soak-task-3-t9). Each cycle reconnects a private fake niri with new app ids and runs eleven hostile or valid IPC cases. Every ten cycles, the test fills all sixteen IPC connection slots.

- **Build.** Tip of `wp/r9-hardening` on `febadc6`, which has R1–R8 and R10 merged.
- **Host.** Fedora 45, kernel 7.3.6, i7-13650HX. Development laptop, not a controlled host.
- **Environment.**
  - Private headless Sway, the Mesa vendor file, llvmpipe with `LP_NUM_THREADS=2`.
  - Unsanitized runs set `GLIBC_TUNABLES=glibc.malloc.mmap_threshold=1048576`.
  - The private PipeWire is absent, so the audio reconnect campaign runs its bounded budget and stops with JGT-AUDIO-004 and JGT-RECOVERY-001. This is the expected Task 4 behaviour.
- **Commands.** Run from `tests/integration`:

```sh
./headless-sway.sh python3 -E -B shell_soak.py build/debug/apps/shell/jgt-shell --mesa-vendor /usr/share/glvnd/egl_vendor.d/50_mesa.json --cycles 1000
JGT_INSPECT=1 ./headless-sway.sh python3 -E -B shell_soak.py build/debug/apps/shell/jgt-shell --mesa-vendor … --cycles 1000
JGT_INSPECT=1 ./headless-sway.sh python3 -E -B shell_soak.py build/asan-ubsan/apps/shell/jgt-shell --mesa-vendor … --cycles 100 --sanitized
```

## Runs (MEASURED)

| Run | Inspector | Cycles | IPC rounds | Time | FDs | Threads | RSS KiB | Soak verdict |
|---|---|---:|---:|---:|---|---|---|---|
| debug | off | 1,000 | 11,022 | 125.5 s | 23 → 23 | 8 → 8 | 144,708 → 146,984 (+2,276) | fails its 2 MiB RSS check |
| debug | on (`JGT_INSPECT=1`) | 1,000 | 11,022 | 126.4 s | 23 → 23 | 8 → 8 | 144,836 → 147,264 (+2,428) | fails its 2 MiB RSS check |
| debug, smaps sampler | off | 1,500 | 16,522 | 189.1 s | 23 → 23 | 8 → 8 | 145,116 → 147,416 (+2,300) | fails its 2 MiB RSS check |
| debug, VMA sampler | off | 1,000 | 11,022 | 127.7 s | 23 → 23 | 8 → 8 | 145,072 → 147,496 (+2,424) | fails its 2 MiB RSS check |
| asan-ubsan, LeakSanitizer | on | 100 | 1,122 | 13.0 s | 23 → 23 | 8 → 9 | not checked (ASan quarantine) | **pass**: exit 0 with `detect_leaks=1` |

- **Logger.** Every run respected the per-(module, code) rate limit.
- **Inspector.** Enabling it changed neither the descriptor nor the thread counts. Its RSS difference is within run-to-run variation.
- **Task 3 comparison.** Task 3 measured 20 FDs and 7 threads at `f5256be`. Task 4 holds three more descriptors for its whole lifetime:
  - the PSI trigger on `/proc/pressure/memory` (R3);
  - two more directory descriptors under the private XDG `jgt-shell` directories. By code reading, these are supervision's pinned state directory and the descriptor its crash handler opens in advance (R2).

  The thread set seen in `/proc/<pid>/task`: four `jgt-shell` threads, two llvmpipe, one Mesa disk-cache and one fontconfig.

## Attribution of the RSS step (MEASURED)

The soak's 2 MiB limit was set for its 40-cycle CTest run. The long probes exceed it, as in Task 3, where 1,000 and 1,500 cycles gave +2,176 and +2,144 KiB.

To attribute the growth, an external sampler read `/proc/<pid>/smaps` every 5 s without touching the process. It recorded RSS, `[heap]` RSS and every resident anonymous mapping.

**1,500-cycle run.**

- RSS stepped up twice and then stayed at 147,416 KiB from about cycle 630 to cycle 1,500.
- `[heap]` stayed at 28,192 KiB from 20 s to the end.

**1,000-cycle run with the full anonymous-mapping list**, from the soak's own baseline at 30 s to the end:

| Component | RSS change |
|---|---:|
| Total RSS | +2,068 KiB |
| `[heap]`, the main malloc arena | +4 KiB |
| glibc thread arena (64 MiB-aligned heap) | +8 KiB |
| Two new anonymous mappings of exactly 1,032 KiB | +2,056 KiB |
| One address reservation extended from 10,244 to 20,488 KiB | +172 KiB resident |

- RSS was flat from 75 s to the end.
- The two 1,032 KiB mappings, 1,056,768 bytes each, match the Mesa llvmpipe constant-upload buffers that Task 3 traced with gdb to `u_upload_alloc` → `llvmpipe_resource_create_all` ([task-03/t9b/soak.md](../task-03/t9b/soak.md)). This run attributes them by size and lifetime only; gdb was not repeated.

**Conclusion.**

- JGT's own allocations grew by about 12 KiB over 1,000 cycles.
- The step is a bounded set of software-renderer buffers that stops growing.
- LeakSanitizer finds no leak.

The long-probe 2 MiB check therefore fails for the same documented llvmpipe reason as in Task 3. The limit and the test were not changed. Hardware drivers use other upload paths, and they are not measured here.

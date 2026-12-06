# Task 4 report: advanced diagnostics, security, reliability and recovery

Status: **complete**. The code is final at `9403af0`; the report commit adds this report, the benchmark evidence and the final plan. Stopped before Task 5.

Evidence labels: VERIFIED means a test or command ran and passed. MEASURED means a number from a recorded run. DOCUMENTED means it is only described. OPEN means it is not done.

## Authorization and scope

On 2026-12-06 the user pasted "JGT SHELL — TASK 4/5" and asked for it to be executed. The plan, with packages R1–R10 and the state-file contracts, is [docs/tasks/TASK-04-PLAN.md](../tasks/TASK-04-PLAN.md).

The user later approved developing `jgt-lock` as a separate process (spec §12) and installing `pam-devel`, which was installed with pkexec as 1.7.2-4.fc45. The following were never authorized and were never done:

- deploying `jgt-lock` or replacing swaylock;
- any `/etc/pam.d` change;
- a live lock or collecting the password;
- touching the live niri session, QML shell, swayidle or system services;
- installing other packages, uploading diagnostics, pushing or publishing.

Every test ran in private environments: headless Sway, a fake niri, private D-Bus and PipeWire, and temporary XDG roots.

## Deliverables (spec §16)

| Deliverable | Where | Evidence |
|---|---|---|
| Completed JGT Diagnostics | `libs/diagnostics` (R1) | Sequence numbers, operation IDs, aggregation of repeated records, a real-time-safe path, flush and shutdown, and per-module verbosity. Unit tests; the soak's logger-rate check. VERIFIED |
| Structured error catalogue | `libs/core/error_catalogue.json` (`jgt.errors.v2`, 109 codes, with cause certainty) | `error_catalogue_documentation` keeps it in step with the [TROUBLESHOOTING.md](../../TROUBLESHOOTING.md#error-catalogue) table. VERIFIED |
| Service health | `HealthReport` with state, cause (None, OptionalUnavailable, Dependency, Failure), code and recovery | IPC `status`, Doctor and bundle tests. VERIFIED |
| Functional JGT Doctor | `jgtctl doctor [--full] [--json] [--module] [--fix --dry-run]`, `diagnostics`, `capabilities`, `recovery …` (R4) | `jgtctl_offline` runs Doctor with no shell and no renderer. VERIFIED |
| Safe Mode | `--safe-mode`, `--no-extensions`, `--no-effects`. Escalated Safe Mode latches; explicit Safe Mode lasts one start (R2) | `supervision_e2e_{escalation,safe-flags,storage-latch}`. VERIFIED |
| Recovery manager | `RecoveryBudget`, provider isolation, audio, niri, GPU, wallpaper and memory recovery, `recovery.jsonl` (R3) | `supervision_e2e_runtime-*` and unit tests. VERIFIED |
| Watchdog integration | `sd_notify` READY, STATUS and WATCHDOG from main-loop progress; `packaging/systemd/jgt-shell.service` (shipped, not installed) | `supervision_e2e_watchdog{,-disabled}` with a private `NOTIFY_SOCKET`. VERIFIED |
| Support bundle generator | `jgtctl report create --redact` (R5, hardened in R8) | `jgtctl_report_privacy` and `jgtctl_report_live`, with seeded markers. VERIFIED |
| Developer inspector | `--inspect` or `JGT_INSPECT=1`, IPC `inspect.*`, `jgtctl inspect` (R6) | `inspector_e2e_{disabled,enabled,budgets}`. VERIFIED |
| Security audit and updated threat model | [SECURITY.md](../../SECURITY.md) (R8 section) | An independent Codex audit; the lead verified and fixed the findings. See below |
| Secure session locking | `apps/lock` (`jgt-lock`, R10), [ADR-0021](../adr/0021-jgt-lock.md) | `lock_e2e_*` with a fake authenticator in private Sway. Real PAM and a real compositor are **not** validated (OPEN, manual) |
| Fault injection suite | [fault-matrix.md](evidence/task-04/fault-matrix.md) (R7) | 22 §13 items plus support-bundle publication. 14 covered, 9 added, no gap. VERIFIED |
| Sanitizer and reliability results | Below, plus [static-analysis.md](evidence/task-04/static-analysis.md) and [soak.md](evidence/task-04/soak.md) | VERIFIED and MEASURED |
| TROUBLESHOOTING, SECURITY and TESTING updates | The root documents | Each package updated them; R8 and R9 finished them |

## Packages

| ID | Commit | Result |
|---|---|---|
| R1 Diagnostics core and catalogue v2 | `a9505d7` | 19 new codes, certainty on every entry, finer module IDs, `HealthCause`. The lead fixed an aggregation crash and a delayed-record bug that the full suite found. |
| R4 Doctor and `jgtctl` families | `1d310ba` | Versioned JSON (`jgt.doctor.v2`), check families, `--fix --dry-run`, works offline. The lead restored the GPU probe semantics and fixed an unsequenced move. |
| R2 Supervision and Safe Mode | `607af11` | `startup.json` state machine, crash marker, watchdog, flags. The lead finished the E2E suite and found two defects: `safe-mode --clear` raced a running shell, and explicit `--safe-mode` latched. Both are fixed. |
| R10 `jgt-lock` | `808b766` | ext-session-lock-v1, PAM in an isolated helper, a locked buffer, a fake authenticator in Debug only. Not deployed. |
| R5 Support bundle | `73d38c3` | Allowlisted, bounded, owner-only and local. |
| R3 Runtime recovery | `1f87c3b` | The lead found and fixed a real defect: on kernel 7.3.6, unprivileged PSI triggers wake every 2–3 s with no stall, which kept the shell in Reduce. `PsiTriggerFilter` now confirms each wakeup against the kernel `some total=`. |
| R6 Inspector | `96a392c` | Opt-in at startup only, bounded replies, titles only on request, build IDs, profiling guide. |
| R8 Security audit fixes | `d7d6090` | See Security audit. |
| R7 Fault injection | `febadc6` | O_TMPFILE writes with stale temp pruning (a real defect: SIGKILL left temp files), and config promotion health. The lead fixed a health overwrite in the Codex change. |
| R9 Validation and hardening | `393ca28`, `dc32f1f`, `9403af0`, plus the report commit | Static-analysis hardening, evidence, documentation and this report. |

## Security audit (spec §11, R8)

**Method.** An independent read-only Codex review of `f5256be..96a392c`, prioritized as jgt-lock, support bundle, inspector, supervision state, logger, IPC and OS layer, then dependencies. The audit returned **HOLD** with 1 high, 5 medium and 2 low findings. The lead checked every finding in the code before acting on it.

| Finding | Severity | Disposition |
|---|---|---|
| Test hooks reachable in a Release build through a multi-config generator | High | Fixed. Configure refuses them outside a single-config Debug build. `lock_production_auth_only` proves this for Release and Ninja Multi-Config. |
| A failed `mlock` left the password buffer usable | Medium | Fixed. The locker refuses to start (JGT-LOCK-004) before it requests the lock. Unit test with `RLIMIT_MEMLOCK` set to 0. |
| Report directory could be substituted in a shared parent | Medium | Fixed. The parent must not be writable by others unless it is sticky. Tested with group-writable, world-writable and sticky parents. |
| Free text from niri in the bundle's version field | Medium | Fixed. Only the numeric version and a hexadecimal revision are kept. The live test seeds a labelled version. |
| Inspector titles reachable by any same-UID IPC client while inspection is enabled | Medium | Accepted and documented (SECURITY.md, ADR-0011). Inspection is a startup-only opt-in, and same-UID clients can already read titles from niri. |
| Safe Mode latch lost on a crash-marker read or `startup.json` write failure | Medium | Fixed. Two E2E tests; both fail on the old code (negative controls). |
| PID reuse could attribute another process to the shell in the bundle | Low | Fixed. Reads go through one verified `/proc/<pid>` descriptor. |
| File deadlines are cooperative | Low | Documented. |

The spec §11 areas outside the Task 4 diff were reviewed in Tasks 2 and 3 (T9 security reviews; see TASK-03.md and the SECURITY.md STRIDE table):

- IPC peer identity, socket permissions, schemas and size limits;
- configuration parsing, archive extraction, path traversal and symlinks;
- image decoding, desktop entries and external process execution;
- D-Bus metadata, extension trust and resource exhaustion.

Task 4 re-exercised them through the fault matrix and the soak. Thread and memory safety rest on the ASan/UBSan and TSan suites and the fuzzers. Passing sanitizers are not proof that no defect exists.

**Dependencies.** Task 4 adds PAM (`pam-libs` 1.7.2-4.fc45, BSD-3-Clause AND GPL-2.0-or-later) and new consumers of cairo, xkbcommon and wayland-client, all in `jgt-lock`. `jgtctl` links `systemd-libs` and can run `coredumpctl`. The licences come from local RPM metadata. The installed PAM changelog lists fixes for CVE-2026-54411 and CVE-2024-10963. No network advisory lookup was made.

## Secure session locking (spec §12)

**Production.** Swaylock and the existing `niri-lock` integration remain the production locker and were not changed. Their audit is in SECURITY.md "Locking and privileged operations".

**`jgt-lock`, developed and not deployed.**

- **Design.** It unlocks only after the compositor confirms `locked` and PAM succeeds from the active attempt while the submitting seat keeps focus. Escape, focus or seat loss, and a 30 s deadline each cancel the attempt.
- **Failure handling.** A crash, SIGTERM or helper death leaves the session locked.
- **PAM helper.** Forked, with a cleared environment, closed descriptors, `PR_SET_PDEATHSIG` and `PR_SET_DUMPABLE` 0.
- **Password buffer.** Mapped with `MADV_DONTFORK`, `MADV_DONTDUMP` and `mlock`, and zeroed with `explicit_bzero`. The buffer is required; the copy PAM's conversation ABI needs is a documented residual.

**Automated evidence, VERIFIED.** The `lock_e2e_{flow,crash,editing,missing-pam}` tests run with the fake authenticator in private headless Sway. Unit tests cover the buffer, the backoff and service-name validation.

**OPEN, manual, needs user approval.** Per SECURITY.md §5:

- real PAM: success, wrong password, multi-prompt, stalled;
- real niri lock and recovery after the locker dies;
- multiple physical outputs, hotplug, suspend and resume.

Replacing swaylock needs this validation, a reviewed `/etc/pam.d/jgt-lock` and the user's explicit approval.

## Reliability validation (spec §14)

### Full test suite at the final revision

VERIFIED at `9403af0` with `.dev/fullsuite.sh`, which builds and tests four presets. Every build had zero warnings or errors.

| Preset | Tests run | Passed | Skipped | Failed |
|---|---:|---:|---:|---:|
| debug (GCC 16.2.1) | 420 | 419 | 1 | 0 |
| debug-clang (Clang 23) | 420 | 419 | 1 | 0 |
| asan-ubsan | 381 | 377 | 4 | 0 |
| tsan | 380 | 376 | 4 | 0 |

The clean Release build made by the benchmark compiles product code with no warnings. It reports 6 known GCC `-Wmaybe-uninitialized` warnings in `tests/integration/clipboard_smoke.cpp`, from libstdc++ `std::move_only_function` at `-O2`. These are the Task 2 class of warning, and the file is unchanged since Task 3.

Task 3 ended with 360 tests in debug, 343 in ASan and 342 in TSan. Task 4 added the following test groups:

- the supervision, inspector, report and lock E2E tests;
- the storage fault tests;
- the D-Bus delay and disappearance tests;
- the matching unit tests.

Skips are explicit and expected:

- the SVG budget test, in every preset;
- the fatal-handler and allocator tests under sanitizers;
- the `mlock` observation under ASan and TSan, whose runtimes turn `mlock` into a successful no-op.

LeakSanitizer runs in the ASan preset (`detect_leaks=1`). TSan runs separately.

### Static analysis

clang-tidy (LLVM 23.1.6) and cppcheck 2.22.0 ran over every source in `apps/` and `libs/`, all 187 translation units. Neither found an actionable defect in Task 4 code beyond two hardening changes, which were made:

- explicit-length `%.*s` for string views in the journal sink and the locker;
- `from_chars` instead of `sscanf` for `JOURNAL_STREAM`.

The full triage is in [static-analysis.md](evidence/task-04/static-analysis.md).

### Fault injection

Every §13 item has a test in a private environment that checks the real recovery outcome ([fault-matrix.md](evidence/task-04/fault-matrix.md)). The LD_PRELOAD storage interposer returns ENOSPC or EACCES at a chosen atomic publication without filling a disk or mounting anything.

Defects found and fixed:

- an interrupted write left a temp file permanently;
- config promotion failures were invisible in health;
- the Safe Mode latch was lost under storage faults;
- `safe-mode --clear` raced a running shell;
- explicit Safe Mode latched;
- spurious PSI wakeups kept the shell in Reduce.

### Soak

MEASURED. The evidence is in [soak.md](evidence/task-04/soak.md).

| Run | FDs | Threads | RSS growth | LSan |
|---|---|---|---:|---|
| 1,000 cycles, inspector off | 23 → 23 | 8 → 8 | +2,276 KiB | — |
| 1,000 cycles, inspector on | 23 → 23 | 8 → 8 | +2,428 KiB | — |
| 1,500 cycles, inspector off | 23 → 23 | 8 → 8 | +2,300 KiB | — |
| ASan/UBSan, 100 cycles, inspector on | stable | stable | — | clean |

- **The 2 MiB check fails on the long probes.** The soak's own check, sized for its 40-cycle CTest run, fails on every long probe, as it did in Task 3. The test and its limit were not changed.
- **Attribution from `/proc/<pid>/smaps`.** Of +2,068 KiB, 2,056 KiB are two new anonymous mappings of exactly 1,032 KiB. They match the Mesa llvmpipe upload buffers that Task 3 traced with gdb. The main heap grew by 4 KiB and the thread arena by 8 KiB.
- **The growth stops.** RSS is flat from about cycle 630 to cycle 1,500.
- **Hardware drivers** were not soaked.

### Diagnostic resource budgets (spec §10)

MEASURED on the Release build at `9403af0`. The test is `inspector_e2e_budgets`, which starts the shell twice in private headless Sway, once with `JGT_INSPECT=0` and once with `JGT_INSPECT=1`, and reads `diagnostics_memory` from IPC `status`. Three repetitions gave identical numbers.

| Budget (spec §10) | Target | Inspection off | Inspection on |
|---|---|---:|---:|
| Recent event ring | ≤ 512 KiB | 524,288 B capacity, 1,375 B used | same |
| Tracked retained diagnostic memory | < 5 MiB | 637,421 B | 645,813 B (+8,392 B: 8,208 B timer-lateness history, 168 B inspector history, 16 B frame samples) |
| Application-managed logs | ≈ 20 MiB | `shell.jsonl` plus three rotations at 5 MiB each = 20 MiB, enforced in `appendFile` | same |
| Expensive instrumentation | off by default | the inspector, frame samples and timer-lateness history are not allocated | allocated only when enabled at startup |
| Continuous monitoring | none unnecessary | the inspector adds no timer; it records lateness of the loop's existing timers | same |
| External telemetry | none | no network path; support bundles are local files | same |

- **Whole-process RSS.** It varied by up to 6 MiB between back-to-back starts, and the inspection-on start was lower in all three repetitions. RSS therefore cannot resolve an 8 KiB difference; the tracked byte counts are the measurement.
- **Debug build.** It gives the same 8,392 B delta (636,461 → 644,853 B).
- **Soak.** The 1,000-cycle soak changed by 0.7% in duration and not at all in descriptors or threads with the inspector on (see Soak).

### Benchmark gate

MEASURED. The evidence is in [benchmark.md](evidence/task-04/benchmark.md). There are two runs of the Phase 3 gate command, 12 interleaved runs each. All 24 are `ok`, none is dGPU-contaminated, and they run on Mesa on i915.

| Check | Gate run (`9403af0`) | Dock visible (diagnostic) | Task 3 final |
|---|---|---|---|
| Pss_Anon, JGT / QML (limit 50%) | 48.11% | 48.27% | 47.63% |
| Private excluding clean file (limit 30 MiB) | 20.72 MiB | 20.76 MiB | 20.54 MiB |
| Cold start to first presentation (limit 500 ms) | 107.6 ms | 115.7 ms | 123.7 ms |
| `gate.py` | PASS | PASS | PASS |
| `regress.py` against `e12bdbe` | 14/15; `frame_cpu_us.p95` flagged | 15/15 | 14/15; the same flag |

- **The flag has the cause found in Task 3.** With the auto-hide dock default, a workspace switch repaints only the bar. That halves the frame samples, so the nearest-rank p95 lands on a startup-sized frame.
- **Like-for-like comparison.** With the dock pinned visible, p95 is 1851 µs against 1946 µs in the baseline. Against Task 3's dock-visible run, p50 is 343 µs against 333 µs, and max is 6200 µs against 6234 µs.
- **Within tolerance:**
  - descriptors went from 19 to 22, from the PSI trigger and two supervision directory descriptors;
  - Pss_Anon grew by 190–200 KiB over Task 3;
  - idle context switches went from 0.45/s to 0.58–0.68/s, below the 0.825/s limit and below QML's 0.758/s. The source is not attributed in the benchmark environment. A 60 s `strace` of an idle shell in a private environment showed no PSI wakeup, only the minute clock and two timers about 30 s apart (see benchmark.md). Idle CPU is 0.017–0.025%, against a 0.1% target.
- **Lite RSS** (about 84 MiB) still misses its non-gating 45 and 80 MiB budgets.

## Known limitations and residual risks

- **`jgt-lock`.** Manual validation is OPEN, and no PAM service file is installed. The PAM response copy sits in the helper's pageable heap. In sanitizer builds `mlock` is a no-op, so the protection is observable only in normal builds.
- **Inspector.** While enabled, it exposes titles to same-UID IPC clients (accepted).
- **Support bundle deadlines** are cooperative: a stalled filesystem call can exceed them.
- **State directory.** If it cannot be opened at all, the start is normal and reports JGT-SUP-007; a latch cannot be read without it.
- **Temporary files.** A kill between `linkat` and `rename` leaves a named temp file. The next successful publication in that directory removes it once it is 10 minutes old.
- **Task 3 residuals** remain as listed in SECURITY.md: notification lock gating, launcher spawn on the loop, late storage completion, XDG ancestors and clipboard persistence estimates.

## Unresolved critical defects

None known. No finding of critical severity was reported. The one high finding was fixed, with a test.

## Owner decisions pending

1. **Benchmark fixture** (carried over from Task 3). Pin `dock.autoHide=false` in the benchmark fixture, or record a new baseline for the auto-hide default. Task 4 shows the same picture: the committed gate flags only `frame_cpu_us.p95`, and the dock-visible diagnostic passes 15/15. Nothing in the gate, the tolerances, the baseline or the fixture was changed.
2. **`jgt-lock`.** Whether to run the manual validation session and, after it, deploy. Each step needs explicit approval.

## Peer use

Codex was the main engineering partner, with one write worktree per package. Claude verified every result, ran the socket-binding and E2E tests, fixed the defects it found and merged.

From ai-peer's usage database, 2026-12-06 20:14 to 23:58:

| Outcome | Calls |
|---|---:|
| Completed | 6 |
| Timed out at 600 s | 6 |
| Failed | 3 |
| **Total** | **15** |

- **Timed-out calls.** Claude committed the partial work and finished or continued it.
- **Totals.** About 121 minutes of peer time, 19.1 M input tokens (18.4 M cached, 0.72 M uncached) and 121 k output tokens.
- **The R8 audit** was a read-only call: 225 s, 2.1 M input tokens (0.15 M uncached).

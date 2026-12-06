# Task 4 plan: advanced diagnostics, security, reliability and recovery

Status: **complete** (2026-12-07). The code is final at `9403af0`; the report is [docs/reports/TASK-04.md](../reports/TASK-04.md).

- Owners: Claude is the lead; Codex is the main engineering partner. Each package is a Codex write run in its own worktree. Claude verifies the result, runs the socket-binding tests and merges.
- Resume point: this file plus `.ai/STATE.md`. Update a package's status column when it is integrated.

## Authorization (user, 2026-12-06)

The user pasted "JGT SHELL — TASK 4/5" and asked for it to be executed now.

Scope:

- complete JGT Diagnostics;
- the error catalogue and service health;
- JGT Doctor;
- automatic recovery;
- Safe Mode;
- watchdog and supervision;
- support bundles;
- the developer performance inspector;
- diagnostic resource budgets;
- a security audit;
- an audit of the secure-locking integration;
- fault injection;
- reliability validation;
- documentation and `docs/reports/TASK-04.md`.

Stop after Task 4.

Not authorized:

- installing packages, using `sudo`, or changing drivers, PAM or system services;
- deploying to the live desktop or changing the active niri, QML or lock setup;
- triggering a live lock, shutdown, restart, suspend or network disconnection;
- uploading diagnostics, pushing or publishing;

The systemd user unit is shipped as a file in the repository. It is never installed or enabled.

**`jgt-lock` authorization (user, 2026-12-06, after the Task 4 start).**

- The user approved developing `jgt-lock` as a separate process (spec §12), and approved installing `pam-devel` (headers only). It was installed with pkexec: pam-devel 1.7.2-4.fc45.
- That dnf run invalidated a pending offline system update scheduled by `dnf5daemon-server`. The user was told; it was not rescheduled.
- Still not authorized:
  - deploying it or replacing swaylock as the production locker;
  - adding `/etc/pam.d/jgt-lock` or any PAM configuration change;
  - triggering a live lock or collecting the user's password.
- Automated tests use a fake authenticator in private headless Sway only. Manual validation with real PAM and the user's explicit approval are required before any production change.

## Starting point (VERIFIED at `f5256be`, 2026-12-06)

| Area | Exists | Missing for Task 4 |
|---|---|---|
| Logger (`libs/diagnostics`) | Six levels; `ts_mono` and `ts_wall`; module, code and op fields; per-module verbosity; token buckets with `suppressed` counts; journal sink only under a systemd journal stream; 5 MiB file fallback; a 512 KiB ring; a mutex | Sequence numbers, operation correlation IDs, aggregation of repeated messages within a window, a non-blocking path for real-time callers, explicit flush and shutdown, module IDs below the `Services` granularity |
| Error catalogue | 83 codes (`jgt.errors.v1`), a generated enum, and the table in TROUBLESHOOTING.md | A `JGT-MEM` family; codes for supervision, recovery, Doctor, report and inspector; cause certainty per entry; a check that the generated and documented catalogues agree |
| Health | Seven states and `HealthRegistry` | Distinguishing optional-unavailable from failure, and a recovery history per module |
| Doctor (`apps/jgtctl`) | `doctor [--json]`, `config validate`, `status`, `recovery restore --last-known-good`, `recovery safe-mode --clear`, exit codes 0–6 and 64 | `--full`, `--module`, `--fix --dry-run`, `diagnostics`, `capabilities`, `recovery status` and `list`, and most check families |
| Supervision | `READY=1`, `--safe-mode`. `jgtctl` reads `startup.json` | The shell never writes `startup.json`. No crash marker, watchdog, `--no-extensions`, `--no-effects`, escalation logic or unit file |
| Recovery | Config and theme last-known-good, niri reconnect (T9b soak), `RecoveryPolicy` backoff in the module framework, `MemoryPressureMonitor` (not wired) | Bounded audio reconnect, wallpaper fallback, pressure shedding, extension or provider isolation, GPU context-loss handling, a recovery history |
| Support bundle and inspector | Documented only | Everything |
| Tools on the host | clang-tidy, cppcheck, scan-build, gdb, valgrind, coredumpctl, eu-unstrip | heaptrack and perf are not installed; installing them needs authorization. `perf_event_paranoid` is 2 |

## State-file contracts

These are fixed here so that the shell (R2, R3) and `jgtctl` (R4, R5) can be built in parallel. All three files live in `$XDG_STATE_HOME/jgt-shell/`, are mode 0600, are written atomically, are read with bounds and are never followed through symlinks.

- **`startup.json`** (`schema: "jgt.startup.v1"`).
  - Keeps the existing keys `consecutiveFailures` (unsigned) and `safeMode` (bool).
  - Adds:
    - `phase`: `starting`, `ready`, `running` (stable 30 s or more after READY) or `stopped`. Readers must tolerate unknown values;
    - `lastStart`: ISO 8601 UTC;
    - `readyAt` (optional);
    - `lastExit`, an object of `kind` (`clean`, `startup-failure`, `crash`, `watchdog` or `unknown`), `signal` (optional), `status` (optional) and `at` (optional);
    - `mode`: `normal`, `recovery`, `safe` or `refused`. `refused` means Safe Mode itself failed: the shell exits 78 until `jgtctl recovery safe-mode --clear`.
  - Writer: the shell. Reader: `jgtctl`.
- **`recovery.jsonl`** (`jgt.recovery.v1`, one JSON object per line).
  - Fields: `ts_wall`, `seq`, `module`, `code`, `strategy`, `attempt`, `result` (`succeeded`, `failed`, `deferred` or `not-attempted`), and an optional `detail` taken from an allowlist.
  - Bounded to the last 256 entries and 128 KiB by an atomic rewrite.
  - Writer: the shell; `jgtctl` writes only for explicit recovery commands.
- **`crash-marker`**. A fixed-size binary or ASCII record of the signal number and a monotonic timestamp. The signal handler writes it async-signal-safely through a descriptor opened in advance. The next start turns it into `lastExit` and a `recovery.jsonl` entry, then removes it.

## Packages (dependency order)

| ID | Package | Depends on | Owner | Status |
|---|---|---|---|---|
| R1 | Diagnostics core: sequence numbers, op IDs, aggregation, non-blocking path for real-time callers, flush and shutdown, finer module IDs; catalogue v2 with the `JGT-MEM` family, all Task 4 codes and cause certainty, plus a consistency test; health reasons that separate optional-unavailable from failure | — | X, C review | done (`a9505d7`; lead fixed an aggregation crash and a delayed-record bug found by the fullsuite) |
| R2 | Supervision and Safe Mode: the `startup.json` state machine (normal, recovery and safe); crash marker; watchdog heartbeat only from main-loop progress; `--no-extensions` and `--no-effects`; Safe Mode semantics; `recovery.jsonl`; behaviour with a read-only state directory; `packaging/systemd/jgt-shell.service` (not installed); fault hooks compiled only into test builds | R1 | X, C review | done (`607af11`; fullsuite debug/Clang 382, ASan 358, TSan 357, 0 warnings; lead finished the E2E suite, added the status fields Doctor reads, fixed `safe-mode --clear` racing a running shell, and made explicit `--safe-mode` last one start) |
| R4 | Doctor and `jgtctl` command families; versioned JSON; check families; `--fix --dry-run`; works with no shell or renderer | R1 (codes), the contracts above | X, C review | done (`1d310ba`; lead restored the GPU probe semantics and fixed an unsequenced move) |
| R3 | Runtime recovery: bounded audio reconnect, wallpaper fallback, memory-pressure shedding, isolation of failing providers, GPU context loss (one recreation, then a clean exit), niri resynchronization check, everything recorded in history | R2 | X, C review | done (`1f87c3b`; lead fixed spurious PSI triggers on kernel 7.3.6 that kept the shell in Reduce, the memory health cause, and the bundle's module allowlist) |
| R5 | Support bundle: `jgtctl report create --redact`, allowlisted, bounded, owner-only, local only, `REPORT.md`, privacy marker tests | R4 | X, C review | done (`73d38c3`; fullsuite debug/Clang 392, ASan 367, TSan 366; offline and live privacy E2E) |
| R6 | Developer inspector: opt-in IPC `inspect.*` and `jgtctl inspect`; event-loop latency; caches, queues, workers, FDs and threads; dirty-region overlay; build IDs and debug-symbol docs | R3 | X, C review | done (`96a392c`; fullsuite debug/Clang 408, ASan 376, TSan 375; diagnostics 636 KiB off / 645 KiB on) |
| R7 | Fault-injection suite covering the spec §13 list in private environments | R2–R6 | X, C runs | done (`febadc6`; 22 §13 items plus support-bundle publication: 14 covered, 9 added, no gap. The lead fixed a config-health overwrite, added the JGT-REPORT-003 and refusal-under-write-failure assertions and ran every socket test. Fullsuite at `30072a0`: debug/Clang 420, ASan 381, TSan 380, 0 warnings) |
| R8 | Independent security audit (read-only Codex review), lock-integration audit, licence and advisory check, SECURITY.md threat model update | R1–R7 | X review, C fixes | done (`d7d6090`; the audit returned HOLD: 1 high, 5 medium and 2 low, all verified. 6 fixed with tests, including negative controls, and 2 documented. The SECURITY.md threat model, trust assumptions and licences were updated) |
| R10 | `jgt-lock`: separate process; ext-session-lock-v1 with compositor-confirmed `locked`; PAM with no password persistence (zeroed buffers, mlock where possible); multiple outputs and hotplug; cancellation; secure failure (a crash leaves the session locked); fake authenticator for tests only; never auto-deployed | R1 | X, C review, X security review | merged (`808b766`; fullsuite debug/Clang 390, ASan 366, TSan 365; lead fixed an ASan exit leak report from cairo's font caches); independent security review done in R8 (mlock is now required; test hooks are refused outside a single-config Debug build) |
| R9 | Reliability validation: full suite in four presets, clang-tidy, cppcheck, soak, diagnostics overhead with diagnostics on and off, benchmark gate; TROUBLESHOOTING, TESTING and SECURITY updates; TASK-04.md | all | C | done (`9403af0` plus the report). Fullsuite at `9403af0`: debug/Clang 420 (1 skipped), ASan 381 (4 skipped), TSan 380 (4 skipped), 0 failed, 0 warnings. Static analysis and soak evidence are in docs/reports/evidence/task-04/ |

R2 and R4 run in parallel in separate worktrees with disjoint files: `apps/shell` versus `apps/jgtctl`. New catalogue codes come only from R1; a later package that needs a code adds it in its own commit, and Claude resolves conflicts.

**Critical path:** R1 → R2 → R3 → R6 → R7 → R8 → R9.

**Validation for every package:**

- build with GCC and Clang, zero warnings;
- the full suite in debug, ASan+UBSan, TSan and Clang;
- E2E runs in private headless Sway, D-Bus, PipeWire and XDG environments;
- a mutant for every new safety rule;
- no change to the live session.

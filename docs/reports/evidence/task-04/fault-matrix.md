# Task 4 §13 fault-injection matrix

Baseline `d7d6090` (R8 merged). Covered means an existing test asserts the outcome. Added means this package supplies the assertion. Gap means part of the required outcome still needs evidence or implementation. The statuses describe test coverage. Test execution is tracked below.

| §13 item | Test names | Environment | Injected fault | Asserted recovery outcome | Status |
|---|---|---|---|---|---|
| Malformed and oversized IPC | `IPC rejects malformed JSON`, `IPC rejects an oversized length from the header alone`, `fuzz_replay_ipc_frames`, `shell_soak` | Unit, fuzz, private Sway | Bad JSON, zero or oversized frame length, unknown method | JGT-IPC-004, bounded frames, bad peer closes and other queries succeed | covered |
| Partial messages | `IPC reassembles a split header and body`, `IPC delivers earlier replies when the stream ends inside a frame`, `supervision_e2e_partial-ipc`, `IPC drops an unread reply at the idle deadline while serving another peer` | Unit, private Sway | Fragmented and truncated frames, stalled half-frame, client leaves reply unread | Complete fragments assemble, earlier replies survive EOF, frame deadline drops the stalled peer with JGT-IPC-004, a fresh client gets a reply while the bar redraws. The unread reply expires while a second peer completes its handshake | added |
| Niri connection loss | `shell_e2e_lifecycle`, `shell_soak` | Private Sway, fake niri | Close fake event connection, restart with different data | Shell clears stale windows, workspaces, casts and focus while rendering, then publishes a fresh snapshot with a successful recovery and no replayed actions | covered |
| D-Bus service disappearance | `dbus_network`, `dbus_bluez` | Private D-Bus | Drop the mock name owner's connection and rebind a fresh owner | Health becomes Unavailable, device model clears, and health returns to Ready with a full model | covered |
| Audio disconnection | `supervision_e2e_audio-disconnect`, `supervision_e2e_runtime-audio` | Private Sway, private PipeWire for disconnect | Terminate and restart the private daemon. Separately, address a missing remote until the retry budget expires | Unavailable with JGT-AUDIO-001, then Ready with recorded successful recovery. The exhausted campaign reports JGT-AUDIO-004 | added |
| Corrupt configuration | `shell_e2e_corrupt_config`, `supervision_e2e_last-known-good` | Private Sway | Invalid active JSON, then forced Recovery startup in a separate test | Preserve and archive invalid bytes, render with fallback, and load the unmodified last-known-good copy in Recovery | covered |
| Invalid themes | `Theme switches reject invalid candidates and conflicting state writes atomically`, `Theme startup falls back through missing, truncated, corrupt and wrong-version records`, `fuzz_replay_theme_import` | Unit, fuzz | Invalid theme, stale update, corrupt or incompatible state | Reject candidate without changing the last active theme, use valid backup or defaults | covered |
| Malicious theme archives | `shell_e2e_studio_settings` | Private Sway | Submit a ZIP disguised as JSON containing traversal and overwrite entries via Studio install | JGT-THEME-003, original installed theme and external sentinel unchanged, catalogue and active theme unchanged | added |
| Oversized images | `ImageDecoder rejects corrupt and truncated input and oversized source or target`, `fuzz_replay_image_decoder` | Unit, fuzz | Oversized source header, target or limits | Return a typed error for the oversized input and still accept valid inputs | covered |
| Image decoder failures | `supervision_e2e_runtime-wallpaper`, `ImageDecoder rejects corrupt and truncated input and oversized source or target` | Private Sway, unit | Corrupt wallpaper bytes and malformed image streams | JGT-IMG-001, solid fallback survives output rescale, recovery history records success without the filename | covered |
| Memory pressure | `supervision_e2e_runtime-memory`, `shell_e2e_ledger_pressure`, `PSI trigger enters Reduce immediately and samples only until recovery` | Private Sway, unit | Low MemAvailable, PSI event and a bounded image ledger | Shed resources, preserve responsiveness and restore Ready with successful recovery after pressure recedes | covered |
| Disk full | `storage_fault_enospc` | Private Sway | Return ENOSPC at atomic publication of last-known-good config, theme, startup and recovery history | Preserve previous bytes, remove temp files and keep serving IPC. Theme and supervision expose JGT-THEME-001 and JGT-SUP-007. Config promotion logs JGT-CONFIG-002 and IPC reports Degraded with cause Dependency. After one successful retry, IPC reports Ready and the backup matches the applied config. A refused `startup.json` that cannot be rewritten still refuses the start with exit 78 and JGT-SUP-007 | added |
| Permission failures | `storage_fault_eacces`, `Recovery startup files accept legacy clear and reject symlinks or read-only storage` | Private Sway, unit | Return EACCES at the same shell publication boundaries and reject unsafe storage | Preserve previous bytes, remove temp files, report typed config, theme and supervision health, keep serving IPC and verify config health returns to Ready on retry | added |
| Support-bundle publication under disk or permission failure | `storage_fault_report`, `jgtctl_report_privacy` | Offline private XDG | Return ENOSPC or EACCES when publishing the manifest; refused output parents | Report exits 2 with JGT-REPORT-003, omits the manifest, leaves no temporary file, preserves the previous bundle and succeeds on a fresh output path | added |
| Worker failure | `Worker exceptions release the reservation and allow a follow-up job` | Unit | Throw from a submitted job | Complete with CORE_001, release the full reservation, and run a subsequent interactive job successfully | added |
| Worker timeout | `Worker deadline reports timeout for an admitted job`, `Worker shutdown is bounded while an expired native decoder is still running` | Unit | Block pool past job deadline, leave native work running | Deliver a typed timeout and bound shutdown even while native work remains blocked | covered |
| Delayed service response | `dbus_network` | Private D-Bus | Delay mock NetworkManager's scan reply beyond the client deadline | JGT-DBUS-004 with ETIMEDOUT, timers run during the wait, late reply cannot replace the completion, fresh scan succeeds with updated state | added |
| GPU initialization failure | `shell_e2e_gpu_failure`, `gles_init_failure`, `jgtctl_offline` | Private Sway, offline private XDG | Select a missing EGL vendor file | Typed EGL initialization failure, controlled exit, offline diagnostics remain callable | covered |
| Context loss where safely testable | `shell_e2e_graphics_recovery` | Private Sway | Test interposer reports EGL_CONTEXT_LOST or EGL_BAD_SURFACE on swap | Recreate context or surface once and render, then exit cleanly with a typed failure if the injected error repeats | covered |
| Output removal | `shell_e2e_lifecycle`, `shell_e2e_ledger_pressure` | Private Sway | Unplug synthetic output, including during image budget pressure | Remaining output keeps rendering, retired output leaves shell status, wallpaper accounting and resource limits recover | covered |
| Extension failure | `supervision_e2e_runtime-provider`, `Provider isolation counts a rolling window and is session scoped` | Private Sway, unit | Repeated calculator provider errors | JGT-EXT-001, quarantine calculator after three failures, application search and launch still work | covered |
| Repeated startup crashes | `supervision_e2e_escalation`, `supervision_e2e_clean-reset`, `supervision_e2e_storage-latch`, `Recovery distinguishes running crashes from failures and resets on health or clean exit` | Private Sway, unit | Abort before READY repeatedly and classify synthetic early crashes; corrupt the crash marker of a refused state | Recovery then Safe Mode, refusal persists after a Safe Mode failure and despite an unreadable crash marker, TTY clear and clean exit restore normal startup | covered |
| Interrupted configuration writes | `storage_fault_interrupt`, `A cancelled new storage write removes its temporary file before publication`, `An anonymous storage write has no name until publication`, `Atomic publication prunes only stale regular temporary siblings` | Offline private XDG, unit | Kill the migrating CLI after the replacement file is linked and just before rename, age the remnant, then retry. Separately cancel a write | Original remains byte-identical and validates, retry commits and prunes stale regular temp files owned by the effective UID, and a fresh temp file survives. The anonymous inode stays unnamed until publication and cancellation leaves no temp file | added |

Coverage totals are 14 covered and 9 added, with no gap, across the 22 §13 items and the separate support-bundle row.

The storage interposer intercepts a selected `renameat2` call after the temporary file is synced and named. It tests failure before publication without mounting filesystems or filling disks. It fails last-known-good promotion once so that the same shell process can retry. The interrupt case drives `jgtctl migrate --apply` and uses `os.utime` to simulate more than ten minutes passing before retry. The unit test separately checks that the file remains anonymous before publication on filesystems supporting `O_TMPFILE`.

## Lead validation for call 1

- VERIFIED by the lead on `a5e7cb9` in a socket-capable GCC Debug environment. All 26 tests passed, including `^IPC `, `fuzz_replay_ipc_frames`, `dbus_network`, `dbus_bluez`, `supervision_e2e_partial-ipc`, `supervision_e2e_audio-disconnect`, `shell_e2e_studio_settings` and `storage_fault_{report,interrupt,enospc,eacces}`.
- MEASURED by the lead in that run. `storage_fault_enospc` and `storage_fault_eacces` each took about 21 s before the recovery assertions were added.

## Call 2 validation in the restricted worktree

- VERIFIED. GCC Debug, Clang Debug and TSan builds passed. `ctest --test-dir build/debug -L unit -E '^IPC '` reported 323 passes, one SVG skip and one socket-related failure in `fuzz_replay_ipc_frames`.
- VERIFIED. TSan passed 19 storage unit tests and the worker exception test. Injecting EOPNOTSUPP on `O_TMPFILE` passed three storage tests on the named-file fallback.

## Lead validation after call 2 and the R8 rebase

- VERIFIED at `5578f30`, GCC Debug, in a socket-capable environment. The lead ran 42 tests, and all passed:
  - `^IPC `, `fuzz_replay_ipc_frames`, `dbus_network`, `dbus_bluez`;
  - `supervision_e2e_{partial-ipc,audio-disconnect,last-known-good}`;
  - `shell_e2e_{studio_settings,corrupt_config}`;
  - `storage_fault_{report,interrupt,enospc,eacces}`;
  - the atomic-write and settings storage unit tests.
- Lead change at `5578f30`: config promotion owns config health only while health is Ready or reports a promotion failure, so it never replaces a degraded load reason.
- VERIFIED after the rebase onto `d7d6090` (R8): `storage_fault_*`, `supervision_e2e_storage-latch` and `jgtctl_report_*` passed (7 of 7).
- Negative control: with the pre-R8 `supervision.cpp`, `storage_fault_enospc` fails because the refused start runs normally.
- MEASURED. `storage_fault_enospc` and `storage_fault_eacces` each take about 31 s, including the 10 s promotion timer and one retry.
- VERIFIED. The full suite at `30072a0`:

| Preset | Tests passed | Failed | Skipped | Warnings |
|---|---:|---:|---:|---:|
| debug | 420 | 0 | 1 | 0 |
| debug-clang | 420 | 0 | 1 | 0 |
| asan-ubsan | 381 | 0 | 4 | 0 |
| tsan | 380 | 0 | 4 | 0 |

The skips are explicit:
- the SVG budget test in every preset;
- in the sanitizer presets, the fatal-handler and allocator tests, and the `mlock` observation, because sanitizer runtimes intercept `mlock`.

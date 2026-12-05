# JGT Shell troubleshooting

Run Doctor from the affected user's session or a TTY. Doctor is a separate CLI with no EGL or JGT Engine dependency. It can run when graphics fail. Features in this guide are planned contracts and become usable as their implementation phases land. **Status:** draft for review; no command or procedure here has been run against JGT code, because none exists yet.

## Error catalogue

The machine-readable catalogue defines the stable codes used by the C++ enum, Doctor output and this table. A **confirmed** observation describes what the check saw. Causes listed as **suspected** require independent evidence. Recovery results below describe the intended reporting behavior. A record must reflect the actual outcome, including a skipped or failed recovery.

| Code | Subsystem | Meaning and confirmed or suspected cause | Impact | Recommended action | Automatic recovery | Result reported |
|---|---|---|---|---|---|---|
| `JGT-CORE-001` | Core | Fatal invariant failed. The violated invariant is confirmed. Its trigger may be unknown. | Process exits. | Record the build and failure stage. Use Safe Mode after repeated startup failures. | Exit safely. User supervision can restart within its limit. | Fatal event or crash marker, followed by supervisor or recovery history. |
| `JGT-CORE-002` | Event loop | Watchdog expired. A blocked or overloaded loop is suspected until diagnosed. | Shell stops responding. | Check the user journal and correlate the last operation with the watchdog event. | Optional watchdog and user supervisor perform a bounded restart. | Supervisor timeout and restart result when available. |
| `JGT-CORE-003` | Core resources | An allocation, descriptor or other resource limit was hit. The failed operation is confirmed. A leak is suspected only with evidence. | Optional work can be rejected. Essential failure can prevent startup or continued operation. | Check the resource named in the event and repeat under Safe Mode if needed. | Backpressure or shedding optional work where safe. Exit if essential work cannot continue safely. | Resource class, failed operation and recovery outcome. |
| `JGT-CORE-004` | Module registry | Registered dependencies form a cycle. | The module graph cannot be activated. | Remove the cycle in the module descriptors. | Reject the graph before calling lifecycle methods. | Graph validation failure. |
| `JGT-CORE-005` | Module registry | A required dependency ID has no registered module. | The module graph cannot be activated. | Register the required module or correct the dependency ID. | Reject the graph before calling lifecycle methods. | Graph validation failure. |
| `JGT-CORE-006` | Module registry | A descriptor is invalid, an ID is duplicated, or registration is closed. | The rejected module is absent from the graph. | Check the descriptor and register all modules before activation. | Preserve the existing registrations. | Registration failure. |
| `JGT-GPU-001` | EGL | EGL initialization returned an error. Driver, device or session setup problems are suspected until checked. | Graphical shell may not start. | Run graphics Doctor and the TTY procedure below. | Evaluate the supported EGL path. Exit with diagnostics if initialization still fails. | Failed stage, sanitized EGL status and probe result if available. |
| `JGT-GPU-002` | GLES | A GLES 3.0 context or baseline capability was unavailable on the tested path. | Rendering cannot start on that path. | Compare the probe's renderer and context version with the required baseline. | Preserve CLI diagnostics. A software renderer is used only as `graphics.softwareRendering` allows. | Observed capability, required baseline and renderer availability. |
| `JGT-GPU-003` | Renderer | Context was lost or reset. The driver or hardware trigger may be unknown. | Rendering pauses or the shell exits. | Check the recovery result. Collect a redacted report if the loss recurs. | Recreate the context once. Exit on a second failure. | Context loss, recreation result and exit if applicable. |
| `JGT-GPU-004` | GPU selection | The queried EGL device differs from the compositor's dmabuf main device. Cause is unconfirmed. | The shell may render on an unintended GPU. | Compare both device reports and inspect session graphics configuration. | Report the mismatch. No automatic GPU override. | Mismatch warning and sanitized device comparison. |
| `JGT-GPU-005` | Renderer profile | A software renderer (llvmpipe, softpipe or swrast) was detected. Its selection cause may be unknown. | Higher CPU load and lower responsiveness. | Check the session graphics configuration and the Doctor explanation. | Per `graphics.softwareRendering`: `notify` (default) runs in forced Lite with health Degraded, a persistent bar indicator and one notification; `refuse` exits with an actionable report; `allow` (tests and CI only) runs without an indicator. Never silent by default. | Renderer warning or error, selected mode and profile. |
| `JGT-GPU-006` | GPU selection | `graphics.eglVendor = mesa` could not be applied. | EGL uses the system vendor selection. | Check the EGL selection reason in Doctor. Choose `system` to leave selection to EGL. | Continue with the system vendor selection. | Selection policy, driver, vendor and reason. |
| `JGT-GPU-007` | EGL presentation | EGL could not present a Wayland frame. The underlying driver or surface failure may be unknown. | Rendering pauses or the shell exits. | Check the recovery result and collect a redacted report if the failure recurs. | Recreate the renderer and its EGL targets once. Exit if recreation fails or presentation fails again. | Presentation failure, recovery result and exit if applicable. |
| `JGT-WAYLAND-001` | Wayland connection | Display connection failed or was lost. Missing session context or compositor exit are possible causes. | Shell surfaces are unavailable. | Check the actual graphical session and compositor journal. TTY results apply to the environment from which Doctor ran. | Report the failure. A fresh start can connect when the display is available. | Connect or disconnect phase and health or startup failure. |
| `JGT-WAYLAND-002` | Wayland capabilities | Required layer-shell capability was missing. | Shell surfaces cannot be created. | Verify that the session uses a supported compositor with layer-shell. | Exit the graphical path with an actionable diagnostic. | Required capability and startup failure. |
| `JGT-WAYLAND-003` | Wayland capabilities | An optional protocol was missing. | Its feature may be disabled or use a fallback. | Check which capability and feature Doctor identifies. | Use a supported fallback or disable the affected feature. | Missing capability and fallback or degraded health. |
| `JGT-WAYLAND-004` | Wayland protocol | A protocol error was received. The request, compositor or version defect needs diagnosis. | The display connection may be unusable. | Save the sanitized protocol diagnostic and version details. | Tear down the invalid connection. Use a fresh supervised process when appropriate. | Protocol/interface details and resulting health or exit. |
| `JGT-NIRI-001` | niri connection | The socket was unavailable or the stream disconnected. The reason may be unknown. | Workspace, window and focus models become unavailable. | Check niri and the session's socket context. Follow the disconnect procedure below. | Invalidate stale state; reconnect with 0.5–30 s backoff and ±20% jitter; replace state with the next complete snapshot. Timer retries stop after 10 minutes; then only the socket reappearing, a Wayland output change or `jgtctl reload` starts a new bounded schedule. | Unavailable, Recovering, Degraded after 5 consecutive failures, Ready on resync. |
| `JGT-NIRI-002` | niri parser | A message was malformed or exceeded a size limit. | The bad input is rejected. Stream state may need resync. | Check the niri version and sanitized parser diagnostic. | Reject the input and resynchronize if the stream must be reset. | Parser or size classification and any resync result. |
| `JGT-NIRI-003` | niri compatibility | An unknown version or incompatible known schema was observed. The source of a drift may be unknown. | Affected capabilities may be unavailable. | Compare the niri version and affected capability with the compatibility matrix. | Tolerate unknown additive fields and events. Keep incompatible state or actions unavailable until validated. | Version or schema diagnostic and capability health. |
| `JGT-NIRI-004` | niri actions | niri rejected a request. A stale target or unsupported action is suspected unless the reply establishes the reason. | Requested action did not complete successfully. | Refresh state and reselect the target before intentionally retrying. | Return the typed failure. Avoid blind replay of actions. | Failed action result with a sanitized reason. |
| `JGT-NIRI-005` | niri snapshot | The initial snapshot was incomplete: `WorkspacesChanged`, `WindowsChanged` or `KeyboardLayoutsChanged` did not arrive within 2 s. | The missing domains are flagged `stale`; the rest is usable. | Check the niri version against the compatibility matrix; reconnect with `jgtctl reload` if it persists. | Publish what arrived with per-domain `stale` flags; complete the snapshot when the events arrive. | Degraded health and the stale domains. |
| `JGT-NIRI-006` | niri actions | The Version handshake or the relevant event domain is pending or unavailable. | The adapter sends no action request. | Check the connection and the action's advertised capability. | Reevaluate capabilities as events arrive. | Local action rejection. |
| `JGT-NIRI-007` | niri actions | A focus-output name violates the length or character rules. | The adapter sends no action request. | Select an output from the current connector list. | Reject the action locally. | Local action rejection. |
| `JGT-IPC-001` | JGT IPC | A request or reply exceeded its deadline. | The command did not complete. | Retry once; if it repeats, run `jgtctl doctor`. | Cancel the request; the connection stays usable. | Timeout and method class. `jgtctl` exits 5. |
| `JGT-IPC-002` | JGT IPC | `ActionPolicy` rejected the request (Safe Mode restriction, missing confirmation or rate limit). | The action did not run. | Read the reason; confirm in the UI or leave Safe Mode first. | None; rejection is final for that request. | Rejection reason. `jgtctl` exits 6. |
| `JGT-IPC-003` | JGT IPC | The `hello {min, max}` handshake found no common protocol version. | The client cannot talk to this shell. | Use a `jgtctl` built for the running shell version. | Close the connection. | Both version ranges. `jgtctl` exits 5. |
| `JGT-IPC-004` | JGT IPC | A frame was malformed or exceeded 64 KiB (request) or 1 MiB (response), or a partial frame passed its 2 s deadline. | The connection is closed. | Check the client build; report a reproducible case. | Drop the frame and close the connection. | Frame class and limit. `jgtctl` exits 5. |
| `JGT-IPC-005` | JGT IPC | The connection limit (16) or the in-flight limit (8 per connection) was reached. | New requests wait or are refused. | Find the client holding connections (`jgtctl diagnostics`). | Refuse the excess; Doctor queries stay responsive. | Which limit and the current count. `jgtctl` exits 5. |
| `JGT-AUDIO-001` | PipeWire | Connection failed or was lost. Service or session-manager failure is suspected until checked. | Audio controls and dependent features may be unavailable. | Check PipeWire and WirePlumber and run audio Doctor. | Invalidate stale state, reconnect with bounded backoff and refresh devices. | Audio health and reconnect result. |
| `JGT-AUDIO-002` | Capture | Capture could not start or continue. A missing target or denied access is possible. | Visualizer or affected capture information is unavailable. | Check target availability and permissions in audio Doctor. | Stop the capture, clear stale samples and resume only on a valid target. | Capture unavailable and any rebind result. |
| `JGT-DBUS-001` | D-Bus | A required bus connection was unavailable. The bus or session environment may be the cause. | Dependent modules lose access to their services. | Identify the session or system bus shown in Doctor and check its availability. | Keep dependent features unavailable until the bus and owners can be verified. | Bus scope and affected module health. |
| `JGT-DBUS-002` | D-Bus names | JGT did not acquire the requested name because it was owned. | The optional server or watcher cannot own that name. | Verify that the active provider is the one you expect. | Keep the incumbent. Use the notification bridge or tray host where configured. | Acquisition declined and selected bridge or host mode. |
| `JGT-DBUS-003` | D-Bus data | A provider returned a different signature or a value outside the supported bounds. | The affected update is rejected. | Check the provider and its interface version. | Keep unvalidated values out of the service model. | Affected module health and error code. |
| `JGT-DBUS-004` | D-Bus calls | The request was invalid, the provider refused it, or the reply deadline expired. | The requested read or action could not be confirmed. | Check the provider and retry an explicit action only when the target is available. | Wait for a verified provider and fresh state before accepting dependent actions. | Affected module health or action error code. |
| `JGT-CONFIG-001` | Config validation | Active config failed validation. | Shell loads a validated fallback. Recent settings may be absent. | Run `jgtctl config validate`, then use the reported JSON pointer and preserve the original. | Preserve the invalid original and load validated fallback settings. | Validation code, safe pointer and fallback outcome. |
| `JGT-CONFIG-002` | Config storage | Write failed. Confirmed examples include `EACCES`, `ENOSPC` and `EROFS`. | Settings may fail to persist. | Check the exact file or directory role and follow the storage procedure below. | Use atomic writes. Surface durability failures and keep validated backups available. | Failed write stage, errno and known persistence outcome. |
| `JGT-CONFIG-003` | Config migration | A schema migration failed. The reported failing step is confirmed when available. | Upgraded settings cannot be activated. | Keep the original and inspect the migration diagnostic before another attempt. | Reject the failed migration and retain or restore validated settings. | Schema versions, migration result and fallback outcome. |
| `JGT-CONFIG-004` | Config storage | A concurrent writer changed the file: the base hash no longer matches at commit. | This write was not applied; the file stays valid. | Re-read and re-apply; key-level edits are re-applied automatically. | Re-apply key-level edits to the fresh file; report the rest for a retry. | Conflicting keys and outcome. |
| `JGT-THEME-001` | Theme activation | Candidate theme failed validation. | Requested theme is unavailable. | Inspect the validation pointer or asset diagnostic. | Keep or restore the last-known-good theme. Use a validated built-in theme in Safe Mode. | Rejection and active fallback result. |
| `JGT-THEME-002` | Theme contrast | A token pair failed WCAG contrast (4.5:1 text, 3:1 UI), or a translucent surface failed against the worst-case black or white backdrop. | Text or controls may be hard to read. | Review the affected tokens or select another theme. | For translucent surfaces, raise the backing alpha or switch to opaque until both backdrops pass. Token pairs are reported, not changed. | Warning, affected tokens and any alpha change. |
| `JGT-THEME-003` | Theme import | Import was rejected by an input validation or safety check. | Candidate is not installed. | Inspect the reported category and obtain a clean copy if needed. | Abort staging and retain the current theme. | Rejection category and import result. |
| `JGT-IMG-001` | Images | Decoding failed or the file is corrupt. | That image is not shown. | Replace or remove the file; check the path Doctor reports (shown with `~`). | Use the fallback (next valid wallpaper, solid colour or placeholder). | Decoder class and fallback used. |
| `JGT-IMG-002` | Images | A per-image limit (16 MiB file, 8192 px side, 64 MiB decoded; SVG 2 MiB, 20,000 elements, nesting 64) or the profile's decode budget was exceeded. | That image is rejected or delayed. | Use a smaller image or a higher profile. | Reject before allocating; never decode unbounded. | Limit name and value. |
| `JGT-EXT-001` | Extension/provider | Provider failed and its failure was isolated. Cause requires the recorded exit or timeout evidence. | Its feature is unavailable. | Retry with `--no-extensions` to confirm scope, then inspect the provider diagnostic. | Isolate or disable the failing provider. | Provider health and isolation or disable result. |
| `JGT-EXT-002` | Extension sandbox | A required sandbox control (bubblewrap, Landlock, seccomp or resource limits) is unavailable or failed its fixture test. | The provider stays disabled. | Install or enable the control, or explicitly allow the provider to run unsandboxed (the UI marks it). | Keep the provider disabled. | Missing control and provider state. |
| `JGT-SEC-001` | IPC security | Peer UID failed the socket identity check. | Request is denied. | If unexpected, check which user and runtime environment invoked the client. | Reject the peer. | Local rejection event without the request payload. |
| `JGT-SEC-002` | Session lock | Lock readiness was not confirmed: swaylock, spawned with `--ready-fd`, gave no readiness within 3 s or exited early. | The secure state cannot be declared; a suspend that waits for the lock does not start. An already confirmed lock stays protected. | Follow the approved locker recovery path and confirm the lock before relying on it. | Fail closed. Never issue an unlock as recovery. Process-name checks are never proof. | Unconfirmed lock and the actual recovery result. |
| `JGT-SEC-003` | Input security | A safety check rejected an unsafe input. | Input is not acted on. | Use the sanitized rejection category to correct or discard the input. | Reject it and preserve the prior valid state where applicable. | Rejection category without raw data. |
| `JGT-RES-001` | Resource policy | Memory pressure crossed the configured policy threshold. | Thumbnails, caches or optional effects may be reduced. | Check memory pressure and wait for recovery before evaluating effects or cache performance. | Shrink caches, drop thumbnails and disable optional effects. Restore under hysteresis and cooldown rules. | Pressure transition, policy applied and restoration when it occurs. |
| `JGT-RES-002` | Memory ledger | A reservation in the aggregate memory ledger was refused: the profile budget for textures, atlas or in-flight decode is used up. | The work waits, or is dropped if optional. | Close heavy surfaces, or use a higher profile if the machine allows. | Queue interactive work in its reserved slots; drop optional work. | Budget name, requested and available bytes. |

Events use the stable code, module, operation and `recovery{attempt,result}` where applicable. Check Doctor for current health and the local journal or diagnostic history for transitions. A crash or watchdog termination may leave the supervisor as the only source of the final result.

The shell sends structured records to journald only when its stderr is the journal stream named by `JOURNAL_STREAM`, as under `jgt-shell.service`. Started any other way, or when journald is unavailable, it writes records to stderr and redacted records to `shell.jsonl` under `$XDG_STATE_HOME/jgt-shell/logs`. It keeps up to three rotated files alongside the active file, with a 5 MiB limit per file.

## Doctor and recovery commands

| Command | Purpose |
|---|---|
| `jgtctl doctor` | Run default read-only checks. |
| `jgtctl doctor --full` | Run the wider diagnostic set. |
| `jgtctl doctor --json` | Emit a machine-readable report. |
| `jgtctl doctor --module graphics` | Check graphics and session capabilities. ADR-0001 places the graphics probe in a separate, timed process. |
| `jgtctl doctor --module audio` | Check audio services, device availability and capture health. |
| `jgtctl doctor --fix --dry-run` | Preview repairs and explain the intended changes without applying them. System-level repairs require explicit approval. |
| `jgtctl diagnostics` | Show diagnostics. |
| `jgtctl capabilities` | Show available capabilities. |
| `jgtctl status` | Check the running shell's status. |
| `jgtctl config validate` | Validate settings. |
| `jgtctl config export` | Export settings. Treat an ordinary export as private. |
| `jgtctl config import` | Import settings. A dry run is the default and reports mapped, unmapped and rejected keys; nothing is written without `--apply`. For QML migration: `jgtctl config import --from niri-monochrome`, then `--apply`. |
| `jgtctl recovery status` | Show active recovery state. |
| `jgtctl recovery list` | List recovery candidates. |
| `jgtctl recovery restore --last-known-good` | Explicitly restore a validated last-known-good copy. |
| `jgtctl recovery safe-mode --clear` | Clear the Safe Mode state and the startup-failure counter after a repair. |
| `jgtctl inspect` | Show live shell state on the terminal, including window titles; never written to logs or bundles. |

Command names come from Spec 00 §13 and ADR-0007. Exit codes come from Decisions §5.

| Exit | Meaning |
|---|---|
| `0` | OK |
| `1` | Warnings or degraded operation |
| `2` | Errors found |
| `3` | Internal failure |
| `4` | Shell not running (socket absent or connection refused) |
| `5` | IPC failure: timeout, incompatible version or malformed reply |
| `6` | Request rejected by policy |
| `64` | Usage error |

Offline checks can complete while the shell is unavailable. Distinguish a missing optional capability from a malfunction.

### Proposed Doctor JSON v1 schema

The specification requires machine-readable output but leaves its wire schema open. This proposal uses stable codes and health enums, separates confirmed observations from suspected causes, and keeps fields suitable for local diagnostics. A normal JSON report's `exitCode` matches the process status. A usage error can exit before a report is generated.

```json
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "type": "object",
  "additionalProperties": false,
  "required": ["schemaVersion", "exitCode", "shellReachable", "checks"],
  "properties": {
    "schemaVersion": { "const": 1 },
    "exitCode": { "enum": [0, 1, 2, 3, 4, 5, 6, 64] },
    "shellReachable": { "type": ["boolean", "null"] },
    "checks": {
      "type": "array",
      "items": { "$ref": "#/$defs/check" }
    }
  },
  "$defs": {
    "check": {
      "type": "object",
      "additionalProperties": false,
      "required": ["module", "health", "severity", "code", "message", "cause", "recovery"],
      "properties": {
        "module": { "type": "string" },
        "health": {
          "enum": ["Starting", "Ready", "Degraded", "Unavailable", "Recovering", "Disabled", "Failed"]
        },
        "severity": { "enum": ["ok", "warning", "error"] },
        "code": {
          "type": ["string", "null"],
          "pattern": "^JGT-[A-Z]+-[0-9]{3}$"
        },
        "message": { "type": "string" },
        "cause": {
          "type": "object",
          "additionalProperties": false,
          "required": ["certainty", "detail"],
          "properties": {
            "certainty": { "enum": ["confirmed", "suspected", "unknown", "notApplicable"] },
            "detail": { "type": ["string", "null"] }
          }
        },
        "action": { "type": "string" },
        "recovery": {
          "type": ["object", "null"],
          "additionalProperties": false,
          "required": ["attempt", "result"],
          "properties": {
            "attempt": { "type": "string" },
            "result": { "enum": ["pending", "succeeded", "failed", "skipped"] }
          }
        }
      }
    }
  }
}
```

`shellReachable` is `null` when IPC was not checked. A check without a catalogue event uses `code: null`. Text fields must follow the diagnostics allowlist. The schema URI identifies the JSON Schema dialect and offline validation can use a locally available validator.

## Recovery procedures

Perform manual starts only after stopping any existing JGT instance and preventing its supervisor from launching a second one. Use the affected Wayland session for graphical starts and never interrupt a lock to recover the shell.

### Safe Mode, extensions and effects

- Start `jgt-shell --safe-mode` for the built-in default config and theme, the Lite profile, no extensions, no optional providers (tray watcher, notification server, visualizer) and a solid-colour wallpaper. Check `jgtctl recovery status` and the event that caused the transition.
- Start `jgt-shell --no-extensions` to diagnose provider-related failures or `jgt-shell --no-effects` to diagnose failures in optional graphics effects. Test one change at a time after a successful Safe Mode start.
- Inspect candidates with `jgtctl recovery list`. Restore with `jgtctl recovery restore --last-known-good`, then run `jgtctl config validate` and verify normal startup and health. Backups and last-known-good copies live under `$XDG_STATE_HOME/jgt-shell/backups` per ADR-0007. Preserve any `*.invalid-<UTC>` originals for diagnosis.

### Startup crash loop

1. Read the user journal with `journalctl --user -u jgt-shell.service -b` where the systemd user unit is used. Inspect `jgtctl recovery status` from a terminal or TTY.
2. A startup failure is an abnormal exit before READY or within 30 s after it. After 2 consecutive startup failures the next start is Safe Mode; if Safe Mode fails too, the shell stops and leaves a recovery note. The counter lives in `$XDG_STATE_HOME/jgt-shell/startup.json` and resets after 120 s of healthy running. The user unit restarts on failure after 2 s (`RestartSec=2`) and allows 3 starts in 60 s (`StartLimitBurst=3`, `StartLimitIntervalSec=60`, the initial policy of `source-00.md` §15): the first start, one restart and the Safe Mode start. A fatal signal requires a fresh process. Preserve the crash evidence (systemd-coredump).
3. If startup still fails, stop the restart cycle through the configured supervisor, diagnose from the CLI, and restore validated settings or resolve the reported dependency. If systemd's start limit remains latched after the repair, `systemctl --user reset-failed jgt-shell.service` clears the unit's failed state and start-rate counter. Then run `jgtctl recovery safe-mode --clear`, start the unit once and check health. The shell's own startup counter, not systemd, decides on Safe Mode.

### Graphics initialization fails

Switch to a TTY and run `jgtctl doctor --module graphics` and `jgtctl doctor --json`. For supervised starts, check `journalctl --user -u jgt-shell.service -b`. Compare the failed stage, Wayland capability, EGL initialization, GLES version, renderer and GPU-device match. A TTY can lack the affected graphical session's environment. Treat a Wayland connection result from that context accordingly and use the failing service's journal to establish what happened there.

Try `--no-effects` if baseline EGL and GLES work and the failure concerns optional effects. A renderer reset triggers one context recreation; repeated reset exits with `JGT-GPU-003`. If Doctor reports JGT-GPU-005, the shell is on a software renderer; `graphics.softwareRendering` decides between `notify` (default), `refuse` and `allow`. If `graphics.eglVendor = mesa` was set, try `system`. Avoid changing drivers or forcing a different GPU as part of routine recovery.

### niri disconnect

Confirm that niri is running and that the shell uses the intended session socket. Dependent windows, workspaces and focus models become unavailable immediately. The adapter retries with backoff from 0.5 to 30 seconds and ±20% jitter, and reports Degraded after 5 consecutive failures. Timer retries stop after 10 minutes. After that, a new bounded schedule starts only when the niri socket reappears, an output changes, or you run `jgtctl reload`. Wait for repopulation from the next complete snapshot (JGT-NIRI-005 marks missing domains as stale) and verify outputs separately through Wayland. Retry a user action only after its target is fresh.


### PipeWire loss

Run `jgtctl doctor --module audio`. Check PipeWire and WirePlumber in the affected session, then wait for bounded reconnection and fresh device enumeration. Reselect the intended sink if the previous target disappeared. A failed capture clears the visualizer's stale samples. Unavailable capture indicators must be treated as unknown. Leave hardware capture sources untouched when recovering the visualizer.

### Invalid theme or configuration

Use the reported code and JSON pointer. For configuration, review the preserved invalid file and validate a corrected copy before importing it. For a theme, keep the active last-known-good theme, or use Safe Mode for a validated built-in theme. Replace only the rejected candidate and check the activation or import result. Invalid migrations and rejected imports must preserve recoverable data. QML migration is explicit: the default dry run leaves QML configuration intact, and only `--apply` writes JGT's config.

### Disk full or permission denied

For `ENOSPC`, check both available bytes and inodes on the filesystem containing the reported XDG directory. Preserve backups and invalid originals while freeing space or moving unrelated data you control. For `EACCES`, inspect ownership and access on the destination and its parent directories as the session user. For `EROFS`, determine whether the target filesystem is intentionally read-only. Avoid running JGT as root or broadening runtime socket permissions. After the underlying issue is resolved, validate the active file and retry the intended write once. If a directory sync failed after rename, verify the on-disk contents before assuming the write was durable.

## Redacted support bundle

```sh
jgtctl report create --redact
```

Run the command as the affected user. Inspect the output locally before sharing it. The report can contain build version and commit, OS and compositor capabilities, graphics information, service health, sanitized config, recent diagnostics, performance summaries and recovery history. Check that it excludes raw core dumps, credentials, clipboard contents, notification summaries and bodies, window titles, network identifiers, unnecessary personal paths and unrelated files. Add the expected behavior, observed code and approximate failure time to your report. JGT does not upload bundles automatically.

## Roll back to the QML shell

1. Perform the cutover only with explicit user approval in an unlocked session. Preserve JGT config, state and migration backups. Keep swaylock, `niri-lock`, swayidle, mako, the clipboard provider and the Polkit agent available.
2. Stop JGT and remove its automatic launch through the mechanism used at deployment. For `jgt-shell.service`, stop the user unit and disable its autostart if that was enabled for the deployment. Ensure a compositor startup entry cannot launch another copy. Stop any JGT Studio preview that is still active.
3. Restore only deployment-touched startup entries and bindings from the verified pre-migration backup. Preserve the original QML working tree and its separate configuration. The QML installer's `bash scripts/install.sh --dry-run`, run from the QML checkout, previews changes. Existing files backed up by that installer use `.bak-<timestamp>` names. Select backups by comparing contents and the cutover record.
4. Restore the original single QML startup entry. For immediate recovery inside the affected Niri session, first check whether QML is already running. If absent, run `qs -c niri-monochrome` once. The original checkout is normally under `~/.config/quickshell/niri-monochrome`. The QML example `startup.kdl` uses the same invocation.
5. Verify the bar, dock and launcher, check `qs -c niri-monochrome ipc call shell status`, and confirm the expected notification and tray owners. Verify that lock bindings still route through the approved helper. Keep live lock testing for a separate, explicitly authorized manual check.

Sources for the rollback invocation and installer behavior are the QML `README.md`, `examples/niri/startup.kdl`, `scripts/install.sh` and Phase 0 QML audit.

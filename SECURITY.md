# JGT Shell security policy

**Status:** draft for review. No JGT code exists; every mitigation below is a requirement, verified only when its phase gate passes.

This document specifies security requirements for the native shell and is the Task 1 threat model. Requirement references use `Spec 00`–`Spec 03` for `source-00.md`–`source-03.md`, `ADR-xxxx` for [docs/adr/](docs/adr/README.md), and `Decisions §N` for `DECISIONS.md` (version 2.1).

## Threat model

**Assets.** Protect session lock state and authentication secrets, the integrity and availability of shell services and user settings, and the confidentiality of clipboard history, notifications, media metadata, capture state, window information and diagnostics. Protect control over app launches, compositor actions and privileged system operations.

**Adversaries.** Assume a local process running as the same user can submit IPC and session-bus traffic and can exercise the permissions it already holds. Treat Flatpak apps as untrusted across every interface their sandbox can reach. Treat themes, archives, SVGs, raster images, desktop entries, notifications, MPRIS metadata, clipboard offers, IPC requests and extension results as hostile inputs, even when received through a known service. Assume a physical attacker can interact with the locked display and attach or remove peripherals.

**Scope.** Root and a compromised compositor are out of scope. The session lock protects the running graphical session and depends on compositor behavior. A same-UID process with independent access to user files or services retains that access. The IPC socket authenticates a Unix user, with no assurance about which executable or Flatpak application sent the request.

## Trust boundaries

```mermaid
flowchart LR
    Client["Same-UID processes and reachable Flatpak apps"]
    Content["Themes, archives, images and desktop entries"]
    Physical["Physical input at the lock screen"]

    subgraph Session["User session"]
        IPC["Unix IPC socket and typed action validation"]
        Shell["JGT Shell"]
        Parse["Bounded parsers and decoder workers"]
        Services["Typed D-Bus and PipeWire adapters"]
        WM["niri IPC and Wayland compositor"]
        Bus["Session D-Bus and PipeWire services"]
        Provider["Stage 2 provider process"]
        Doctor["jgtctl Doctor and report generator"]
        Probe["Timed GPU probe subprocess"]
        Report["Local redacted support bundle"]
    end

    subgraph Lock["Independent lock path"]
        Locker["swaylock during migration; future jgt-lock"]
        PAM["Separate PAM helper for jgt-lock"]
    end

    System["System services and Polkit"]
    Client --> IPC --> Shell
    Client --> Bus
    Content --> Parse --> Shell
    Bus <--> Services <--> Shell
    WM <--> Shell
    Provider <-->|Versioned provider IPC| Shell
    Doctor --> IPC
    Doctor --> Probe
    Doctor --> Report
    Shell -->|Typed system requests| System
    Physical --> Locker
    Locker <-->|Compositor-confirmed session lock| WM
    Locker <-->|Private authentication channel| PAM
```

The PipeWire monitor treats `pw-dump` output as untrusted. Each document has a 16 MiB byte limit, a depth limit of 64 and a budget of 262,144 JSON values enforced during parsing. The first document must arrive within two seconds of startup, and each subsequent document must complete within two seconds of its first bytes. The backend clears its snapshot and stops capture on a timeout or parser failure, then reports `JGT-AUDIO-001` as Unavailable and retries. The audio node table rejects overflow so extra sinks cannot hide a duplicate name.

## STRIDE review

S is spoofing, T is tampering, R is repudiation, I is information disclosure, D is denial of service and E is elevation of privilege.

| Component | STRIDE and exposure | Required mitigation and reference |
|---|---|---|
| IPC socket | S/E through an unauthorized peer or operation. T/D through malformed requests. R/I through ambiguous results or verbose replies. | Use `$XDG_RUNTIME_DIR/jgt-shell/ipc.sock` with directory `0700` and socket `0600`. Verify `SO_PEERCRED` against `getuid()` and reject mismatches with JGT-SEC-001. Frames are a 4-byte little-endian length plus JSON `{id, method, params}`; the first frame is `hello {min, max}` for `jgt.ipc.v1`, answered with the chosen version or JGT-IPC-003. Enforce 64 KiB requests and 1 MiB responses (JGT-IPC-004), at most 16 connections and 8 in-flight requests per connection (JGT-IPC-005), a 2 s partial-frame deadline, a 30 s idle timeout, disconnection of a client with more than 1 MiB unread output, and 256-event subscription queues with drop-oldest and an `overflow` marker. Doctor queries stay responsive while another client stalls. Methods are classified `query`, `action` or `sensitive` (session, power, lock, config apply, extension enable). One `ActionPolicy` checks every path (UI, IPC and keybinding) against the same Safe Mode restrictions, confirmation rules and rate limits; a rejection is JGT-IPC-002. Peer UID alone never authorizes a sensitive method. Correlate results with request IDs and keep payloads out of logs. ADR-0010, ADR-0011, Spec 00 §17. |
| D-Bus names and proxies | S/T through owner changes or forged metadata. D through contention, descriptor transfer or oversized messages. E through a shell acting as a deputy. | Disable Unix FD negotiation before starting session, system and explicit-address connections. Use typed sd-bus proxies with bounded inputs and timeouts. Track unique owners, discard stale replies and revalidate subscriptions after owner change. Limit tray registrations, refreshes and decoded pixmap memory per unique owner. Bound total tray pixmap memory and fall back to icon names and tooltip text when admitting pixels would exceed a limit. Acquire names with `DO_NOT_QUEUE` semantics and never use `REPLACE_EXISTING`. Notification server mode requires opt-in and an unowned name. Mako remains the default bridge provider. Acquire the SNI watcher name only if unowned, otherwise operate as a host. Treat a failed ownership check as unknown and rely on the bus to arbitrate acquisition. ADR-0008, Decisions §4, Spec 02 §10. |
| niri adapter | S/T through an unexpected endpoint, malformed events or stale window IDs. D through stalled requests. | Use typed actions and version checks. Keep one EventStream and separate nonblocking requests with a 1 s deadline, a 4 MiB reply ceiling and a 1 MiB event-line ceiling (JGT-NIRI-002). Ignore unknown fields and events and log once at DEBUG without payloads. Publish snapshots only through the barrier (2 s deadline, JGT-NIRI-005), so models never expose a half-applied burst. Invalidate dependent models on disconnect and replace them with the next complete snapshot. Wayland remains authoritative for outputs. ADR-0009, Spec 02 §8. |
| Image and SVG decoding | T/E through decoder defects. D through oversized decode or rendering work. I through external references. | Decode off the UI thread with bounded work and allocation. For untrusted images enforce 16 MiB encoded, 8192 px per side and 64 MiB decoded, plus any tighter feature limits. Check dimensions and size arithmetic before allocating. Decode at target size. Allow only self-contained SVG assets with no scripts or external file or network resolution, and cap SVG at 2 MiB, 20,000 elements and nesting 64, with a time budget per icon. Every decode reserves its peak bytes from the aggregate memory ledger first (JGT-IMG-002, JGT-RES-002). The SVG library (librsvg or LunaSVG + PlutoVG) is chosen and fuzzed in the Phase 2 spike. ADR-0003, ADR-0006, Spec 02 §§6–7, Spec 00 §17. |
| Theme and config import | T/E through traversal, archive links, executable content or overwrites. D through expansion, excessive depth or cycles. | Validate schemas and integer `schemaVersion` before activation. Cap config at 1 MiB and theme JSON at 256 KiB, enforce parser depth and cap theme inheritance at four levels with cycle detection. If archives are supported, bound entry count and expanded bytes, reject absolute and escaping paths, links, special files and duplicate destinations. Stage extraction under a private directory and resolve writes relative to it without following links. Validate every asset before promotion. Preserve invalid originals and last-known-good copies. Built-in themes are immutable. Import is a dry run by default and changes nothing until an explicit `--apply`; a rejected theme import is JGT-THEME-003. Writes use `flock` plus a base-hash check, so a concurrent writer gets JGT-CONFIG-004 instead of a silent overwrite. ADR-0007, ADR-0018, Spec 00 §§11, 18. |
| Launcher and desktop `Exec` | T/E through injected arguments or a desktop entry presented as trusted UI. R through unclear action provenance. | Parse desktop entry quoting and supported field codes according to the desktop entry specification. Reject malformed or unsupported expansions. Pass explicit argv, including for a configured terminal wrapper, without shell interpolation. Treat desktop entries as executable launch instructions. Automatic discovery and previews never execute them. Drop empty list items and keep at most 64 per list (visibility lists over the limit reject the entry), cap `Exec` at 256 arguments and stop indexing at 16 MiB of retained entry data. Require an explicit selection to launch and confirmation for destructive or privileged actions. ADR-0017, Spec 02 §10, Spec 00 §17. |
| Clipboard manager | I through collection, persistence or previews. T/D through malformed or stalled offers. | Prefer `ext_data_control_v1` with `zwlr_data_control` v2 fallback. Keep history in memory by default and make persistence opt-in. Skip offers marked `x-kde-passwordManagerHint: secret`. Skip such offers before reading any payload. Enforce 1 MiB for text, 8 MiB for images, 100 history entries and a total byte budget (Lite 16, Balanced 32, Ultra 64 MiB); transfers time out after 2 s. Bound reads and decode work. Never re-offer a selection except on an explicit user pick. Keep content out of logs, reports and lock surfaces. Coexist with cliphist. Decisions §4, Spec 00 §17. |
| Notification markup and images | S through spoofed identity. T through hostile markup, actions or images. I through lock-screen disclosure. D through floods. | Treat app labels, icons and bodies as untrusted. Render plain text or a narrowly sanitized markup subset. Forbid markup-driven resource loads and apply image limits and backpressure. Bind actions to their originating notification and require user activation. Suppress private content on the lock screen. ADR-0006, ADR-0008, Decisions §4, Spec 02 §10. |
| Tray menus | S/T through an impersonated item or changed menu. D through recursive or oversized menus. E through unintended callbacks. | Bind SNI items and `com.canonical.dbusmenu` calls to the current owner. Bound depth, entry count and update frequency. Validate icons, labels, menu IDs and activation requests. Drop stale menus and callbacks when ownership changes. ADR-0008, Decisions §4, Spec 02 §10. |
| PipeWire capture | S through mislabeled nodes. I through unintended PCM capture or a misleading privacy indicator. D through stalled callbacks. | Start the visualizer only on demand. Require a uniquely named sink and pass its PipeWire `object.serial` to `pw-cat`. Disable stream fallback, reconnection and movement. Stop on removal, identity change or name ambiguity. Drop stale samples and keep PCM out of diagnostics. Use reliable PipeWire stream state for mic/camera indicators and niri `CastsChanged` for screencasts. Surface unknown state when a feed fails. Decisions §4, Spec 02 §§7, 10, QML audit. |
| Stage 2 extension processes | E/I through ambient filesystem or bus access. T through forged results. D through crashes, CPU or memory use. | Keep Stage 1 declarative, with explicit argv for launcher actions, and exclude native plugins and scripting VMs. Stage 2 uses separate processes, a versioned restricted protocol, deadlines, cancellation and result limits. The launch argv comes only from trusted user config: a manifest declares, the user approves. Apply `MemoryMax`, `CPUQuota` and `TasksMax` through `systemd-run --user --scope`. Claim each restriction (bubblewrap namespaces and binds, Landlock path rules, a seccomp deny-list, resource limits) only when a fixture test against the denied resource verifies it. If a control is unavailable, report JGT-EXT-002 and keep the provider disabled unless the user explicitly allows it unsandboxed, which the UI marks. Disable or isolate failed providers (JGT-EXT-001). ADR-0017, Spec 00 §12. |
| Doctor and support bundles | I through raw logs, paths or dumps. T/R through misleading diagnoses. D through failed drivers. E through repairs. | Default to read-only checks, label cause certainty and export only allowlisted fields. Run the GPU probe as a timed subprocess: resolve it next to `jgtctl` or through absolute `PATH` entries only, pass a GPU, locale and runtime environment allowlist and stdio only, and kill its whole process group at the deadline. Separate repair previews from execution and require explicit authorization for system-level changes. Generate bundles locally and allow inspection before sharing. ADR-0001, ADR-0011, Spec 00 §§13, 15. |
| GPU vendor selection | T/D through an environment override leaking into launched applications or forcing the wrong GPU. | Never force the dGPU; never call NVML or `nvidia-smi`. `graphics.eglVendor = mesa` is opt-in, refused on the `nvidia` driver (JGT-GPU-006), and `__EGL_VENDOR_LIBRARY_FILENAMES` is removed from every child environment. ADR-0016. |
| `jgt-lock` | S/E through false lock or unlock states. I through password exposure. D/T through PAM failure, crash or output changes. | Keep swaylock through migration; JGT's own lock action spawns it as a child with `--ready-fd` and without `--daemonize`, and no readiness within 3 s or an early exit is JGT-SEC-002. Gate the future locker on compositor-confirmed `ext-session-lock`, a separate PAM process, credential protections and the manual validation below. ADR-0001, Decisions §4, Spec 03 §10, Spec 00 §§14, 17. |

T7c binds the clipboard selection on one Wayland seat. The port observes MIME metadata and reads payloads only after an explicit request. A history capture rejects an incomplete MIME list or an offer with `application/x-jgt-secret`. For `x-kde-passwordManagerHint`, the capture policy requires a successful probe of at most 64 bytes before requesting a payload and rejects the value `secret`. The current history caps are 50 entries, 256 KiB for text and 4 MiB for opt-in PNG, with a default total of 16 MiB. Clipboard transfers time out after two seconds. Persistence requires a separate opt-in and writes `clipboard.json` with mode 0600 under the supplied JGT state directory. Malformed files are preserved locally. Clipboard contents and MIME payloads stay out of diagnostics.

## Privacy and diagnostics

- Allowlist the record envelope `ts_mono`, `ts_wall`, `level`, `module`, `code`, `op`, `msg`, `fields` and `recovery{attempt,result}`. Allow bounded enums and numeric diagnostics such as health, protocol version, errno, duration or item count. Build messages from controlled text and normalize home path prefixes to `~` when a path field is necessary. Exclude raw request bodies, raw external error strings, credentials, tokens, clipboard content, notification bodies, media content and unnecessary personal data.
- Use journald when available without changing its global configuration. Otherwise use four rotating files of 5 MiB each under `$XDG_STATE_HOME/jgt-shell/logs`. Bound the in-memory ring to 512 KiB and rate-limit by module and code. Treat diagnostic access as local user data access. ADR-0011, Spec 00 §13.
- Log calls use fixed message templates with allowlisted fields (ids, codes, counts, durations, `app_id`). Shader failures report the stage and the size of the driver info log, never its text. Never logged at any level: window titles, clipboard content, notification summaries and bodies, credentials, and full paths under `$HOME`. `jgtctl inspect` may show titles live on the terminal only, never in logs, the ring or support bundles. Verify with seeded marker strings in titles, clipboard and notifications: zero hits in the journal, log files, ring and support bundle. ADR-0011.
- Filter support data at collection and serialization. Export sanitized config and diagnostics, excluding dumps, clipboard data, authentication data, notification bodies, window titles, network identifiers, personal paths and unrelated files. There is no automatic upload or external telemetry and no mandatory account or cloud service. Spec 03 §10, Spec 00 §§15, 17.

## Locking and privileged operations

Retain swaylock and the existing `niri-lock` integration during migration. The QML audit found that the opt-in QML lock uses compositor confirmation and PAM, but direct QML calls lack the external helper's fallback. The helper's process-name detection cannot establish lock state for the current session. Its PAM conversation supplies the password once, which warrants explicit testing of multi-prompt behavior. Do not carry those behaviors into the native lock contract. Process-name checks such as `pgrep` are never accepted as proof of lock state; JGT relies on swaylock's `--ready-fd` (swaylock 1.8.6, `swaylock-options.txt`), and a suspend that waits for the lock does not start after JGT-SEC-002.

For the future `jgt-lock`:

1. Run separately from `jgt-shell`. Use `ext-session-lock` and report secure state only after the compositor's `locked` event. Cover every output, including during hotplug and mixed scaling. A fullscreen surface never substitutes for the protocol.
2. Run PAM in a separate process over a private channel. Bind results to the active authentication attempt. Unlock only on PAM success for the current locked session. Handle cancellation, conversation errors, multiple prompts and helper death as authentication failures.
3. Keep passwords transient. Exclude secrets from files, logs, environment variables, argv, clipboard and diagnostics. Zeroise controllable password buffers on success, failure and cancellation. Set `PR_SET_DUMPABLE` to `0` in the locker and PAM helper before they handle credentials and treat failure to establish the required protection as a lock-path error. Keep these processes out of routine core-dump collection.
4. Fail closed. After confirmed lock, an error, restart or component crash must never request unlock. Before confirmation, report `JGT-SEC-002` and never claim protection or count the attempt as successful. Validate the compositor's handling of locker death and the trusted recovery path before deployment. Recovery must preserve protection and require authentication.
5. In Phase 9, manually validate success, incorrect passwords, cancellation, multi-prompt PAM, multiple outputs, hotplug, suspend and resume, compositor refusal, crash and recovery in an approved test session. Replacement requires explicit user approval after validation. Automated development must never trigger live locking or suspend.

Run the shell without root. Retain the existing mate-polkit agent and use authorized system-service APIs with the installed Polkit policy for legitimate privileged operations. Require an explicit user action before requesting a privileged change. A tray callback, extension result or same-UID IPC request does not confer system-service authorization. Handle denial and cancellation without bypass, escalation or policy edits. Preserve swayidle and the existing locker path. Decisions §4, Spec 02 §10, Spec 00 §§17, 25.

## Dependency and release integrity

Prefer maintained distribution packages and document version floors, provenance and licenses. Pin vendored revisions and verify source digests against recorded SHA-256 values before building. Keep license files and attribution with vendored code, including LunaSVG and PlutoVG if the spike selects them. Build offline when dependencies are available and use `SOURCE_DATE_EPOCH` where applicable. Review dependency and license changes in CI and document packaging rollback. External repositories and imported data cannot authorize commands during a build or import.

The project license remains open, with MIT proposed. Dynamically link LGPL libraries, keep optional GPL `qalc` out of process, and implement the niri IPC client independently. Record provenance and license terms for any adopted third-party snippets, palettes or assets. ADR-0006, ADR-0015, Spec 03 §2, Spec 00 §19.

## Security validation

- Fuzz IPC framing and methods, niri replies and events, config and theme schemas, archive paths and metadata, desktop entry and `Exec` parsing, notification markup and image headers including SVG. Add regression inputs for each fixed parser fault. ADR-0019.
- Run ASan and UBSan, TSan separately, and LSan where supported. Exercise quotas, timeouts, IPC connection and in-flight limits, `ActionPolicy` rejection on every path, ownership changes, peer UID rejection, stale IDs, disconnects, clipboard MIME filtering, capture retargeting and report redaction. Include denied operations and partial failures in integration tests.
- Tier 1 uses fake niri servers, private D-Bus and PipeWire, temporary XDG roots and headless sway; the Tier 2 release gate uses a real niri, nested or in a VM, never the live session. Inject corrupt and oversized assets, permission failures, full disks, worker failures and repeated crashes. Keep manual lock and physical output checks separate from automated desktop tests. Spec 00 §§20, 24–25.

## Residual risks and vulnerability reporting

Same-UID programs may already read session data or masquerade as applications through other services. An opted-in external provider retains ambient user access until enforceable isolation is in place. In-process decoder workers share the shell's address space. The clipboard secret hint is voluntary, and independent clipboard tools maintain their own histories. Privacy indicators are limited by the reliability of the underlying feeds. Redacted reports can still reveal system versions and capabilities. The future lock depends on niri, PAM and the named host protections.

Use the project's private reporting route once published. The reporting contact and response policy are **OPEN** and must be documented before release. Reports should provide the affected build, observed impact, affected boundary and a minimal sanitized reproduction. Keep real credentials, clipboard contents and raw dumps out of reports.

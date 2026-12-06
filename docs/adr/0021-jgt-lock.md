# ADR 0021 — Separate session locker

**Status** — Proposed for Task 4 development. Production use requires independent security review, manual validation and explicit user approval.

## Context and decision

`jgt-lock` is a standalone Wayland client. It requires `ext-session-lock-v1`, creates a lock surface for every advertised output and acknowledges each configure with a correctly sized opaque shared-memory buffer. The locker publishes readiness only on the compositor's `locked` event. Output removal, including loss of all outputs, preserves the lock. The compositor handles secure blanking when a surface is absent. Ordinary fullscreen windows and layer-shell surfaces have no role in the lock.

Before requesting a lock, the program validates the service name and checks for a readable regular file under `/etc/pam.d/`. Linux-PAM can fall back to `other` when the service is missing. Each attempt forks a child that resolves the caller's real UID through `getpwuid` and runs `pam_start`, `pam_authenticate` and `pam_end`. PAM modules and NSS can block, so the main process continues dispatching Wayland and input while the helper runs. The helper closes inherited descriptors with `closefrom`, retains two private close-on-exec pipe endpoints, redirects standard streams to `/dev/null`, and clears the inherited environment before calling NSS or PAM. It receives one bounded credential and sends one result. Unlock requires a timely success reply, normal helper exit and continued keyboard focus for the current attempt. A Wayland roundtrip synchronizes the unlock request.

The locker accepts one hidden password prompt and ignores informational prompts. A successful attempt must have supplied the password. Unsupported prompts and interrupted conversations fail closed. Escape clears input and, during checking, kills the helper and discards any result. Loss of the submitting seat, its keyboard focus or its keymap cancels the attempt too. Without a focused keyboard the locker stays locked. A 30-second deadline cancels a hung attempt. Cancellation and authentication failures impose a delay of 1, 2, 4 and then 8 seconds. The UI can redraw while a cancelled helper is being reaped.

## Threat model and tradeoffs

The design trusts the compositor, the kernel, the session's input routing, Linux-PAM and the administrator's PAM configuration and modules. Running PAM in the UI would let a slow module block rendering, hotplug and cancellation. The fork confines the blocking work to the helper and keeps the Wayland connection out of PAM. The helper runs with the caller's privileges and provides process isolation, while PAM modules remain trusted code.

Fixed private password buffers use best-effort `mlock`, `MADV_DONTFORK`, `MADV_DONTDUMP` and `explicit_bzero`. Both processes require `prctl(PR_SET_DUMPABLE, 0)` before handling credentials. The UI clears its buffer after the pipe write. The helper clears its buffer when it creates the PAM reply or finishes the attempt. PAM owns the heap-allocated conversation reply and controls any further copies. The locker omits credentials, their length and the user name from logs. There is no remote unlock endpoint. Opt-in Debug builds can select the fake backend through a test fixture path. The release preset disables it and the release test scans the binary.

A compositor refusal or `finished` event ends the process without an unlock request. On SIGINT and SIGTERM the locker exits without requesting unlock and kills and reaps any active helper. Parent death triggers SIGKILL in the helper. A locker crash after confirmation leaves the session locked by the protocol. The compositor controls blanking and recovery after locker death. Recovery must preserve authentication.

## Deployment and verification

Swaylock and the existing `niri-lock` path remain the production default. Development ships no `/etc/pam.d/jgt-lock` file and makes no desktop or PAM changes. Before any switch, validate real PAM, failure, cancellation, multi-output and hotplug, suspend/resume, compositor refusal, process death and recovery in an approved test session. Obtain explicit user approval to switch the production path.

Unit tests exercise input bounds and clearing, retry delays, service names and the release binary marker. Private headless Sway tests cover compositor confirmation, outputs, hotplug, failed and successful fake authentication, Escape and Backspace editing, crash protection and missing service preflight. Sway tests provide evidence for that compositor only.

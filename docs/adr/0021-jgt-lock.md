# ADR 0021 — Separate session locker

Status: Proposed for Task 4 development. Production use requires independent security review, manual validation and explicit user approval.

## Context and decision

`jgt-lock` is a standalone Wayland client. It requires `ext-session-lock-v1`, creates a lock surface for every advertised output and acknowledges each configure with a correctly sized opaque shared-memory buffer. The locker publishes readiness only on the compositor's `locked` event. Output removal, including loss of all outputs, preserves the lock. The compositor handles secure blanking when a surface is absent. Ordinary fullscreen windows and layer-shell surfaces have no role in the lock.

Before requesting a lock, the program validates the service name and checks that the readable PAM service file exists under `/etc/pam.d/`. Linux-PAM can otherwise fall back to `other`. The user is the caller's real UID resolved with `getpwuid`. Each attempt forks a child that runs `pam_start`, `pam_authenticate` and `pam_end`. The main process remains responsive to Wayland and input while PAM can block in modules or NSS. The helper closes the inherited Wayland and signal descriptors. It receives one bounded credential through an anonymous pipe and returns one result through another. Only an explicit success reply and a normal child exit for the current, uncancelled attempt can unlock a confirmed session. Unlock is synchronized with a Wayland roundtrip.

The locker supports one hidden password prompt and ignores informational prompts. Unsupported prompts and interrupted or cancelled conversations fail closed. Escape clears input and cancels an active attempt. Authentication failures impose a delay of 1, 2, 4 and then 8 seconds.

## Threat model and tradeoffs

The design trusts the compositor, the kernel, the current user session's input routing, Linux-PAM and the administrator's PAM modules. Forking keeps potentially blocking authentication outside the UI and keeps the Wayland connection out of PAM. PAM modules still execute as trusted code alongside their credential and session privileges.

Fixed private password buffers use best-effort `mlock`, mandatory protections against fork inheritance and core-dump inclusion, and explicit clearing. Both processes disable dumpability. The PAM conversation ABI requires a heap-allocated reply owned by PAM, and any further copies inside PAM are controlled by that stack. The locker clears its own buffer as soon as it supplies the reply and never logs credentials, their length or the user name. There is no remote unlock endpoint. Test builds may select the fake backend through a fixture path. The default and all non-Debug configurations exclude that backend.

A compositor refusal or `finished` event ends the process without an unlock request. After confirmation, SIGINT, SIGTERM and crashes leave the session locked by the protocol. Recovery is compositor-specific and must preserve authentication. Secure process death takes precedence over keeping an interactive lock surface visible.

## Deployment and verification

Swaylock and the existing `niri-lock` path remain the production default. Development ships no `/etc/pam.d/jgt-lock` file and makes no desktop or PAM changes. Before any switch, validate real PAM, failure, cancellation, multi-output and hotplug, suspend/resume, compositor refusal, process death and recovery in an approved test session. Obtain explicit user approval to switch the production path.

Unit tests exercise input bounds and clearing, retry delays, service names and the release binary marker. Private headless Sway tests exercise compositor confirmation, outputs, hotplug, failed and successful fake authentication, crash protection and missing service preflight. Sway tests provide evidence for that compositor only.

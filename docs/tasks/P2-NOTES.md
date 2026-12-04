# Task 2 P2 API notes

- `jgt::config::validate` and `validateFile` return typed settings and JSON-pointer
  issues. `ConfigStore::inspect` reads without writing. `load` preserves invalid
  originals and selects a last-known-good copy or defaults. `commit` checks the
  base revision under lock, and the caller promotes an applied revision with
  `markLastKnownGood`. `restoreLastKnownGood` performs an explicit restore.
- `jgt::theme::ThemeEngine` resolves the dark and light built-ins and local
  themes. `switchTheme` validates the candidate and reports paint, layout, and
  motion changes. Contrast checks can substitute an opaque panel fill.
- `jgt::ipc::Server::start` attaches a same-UID server to the event loop and
  accepts an allowlist and an action policy. `jgt::ipc::request` performs a timed
  hello and query. Frames have four little-endian length bytes and a JSON body,
  capped at 64 KiB for requests and 1 MiB for responses.

## jgtctl

- `version` prints the build version. `doctor [--json]` runs local read-only
  checks and uses the separate, timed `jgt-gpu-probe` when available.
- `config validate [path]` returns 0 for valid settings, 1 for warnings, and 2
  for read or validation errors. Validation output is text.
- `status` requests shell status. `recovery restore --last-known-good` restores
  the saved config. `recovery safe-mode --clear` resets the startup counter.
- Common exit codes are 0 (OK), 1 (warning), 2 (errors), 3 (internal), 4 (shell
  offline for IPC commands), 5 (IPC failure), 6 (policy denial), and 64 (usage).

## Open verification and integration

- The offline CLI test isolates XDG and skips vendor initialization by running
  with the optional probe absent. A separate `ldd` check verifies CLI linkage.
- The restricted runner returns `EPERM` from Unix socket `bind`. Seven IPC
  tests require a runner that can bind private Unix pathname sockets.
- The live shell status handler, event subscriptions, shared action policy
  integration, graphics runtime verification, and the wider Doctor and recovery
  command set are pending. IPC integration also needs independent review.

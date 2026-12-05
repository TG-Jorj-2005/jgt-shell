# Task 2 P5 API notes

- The loop-owned `CompositorAdapter` publishes typed state and link status.
  Niri receives an explicit Unix socket path and reports diagnostic codes only.
- Each EventStream connection gets a new generation. The first publication waits
  for workspaces, windows, and layouts, or publishes with stale flags on timeout.
- Version and output metadata use independent bounded requests. Wayland retains
  authority over output topology. Output serials are discarded.
- Actions reject obsolete generations and are never replayed. A lost reply after
  submission leaves the action outcome unspecified.
- Recovery invalidates state and retries within a bounded window. A socket
  creation, output change, or explicit reconnect can re-arm recovery.
- Window state retained across incremental events has a 16 MiB storage budget
  based on projected records and strings. Exceeding it triggers a stream resync.
- Unknown event kinds are ignored. The public report hook carries error codes.
- Socket recreation re-arms recovery while the socket directory remains watched.
  If that directory is replaced, an output change or explicit reconnect can
  re-install the watch.
- Real-compositor validation and independent trust-boundary review remain open.

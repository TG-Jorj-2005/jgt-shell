# Optional systemd user unit

The build ships this example and does not install or activate it. A session
that chooses to use it must supply the compositor environment to the user
manager and make `jgt-shell` available on its executable search path.

The shell can run directly under any compositor session that supplies its
Wayland environment. The systemd user manager adds readiness notifications,
restart limits and a watchdog. Without `NOTIFY_SOCKET`, the shell keeps its
local recovery workflow and runs without those notifications. The current
Linux build uses libsystemd for its D-Bus client regardless of the user
service manager.

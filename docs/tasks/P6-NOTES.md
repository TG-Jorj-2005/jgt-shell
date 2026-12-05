# Task 2 P6 part A prototype

Run under an isolated nested compositor using the shell smoke harness:
`ctest --test-dir build/debug -R shell_smoke --output-on-failure`.
To run manually, point WAYLAND_DISPLAY and XDG_RUNTIME_DIR to the nested
compositor and use separate XDG config, state, cache and data directories.
Unset NIRI_SOCKET unless it points to a nested Niri instance.

Run `build/debug/apps/shell/jgt-shell --help` for option syntax.
Use `--config PATH` for an explicit config or `--safe-mode` for built-in
defaults in Lite mode. `--stats-on-exit` prints one JSON line on stderr.
`--exit-after-frames N` is for testing.

Compositor and rendering integration require a runner that can bind private
Unix sockets. Run the smoke tests before using the prototype interactively.

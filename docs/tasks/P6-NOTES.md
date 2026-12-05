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

## Status and lifecycle coverage

The `status` IPC result includes `niri.link` with the adapter link state
(`unavailable` when no adapter is active), and `niri.workspaces` and
`niri.windows` with counts from the current fresh snapshot. Each `output_details`
entry reports the output `name`, mapped `surfaces` count, `popup_open`, bar
`workspaces` and `dock_apps`. It also reports completed Wayland `bar_frames`,
logical `bar_height`, `clock_bounds` as `[x, y, width, height]` in bar-local
logical coordinates, and `app_label_width` in logical pixels (zero while the
label needs layout).

The E2E suite uses Sway and llvmpipe with a fake niri. It checks exactly one
workspace focus request, calendar grab and outside dismissal, output unplug,
resource retention, and recovery with a different snapshot. The resource
check compares the shell's `/proc` FD, thread and RSS readings after one
warm-up cycle and after 20 measured cycles. The ASan/UBSan variant checks FDs
and threads and reports RSS. The 2 MiB limit applies to the ordinary build
because ASan quarantine and shadow memory affect RSS.

The separate startup cases check recovery from an invalid config with a UTC
archive, graceful SIGTERM, `JGT-GPU-001` on EGL initialization failure, and a
positive rendered app-label width for a non-Latin app ID.

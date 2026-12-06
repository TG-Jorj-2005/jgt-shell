# Developer profiling

Start the shell in an isolated session with `jgt-shell --inspect` or `JGT_INSPECT=1 jgt-shell`. Run `jgtctl inspect` for one summary or select `scene`, `resources`, `recovery`, or `windows`. Add `--json` for compact JSON. `jgtctl inspect windows --titles` requires a terminal on stdout and escapes control characters. Titles and clipboard data are private. The inspector serves its replies in memory on the existing same-UID socket, with a 256 KiB limit including the frame header and JSON envelope. Support reports collect redacted diagnostics independently.

`summary` includes the nearest-rank p50, p95, p99 and max over the most recent 1,024 timer wakes, in microseconds. A timer wake is measured against the earliest due deadline at timer dispatch. There is no sampling timer. `scene` includes shell surface roles, node rectangles and damage, and keyboard and pointer focus per seat. Send `inspect.overlay` with `{"enabled":true}` on the same socket to paint translucent damage on rendered shell views. Overlay frames repaint the whole view to clear the previous highlight. Send `{"enabled":false}` to clear it. Disable the overlay when timing redraws.

`resources` counts Linux procfs entries and classifies descriptors by their link target. The snapshot can race descriptor changes. The counters cover shell subscriptions to desktop, notifications and compositor state, plus D-Bus matches on the desktop and notification connections. Glyph record bytes exclude allocator metadata and atlas pages. `recovery` uses events retained during the current process lifetime.

## Match symbols to the binary

Build with Debug or RelWithDebInfo and preserve the executable and its DWARF files. Use `readelf -n /path/to/binary` to record the GNU build ID. Match symbols by build ID across rebuilt or stripped binaries. To split symbols, use `objcopy --only-keep-debug binary binary.debug` and add a debug link to a stripped copy with `objcopy --add-gnu-debuglink=binary.debug binary`. GDB can also resolve a debug file installed at `/usr/lib/debug/.build-id/ab/cdef.debug` for build ID `abcdef`.

- GDB. Run `gdb --args build/debug/apps/shell/jgt-shell --inspect` in the isolated session. Run `info sharedlibrary` to check loaded symbols. For a live process, use `gdb -p PID` where ptrace is allowed.
- perf. Run `perf record -g --call-graph dwarf -p PID` during the workload, followed by `perf report` and `perf buildid-list`. Preserve the exact build's binaries and debug files.
- heaptrack. Run `heaptrack build/debug/apps/shell/jgt-shell --inspect` in the isolated session, then open the local capture with `heaptrack_print CAPTURE.gz` or `heaptrack_gui CAPTURE.gz`.
- coredumpctl. Use `coredumpctl info PID` to identify the crash and `coredumpctl debug PID` to load its core and executable into GDB. Retain the matching executable and debug files before rebuilding.
- debuginfod. Set `DEBUGINFOD_URLS` to a trusted server when lookup is authorized. Use `debuginfod-find debuginfo BUILD_ID` or enable lookup in GDB with `set debuginfod enabled on`. Use a local symbol store for offline analysis. A remote lookup sends build IDs to the configured server.

## Keep crash data local

Core files may contain clipboard data, window titles, and credentials. Keep cores, heaptrack captures and raw debugger output local. Never attach cores to support reports. Prefer `thread apply all bt` over `bt full`. Use `set print elements 16`, `set print characters 64` and `set print frame-arguments none` before collecting backtraces. Inspect any excerpts for private data before sharing.

## Diagnostic memory budget

The ring reserves 524,288 bytes. The separately allocated timer window retains 1,024 unsigned 64-bit values and two indices, or 8,208 bytes on x86-64. The retained diagnostics target is below 5,242,880 bytes.

Run the paired test in the private headless Sway and llvmpipe harness:

```sh
ctest --test-dir build/debug -R '^inspector_e2e_budgets$' -V
```

The test prints ring capacity and usage, logger storage, opt-in timer and recovery storage, frame sample capacity, tracked retained bytes and process RSS for each mode once the shell is ready and has rendered. It asserts the ring and tracked retained budgets. Compare RSS across runs to see variability from the allocator, compositor, services and renderer. The tracked estimate excludes allocator metadata, transient IPC replies and memory in external logging services. Repeat with representative workloads for peak usage. The socket-free `Inspector diagnostic storage` unit test reports the logger and timer startup allocation separately.

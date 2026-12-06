# T9a parser fuzzing evidence (2026-12-06)

## Environment

- **Host.** Fedora 45, kernel 7.3.6-300.fc45, 13th Gen Intel Core i7-13650HX with 20 logical CPUs. Development laptop, not a controlled benchmark host.
- **Toolchain.** clang 23.1.6 (Fedora 23.1.6-1.fc45), compiler-rt 23.1.6-1.fc45 for libFuzzer, llvm 23.1.6-1.fc45 for `llvm-profdata` and `llvm-cov`.
- **Build.** Preset `fuzz`: RelWithDebInfo, ASan+UBSan, `-fsanitize=fuzzer-no-link` on every JGT target, and libFuzzer linked into the harnesses only.
- **Isolation.** The IPC harness runs in a private `/tmp/jgt-fuzz-ipc-*` runtime directory. No harness touches the live session, its sockets, its D-Bus or its PipeWire. After every run, no such directory was left.

## Campaign (MEASURED)

Command: `scripts/fuzz/run.sh 300`. All twelve harnesses ran in parallel, for 300 s each, with `-timeout=10 -rss_limit_mb=2048 -max_len=16384`, `UBSAN_OPTIONS=halt_on_error=1` and `ASAN_OPTIONS=detect_leaks=1`. Each campaign corpus started from the committed seeds plus the inputs of earlier short runs.

| Harness | Executions | Edge coverage (libFuzzer `cov`) | Result |
|---|---:|---:|---|
| bounded_json | 7,384,178 | 1,562 | ok |
| niri_protocol | 176,763 | 2,593 | ok |
| config_text | 4,293,238 | 2,989 | ok |
| desktop_entry | 14,188,544 | 1,069 | ok |
| calculator | 58,557,466 | 236 | ok |
| notification_text | 35,459,429 | 178 | ok |
| pipewire_dump | 3,409,837 | 1,427 | ok |
| proc_files | 36,636,202 | 104 | ok |
| dbus_messages | 1,114,500 | 3,394 | ok |
| image_decoder | 11,601,005 | 263 | ok |
| svg_document | 8,070,667 | 201 | ok |
| ipc_frames | 2,080,121 | 2,448 | ok |

**Totals.** About 183 million executions, with no crash, leak, UBSan report, timeout or broken invariant. Edge counts cover JGT code only; system libraries are not instrumented.

**pipewire_dump.** After the campaign, realistic pw-dump seeds were added (sink, source, default metadata, non-audio node, removal, long description). A further 120 s run executed 2,351,937 inputs at 1,773 edges, with no findings.

Earlier focused runs: `ipc_frames` with 3,640,087 executions in 300 s, and `dbus_messages` with 986,727 in 180 s, both after the fixes listed below.

## Source coverage of the corpora (MEASURED)

Command: `scripts/fuzz/coverage.sh`. It uses Clang source-based coverage and replays the committed seeds plus the campaign corpora. Some files also hold service, store or monitor code that the harness does not target, so their file percentage understates the parser coverage. The notes column names the parser functions in those files.

| Harness | Source | Lines | Regions | Notes |
|---|---|---:|---:|---|
| bounded_json | `bounded_json.hpp` | 98.3% | 97.7% | |
| niri_protocol | `protocol.cpp` | 83.4% | 91.6% | |
| config_text | `config.cpp`, `shortcuts.cpp` | 72.3% | 62.1% | `config.cpp` also holds the file store and its last-known-good handling |
| desktop_entry | `desktop_entry.cpp` | 98.1% | 97.6% | |
| calculator | `calculator.cpp` | 75.7% | 77.2% | |
| notification_text | `notifications/model.cpp` | 34.2% | 44.1% | The file also holds the notification store. `plainBody`, `validText` and `truncateText` are the targets |
| pipewire_dump | `pw_protocol.cpp` | 86.5% | 93.0% | After the new seeds. 52.1% before them |
| proc_files | `memory_pressure.cpp` | 26.2% | 31.7% | The file also holds the PSI monitor. Both parsers are covered |
| dbus_messages | `dbus/properties.cpp` | 83.2% | 85.0% | |
| | `network_values.hpp`, `bluetooth_values.hpp` | 100% | 100% | |
| | `media_wire.hpp` | 98.5% | 91.3% | |
| | `notifications/wire.hpp` | 100% | 96.9% | |
| | `tray_values.hpp` | 89.8% | 91.7% | |
| | `bluetooth.cpp` | 20.3% | 27.7% | Service code. `readManaged` is 70% and accepted 290 corpus messages |
| image_decoder | `image_decoder.cpp`, `raster_codecs.c` | 66.0% | 65.6% | `raster_codecs.c` 80.4% |
| svg_document | `svg_rasterizer.cpp` | 80.3% | 88.6% | |
| ipc_frames | `ipc.cpp` | 56.8% | 50.9% | The file also holds the client `request()` path and startup and shutdown checks |

## Findings

1. **IPC server: replies lost on a truncated final frame.** VERIFIED and fixed.
   - **Found by.** `ipc_frames`, after 355 executions.
   - **Reproducer.** A valid `hello` frame and a valid `status` frame, then one header byte of a third frame, then `shutdown(SHUT_WR)`.
   - **Old behaviour.** `readFrames()` returned false as soon as it read end-of-stream inside a frame, so the two queued replies were never sent. A malformed complete frame, by contrast, gets an error reply after the earlier replies.
   - **Fix.** The server still reports JGT-IPC-004, clears the frame deadline, marks the peer closing and flushes the queued replies before it closes.
   - **Regression coverage.** Unit test "IPC delivers earlier replies when the stream ends inside a frame", which covers both the truncated and the clean case, plus the reproducer saved as a corpus seed. With the old code, the unit test fails: 1 assertion failed out of 40.
   - **Impact.** `jgtctl` sends one request and waits for its reply, so the default client never hit this.
2. **Harness defect: `poll` did not retry on EINTR.** Fixed.
   - Two apparent IPC hangs came from libFuzzer's timeout alarm interrupting `poll`.
   - A diagnostic run showed the data was already readable: the first `poll` returned -1 with errno 4.
   - The harness now retries with the remaining time. Both inputs pass, and the 3.6-million-execution rerun found nothing.
3. **Harness defect: the D-Bus generator rarely reached typed paths.** Fixed.
   - The first generator almost never paired a schema key with its expected signature. As a result, `readChanges`, `readPaths`, `readProfiles` and the typed `readProperty` branches had zero coverage.
   - Half of the `{sv}` entries now come from the reader's schema. Mirrors of the UPower and power-profiles schemas, a `GetDevices` path-list reader and consistent notification `image-data` and SNI pixmaps were also added.
   - `properties.cpp` line coverage rose from 50% to 83%. Edge coverage rose from 2,535 to 3,394.

## Independent review (2026-12-06)

A Codex review (read-only, task `184cc454`) returned HOLD with five findings. Each is fixed:

1. **High: the whole `fuzz` build did not link.** Global `-fsanitize=fuzzer-no-link` instrumented `jgt_process_test_child`, which links no sanitizer runtime. VERIFIED: `undefined reference to __sanitizer_cov_8bit_counters_init`. The instrumentation now comes from `jgt_enable_sanitizers`, and `JGT_BUILD_FUZZERS` requires sanitizers. `cmake --build build/fuzz` builds every target.
2. **Medium: the IPC harness checks were weak.** An allowed `echo` could return a `leaked` key and trip the sensitive-method check. The rejection counter was never read. The sensitive handler now counts its own calls, and the count must stay zero. Every error reply must also have a matching rejection report. A mutant server that skips `report()` in `reject()` fails the replay at once.
3. **Medium: SVG replay could pass without a backend.** `svg_document` now exits with status 78 when `SvgRasterizer::createDefault()` fails, and CTest reports a skip. The first fix used 77. The follow-up review found that libFuzzer exits with 77 when it finds a bug, so that code would have reported real fuzz-preset failures as skips.
4. **Low: replay order and campaign length.** Fuzz-preset replay passes libFuzzer a sorted list of seed files. The first fix used `-seed=1 -shuffle=0`, which still kept the filesystem order for seeds of equal size. `run.sh` rejects `0` seconds.
5. **Low: D-Bus paths never crossed the readers' 256-byte limit.** One path in eight is now a valid object path of 192–321 bytes.

**After the fixes (MEASURED).**

- `ctest --preset fuzz`: 12/12.
- A 60 s campaign of `dbus_messages`, `ipc_frames` and `svg_document` found nothing:

| Harness | Executions | Edge coverage |
|---|---:|---:|
| `dbus_messages` | 193,846 | 3,421 |
| `ipc_frames` | 576,728 | 2,453 |
| `svg_document` | 1,186,197 | 201 |

**Follow-up review** (task `affc9b75`). It confirmed the instrumentation, IPC and D-Bus fixes. It returned HOLD on the skip code and the replay order, and both are fixed as described above.

**Residual risk.** The IPC check compares totals. A report for a trailing partial frame can mask a missing report for an earlier denied request. The test handlers never return an error, so that server branch was verified only by inspection.

The review confirmed the IPC server fix. A half-closed peer with queued replies stays registered only while its output drains, under the idle timer and the queue caps. `JGT-IPC-004` is reported once, and a closing peer with an empty queue is removed.

## Not covered (OPEN)

- **Theme import and archive paths.** Waits for the ThemeEngine import in T5b.
- **Live compositor surfaces.** Clipboard data from `ext-data-control` and the Wayland protocol paths are exercised by the private Sway integration tests, not by fuzzing.
- **Long campaigns.** The scheduled overnight campaigns in [TESTING.md](../../../../../TESTING.md#cmake-presets-ctest-and-ci) are not run here. This report covers 300 s per harness.

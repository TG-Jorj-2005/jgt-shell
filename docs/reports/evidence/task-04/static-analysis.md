# Task 4 static analysis (R9)

Run by the lead on 2026-12-07 on `main` at `96a392c` (R1–R6, R10). This covers every source under `apps/` and `libs/`. The two later commits do not change the triage below: R8 at `d7d6090` was reviewed by hand during the audit, and the R9 hardening is in this commit.

## Tools and commands

- clang-tidy, LLVM 23.1.6, with the repository's `.clang-tidy`:
  - checks: `bugprone-*`, `performance-*`, `clang-analyzer-*`, `modernize-use-override` and `readability-identifier-naming`;
  - `HeaderFilterRegex` restricted to `jgt/`.
- cppcheck 2.22.0.

```sh
# The GCC debug compile database carries -fmodules-ts, -fmodule-mapper and -fdeps-format,
# which clang does not accept. Strip them into a private copy first.
python3 strip_gcc_module_flags.py build/debug/compile_commands.json > tidy-db/compile_commands.json
run-clang-tidy -p tidy-db -j 6 -quiet -extra-arg=-Wno-unknown-warning-option '/(apps|libs)/'

cppcheck --project=build/debug/compile_commands.json --enable=warning,performance,portability \
  --inline-suppr -q -j 6 --file-filter='*/apps/*' --file-filter='*/libs/*' \
  --suppress=missingIncludeSystem --template='{file}:{line}: {severity}: {id}: {message}'
```

A first clang-tidy run on the unmodified GCC database failed to parse 47 of 187 translation units (`unknown argument: '-fmodules-ts'`). The rerun on the stripped database parsed all 187 and reported the same 435 unique findings, because the 47 were duplicate compilations of sources in test object libraries.

## clang-tidy: 1,025 diagnostics, 435 unique

| Check | Count | Triage |
|---|---:|---|
| `performance-enum-size` | 617 | Style. Enum storage width; no defect. |
| `bugprone-implicit-widening-of-multiplication-result` | 96 | Pixel and byte arithmetic on bounded operands; no overflow path found. |
| `bugprone-signed-bitwise` and `clang-analyzer-optin.core.EnumCastOutOfRange` | 132 | Bit-flag enums (`ReadyMask`, `DirtyFlags`, xkbcommon flags) are combined by design. |
| `bugprone-easily-swappable-parameters` and `readability-identifier-naming` | 89 | Style. |
| `bugprone-unchecked-optional-access` | 27 | Each case was checked. Every access is guarded by an earlier branch or an invariant the checker cannot see, for example `Complete` implying an exit status in `gpu_probe.cpp`. |
| `bugprone-unused-return-value` | 14 | `unique_ptr::release()` after ownership passes to a C owner, and intentional `(void)` health snapshots. |
| `bugprone-suspicious-stringview-data-usage` | 9 | `from_chars(data, data + size)` with explicit ends, which is safe. Three `%s` uses with `string_view::data()` read generated literals; **hardened anyway** to `%.*s` in the locker and the journal sink. |
| `bugprone-empty-catch` | 8 | Catches in `noexcept` logger and hub paths that must not throw. Each drops one record or one callback, and that drop is counted. |
| `clang-analyzer-unix.BlockInCriticalSection` | 4 | `read` and `recv` on non-blocking descriptors (eventfd, timerfd, IPC sockets) under the loop mutex; they cannot block. |
| `bugprone-unchecked-string-to-number-conversion` | 1 | `sscanf("%llu")` on `JOURNAL_STREAM`. Overflow is undefined; **fixed** with `from_chars`, plus overflow and empty-device cases in the unit test. |
| other `performance-*` | 21 | Moves of trivially copyable values and constness that prevents automatic moves. No measurable effect; left unchanged. |
| other `bugprone-*` and `clang-analyzer-*` | 7 | Reviewed, no defect:<br>- a deliberate repeated branch in `supervision.cpp` (both storage failures report JGT-SUP-007);<br>- the `JGT_WL_FUNCTION` macro, which declares identifiers;<br>- `memcpy` with a checked length in the C codec shim (`insecureAPI`);<br>- padding in `Shell`;<br>- an optional unwrapped and re-wrapped after a check in `memory_pressure.cpp`;<br>- a deliberate double-parenthesized assignment in the atlas shelf search;<br>- a sum of two non-negative Pango byte offsets widened to `size_t` in `text.cpp`. |

## cppcheck: 96 findings in project sources, plus 301 in generated Wayland protocol headers

| Id | Count | Triage |
|---|---:|---|
| `uninitMemberVarNoCtor` | 83 | Aggregates without default member initializers. Every instance is created with a braced initializer (`MemoryInfo info{}`, designated initializers); a search for default-initialized declarations found none. |
| `passedByValue` | 9 | Small types, or a deliberate copy. |
| `ignoredReturnValue` | 3 | `unique_ptr::release()` after ownership passes to the Wayland proxy owner. |
| `syntaxError` | 1 | A cppcheck parser limitation with a lambda-initialized `std::array` member in `shortcuts.hpp`. The file builds with GCC 16 and Clang 23 with zero warnings. |

The 301 findings in `build/*/…-client-protocol.h` are C casts in `wayland-scanner` output and are not project code.

## Result

No actionable defect in Task 4 code beyond the two hardening changes above. Both compilers continue to build with zero warnings.

# T9c theme import fuzzing evidence (2026-12-06)

## Scope

`tests/fuzz/theme_import.cpp` imports each input as a custom theme through the public `ThemeEngine` API, the path that Studio and `jgtctl theme import` use. It checks four guarantees:

- Import yields either a typed error or a valid theme whose id starts with `user:`.
- Export is deterministic.
- Re-importing the exported text exports the same bytes.
- Previewing the imported theme and cancelling restores the active theme.

The engine has no user or state directory. The only file the harness writes is the input itself, in a private `mkdtemp` directory under the temporary directory, which the harness removes on exit.

The eight seeds in [tests/fuzz/corpus/theme_import](../../../../../tests/fuzz/corpus/theme_import) cover the following cases:

- a valid theme that inherits a built-in;
- a valid theme with styles and attribution;
- a contrast failure;
- a style cycle;
- an unsupported `schemaVersion`;
- a theme that inherits itself;
- inheritance deeper than four levels;
- a built-in id.

## Environment

The host, toolchain and build match [T9a](../t9a/fuzzing.md):

- **Host:** Fedora 45, kernel 7.3.6-300.fc45, a development laptop.
- **Compiler:** clang 23.1.6.
- **Build:** preset `fuzz` (ASan+UBSan, libFuzzer linked only into the harness).

## Campaign (MEASURED)

Command:

```sh
jgt_fuzz_theme_import -max_total_time=300 -rss_limit_mb=2048 -timeout=10 -dict=tests/fuzz/dict/json.dict <copy of the seeds>
```

The run used `UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1`.

| Harness | Executions | Edge coverage (libFuzzer `cov`) | Features | Final corpus | Peak RSS | Result |
|---|---:|---:|---:|---:|---:|---|
| theme_import | 7,282,222 in 301 s | 3,155 | 12,447 | 1,664 inputs, 159 KiB | 533 MiB | ok |

There were no crashes, leaks, UBSan reports, timeouts, out-of-memory stops or broken invariants, and no artifact files were written. After initialization the eight seeds covered 2,432 edges.

## Replay

Every preset replays the committed seeds as CTest label `fuzz`. `scripts/fuzz/run.sh` and `scripts/fuzz/coverage.sh` include `theme_import` and use the JSON dictionary.

## Not measured

Source coverage for `libs/theme/src/theme.cpp` was not collected for this harness.

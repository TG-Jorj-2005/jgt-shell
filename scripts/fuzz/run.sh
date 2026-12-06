#!/usr/bin/env bash
# Runs a bounded libFuzzer campaign for each parser harness.
#
# Usage: scripts/fuzz/run.sh [seconds-per-target] [target ...]
#
# Builds the `fuzz` preset (Clang, libFuzzer, ASan and UBSan) and fuzzes every harness for the
# given time, 60 s by default, in parallel. The committed seeds in tests/fuzz/corpus are only
# read: new inputs go to build/fuzz/campaign/<target>, crash reproducers to
# build/fuzz/artifacts/<target>. A reproducer that should become a regression seed must be
# reviewed, minimized (-minimize_crash=1) and copied into tests/fuzz/corpus/<target> by hand.
# The script exits non-zero when any harness reports a crash, leak, timeout or UBSan error.
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
seconds=${1:-60}
shift || true
all=(bounded_json niri_protocol config_text desktop_entry calculator notification_text pipewire_dump proc_files dbus_messages image_decoder svg_document ipc_frames theme_import)
targets=("$@")
[ ${#targets[@]} -gt 0 ] || targets=("${all[@]}")
case $seconds in ''|*[!0-9]*|0*) echo "seconds must be a positive integer" >&2; exit 2 ;; esac

# Never inherit a pinned EGL vendor from the desktop session.
unset __EGL_VENDOR_LIBRARY_FILENAMES
export UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
export ASAN_OPTIONS=detect_leaks=1:abort_on_error=1

cd "$root"
[ -f build/fuzz/CMakeCache.txt ] || env XDG_RUNTIME_DIR=/tmp cmake --preset fuzz >/dev/null
cmake --build build/fuzz -j"$(nproc)" --target "${targets[@]/#/jgt_fuzz_}" >/dev/null

dictionary() {
    case $1 in
        bounded_json|niri_protocol|pipewire_dump|config_text|ipc_frames|theme_import) echo "-dict=tests/fuzz/dict/json.dict" ;;
        desktop_entry) echo "-dict=tests/fuzz/dict/desktop.dict" ;;
        svg_document) echo "-dict=tests/fuzz/dict/svg.dict" ;;
    esac
}

pids=()
for target in "${targets[@]}"; do
    work="build/fuzz/campaign/$target"
    artifacts="build/fuzz/artifacts/$target/"
    mkdir -p "$work" "$artifacts"
    # shellcheck disable=SC2046
    "build/fuzz/tests/fuzz/jgt_fuzz_$target" -max_total_time="$seconds" -timeout=10 -rss_limit_mb=2048 \
        -max_len=16384 -print_final_stats=1 -artifact_prefix="$artifacts" $(dictionary "$target") \
        "$work" "tests/fuzz/corpus/$target" >"build/fuzz/$target.log" 2>&1 &
    pids+=("$!")
done

status=0
for i in "${!targets[@]}"; do
    target=${targets[$i]}
    if wait "${pids[$i]}"; then result=ok; else result=FAILED; status=1; fi
    runs=$(grep -o 'stat::number_of_executed_units: *[0-9]*' "build/fuzz/$target.log" | grep -o '[0-9]*$' || echo 0)
    coverage=$(grep -oE 'cov: [0-9]+' "build/fuzz/$target.log" | tail -1 | grep -oE '[0-9]+' || echo 0)
    printf '%-18s %-6s runs=%s cov=%s log=build/fuzz/%s.log\n' "$target" "$result" "$runs" "$coverage" "$target"
done
exit $status

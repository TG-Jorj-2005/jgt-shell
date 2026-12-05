#!/bin/sh
set -eu

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

allow_dirty=false
if [ "${1-}" = --allow-dirty ]; then
    allow_dirty=true
    shift
fi
[ "$#" -eq 1 ] && [ -n "$1" ] || fail "Usage: benchmarks/run_all.sh [--allow-dirty] OUTPUT_DIR"
out=$(python3 -c 'from pathlib import Path; import sys; print(Path(sys.argv[1]).resolve())' "$1")
root=$(CDPATH= cd -P "$(dirname "$0")/.." && pwd)
cd "$root"
[ ! -e "$out" ] || fail "Choose a new output directory."

git_read() {
    git --no-optional-locks "$@"
}

case "$out" in
    "$root"|"$root"/*)
        git_read check-ignore -q -- "$out" || fail "An output directory inside the checkout must be Git-ignored."
        ;;
esac

head=$(git_read rev-parse --verify HEAD)
tree=$(git_read status --porcelain --untracked-files=normal --ignore-submodules=none)
dirty=false
if [ -n "$tree" ]; then
    [ "$allow_dirty" = true ] || fail "Git tree is dirty. Commit the changes or explicitly use --allow-dirty."
    dirty=true
fi

cmake --fresh --preset release
cmake --build --preset release --clean-first

binary=build/release/apps/shell/jgt-shell
version=$("$binary" --version)
case " $version " in
    *" revision=$head "*" dirty=$dirty build_type=Release "*) ;;
    *) fail "Release jgt-shell --version does not match Git HEAD, dirty state and Release build type." ;;
esac
digest=$(sha256sum < "$binary")
qml_binary=$(command -v quickshell) || fail "Required program unavailable: quickshell."
qml_digest=$(sha256sum < "$qml_binary")

check_unchanged() {
    current_head=$(git_read rev-parse --verify HEAD)
    current_tree=$(git_read status --porcelain --untracked-files=normal --ignore-submodules=none)
    current_digest=$(sha256sum < "$binary")
    current_qml_digest=$(sha256sum < "$qml_binary")
    [ "$current_head" = "$head" ] && [ "$current_tree" = "$tree" ] &&
        [ "$current_digest" = "$digest" ] && [ "$current_qml_digest" = "$qml_digest" ] ||
        fail "Checkout or benchmark executable changed during the matrix."
}

check_unchanged
mkdir -p "$(dirname "$out")"
mkdir "$out"
set --
if [ "$allow_dirty" = true ]; then
    set -- --allow-dirty
fi

status=0
for vendor in system mesa; do
    for target in jgt qml; do
        if ! python3 benchmarks/bench.py "$@" --target "$target" --egl-vendor "$vendor" \
                --compositor headless-gpu --runs 5 --warmup 10 --idle 60 --out "$out/$target-$vendor"; then
            status=1
        fi
        check_unchanged
    done
done

{
    printf '# Release benchmark matrix\n\nGit HEAD `%s`. Dirty `%s`. Allow dirty `%s`. JGT SHA-256 `%s`. Quickshell SHA-256 `%s`.\n' \
        "$head" "$dirty" "$allow_dirty" "${digest%% *}" "${qml_digest%% *}"
    for vendor in system mesa; do
        for target in jgt qml; do
            printf '\n'
            summary="$out/$target-$vendor/summary.md"
            if [ -f "$summary" ]; then
                cat "$summary"
            else
                printf '## %s / %s\n\nNo run summary was produced.\n' "$target" "$vendor"
            fi
        done
    done
} > "$out/summary.md"
exit "$status"

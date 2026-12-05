#!/bin/sh
set -eu

shell=$1
mode=$2
unset NIRI_SOCKET NOTIFY_SOCKET
check="$(dirname "$0")/check_stats.py"
if [ "$mode" = frames ]; then
    config="$XDG_CONFIG_HOME/shell-smoke.json"
    printf '%s\n' '{"schemaVersion":1,"bar":{"showSeconds":true}}' > "$config"
    log="$XDG_RUNTIME_DIR/jgt-shell-frames.log"
    if ! "$shell" --config "$config" --exit-after-frames 3 --stats-on-exit 2>"$log"; then
        cat "$log" >&2
        exit 1
    fi
    if ! python3 -I "$check" "$log"; then
        cat "$log" >&2
        exit 1
    fi
else
    log="$XDG_RUNTIME_DIR/jgt-shell-signal.log"
    "$shell" --stats-on-exit 2>"$log" &
    pid=$!
    trap 'kill "$pid" 2>/dev/null || true' EXIT
    sleep 2
    if ! kill -TERM "$pid" || ! wait "$pid"; then
        cat "$log" >&2
        exit 1
    fi
    trap - EXIT
    if ! python3 -I "$check" "$log" settled; then
        cat "$log" >&2
        exit 1
    fi
fi

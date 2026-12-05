#!/bin/sh
set -eu

shell=$1
mode=$2
unset NIRI_SOCKET NOTIFY_SOCKET
number='[0-9]+(\.[0-9]+)?([eE][+-]?[0-9]+)?'
sample="($number|null)"
percentiles="\"p50\":$sample,\"p95\":$sample,\"p99\":$sample,\"samples\":[0-9]+"
stats="^\{\"draw_calls\":[1-9][0-9]*,\"frame_cpu_us\":\{\"max\":$number,$percentiles\},\"frames_rendered\":([3-9]|[1-9][0-9]+),\"frames_skipped_idle\":[0-9]+,\"presented_interval_us\":(null|\{$percentiles\}),\"texture_bytes\":[1-9][0-9]*\}$"
if [ "$mode" = frames ]; then
    config="$XDG_CONFIG_HOME/shell-smoke.json"
    printf '%s\n' '{"schemaVersion":1,"bar":{"showSeconds":true}}' > "$config"
    log="$XDG_RUNTIME_DIR/jgt-shell-frames.log"
    if ! "$shell" --config "$config" --exit-after-frames 3 --stats-on-exit 2>"$log"; then
        cat "$log" >&2
        exit 1
    fi
    if ! grep -Eq "$stats" "$log"; then
        cat "$log" >&2
        exit 1
    fi
else
    log="$XDG_RUNTIME_DIR/jgt-shell-signal.log"
    "$shell" --stats-on-exit 2>"$log" &
    pid=$!
    trap 'kill "$pid" 2>/dev/null || true' EXIT
    sleep 1
    if ! kill -TERM "$pid" || ! wait "$pid"; then
        cat "$log" >&2
        exit 1
    fi
    trap - EXIT
    if ! grep -Eq "$stats" "$log"; then
        cat "$log" >&2
        exit 1
    fi
fi

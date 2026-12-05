#!/usr/bin/env python3
"""Validate the jgt-shell --stats-on-exit line in a log file (stdlib only).

Same conditions the former regex enforced (draw_calls >= 1, frames_rendered >= 3,
frames_skipped_idle >= 0, texture_bytes >= 1, frame CPU and presentation percentiles), plus the
graphics_stack and memory_attribution objects added for the Task 2 audit, including the
requirement that the retained wallpaper shm bytes are charged to the image ledger.
"""
import json
import numbers
import os
import sys


def number(value, allow_none=False):
    return (allow_none and value is None) or (isinstance(value, numbers.Real) and not isinstance(value, bool) and value >= 0)


def percentiles(block, with_max):
    keys = ("p50", "p95", "p99")
    ok = isinstance(block, dict) and all(number(block.get(k), allow_none=True) for k in keys)
    ok = ok and isinstance(block.get("samples"), int) and block["samples"] >= 0
    return ok and (not with_max or number(block.get("max")))


def valid(stats, settled):
    gs = stats.get("graphics_stack")
    mem = stats.get("memory_attribution")
    trim = stats.get("last_malloc_trim")
    calls = stats.get("malloc_trim_calls")
    egl = stats.get("egl_selection")
    glibc = "CS_GNU_LIBC_VERSION" in os.confstr_names and os.confstr("CS_GNU_LIBC_VERSION")
    expected_calls = {int(bool(glibc))} if settled else {0, 1}
    return (isinstance(stats.get("draw_calls"), int) and stats["draw_calls"] >= 1
            and isinstance(stats.get("frames_rendered"), int) and stats["frames_rendered"] >= 3
            and isinstance(stats.get("frames_skipped_idle"), int) and stats["frames_skipped_idle"] >= 0
            and isinstance(stats.get("texture_bytes"), int) and stats["texture_bytes"] >= 1
            and percentiles(stats.get("frame_cpu_us"), True)
            and (stats.get("presented_interval_us") is None or percentiles(stats["presented_interval_us"], False))
            and isinstance(gs, dict) and all(isinstance(gs.get(k), str) and gs[k] for k in
                                             ("egl_vendor", "egl_version", "gl_vendor", "gl_renderer", "gl_version"))
            and isinstance(gs.get("software"), bool)
            and isinstance(egl, dict) and egl.get("policy") == "auto" and egl.get("vendor") == "system"
            and egl.get("reason") == "user-environment" and isinstance(egl.get("main_device_driver"), str)
            and isinstance(stats.get("wallpaper_buffer_released"), int) and stats["wallpaper_buffer_released"] >= 0
            and stats.get("wallpaper_rebuilds") == 0
            and calls in expected_calls
            and ((calls == 0 and trim is None)
                 or (calls == 1 and isinstance(trim, dict) and number(trim.get("mono_us"))
                     and isinstance(trim.get("released"), bool)))
            and isinstance(mem, dict) and number(mem.get("gpu_texture_bytes")) and number(mem.get("glyph_atlas_r8_bytes"))
            # ADR-0014: retained wallpaper shm must be charged to the aggregate image ledger.
            and isinstance(mem.get("wallpaper_shm_bytes"), int) and mem["wallpaper_shm_bytes"] >= 1
            and isinstance(mem.get("image_ledger_used_bytes"), int)
            and mem["image_ledger_used_bytes"] >= mem["wallpaper_shm_bytes"])


def main():
    with open(sys.argv[1], encoding="utf-8", errors="replace") as log:
        for line in log:
            line = line.strip()
            if line.startswith('{"draw_calls"'):
                try:
                    if valid(json.loads(line), len(sys.argv) > 2 and sys.argv[2] == "settled"):
                        return 0
                except json.JSONDecodeError:
                    pass
    return 1


if __name__ == "__main__":
    sys.exit(main())

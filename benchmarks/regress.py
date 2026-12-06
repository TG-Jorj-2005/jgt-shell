#!/usr/bin/env python3
"""Compare the JGT variant of a benchmark matrix summary with a recorded baseline.

The comparison refuses to run when the two measurements are not comparable:
different compositor, renderer, drivers, EGL vendor decision, GL renderer,
warmup or idle duration, build type, or a dirty build. Every compared metric
is lower-is-better. A metric regresses when the current median exceeds
baseline median * (1 + relative) + absolute.
"""

import argparse
import json
from pathlib import Path
import sys

sys.dont_write_bytecode = True
from attribution import redact_home


SCHEMA = "jgt-bench-baseline-v1"
MIN_RUNS = 6
ENVIRONMENT_KEYS = ("compositor", "renderer", "compositor_egl_vendor", "niri_egl_vendor", "drm_driver",
                    "software")

# (metric, relative, absolute, unit). Lower is better for every entry. Phase 3 gate runs
# (2026-12-05, six runs per variant, product-mesa) varied by about 1.6% in tree Pss_Anon medians
# across gate revisions and by 105-120 ms in cold first presentation, so the memory tolerances
# leave room for that noise and the timing tolerances are wider. A tolerance is a review trigger,
# not a waiver: an exceeded tolerance fails the comparison until it is explained in the report
# and a new baseline is recorded by an explicit decision.
TOLERANCES = (
    ("tree.pss_anon_kib", 0.05, 1024, "KiB"),
    ("tree.private_excluding_clean_file_kib", 0.05, 1024, "KiB"),
    ("tree.rss_kib", 0.05, 2048, "KiB"),
    ("interaction.rss_peak_kib", 0.05, 2048, "KiB"),
    ("idle.rss_growth_kib_per_min", 0.0, 64, "KiB/min"),
    ("cold_start.first_presentation_ms", 0.15, 10, "ms"),
    ("idle.cpu_pct", 0.0, 0.05, "%"),
    ("idle.frames_in_settled_window", 0.0, 0, "frames"),
    ("idle.context_switches_per_s", 0.5, 0.5, "1/s"),
    ("interaction.cpu_ms_per_switch", 0.25, 0.5, "ms"),
    ("interaction.frames_per_switch", 0.0, 0.5, "frames"),
    ("interaction.ipc_reply_ms", 0.25, 5, "ms"),
    ("frames.frame_cpu_us.p95", 0.25, 200, "us"),
    ("tree.threads", 0.0, 2, "threads"),
    ("tree.fds", 0.0, 8, "fds"),
)


class NotComparable(ValueError):
    pass


def single(values, what):
    values = {json.dumps(value, sort_keys=True) for value in values}
    if len(values) != 1:
        raise NotComparable(f"{what} differs between runs of one measurement: {sorted(values)}")
    return json.loads(values.pop())


def compact(summary, variant=None):
    """Reduce a matrix summary to the fields the comparison needs."""
    if summary.get("schema") == SCHEMA:
        return summary
    variants = [name for name in summary["variants"] if name.startswith("jgt-")]
    if variant is None:
        if len(variants) != 1:
            raise NotComparable(f"choose one JGT variant with --variant: {variants}")
        variant = variants[0]
    if variant not in variants:
        raise NotComparable(f"variant {variant} is not in the summary: {variants}")
    policy = variant.removeprefix("jgt-")
    runs = [run for run in summary["run_order"]
            if run["target"] == "jgt" and run["target_policy"] == policy and run["status"] == "ok"]
    if not runs:
        raise NotComparable(f"no successful runs for {variant}")
    build = summary["jgt_build"]
    return {
        "schema": SCHEMA,
        "variant": variant,
        "source": {"git_head": build["git_head"], "git_dirty": build["git_dirty"],
                   "cmake_build_type": build["cmake_build_type"], "jgt_sha256": build["sha256"]},
        "pairs": sorted(summary["pairs"]),
        "warmup_s": summary["warmup_s"],
        "idle_s": summary["idle_s"],
        "environment": single(({key: run["compositor_policy"].get(key) for key in ENVIRONMENT_KEYS}
                               for run in runs), "compositor policy"),
        "egl_vendor": single(((run.get("egl_vendor_decision") or {}).get("vendor") for run in runs),
                             "EGL vendor decision"),
        "gl_renderer": single((run["graphics_stack"].get("gl_renderer") for run in runs), "GL renderer"),
        "runs": len(runs),
        "metrics": {name: {key: value[key] for key in ("n", "median", "min", "max") if key in value}
                    for name, value in sorted(summary["variants"][variant]["metrics"].items())},
    }


def check_comparable(baseline, current, allow_dirty):
    problems = []
    for key in ("variant", "pairs", "warmup_s", "idle_s", "environment", "egl_vendor", "gl_renderer"):
        if baseline[key] != current[key]:
            problems.append(f"{key}: baseline {baseline[key]!r}, current {current[key]!r}")
    for name, item in (("baseline", baseline), ("current", current)):
        if item["source"]["cmake_build_type"] != "Release":
            problems.append(f"{name} build type is {item['source']['cmake_build_type']}, not Release")
        if item["source"]["git_dirty"] and not allow_dirty:
            problems.append(f"{name} build is dirty (pass --allow-dirty for an exploratory comparison)")
        if item["runs"] < MIN_RUNS:
            problems.append(f"{name} has {item['runs']} successful runs, fewer than {MIN_RUNS}")
    if problems:
        raise NotComparable("; ".join(problems))


def number(value):
    if isinstance(value, float):
        return f"{value:.0f}" if abs(value) >= 1000 else f"{value:.4g}"
    return str(value)


def compare(baseline, current):
    """Return (passed, markdown lines)."""
    lines = [
        f"Baseline `{baseline['source']['git_head'][:12]}` ({baseline['variant']}, {baseline['runs']} runs), "
        f"current `{current['source']['git_head'][:12]}` ({current['runs']} runs"
        f"{', dirty build' if current['source']['git_dirty'] else ''}).",
        f"Environment: {json.dumps(current['environment'], sort_keys=True)}, EGL vendor "
        f"{current['egl_vendor']}, GL renderer {current['gl_renderer']}.",
        "",
        "| Metric | Baseline median [min, max] | Current median [min, max] | Change | Limit | Result |",
        "|---|---:|---:|---:|---:|---|",
    ]
    passed = True
    for metric, relative, absolute, unit in TOLERANCES:
        before = baseline["metrics"].get(metric)
        after = current["metrics"].get(metric)
        if before is None:
            lines.append(f"| {metric} ({unit}) | not in baseline | | | | NOT COMPARED |")
            continue
        if after is None or after.get("median") is None:
            passed = False
            lines.append(f"| {metric} ({unit}) | {number(before['median'])} | unavailable | | | FAIL |")
            continue
        limit = before["median"] * (1 + relative) + absolute
        change = after["median"] - before["median"]
        ok = after["median"] <= limit
        passed &= ok
        lines.append(
            f"| {metric} ({unit}) | {number(before['median'])} [{number(before['min'])}, {number(before['max'])}] "
            f"| {number(after['median'])} [{number(after['min'])}, {number(after['max'])}] "
            f"| {'+' if change >= 0 else ''}{number(change)} | {number(limit)} | {'PASS' if ok else 'REGRESSION'} |")
    lines.append("")
    lines.append("PASS no regression beyond the tolerances" if passed else
                 "FAIL at least one metric regressed beyond its tolerance or is unavailable")
    return passed, lines


def self_test():
    def summary(head="a" * 40, dirty=False, anon=20000, cold=110.0, runs=6, **environment):
        policy = {"compositor": "headless-niri", "renderer": "gles2", "compositor_egl_vendor": "mesa",
                  "niri_egl_vendor": "mesa", "drm_driver": "i915", "software": False, "boot_vga_matched": True}
        policy.update(environment)
        metrics = {metric: {"n": runs, "median": 1.0, "min": 1.0, "max": 1.0} for metric, *_ in TOLERANCES}
        metrics["tree.pss_anon_kib"] = {"n": runs, "median": anon, "min": anon - 50, "max": anon + 50}
        metrics["cold_start.first_presentation_ms"] = {"n": runs, "median": cold, "min": cold, "max": cold}
        metrics["idle.frames_in_settled_window"] = {"n": runs, "median": 0, "min": 0, "max": 0}
        return {
            "jgt_build": {"git_head": head, "git_dirty": dirty, "cmake_build_type": "Release", "sha256": "0" * 64},
            "pairs": ["product-mesa"], "warmup_s": 10.0, "idle_s": 60.0,
            "run_order": [{"target": "jgt", "target_policy": "product", "status": "ok",
                           "compositor_policy": dict(policy), "egl_vendor_decision": {"vendor": "mesa"},
                           "graphics_stack": {"gl_renderer": "Mesa test renderer"}} for _ in range(runs)]
                         + [{"target": "qml", "target_policy": "mesa", "status": "ok"}],
            "variants": {"jgt-product": {"metrics": metrics}, "qml-mesa": {"metrics": {}}},
        }

    base = compact(summary())
    assert compact(base) is base, "a compact baseline is accepted as is"
    assert compare(base, compact(summary(head="b" * 40)))[0]
    # Memory: 5% + 1024 KiB over 20000 KiB gives a limit of 22024 KiB.
    assert compare(base, compact(summary(anon=22024)))[0]
    passed, lines = compare(base, compact(summary(anon=22025)))
    assert not passed and any("tree.pss_anon_kib" in line and "REGRESSION" in line for line in lines)
    # Cold first presentation: 15% + 10 ms over 110 ms gives 136.5 ms.
    assert compare(base, compact(summary(cold=136.5)))[0]
    assert not compare(base, compact(summary(cold=136.6)))[0]
    # A metric that disappears fails instead of passing silently.
    missing = compact(summary())
    del missing["metrics"]["idle.cpu_pct"]
    passed, lines = compare(base, missing)
    assert not passed and any("idle.cpu_pct" in line and "unavailable" in line for line in lines)
    # A settled-window frame is a regression from zero.
    frames = compact(summary())
    frames["metrics"]["idle.frames_in_settled_window"]["median"] = 1
    assert not compare(base, frames)[0]
    # Incomparable measurements are refused, not compared.
    for current, allow_dirty, text in (
            (summary(drm_driver="amdgpu"), False, "environment"),
            (summary(software=True), False, "environment"),
            (summary(dirty=True), False, "dirty"),
            (summary(runs=5), False, "fewer than 6")):
        try:
            check_comparable(base, compact(current), allow_dirty)
        except NotComparable as error:
            assert text in str(error), error
        else:
            raise AssertionError(f"accepted an incomparable measurement ({text})")
    check_comparable(base, compact(summary(dirty=True)), True)
    mixed = summary()
    mixed["run_order"][0]["compositor_policy"]["drm_driver"] = "amdgpu"
    try:
        compact(mixed)
    except NotComparable as error:
        assert "differs between runs" in str(error)
    else:
        raise AssertionError("accepted mixed drivers inside one measurement")
    print("PASS tolerances, missing metrics, settled frames, comparability and compact baselines")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("baseline", type=Path, nargs="?", help="baseline: compact JSON or matrix summary.json")
    parser.add_argument("current", type=Path, nargs="?", help="current matrix summary.json")
    parser.add_argument("--variant", help="JGT variant, for example jgt-product")
    parser.add_argument("--allow-dirty", action="store_true", help="exploratory comparison of a dirty build")
    parser.add_argument("--write-baseline", type=Path, metavar="OUT",
                        help="write the compact baseline of the first argument to OUT and exit")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    if args.baseline is None or (args.current is None and args.write_baseline is None):
        parser.error("provide a baseline and a current summary, or --write-baseline")
    try:
        baseline = compact(json.loads(args.baseline.read_text()), args.variant)
        if args.write_baseline is not None:
            args.write_baseline.write_text(json.dumps(baseline, indent=1, sort_keys=True) + "\n")
            return 0
        current = compact(json.loads(args.current.read_text()), baseline["variant"])
        check_comparable(baseline, current, args.allow_dirty)
    except NotComparable as error:
        print(f"NOT COMPARABLE {redact_home(str(error))}", file=sys.stderr)
        return 2
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        print(f"FAIL invalid summary: {redact_home(str(error))}", file=sys.stderr)
        return 1
    passed, lines = compare(baseline, current)
    print("\n".join(lines))
    return int(not passed)


if __name__ == "__main__":
    raise SystemExit(main())

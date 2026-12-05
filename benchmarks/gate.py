#!/usr/bin/env python3
"""Evaluate Phase 3 memory and cold startup from a benchmark matrix summary."""

import argparse
from contextlib import contextmanager
import ctypes
import errno
import json
import math
import mmap
import os
from pathlib import Path
import stat
import statistics
import sys

sys.dont_write_bytecode = True
from attribution import redact_home


GATE_RUNS = 6
COLD_PRESENTATION_LIMIT_MS = 500
SETTLING_SECONDS = 10
MEMORY_OFFSETS = (0, 30, 60)
PAIRS = {
    "system": {"jgt": "system", "qml": "system"},
    "mesa": {"jgt": "mesa", "qml": "mesa"},
    "product-system": {"jgt": "product", "qml": "system"},
    "product-mesa": {"jgt": "product", "qml": "mesa"},
}
RSS_BUDGETS = {"Lite": (45, 80), "Balanced": (60, 100), "Ultra": (80, 150)}
KIB_PER_MIB = 1024
COLD_LABEL = "VERIFIED cold start (JGT binary evicted)"
FRESH_XDG_LABEL = "fresh-XDG start, page cache not evicted"
SETTLED_SECONDS = 5
BEFORE_TICK = 0.5
AFTER_TICK = 1.0


def rss_budgets():
    for profile, (idle, interactive) in RSS_BUDGETS.items():
        yield f"{profile} idle RSS (KiB)", "tree.rss_kib", idle * KIB_PER_MIB
        yield f"{profile} interactive RSS (KiB)", "interaction.rss_peak_kib", interactive * KIB_PER_MIB


def variant_samples(runs, interleaved):
    if interleaved:
        for sample in range(1, runs + 1):
            pair = ("jgt", "qml") if sample % 2 else ("qml", "jgt")
            for target in pair:
                yield target, sample
    else:
        for target in ("jgt", "qml"):
            for sample in range(1, runs + 1):
                yield target, sample


def dgpu_changes(before, after):
    return {device: after[device] - before[device] for device in sorted(before.keys() & after.keys())}


def idle_schedule(start, duration):
    """Return minute bounds and sample offsets on one wall clock timeline."""
    end = start + duration
    minute = (int(start) // 60 + 1) * 60
    ticks = list(range(minute, int(end) + 1, 60))
    windows = [(max(0, tick - start - BEFORE_TICK), tick - start + AFTER_TICK) for tick in ticks]
    return min(SETTLED_SECONDS, duration), list(zip(ticks, windows))


def safe_idle_delay(wall, settled):
    phase = wall % 60
    if phase < AFTER_TICK:
        return AFTER_TICK - phase
    if 60 - phase <= settled + BEFORE_TICK:
        return 60 - phase + AFTER_TICK
    return 0


def sampled_frames(before, after, before_minute, after_minute):
    if before["error"] or after["error"]:
        return None, before["error"] or after["error"]
    if before["wall_start_s"] < before_minute or before["wall_end_s"] >= before_minute + 60:
        return None, "start sample outside its planned clock minute"
    if after["wall_start_s"] < after_minute or after["wall_end_s"] >= after_minute + 60:
        return None, "end sample outside its planned clock minute"
    elapsed = after["monotonic_s"] - before["monotonic_s"]
    if abs(after["wall_end_s"] - before["wall_end_s"] - elapsed) > 0.25:
        return None, "wall clock shifted during sampling"
    frames = after["frames"] - before["frames"]
    if frames < 0:
        return None, "frame counter decreased"
    return frames, None


def mapped_files(stream):
    for line in stream:
        parts = line.rstrip("\n").split(maxsplit=5)
        if len(parts) != 6 or not parts[5].startswith("/") or parts[4] == "0":
            continue
        major, minor = (int(value, 16) for value in parts[3].split(":"))
        path = parts[5].replace(r"\012", "\n")
        yield (os.makedev(major, minor), int(parts[4])), path


def process_maps(path):
    with path.open(encoding="utf-8", errors="surrogateescape") as stream:
        return dict(mapped_files(stream))


def same_uid_mappings(proc, uid, candidates):
    shared, unreadable = set(), []
    for process in proc.iterdir():
        if not process.name.isdecimal():
            continue
        try:
            # /proc/PID may be root-owned for a non-dumpable user process. Read Uid from status.
            with (process / "status").open() as status:
                uids = next(line.split()[1:] for line in status if line.startswith("Uid:"))
            if str(uid) in uids:
                shared.update(candidates.keys() & process_maps(process / "maps").keys())
        except (FileNotFoundError, ProcessLookupError, StopIteration):
            continue
        except OSError:
            unreadable.append(int(process.name))
    return shared, sorted(unreadable)


@contextmanager
def open_candidate(identity, path):
    if path.endswith(" (deleted)"):
        raise OSError(errno.ENOENT, "mapping was deleted")
    descriptor = os.open(path, os.O_RDONLY | os.O_CLOEXEC | os.O_NONBLOCK | os.O_NOFOLLOW)
    try:
        opened = os.fstat(descriptor)
        if not stat.S_ISREG(opened.st_mode) or (opened.st_dev, opened.st_ino) != identity:
            raise OSError(errno.EINVAL, "mapping no longer identifies a regular file")
        yield descriptor, opened.st_size
    finally:
        os.close(descriptor)


def advise_drop(descriptor):
    os.posix_fadvise(descriptor, 0, 0, os.POSIX_FADV_DONTNEED)


_libc = ctypes.CDLL(None, use_errno=True)
_libc.mmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int,
                      ctypes.c_int, ctypes.c_long]
_libc.mmap.restype = ctypes.c_void_p
_libc.mincore.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_ubyte)]
_libc.mincore.restype = ctypes.c_int
_libc.munmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
_libc.munmap.restype = ctypes.c_int


def resident_file_bytes(descriptor, size):
    if size == 0:
        return 0
    page_size = mmap.PAGESIZE
    pages = (ctypes.c_ubyte * ((size + page_size - 1) // page_size))()
    address = _libc.mmap(None, size, mmap.PROT_READ, mmap.MAP_SHARED, descriptor, 0)
    if address == ctypes.c_void_p(-1).value:
        error = ctypes.get_errno()
        raise OSError(error, os.strerror(error))
    try:
        if _libc.mincore(address, size, pages) != 0:
            error = ctypes.get_errno()
            raise OSError(error, os.strerror(error))
        return sum(page & 1 for page in pages) * page_size
    finally:
        _libc.munmap(address, size)


def cold_eviction(candidates, target_identity, *, proc=Path("/proc"), uid=None,
                  advise=advise_drop, residency=resident_file_bytes):
    shared, unreadable = same_uid_mappings(proc, os.getuid() if uid is None else uid, candidates)
    report = {"label": FRESH_XDG_LABEL, "target_binary_evicted": False,
              "evicted": [], "partially_resident": [], "skipped_shared": [], "skipped_other": [],
              "unreadable_proc_pids": unreadable, "evicted_bytes": 0, "residual_resident_bytes": 0}
    for identity, path in sorted(candidates.items(), key=lambda item: item[1]):
        label = redact_home(path)
        if identity in shared:
            report["skipped_shared"].append(label)
            continue
        try:
            with open_candidate(identity, path) as (descriptor, size):
                try:
                    before = residency(descriptor, size)
                finally:
                    advise(descriptor)
                after = residency(descriptor, size)
        except OSError as error:
            report["skipped_other"].append({"path": label, "reason": error.strerror})
        else:
            category = "partially_resident" if after else "evicted"
            report[category].append({"path": label, "resident_bytes_before": before,
                                     "resident_bytes_after": after})
            report["evicted_bytes"] += max(0, before - after)
            report["residual_resident_bytes"] += after
            if identity == target_identity and after == 0:
                report.update(label=COLD_LABEL, target_binary_evicted=True)
    return report


def median_metric(variant, metric):
    stat = variant.get("metrics", {}).get(metric, {})
    value = stat.get("median")
    if stat.get("n") != GATE_RUNS or type(value) not in (int, float) or not math.isfinite(value) or value < 0:
        return None
    return value


def vendor_decision(run):
    decision = run.get("egl_vendor_decision") or {}
    vendor = decision.get("chosen_vendor") or decision.get("selected_vendor") or decision.get("vendor")
    return vendor.lower() if isinstance(vendor, str) else None


def pair_evidence(runs, policies):
    expected = list(variant_samples(GATE_RUNS, interleaved=True))
    if [(run.get("target"), run.get("sample")) for run in runs] != expected:
        return "expected three JGT–QML–QML–JGT blocks with six valid slots per target"
    first = runs[0]
    if not first.get("session_id") or any(run.get("session_id") != first["session_id"] for run in runs):
        return "runs must share one isolated session"
    if not first.get("compositor_policy") or any(run.get("compositor_policy") != first["compositor_policy"]
                                                  for run in runs):
        return "effective compositor policy differs across the pair"
    for run in runs:
        policy = policies[run["target"]]
        if run.get("target_policy") != policy:
            return "recorded target policy differs from the requested pair"
        if (run.get("measurement_scope") == "fixture only") != (policy == "mesa"):
            return "fixture scope conflicts with the target policy"
        if policy == "product":
            selected = vendor_decision(run)
            expected_vendor = policies["qml"]
            if selected != expected_vendor:
                return f"JGT product selected {selected or 'unknown'}; QML used {expected_vendor}"
    identities = [tuple((run.get("graphics_stack") or {}).get(key) for key in ("gl_vendor", "gl_renderer"))
                  for run in runs]
    if not all(identities[0]) or any(identity != identities[0] for identity in identities):
        return "GL vendor or renderer differs across the pair, or is unavailable"
    return None


def mib(value):
    return "unavailable" if value is None else f"{value / KIB_PER_MIB:.3f} MiB"


def cold_presentation_median(runs):
    probes = [run.get("cold_start") or {} for run in runs if run["target"] == "jgt"]
    if len(probes) != GATE_RUNS:
        return None
    samples = []
    for probe in probes:
        value = probe.get("first_presentation_ms")
        if (probe.get("label") != COLD_LABEL or probe.get("target_binary_evicted") is not True
                or probe.get("first_presentation_proxy") is not False
                or type(value) not in (int, float) or not math.isfinite(value) or value < 0):
            return None
        samples.append(value)
    return statistics.median(samples)


def evaluate(summary):
    """Return product gate outcome and plain-text evidence for the CLI."""
    pairs = summary.get("pairs", [])
    if not pairs or any(pair not in PAIRS for pair in pairs):
        return False, ["FAIL missing or unknown EGL policy pairs in matrix summary"]
    lines = []
    variants = summary.get("variants", {})
    valid = [run for run in summary.get("run_order", []) if run.get("status") == "ok"]
    complete = True
    qualifying = False
    startup_complete = True
    timing_ok = summary.get("warmup_s") == SETTLING_SECONDS and summary.get("idle_s") == MEMORY_OFFSETS[-1]
    global_order = [run["global_run"] for run in summary.get("run_order", [])]
    if global_order != list(range(1, len(global_order) + 1)):
        return False, ["FAIL inconsistent global run order"]
    if not timing_ok:
        lines.append("FAIL memory gate requires 10 s settling and 60 s idle")
    if summary.get("session_error"):
        lines.append(f"FAIL private session: {summary['session_error']}")
    for pair in pairs:
        policies = PAIRS[pair]
        jgt = variants.get(f"jgt-{policies['jgt']}") or {}
        qml = variants.get(f"qml-{policies['qml']}") or {}
        runs = [run for run in valid if run.get("pair") == pair]
        issue = pair_evidence(runs, policies)
        jgt_anon = median_metric(jgt, "tree.pss_anon_kib")
        qml_anon = median_metric(qml, "tree.pss_anon_kib")
        private = median_metric(jgt, "tree.private_excluding_clean_file_kib")
        ratio = jgt_anon / qml_anon if jgt_anon is not None and qml_anon else None
        relative_pass = issue is None and timing_ok and ratio is not None and ratio <= 0.50
        absolute_pass = issue is None and timing_ok and private is not None and private <= 30 * KIB_PER_MIB
        fixture_only = policies["jgt"] == "mesa"
        complete &= relative_pass and absolute_pass
        qualifying |= relative_pass and absolute_pass and not fixture_only
        lines.append(f"{pair}" + (" (JGT fixture only)" if fixture_only else ""))
        if issue:
            lines.append(f"  FAIL pair evidence: {issue}")
        percent = f"{ratio:.2%}" if ratio is not None else "unavailable"
        lines.append(f"  {'PASS' if relative_pass else 'FAIL'} median Pss_Anon "
                     f"JGT {mib(jgt_anon)} / QML {mib(qml_anon)} = {percent} (limit 50%)")
        lines.append(f"  {'PASS' if absolute_pass else 'FAIL'} median JGT private_excluding_clean_file "
                     f"{mib(private)} (limit 30 MiB)")
        warm_startup = median_metric(jgt, "first_presentation_ms")
        warm_text = f"{warm_startup:.3f} ms" if warm_startup is not None else "unavailable"
        lines.append(f"  INFO warm start to first presentation {warm_text}")
        startup = cold_presentation_median(runs)
        startup_pass = issue is None and startup is not None and startup < COLD_PRESENTATION_LIMIT_MS
        startup_complete &= startup_pass
        startup_text = f"{startup:.3f} ms" if startup is not None else "unavailable"
        lines.append(f"  {'PASS' if startup_pass else 'FAIL'} cold start to first presentation "
                     f"{startup_text} (limit {COLD_PRESENTATION_LIMIT_MS} ms)")
        for label, metric, limit in rss_budgets():
            value = median_metric(jgt, metric)
            status = "UNAVAILABLE" if value is None else "MISS" if value > limit else "MET"
            lines.append(f"  {status} {label.removesuffix(' (KiB)')} "
                         f"{mib(value)} (budget {mib(limit)}, non-gating)")
    if not qualifying:
        lines.append("FAIL no qualifying product or system pair")
    passed = complete and qualifying and not summary.get("session_error")
    lines.append(f"{'PASS' if passed else 'FAIL'} Phase 3 memory gate")
    return passed and startup_complete, lines


def self_test():
    def summary_for(pair, anon=16, private=30):
        policies = PAIRS[pair]
        runs = [{"pair": pair, "target": target, "sample": sample, "status": "ok",
                 "global_run": index, "session_id": "private", "compositor_policy": {"niri": "system"},
                 "target_policy": policies[target],
                 "measurement_scope": "fixture only" if policies[target] == "mesa" else "no target injection",
                 "graphics_stack": {"gl_vendor": "Mesa", "gl_renderer": "iris"},
                 "egl_vendor_decision": {"chosen_vendor": "mesa"} if policies[target] == "product" else None}
                for index, (target, sample) in enumerate(variant_samples(GATE_RUNS, True), 1)]
        for run in runs:
            if run["target"] == "jgt":
                run["cold_start"] = {"label": COLD_LABEL, "target_binary_evicted": True,
                                     "first_presentation_ms": 400 + run["sample"], "first_presentation_proxy": False}
        variants = {
            f"jgt-{policies['jgt']}": {"metrics": {
                name: {"n": 6, "median": value * KIB_PER_MIB} for name, value in {
                    "tree.pss_anon_kib": anon, "tree.private_excluding_clean_file_kib": private,
                    "tree.rss_kib": 90, "interaction.rss_peak_kib": 151}.items()}},
            f"qml-{policies['qml']}": {"metrics": {"tree.pss_anon_kib": {"n": 6, "median": 32 * KIB_PER_MIB}}},
        }
        return {"pairs": [pair], "run_order": runs, "variants": variants, "warmup_s": 10, "idle_s": 60}

    passed, lines = evaluate(summary_for("system"))
    assert passed and "50.00%" in lines[1] and sum("MISS" in line for line in lines) == 6
    assert "  PASS cold start to first presentation 403.500 ms (limit 500 ms)" in lines
    for invalid in ({"label": FRESH_XDG_LABEL}, {"target_binary_evicted": False},
                    {"first_presentation_proxy": True}, {"first_presentation_proxy": None},
                    {"first_presentation_ms": None}):
        summary = summary_for("system")
        summary["run_order"][0]["cold_start"].update(invalid)
        passed, lines = evaluate(summary)
        assert not passed and "PASS Phase 3 memory gate" in lines
        assert "  FAIL cold start to first presentation unavailable (limit 500 ms)" in lines
    summary = summary_for("system")
    for run in summary["run_order"]:
        if run["target"] == "jgt":
            run["cold_start"]["first_presentation_ms"] = COLD_PRESENTATION_LIMIT_MS
    passed, lines = evaluate(summary)
    assert not passed and "  FAIL cold start to first presentation 500.000 ms (limit 500 ms)" in lines
    assert not evaluate(summary_for("system", anon=17))[0]
    assert not evaluate(summary_for("system", private=31))[0]
    assert not evaluate(summary_for("mesa"))[0]
    summary = summary_for("product-mesa")
    assert evaluate(summary)[0]
    summary["run_order"][0]["egl_vendor_decision"] = {"chosen_vendor": "system"}
    assert not evaluate(summary)[0]
    summary = summary_for("system")
    summary["run_order"][0]["status"] = "contaminated"
    assert not evaluate(summary)[0]
    summary = summary_for("system")
    summary["run_order"][0]["session_id"] = "different"
    assert not evaluate(summary)[0]
    print("PASS memory and cold startup thresholds, ABBA evidence, product eligibility, and non-gating RSS")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("summary", type=Path, nargs="?", help="matrix summary.json")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    if args.summary is None:
        parser.error("provide a matrix summary.json")
    try:
        passed, lines = evaluate(json.loads(args.summary.read_text()))
    except (OSError, ValueError, AttributeError, KeyError, TypeError) as error:
        print(f"FAIL invalid matrix summary: {redact_home(str(error))}", file=sys.stderr)
        return 1
    print("\n".join(lines))
    return int(not passed)


if __name__ == "__main__":
    raise SystemExit(main())

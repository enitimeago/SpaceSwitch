#!/usr/bin/env python3
"""Runs every simulator scenario of tests/scenarios/scenarios.py on each rig and compares the metrics with
tests/scenarios/baseline.json.

Usage:
  python tools/run_scenarios.py [--sim <lhsync_sim>] [--write] [--jobs <n>] [--only <text>] [--baseline <file>]
                                [--replay <lhsync_replay>]

--sim       the lhsync_sim executable; default: the first of build/sim/bin/Release/lhsync_sim.exe,
            build/sim-wsl/b/bin/lhsync_sim, build/sim/bin/lhsync_sim that exists.
--write     writes the metrics to the baseline file (the tolerances in it are kept).
--jobs      scenarios run at once; default: the number of processors.
--only      runs the scenarios whose name (<scenario>.<rig>) holds this text.
--baseline  default tests/scenarios/baseline.json.
--replay    also records each scenario (format 2) and replays the recording with this lhsync_replay
            (--learn-timing): the replay's transforms, its engine digest (--digest) and its gravity fits (--gravity) must
            equal the simulator's.

Prints one line per scenario. A metric differs when it is null on one side only, or when |run - baseline| exceeds
max(abs, rel * |baseline|) of its tolerance; state_end differs when the text differs. Exit status: 0 no difference
(or --write), 1 a difference or a failed run, 2 usage.
"""

import argparse
import concurrent.futures
import json
import os
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCENARIOS = os.path.join(ROOT, "tests", "scenarios")
sys.path.insert(0, SCENARIOS)
import scenarios  # noqa: E402

# metric: [abs, rel]
DEFAULT_TOLERANCE = {
    "first_lock_s": [2.0, 0.1],
    "error_60s_cm": [0.5, 0.1],
    "error_60s_deg": [0.05, 0.1],
    "error_end_cm": [0.5, 0.1],
    "error_end_deg": [0.05, 0.1],
    "off_10cm_s": [3.0, 0.1],
    "max_error_after_lock_cm": [2.0, 0.1],
    "recover_s": [2.0, 0.1],
    "clock_error_max_ms": [0.1, 0.1],
    "clock_over_1ms_s": [0.5, 0.1],
    "tilt_error_60s_deg": [0.05, 0.1],
    "tilt_error_end_deg": [0.05, 0.1],
    "frames": [0, 0.0],
    "spots": [0, 0.01],
}
COLUMNS = ("first_lock_s", "error_60s_cm", "error_end_cm", "off_10cm_s", "max_error_after_lock_cm", "recover_s")


def find_sim():
    for rel in ("build/sim/bin/Release/lhsync_sim.exe", "build/sim-wsl/b/bin/lhsync_sim", "build/sim/bin/lhsync_sim"):
        p = os.path.join(ROOT, rel)
        if os.path.isfile(p):
            return p
    return None


def scenario_docs(only):
    docs = scenarios.documents(os.path.join(ROOT, "tests", "rigs"))
    return [(n, d) for n, d in docs if not only or only in n]


def replay_check(replay, rec, xf_sim, digest_sim, tmp, name):
    """Empty when the replay of rec gives the transforms in xf_sim, the digest in digest_sim and the recording's own
    gravity fits; else why."""
    state = os.path.join(tmp, name + ".state")
    os.makedirs(state, exist_ok=True)
    xf = os.path.join(tmp, name + ".replay.xf")
    digest = os.path.join(tmp, name + ".replay.digest")
    grav = os.path.join(tmp, name + ".replay.gravity")
    p = subprocess.run([replay, rec, "--dir", state, "--learn-timing", "--xf", xf, "--digest", digest],
                       capture_output=True, text=True)
    if p.returncode != 0:
        return "replay failed"
    with open(xf_sim, "rb") as a, open(xf, "rb") as b:
        if a.read() != b.read():
            return "replay transforms differ"
    with open(digest_sim, "rb") as a, open(digest, "rb") as b:
        if a.read() != b.read():
            return "replay digest differs"
    p = subprocess.run([replay, rec, "--gravity", "--out", grav], capture_output=True, text=True)
    if p.returncode != 0:
        return "gravity replay failed"
    with open(rec, "rb") as f:
        own = [l.rstrip(b"\r\n") for l in f if b" I gravity " in l]
    with open(grav, "rb") as f:
        got = [l.rstrip(b"\r\n") for l in f]
    return "" if own == got else "replay gravity fits differ"


def run_one(sim, name, doc, tmp, replay=None):
    path = os.path.join(tmp, name + ".json")
    with open(path, "w", newline="\n") as f:
        json.dump(doc, f, indent=1)
    out = os.path.join(tmp, name + ".metrics.json")
    cmd = [sim, "--scenario", path, "--metrics", out]
    rec, xf = os.path.join(tmp, name + ".lhrec"), os.path.join(tmp, name + ".xf")
    digest = os.path.join(tmp, name + ".digest")
    if replay:
        cmd += ["--out", rec, "--xf", xf, "--digest", digest]
    t0 = time.monotonic()
    p = subprocess.run(cmd, capture_output=True, text=True)
    secs = time.monotonic() - t0
    if p.returncode != 0:
        return name, None, secs, (p.stderr or p.stdout).strip()
    with open(out) as f:
        m = json.load(f)
    err = replay_check(replay, rec, xf, digest, tmp, name) if replay else ""
    for f in (rec, xf, digest, os.path.join(tmp, name + ".replay.digest")):
        if os.path.isfile(f):
            os.remove(f)
    return name, m, secs, err


def fmt(v):
    if v is None:
        return "-"
    if isinstance(v, float):
        return "%g" % v
    return str(v)


def compare(m, b, tol):
    diffs = []
    for key, (abs_tol, rel_tol) in tol.items():
        if key not in m and key not in b:
            continue
        x, y = m.get(key), b.get(key)
        if x is None and y is None:
            continue
        if x is None or y is None:
            diffs.append("%s %s (baseline %s)" % (key, fmt(x), fmt(y)))
            continue
        if abs(x - y) > max(abs_tol, rel_tol * abs(y)):
            diffs.append("%s %s (baseline %s)" % (key, fmt(x), fmt(y)))
    if m.get("state_end") != b.get("state_end"):
        diffs.append("state_end %s (baseline %s)" % (m.get("state_end"), b.get("state_end")))
    return diffs


def main():
    ap = argparse.ArgumentParser(add_help=True)
    ap.add_argument("--sim")
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    ap.add_argument("--only")
    ap.add_argument("--baseline", default=os.path.join(SCENARIOS, "baseline.json"))
    ap.add_argument("--replay")
    args = ap.parse_args()
    replay = os.path.abspath(args.replay) if args.replay else None
    sim = os.path.abspath(args.sim) if args.sim else find_sim()
    if not sim or not os.path.isfile(sim):
        print("lhsync_sim not found; pass --sim", file=sys.stderr)
        return 2
    docs = scenario_docs(args.only)
    if not docs:
        print("no scenario", file=sys.stderr)
        return 2

    baseline = {"tolerance": DEFAULT_TOLERANCE, "scenarios": {}}
    if os.path.isfile(args.baseline):
        with open(args.baseline) as f:
            baseline = json.load(f)
    tol = baseline.get("tolerance", DEFAULT_TOLERANCE)

    t0 = time.monotonic()
    results = {}
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
            futures = [pool.submit(run_one, sim, n, d, tmp, replay) for n, d in docs]
            for fut in futures:
                name, m, secs, err = fut.result()
                if m is None:
                    print("%-48s FAILED %s" % (name, err))
                    failed += 1
                    continue
                results[name] = m
                line = "%-48s " % name + " ".join("%s=%s" % (c, fmt(m.get(c))) for c in COLUMNS if c in m)
                line += " state=%s (%.1f s)" % (m.get("state_end"), secs)
                if not args.write:
                    b = baseline.get("scenarios", {}).get(name)
                    diffs = ["not in the baseline"] if b is None else compare(m, b, tol)
                    if err:
                        diffs.append(err)
                    if diffs:
                        failed += 1
                        line += "\n    DIFFERS: " + "; ".join(diffs)
                print(line)
    total = time.monotonic() - t0
    print("%d scenarios, %d with a difference or failure, %.1f s" % (len(docs), failed, total))

    if args.write:
        merged = dict(baseline.get("scenarios", {})) if args.only else {}
        merged.update(results)
        doc = {"tolerance": tol, "scenarios": {k: merged[k] for k in sorted(merged)}}
        with open(args.baseline, "w", newline="\n") as f:
            f.write(json.dumps(doc, indent=1) + "\n")
        print("wrote %s" % os.path.relpath(args.baseline, ROOT))
        return 1 if failed else 0
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

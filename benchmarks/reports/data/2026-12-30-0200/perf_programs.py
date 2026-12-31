#!/usr/bin/env python3
"""
perf stat cycles of a list of programs on one or two protoST builds, with the
discipline of benchmarks/const_read_gate.py (it reuses its `measure`): refuse
while a compiler, ctest or another proto* process runs; a fresh copy of the
binary and libprotoCore.so* per measurement; ldd must resolve the copy;
`perf stat -r REPEAT -e cycles`; every run must print its marker as its last
line. Rounds alternate the build order. Used for the 0.20.0 release report
(explicit-state II, Task 18).

Programs: NAME=FILE[,ARG...]=MARKER[=BUILDS], BUILDS `old`, `new` or `both`
(default). FILE is relative to the repository root; `-e` runs the empty
startup program.

Usage:
  python3 perf_programs.py --old OLD --new NEW --libdir LIB --runs-root DIR \
      --json OUT.json [--rounds 3] PROGRAM...
"""
import argparse
import json
import os
import sys
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "benchmarks"))
from const_read_gate import MeasureError, measure, sha256  # noqa: E402
from compare_builds import competitors_running  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--old", required=True)
    ap.add_argument("--new", required=True)
    ap.add_argument("--libdir", required=True)
    ap.add_argument("--runs-root", required=True)
    ap.add_argument("--json", required=True)
    ap.add_argument("--rounds", type=int, default=3)
    ap.add_argument("--repeat", type=int, default=3)
    ap.add_argument("--core-version", default="3.7.2")
    ap.add_argument("programs", nargs="+")
    args = ap.parse_args()
    args.libdir = str(Path(args.libdir).resolve())
    args.runs_root = Path(args.runs_root).resolve()
    builds = {}
    for label, path in (("old", args.old), ("new", args.new)):
        path = str(Path(path).resolve())
        builds[label] = {"label": label, "path": path, "sha256": sha256(path),
                         "stdlib": str(Path(path).parent.parent / "lib")}
    progs = []
    for spec in args.programs:
        parts = spec.split("=")
        name, filespec, marker = parts[0], parts[1], parts[2]
        which = parts[3] if len(parts) > 3 else "both"
        f = filespec.split(",")
        if f[0] == "-e":
            tail = ["-e", "'VERIFIED ' , 42 printString"]
        else:
            tail = [str(ROOT / f[0])] + f[1:]
        progs.append((name, tail, marker, ["old", "new"] if which == "both" else [which]))
    contenders = competitors_running()
    if contenders:
        sys.exit(f"refusing to start: running {contenders}")
    log = []
    out = {"date": datetime.now().isoformat(timespec="seconds"), "builds": list(builds.values()),
           "repeat": args.repeat, "rounds": args.rounds, "measurements": log}
    try:
        for rnd in range(args.rounds):
            print(f"round {rnd + 1}/{args.rounds}", flush=True)
            for name, tail, marker, which in progs:
                order = which if rnd % 2 == 0 else which[::-1]
                for label in order:
                    measure(builds[label], name, tail, marker, args, log)
    except MeasureError as e:
        out["error"] = str(e)
        Path(args.json).write_text(json.dumps(out, indent=1))
        sys.exit(f"MEASUREMENT FAILURE: {e}")
    summary = {}
    for m in log:
        summary.setdefault(m["program"], {}).setdefault(m["build"], []).append(m["cycles"])
    out["mean_cycles"] = {p: {b: round(sum(v) / len(v)) for b, v in bv.items()} for p, bv in summary.items()}
    out["rounds_cycles"] = summary
    Path(args.json).write_text(json.dumps(out, indent=1))
    print("\nmean cycles over rounds (new/old)")
    for p, bv in out["mean_cycles"].items():
        ratio = f"{bv['new'] / bv['old']:.4f}" if "old" in bv and "new" in bv else "-"
        spread = {b: [f"{c / 1e6:.1f}M" for c in summary[p][b]] for b in summary[p]}
        print(f"  {p:<22} " + "  ".join(f"{b} {v:>14,}" for b, v in bv.items()) + f"  {ratio}  {spread}")


if __name__ == "__main__":
    main()

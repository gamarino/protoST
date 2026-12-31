#!/usr/bin/env python3
"""
The value churn flatness gate (explicit-state II addendum §6.2 criterion 3).

Runs benchmarks/micro/value_churn.st once per mode and reads its output:

  ROUND <r> <writes so far> <ms per 200000 `Array new: 4`>
  BIRTHS <before> <after>      mutable births of the churn phases only
  HANDLES <before> <after>     mutable-table handle rises of the churn phases only
  CHECKSUM <c>                 a field of every fifth churn result, summed
  VERIFIED <rounds * per>      writes counted by the churn loops themselves

For every mode the script:
  1. refuses to start while a compiler, a test runner or another protoCore
     runtime is running (competitors_running, from compare_builds.py);
  2. copies the binary and libprotoCore.so* into a directory under RUNS_ROOT
     that never existed before (library placement alone moves timings);
  3. checks with `ldd` that the copy resolves the copied libprotoCore;
  4. runs the program with LD_LIBRARY_PATH set to that directory, PROTOST_LIB
     set to the build's own standard library and the working directory set to
     the fresh directory;
  5. checks the exit status, one ROUND line per round, CHECKSUM against
     rounds * 5 * m(m+1)/2 (m = per // 5) and VERIFIED.

It reports per mode the ratio (mean of the last two rounds) / (first round)
and the birth and handle deltas. Verdicts:

  - a value mode (seq, value, withx, map) whose birth or handle delta exceeds
    the slack (16), or whose handle count was incomplete (-1): FAIL;
  - a value mode whose ratio exceeds 1.25: FAIL;
  - `put` (the mutable baseline) with a ratio below 1.3 prints
    `baseline not reproduced`: flatness is not demonstrated on this machine.

Exit status: 0 when every measured value mode passes and the baseline, if
measured, reproduced; 1 on a FAIL; 3 when only the baseline was not
reproduced; 2 when a run could not be made or verified. A breach (1 or 3)
blocks the release until the maintainer accepts the figures.

Each invocation may measure a subset of the modes (--mode, repeatable), so
that every command stays short; --combine A.json B.json ... reads earlier
result files and applies the verdicts to all of their modes together.

Usage:
  python3 benchmarks/value_churn_gate.py --protost build_release/protost \\
      --libdir PROTOCORE/lib --rounds 10 --per 500000 --json OUT.json \\
      [--mode put] [--runs-root DIR] [--stdlib DIR] [--core-version X.Y.Z]
  python3 benchmarks/value_churn_gate.py --combine A.json B.json ... --json OUT.json
"""

import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
from datetime import datetime
from pathlib import Path

from compare_builds import competitors_running

SCRIPT_DIR = Path(__file__).resolve().parent
PROGRAM = SCRIPT_DIR / "micro" / "value_churn.st"
MODES = ["put", "seq", "value", "withx", "map"]
VALUE_MODES = ["seq", "value", "withx", "map"]
SLACK = 16
RATIO_BOUND = 1.25
BASELINE_MIN = 1.3
TIMEOUT = 570  # seconds per run: every command stays under 10 minutes


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def next_run_dir(root):
    """A directory under root that has never existed: the next free integer."""
    root.mkdir(parents=True, exist_ok=True)
    n = 1 + max((int(p.name) for p in root.iterdir() if p.name.isdigit()), default=0)
    d = root / str(n)
    d.mkdir()
    return d


def fresh_copy(binary, libdir, root):
    d = next_run_dir(root)
    shutil.copy2(binary, d / "protost")
    copied = [lib.name for lib in sorted(Path(libdir).glob("libprotoCore.so*"))]
    if not copied:
        sys.exit(f"no libprotoCore.so* in {libdir}")
    for name in copied:
        shutil.copy2(Path(libdir) / name, d / name, follow_symlinks=False)
    return d


def resolved_core(binary, env):
    out = subprocess.run(["ldd", str(binary)], capture_output=True, text=True, env=env).stdout
    line = next((l.strip() for l in out.splitlines() if "libprotoCore" in l), "")
    return line.split(" (0x")[0]


class MeasureError(Exception):
    pass


def core_version_of(libdir):
    """X.Y.Z of the single regular file libprotoCore.so.X.Y.Z in libdir."""
    found = sorted(p.name[len("libprotoCore.so."):] for p in Path(libdir).glob("libprotoCore.so.*")
                   if not p.is_symlink() and re.fullmatch(r"\d+\.\d+\.\d+", p.name[len("libprotoCore.so."):]))
    if len(found) != 1:
        sys.exit(f"cannot tell the libprotoCore version in {libdir} (found {found}); pass --core-version")
    return found[0]


def parse_output(text, rounds, per):
    """(round ms list, births pair or None, handles pair or None, verified, checksum)."""
    ms, births, handles, verified, checksum = [], None, None, None, None
    for line in text.splitlines():
        f = line.split()
        if not f:
            continue
        if f[0] == "ROUND" and len(f) == 4:
            if int(f[1]) != len(ms) + 1 or int(f[2]) != (len(ms) + 1) * per:
                raise MeasureError(f"out-of-order or miscounted round line: {line!r}")
            ms.append(float(f[3]))
        elif f[0] == "BIRTHS":
            births = None if f[1:] == ["unavailable"] else (int(f[1]), int(f[2]))
        elif f[0] == "HANDLES":
            handles = None if f[1:] == ["unavailable"] else (int(f[1]), int(f[2]))
        elif f[0] == "CHECKSUM":
            checksum = int(f[1])
        elif f[0] == "VERIFIED":
            verified = int(f[1])
    if len(ms) != rounds:
        raise MeasureError(f"{len(ms)} ROUND lines, expected {rounds}")
    if verified != rounds * per:
        raise MeasureError(f"VERIFIED {verified}, expected {rounds * per}")
    m = per // 5
    if checksum != rounds * 5 * m * (m + 1) // 2:
        raise MeasureError(f"CHECKSUM {checksum}, expected {rounds * 5 * m * (m + 1) // 2}")
    return ms, births, handles, verified, checksum


def measure(mode, args, stdlib):
    contenders = competitors_running()
    if contenders:
        print(f"refusing to measure {mode}: running {contenders}", file=sys.stderr)
        sys.exit(2)
    run_dir = fresh_copy(args.protost, args.libdir, args.runs_root)
    binary = run_dir / "protost"
    env = {**os.environ, "LD_LIBRARY_PATH": str(run_dir), "PROTOST_LIB": str(stdlib),
           "LC_ALL": "C"}
    core = resolved_core(binary, env)
    real = Path(core.split("=>")[1].strip()).resolve() if "=>" in core else None
    if (real is None or real.parent != run_dir
            or not real.name.endswith(".so." + args.core_version)):
        raise MeasureError(f"{mode}: ldd resolves {core!r} -> {real}, not the copied "
                           f"libprotoCore {args.core_version} in {run_dir}")
    load_before = os.getloadavg()
    started = datetime.now().isoformat(timespec="seconds")
    p = subprocess.run([str(binary), str(PROGRAM), mode, str(args.rounds), str(args.per)],
                       cwd=run_dir, env=env, capture_output=True, text=True, timeout=TIMEOUT)
    load_after = os.getloadavg()
    (run_dir / "stdout.txt").write_text(p.stdout)
    (run_dir / "stderr.txt").write_text(p.stderr)
    if p.returncode != 0:
        raise MeasureError(f"{mode}: exit {p.returncode}; stderr: {p.stderr.strip()[:300]}")
    ms, births, handles, verified, checksum = parse_output(p.stdout, args.rounds, args.per)
    ratio = (sum(ms[-2:]) / 2) / ms[0]
    rec = {"mode": mode, "run_dir": str(run_dir), "protoCore": core,
           "protoCore_file": str(real), "rounds": args.rounds, "per": args.per,
           "round_ms": ms, "ratio": round(ratio, 4),
           "births": list(births) if births else None,
           "birth_delta": births[1] - births[0] if births else None,
           "handles": list(handles) if handles else None,
           "handle_delta": handles[1] - handles[0] if handles else None,
           "verified": verified, "checksum": checksum, "started": started,
           "load_before": [round(x, 2) for x in load_before],
           "load_after": [round(x, 2) for x in load_after],
           "competitors_after": competitors_running()}
    print(f"  {mode:<6} ratio {ratio:6.3f}  births {rec['birth_delta']}  handles "
          f"{rec['handle_delta']}  ms {' '.join('%.1f' % x for x in ms)}  {run_dir}", flush=True)
    return rec


def verdicts(modes):
    """(exit status, lines) over a {mode: record} map."""
    lines, status = [], 0
    for mode in VALUE_MODES:
        m = modes.get(mode)
        if m is None:
            lines.append(f"  {mode:<6} not measured")
            continue
        bad = []
        if m["handles"] is not None and -1 in m["handles"]:
            bad.append("handle count incomplete (-1)")
        if m["birth_delta"] is None or m["birth_delta"] > SLACK:
            bad.append(f"birth delta {m['birth_delta']} > {SLACK}")
        if m["handle_delta"] is None or m["handle_delta"] > SLACK:
            bad.append(f"handle delta {m['handle_delta']} > {SLACK}")
        if m["ratio"] > RATIO_BOUND:
            bad.append(f"ratio {m['ratio']} > {RATIO_BOUND}")
        lines.append(f"  {mode:<6} ratio {m['ratio']:.3f}  births {m['birth_delta']}  "
                     f"handles {m['handle_delta']}  " + ("FAIL: " + "; ".join(bad) if bad else "ok"))
        if bad:
            status = 1
    put = modes.get("put")
    if put is None:
        lines.append("  put    not measured: baseline reproduction undecided")
    else:
        lines.append(f"  put    ratio {put['ratio']:.3f}  births {put['birth_delta']}  "
                     f"handles {put['handle_delta']}  (baseline, needs >= {BASELINE_MIN})")
        if put["ratio"] < BASELINE_MIN:
            lines.append("baseline not reproduced")
            if status == 0:
                status = 3
    return status, lines


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--protost", help="the protost binary")
    ap.add_argument("--libdir", help="directory holding libprotoCore.so*")
    ap.add_argument("--stdlib", help="the build's lib/ (default: <binary>/../../lib)")
    ap.add_argument("--rounds", type=int, default=10)
    ap.add_argument("--per", type=int, default=500000)
    ap.add_argument("--mode", action="append", choices=MODES, help="repeatable; default: all")
    ap.add_argument("--json", required=True)
    ap.add_argument("--runs-root", default=None,
                    help="where the fresh copies go (default: gate-runs under $TMPDIR)")
    ap.add_argument("--core-version", default=None,
                    help="the libprotoCore version the copy must resolve to "
                         "(default: X.Y.Z of the one libprotoCore.so.X.Y.Z in --libdir)")
    ap.add_argument("--combine", nargs="+", metavar="JSON",
                    help="apply the verdicts to the modes of earlier result files")
    args = ap.parse_args()

    if args.combine:
        modes, sources = {}, []
        for f in args.combine:
            r = json.loads(Path(f).read_text())
            sources.append({"file": str(Path(f).resolve()), "protost": r.get("protost")})
            for m in r["modes"]:
                if m["mode"] in modes:
                    sys.exit(f"mode {m['mode']} appears in more than one file")
                modes[m["mode"]] = m
        status, lines = verdicts(modes)
        print("\n".join(lines))
        Path(args.json).write_text(json.dumps(
            {"date": datetime.now().isoformat(timespec="seconds"), "combined": sources,
             "modes": list(modes.values()), "verdict": lines, "status": status}, indent=1))
        sys.exit(status)

    if not (args.protost and args.libdir):
        ap.error("--protost and --libdir are required unless --combine is given")
    args.protost = str(Path(args.protost).resolve())
    args.libdir = str(Path(args.libdir).resolve())
    if args.core_version is None:
        args.core_version = core_version_of(args.libdir)
    args.runs_root = Path(args.runs_root or Path(os.environ.get("TMPDIR", "/tmp")) / "gate-runs").resolve()
    stdlib = Path(args.stdlib).resolve() if args.stdlib else Path(args.protost).parent.parent / "lib"
    if not (stdlib / "kernel" / "00-manifest.txt").is_file():
        sys.exit(f"no kernel manifest under {stdlib}")
    contenders = competitors_running()
    if contenders:
        print(f"refusing to start: running {contenders}", file=sys.stderr)
        sys.exit(2)

    env = {**os.environ, "LD_LIBRARY_PATH": args.libdir, "PROTOST_LIB": str(stdlib)}
    results = {"date": datetime.now().isoformat(timespec="seconds"), "host": platform.node(),
               "kernel": platform.release(), "protost": args.protost,
               "protost_sha256": sha256(args.protost),
               "version": subprocess.run([args.protost, "--version"], capture_output=True,
                                         text=True, env=env).stdout.strip(),
               "stdlib": str(stdlib), "libdir": args.libdir,
               "program_sha256": sha256(PROGRAM), "rounds": args.rounds, "per": args.per,
               "modes": []}
    try:
        for mode in (args.mode or MODES):
            results["modes"].append(measure(mode, args, stdlib))
    except (MeasureError, subprocess.TimeoutExpired) as e:
        results["error"] = str(e)
        Path(args.json).write_text(json.dumps(results, indent=1))
        print(f"\nMEASUREMENT FAILURE: {e}")
        sys.exit(2)
    status, lines = verdicts({m["mode"]: m for m in results["modes"]})
    results["verdict"], results["status"] = lines, status
    Path(args.json).write_text(json.dumps(results, indent=1))
    print("\n".join(lines))
    sys.exit(status)


if __name__ == "__main__":
    main()

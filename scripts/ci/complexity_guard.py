#!/usr/bin/env python3
"""Fail when a function's cyclomatic complexity goes over the limit.

Functions that were already over it are listed in complexity-baseline.json and may
only get simpler. A new function over the limit, or a listed one that grows, fails.
Run with --update after simplifying to lower the baseline (it never raises an entry).

    python scripts/ci/complexity_guard.py            # check
    python scripts/ci/complexity_guard.py --update   # ratchet the baseline down
"""
import argparse
import json
import sys
from pathlib import Path

import lizard

ROOT = Path(__file__).resolve().parents[2]
BASELINE = Path(__file__).with_name("complexity-baseline.json")
SOURCE_DIRS = ["src"]
LIMIT = 25


def measure():
    found = {}
    for source_dir in SOURCE_DIRS:
        for path in sorted((ROOT / source_dir).rglob("*")):
            if path.suffix not in (".cpp", ".h") or not path.is_file():
                continue
            rel = path.relative_to(ROOT).as_posix()
            for fn in lizard.analyze_file(str(path)).function_list:
                key = f"{rel}::{fn.long_name}"
                found[key] = max(found.get(key, 0), fn.cyclomatic_complexity)
    return found


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--update", action="store_true", help="lower the baseline to today's values")
    parser.add_argument("--init", action="store_true", help="write a fresh baseline (first run only)")
    args = parser.parse_args()

    current = measure()
    over = {k: v for k, v in current.items() if v > LIMIT}
    baseline = json.loads(BASELINE.read_text()) if BASELINE.exists() else {}

    if args.init:
        BASELINE.write_text(json.dumps(dict(sorted(over.items())), indent=1) + "\n")
        print(f"baseline: {len(over)} functions over {LIMIT}")
        return 0

    failures = []
    for key, value in sorted(over.items()):
        allowed = baseline.get(key)
        if allowed is None:
            failures.append(f"new function over {LIMIT}: {key} = {value}")
        elif value > allowed:
            failures.append(f"grew from {allowed} to {value}: {key}")

    if args.update:
        lowered = {k: min(v, over[k]) for k, v in baseline.items() if k in over}
        BASELINE.write_text(json.dumps(dict(sorted(lowered.items())), indent=1) + "\n")
        print(f"baseline: {len(baseline)} -> {len(lowered)} functions")
        baseline = lowered

    if failures:
        print("Complexity check failed. Split the function, or simplify it, instead of "
              "adding to it:\n  " + "\n  ".join(failures))
        return 1
    shrunk = sum(1 for k, v in baseline.items() if k not in over or over[k] < v)
    print(f"complexity ok: {len(over)} functions over {LIMIT}, all at or below baseline"
          + (f" ({shrunk} simpler than recorded: run --update)" if shrunk else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())

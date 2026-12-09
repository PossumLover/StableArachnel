#!/usr/bin/env python3
"""Fail when a QML facade gains members.

The facades (Core, CatalogFacade, InstallFacade, LibraryFacade) are what QML sees. New
features tend to land there by default, and they grow into one class that knows everything.
facade-baseline.json records how many Q_INVOKABLE methods and Q_PROPERTY entries each facade
header has; this check fails if any count goes up.

If a new feature needs QML access, prefer exposing its own service object as one CONSTANT
property (as Core.pluginCatalog or CatalogFacade.catalogDiscovery do) and putting the methods
there. If a facade member really is the right place, raise its count in facade-baseline.json
in the same change, so the growth is a decision someone reviewed.

    python scripts/ci/facade_size_guard.py            # check
    python scripts/ci/facade_size_guard.py --update   # lower the baseline after removing members
"""
import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BASELINE = Path(__file__).with_name("facade-baseline.json")
FACADE_HEADERS = [
    "src/core/facade/core_controller.h",
    "src/core/facade/core_controller_api.h",
    "src/core/facade/catalog_facade.h",
    "src/core/facade/install_facade.h",
    "src/core/facade/library_facade.h",
]
COUNTED = {"invokables": re.compile(r"^\s*Q_INVOKABLE\b"), "properties": re.compile(r"^\s*Q_PROPERTY\(")}


def measure():
    counts = {}
    for rel in FACADE_HEADERS:
        lines = (ROOT / rel).read_text(encoding="utf-8").splitlines()
        counts[rel] = {name: sum(1 for line in lines if pattern.match(line))
                       for name, pattern in COUNTED.items()}
    return counts


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--update", action="store_true", help="lower the baseline to today's counts")
    args = parser.parse_args()

    current = measure()
    baseline = json.loads(BASELINE.read_text()) if BASELINE.exists() else {}
    if not baseline:
        BASELINE.write_text(json.dumps(current, indent=1) + "\n")
        print("facade baseline written")
        return 0

    failures = []
    for rel, counts in current.items():
        for name, value in counts.items():
            allowed = baseline.get(rel, {}).get(name, 0)
            if value > allowed:
                failures.append(f"{rel}: {name} grew from {allowed} to {value}")

    if args.update:
        lowered = {rel: {name: min(baseline.get(rel, {}).get(name, value), value)
                         for name, value in counts.items()}
                   for rel, counts in current.items()}
        BASELINE.write_text(json.dumps(lowered, indent=1) + "\n")
        baseline = lowered

    if failures:
        print("Facade size check failed. Expose a service object instead of adding facade "
              "members, or raise the count in scripts/ci/facade-baseline.json on purpose "
              "(see the top of this script):\n  " + "\n  ".join(failures))
        return 1
    total = sum(sum(c.values()) for c in current.values())
    print(f"facade size ok: {total} QML members across {len(current)} facade headers")
    return 0


if __name__ == "__main__":
    sys.exit(main())

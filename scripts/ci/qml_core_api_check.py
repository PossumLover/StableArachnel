#!/usr/bin/env python3
"""Fail when QML uses a member a C++ singleton does not declare.

QML resolves `Core.foo` at runtime, so a renamed or moved member only shows up as
`undefined` (or a silently dead `Connections` handler) once the page is opened.
This checks every `<Singleton>.<member>` and every `function onX()` inside a
`Connections { target: <Singleton> }` against the singleton's Q_PROPERTY,
Q_INVOKABLE and signal declarations.

    python scripts/ci/qml_core_api_check.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# QML singleton name -> headers that declare its QML-visible surface.
SINGLETONS = {
    "CatalogFacade": ["src/core/facade/catalog_facade.h"],
    "InstallFacade": ["src/core/facade/install_facade.h"],
    "LibraryFacade": ["src/core/facade/library_facade.h"],
    "Core": ["src/core/facade/core_controller.h", "src/core/facade/core_controller_api.h"],
}

PROPERTY = re.compile(r"Q_PROPERTY\(\s*[\w:<>*\s]+?[\s*&]+(\w+)\s+(?:READ|MEMBER)\b")
INVOKABLE = re.compile(r"Q_INVOKABLE\s+[^;(]*?\b(\w+)\s*\(")
SIGNAL_BLOCK = re.compile(r"\bsignals\s*:(.*?)(?:\b(?:public|private|protected)\b[^:]*:|\};)", re.S)
SIGNAL = re.compile(r"\bvoid\s+(\w+)\s*\(")


def declared(headers):
    props, methods, signals = set(), set(), set()
    for header in headers:
        text = (ROOT / header).read_text(encoding="utf-8")
        props.update(PROPERTY.findall(text))
        methods.update(INVOKABLE.findall(text))
        for block in SIGNAL_BLOCK.findall(text):
            signals.update(SIGNAL.findall(block))
    # A NOTIFY signal of a property is also reachable as onXChanged.
    return props | methods | signals, signals


def connections_blocks(text, target):
    """Yield the bodies of `Connections { ... target: <target> ... }` blocks."""
    for match in re.finditer(r"\bConnections\s*\{", text):
        depth, i = 1, match.end()
        while depth and i < len(text):
            depth += {"{": 1, "}": -1}.get(text[i], 0)
            i += 1
        body = text[match.end():i - 1]
        if re.search(r"^\s*target\s*:\s*" + re.escape(target) + r"\s*$", body, re.M):
            yield body


def main():
    problems = []
    surfaces = {name: declared(headers) for name, headers in SINGLETONS.items()}
    names = "|".join(map(re.escape, SINGLETONS))
    use = re.compile(r"(?<![\w.])(" + names + r")\.(\w+)")
    for qml in sorted((ROOT / "qml").rglob("*.qml")):
        text = qml.read_text(encoding="utf-8")
        rel = qml.relative_to(ROOT).as_posix()
        for lineno, line in enumerate(text.splitlines(), 1):
            if line.lstrip().startswith("//"):
                continue
            for singleton, member in use.findall(line):
                if member not in surfaces[singleton][0]:
                    problems.append(f"{rel}:{lineno}: {singleton}.{member} is not declared")
        for singleton, (_, signals) in surfaces.items():
            for body in connections_blocks(text, singleton):
                for handler in re.findall(r"\bfunction\s+on([A-Z]\w*)\s*\(", body):
                    signal = handler[0].lower() + handler[1:]
                    if signal not in signals:
                        problems.append(f"{rel}: Connections on {singleton} handles "
                                        f"on{handler} but {singleton} has no signal {signal}")
    if problems:
        print("QML uses singleton members C++ does not declare:")
        print("\n".join("  " + p for p in problems))
        return 1
    print(f"qml api ok: every use of {', '.join(SINGLETONS)} in qml/ is declared")
    return 0


if __name__ == "__main__":
    sys.exit(main())

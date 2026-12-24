#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Kokeb Labs
"""Code size, static RAM, largest stack frame and no-heap budgets of the port's own objects in a target build.

    python3 -I tools/size_budgets.py --target NAME --prefix TOOL-PREFIX --objects DIR [DIR ...] [--budgets FILE]

Measures every object file under the given folders (a build made with -fstack-usage) and sums text (code and
constants) and data + bss, takes the largest frame of one function, and compares them with the entry NAME of
tools/size_budgets.json. It fails on a value over its budget, on a target without a budget, on a frame whose size the
compiler cannot bound, on a reference to an allocator, and when there is nothing to measure.

The budgets are the values CI measured, plus 10 %, rounded up to 64 bytes (text) and 16 bytes (RAM, frame). Raise one
only in the pull request that needs it, and say why there.

Not measured: the header-only templates (the application sizes those), the stack of a call chain (one function's own
frame only), the SDK, kb-core and the linked image.

Exit code 0: within budget; 1: a check failed; 2: cannot measure.
"""
import argparse
import json
import pathlib
import re
import subprocess
import sys

HEAP = re.compile(r"^\s*U (malloc|calloc|realloc|free|_malloc_r|_free_r|_Zn[wa]\w*|_Zd[la]\w*)$", re.M)


def tool(*cmd: str) -> str:
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def measure(prefix: str, folders: list[str]) -> tuple[dict[str, int], list[str]]:
    row = {"text": 0, "ram": 0, "frame": 0}
    errors: list[str] = []
    objects = sorted(p for d in folders for p in pathlib.Path(d).rglob("*") if p.suffix in (".obj", ".o"))
    if not objects:
        raise SystemExit(f"cannot measure: no object file under {' '.join(folders)}")
    frames = 0
    for obj in objects:
        text, data, bss = (int(v) for v in tool(f"{prefix}size", "-B", str(obj)).splitlines()[1].split()[:3])
        row["text"] += text
        row["ram"] += data + bss
        for name in HEAP.findall(tool(f"{prefix}nm", str(obj))):
            errors.append(f"{obj.name} uses the heap: {name}")
        su = obj.with_suffix(".su")
        if not su.is_file():
            if text:
                raise SystemExit(f"cannot measure: no stack-usage file beside {obj} (build with -fstack-usage)")
            continue
        for line in su.read_text().splitlines():
            where, size, kind = line.rsplit("\t", 2)
            frames += 1
            row["frame"] = max(row["frame"], int(size))
            if kind == "dynamic":
                errors.append(f"stack frame without a bound: {where}")
    if not frames or not row["text"]:
        raise SystemExit("cannot measure: no code or no stack frame found")
    print(f"measured {len(objects)} objects, {frames} frames")
    return row, errors


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--target", required=True)
    ap.add_argument("--prefix", required=True)
    ap.add_argument("--objects", required=True, nargs="+")
    ap.add_argument("--budgets", default=str(pathlib.Path(__file__).with_name("size_budgets.json")))
    args = ap.parse_args()
    budget = json.loads(pathlib.Path(args.budgets).read_text(encoding="utf-8")).get(args.target)
    row, errors = measure(args.prefix, args.objects)
    if budget is None:
        errors.append(f"{args.target} has no budget")
        budget = {}
    print(f"{args.target}: " + ", ".join(f"{k} {v} B (budget {budget.get(k, '-')})" for k, v in row.items()))
    errors += [f"{args.target}: {k} {row[k]} B over the budget {budget[k]} B" for k in row if k in budget and row[k] > budget[k]]
    for error in errors:
        print(f"FAIL {error}")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Kokeb Labs
"""Adds to the release SBOM what ci-tools release_assets.py cannot see: the code this repository vendors or fetches.

    python3 -I tools/sbom_vendored.py SBOM.spdx.json

release_assets.py lists the repository and its git submodules. This port has no submodules: kb-core is a copy in
third_party/ (pinned by third_party/kb-core.lock). Each becomes a package the repository depends on,
with its source and commit. Fails when a pin cannot be read, so the list cannot silently go empty.
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]


def vendored() -> list[tuple[str, str, str]]:
    """(name, repository URL, commit) of every pinned dependency."""
    lock = (ROOT / "third_party/kb-core.lock").read_text(encoding="utf-8")
    repo = re.search(r"^repo (\S+)$", lock, re.M)
    commit = re.search(r"^commit ([0-9a-f]{40})$", lock, re.M)
    if not repo or not commit:
        raise SystemExit("error: third_party/kb-core.lock names no repository and commit")
    found = [("kb-core", repo.group(1), commit.group(1))]
    return found


def main(argv: list[str]) -> int:
    if len(argv) != 1:
        print("usage: sbom_vendored.py SBOM.spdx.json", file=sys.stderr)
        return 2
    path = pathlib.Path(argv[0])
    doc = json.loads(path.read_text(encoding="utf-8"))
    mains = [r["relatedSpdxElement"] for r in doc["relationships"] if r["relationshipType"] == "DESCRIBES"]
    if len(mains) != 1:
        raise SystemExit("error: the SBOM does not describe exactly one package")
    for name, url, commit in vendored():
        ref = "SPDXRef-Dependency-" + re.sub(r"[^A-Za-z0-9.-]", "-", name)
        doc["packages"].append({"SPDXID": ref, "name": name, "versionInfo": commit,
                                "downloadLocation": f"git+{url}@{commit}", "filesAnalyzed": False,
                                "licenseConcluded": "NOASSERTION", "licenseDeclared": "NOASSERTION",
                                "copyrightText": "NOASSERTION"})
        doc["relationships"].append({"spdxElementId": mains[0], "relationshipType": "DEPENDS_ON",
                                     "relatedSpdxElement": ref})
        print(f"added {name} {commit[:12]} {url}")
    path.write_text(json.dumps(doc, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

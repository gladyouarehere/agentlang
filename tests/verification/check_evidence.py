#!/usr/bin/env python3
"""Checks that every test named in the audit evidence of coverage.md exists.

    python3 tests/verification/check_evidence.py [coverage.md]

Only the part of coverage.md after the line "## Audit evidence" is read. Every
backticked reference of one of these forms must resolve, or the script exits 1:

    al-cli/tests/cli.rs::live_counter_lifecycle     Rust test (compiler/crates/...): `fn NAME` in the file
    al-syntax/src/lexer.rs::tests::name              Rust test in a src module (last segment is the fn)
    test_host.c:test_park                            C test (runtime/tests/...): NAME defined in the file
    runtime/qualification/test_check.py:test_x       Python test: `def NAME` in the file
    e2e/store/run.sh  conformance/run/x.al           files under tests/ (or any repo-relative path)
    e2e/store/run.sh:kill_after_patch                shell case: NAME appears in the file

It also prints the number of rows per status, so a reviewer sees what the table
claims. It checks that cited tests exist, not that they pass: run the suites for that.
"""
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
STATUSES = ("covered", "partial", "design review", "open question", "skipped")


def resolve(path):
    if path.startswith("al-"):
        return os.path.join("compiler/crates", path)
    if re.fullmatch(r"test_\w+\.c", path):
        return os.path.join("runtime/tests", path)
    if path.startswith(("e2e/", "conformance/", "model/", "verification/")):
        return os.path.join("tests", path)
    return path


# A path has a directory part, or is a runtime test file; `ir.json` or a case key is not a path.
REF = re.compile(r"`((?:[A-Za-z0-9_.-]+/)+[A-Za-z0-9_.-]+\.(?:rs|c|py|sh|al|json|md)|test_\w+\.c)((?:::|:)[A-Za-z0-9_:]+)?`")


def check(ref_file, member):
    path = resolve(ref_file)
    full = os.path.join(ROOT, path)
    if ref_file.endswith("/") or not os.path.exists(full):
        return f"{path}: no such file"
    if not member:
        return None
    if os.path.isdir(full):
        return f"{path}: is a directory"
    text = open(full, encoding="utf-8", errors="replace").read()
    name = member.lstrip(":").split("::")[-1]
    if path.endswith(".rs"):
        pattern = rf"\bfn\s+{re.escape(name)}\b"
    elif path.endswith(".py"):
        pattern = rf"\bdef\s+{re.escape(name)}\b"
    elif path.endswith(".c"):
        pattern = rf"\b{re.escape(name)}\s*\("
    else:
        pattern = rf"\b{re.escape(name)}\b"
    if not re.search(pattern, text):
        return f"{path}: no {name}"
    return None


def main():
    doc = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "tests/verification/coverage.md")
    lines = open(doc, encoding="utf-8").read().splitlines()
    try:
        start = next(i for i, line in enumerate(lines) if line.startswith("## Audit evidence"))
    except StopIteration:
        print(f"{doc}: no '## Audit evidence' section", file=sys.stderr)
        return 1
    errors, refs, counts = [], 0, {s: 0 for s in STATUSES}
    for number, line in enumerate(lines[start:], start + 1):
        cells = [c.strip() for c in line.split("|")]
        if line.startswith("| `") and len(cells) > 2:
            status = cells[2].lower()
            for s in STATUSES:
                if status.startswith(s):
                    counts[s] += 1
        for match in REF.finditer(line):
            refs += 1
            problem = check(match.group(1), match.group(2))
            if problem:
                errors.append(f"{os.path.relpath(doc, ROOT)}:{number}: {problem}")
    for error in errors:
        print(error, file=sys.stderr)
    summary = ", ".join(f"{n} {s}" for s, n in counts.items() if n)
    print(f"evidence: {refs} references checked, {len(errors)} unresolved; rows: {summary}")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())

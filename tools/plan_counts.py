#!/usr/bin/env python3
"""Derive the consolidated plan's global counts from its phase subtotals.

The phase checkboxes and "Subtasks: X/Y checked" lines are authoritative.
This tool sums them and either reports drift (--check) or updates the global
header (--write). It does not edit individual phase entries.
"""
import argparse
import re
import sys
from pathlib import Path

HEADER_RE = re.compile(
    r"\*\*(\d+)/(\d+) phases fully checked; (\d+)/(\d+) phase subtasks checked\.\*\*"
)
PHASE_RE = re.compile(r"^- \[([ x])\] \*\*Phase ", re.MULTILINE)
SUBTASK_RE = re.compile(r"Subtasks: (\d+)/(\d+) checked")


def derive(text):
    phases = PHASE_RE.findall(text)
    subtasks = [(int(a), int(b)) for a, b in SUBTASK_RE.findall(text)]
    if len(phases) != len(subtasks):
        raise ValueError(
            f"found {len(phases)} phase entries but {len(subtasks)} subtotal lines"
        )
    return {
        "phases_checked": phases.count("x"),
        "phases_total": len(phases),
        "subtasks_checked": sum(a for a, _ in subtasks),
        "subtasks_total": sum(b for _, b in subtasks),
    }


def render(counts):
    return (f"**{counts['phases_checked']}/{counts['phases_total']} phases fully checked; "
            f"{counts['subtasks_checked']}/{counts['subtasks_total']} phase subtasks checked.**")


def check(text):
    match = HEADER_RE.search(text)
    if not match:
        raise ValueError("global count header not found")
    counts = derive(text)
    actual = (int(match.group(1)), int(match.group(2)), int(match.group(3)), int(match.group(4)))
    expected = (counts["phases_checked"], counts["phases_total"],
                counts["subtasks_checked"], counts["subtasks_total"])
    return counts, actual == expected, actual, expected


def write(text):
    counts = derive(text)
    replaced, n = HEADER_RE.subn(render(counts), text, count=1)
    if n != 1:
        raise ValueError("global count header not uniquely replaceable")
    return replaced, counts


def self_test():
    sample = (
        "Header **0/2 phases fully checked; 0/5 phase subtasks checked.**\n"
        "- [x] **Phase 1 — one.**\n"
        "  - **Subtasks: 1/2 checked.**\n"
        "- [ ] **Phase 2 — two.**\n"
        "  - **Subtasks: 2/3 checked.**\n"
    )
    counts, ok, actual, expected = check(sample)
    assert not ok and expected == (1, 2, 3, 5)
    updated, _ = write(sample)
    assert "**1/2 phases fully checked; 3/5 phase subtasks checked.**" in updated
    print("plan count self-test passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--plan", default="docs/FULL_STACK_PROGRAMMING_PLAN.md")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return
    if args.check == args.write:
        parser.error("choose exactly one of --check or --write")
    path = Path(args.plan)
    text = path.read_text(encoding="utf-8")
    if args.write:
        updated, counts = write(text)
        path.write_text(updated, encoding="utf-8")
        print(render(counts))
        return
    counts, ok, actual, expected = check(text)
    print(render(counts))
    if not ok:
        print(f"header mismatch: header={actual} derived={expected}", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()

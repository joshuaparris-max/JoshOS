#!/usr/bin/env python3
"""Derive every progress total from the actual stable task checkboxes.

Individual Pn.xx task states and evidence are authoritative. Phase checkboxes,
phase subtotals and the global headline are generated views, not extra work.
Do not treat the number of checked tasks as the amount of engineering done.
"""
import argparse
import re
import sys
from pathlib import Path

HEADER_RE = re.compile(
    r"\*\*(\d+)/(\d+) phases fully checked; (\d+)/(\d+) phase subtasks checked\.\*\*"
)
PHASE_RE = re.compile(r"^- \[([ x])\] \*\*Phase (\d+) —[^\n]*$", re.M)
SUBTASK_RE = re.compile(r"^  - \*\*Subtasks: (\d+)/(\d+) checked\.\*\*", re.M)
TASK_RE = re.compile(r"^  - \[([ x])\] \*\*P(\d+)\.(\d+)\*\*", re.M)


def sections(text):
    phases = list(PHASE_RE.finditer(text))
    if not phases:
        raise ValueError("no phase entries")
    seen = set()
    previous = None
    for i, phase in enumerate(phases):
        number = int(phase.group(2))
        if previous is not None and number != previous + 1:
            raise ValueError(f"out-of-order or missing phase {number}")
        previous = number
        end = phases[i + 1].start() if i + 1 < len(phases) else len(text)
        chunk = text[phase.start():end]
        subtotals = list(SUBTASK_RE.finditer(chunk))
        tasks = list(TASK_RE.finditer(chunk))
        if len(subtotals) != 1 or not tasks:
            raise ValueError(f"phase {number} needs one subtotal and task rows")
        for task in tasks:
            key = (int(task.group(2)), int(task.group(3)))
            if key[0] != number or key in seen:
                raise ValueError(f"wrong phase or duplicate task P{key[0]}.{key[1]:02}")
            seen.add(key)
        # Reject apparent task rows not recognised by TASK_RE.
        apparent = re.findall(r"^  - \[[^\n]*\*\*P\d+\.", chunk, re.M)
        if len(apparent) != len(tasks):
            raise ValueError(f"malformed task row in phase {number}")
        checked = sum(task.group(1) == "x" for task in tasks)
        yield phase, subtotals[0], checked, len(tasks)


def derive(text):
    rows = list(sections(text))
    return {
        "phases_checked": sum(checked == total for _, _, checked, total in rows),
        "phases_total": len(rows),
        "subtasks_checked": sum(checked for _, _, checked, _ in rows),
        "subtasks_total": sum(total for _, _, _, total in rows),
    }


def render(counts):
    return (f"**{counts['phases_checked']}/{counts['phases_total']} phases fully checked; "
            f"{counts['subtasks_checked']}/{counts['subtasks_total']} phase subtasks checked.**")


def write(text):
    rows = list(sections(text))
    counts = derive(text)
    edits = []
    for phase, subtotal, checked, total in rows:
        marker = phase.start(1)
        edits.append((marker, marker + 1, "x" if checked == total else " "))
        edits.append((phase.start() + subtotal.start(), phase.start() + subtotal.end(),
                      f"  - **Subtasks: {checked}/{total} checked.**"))
    headers = list(HEADER_RE.finditer(text))
    if len(headers) != 1:
        raise ValueError("expected exactly one global count header")
    edits.append((headers[0].start(), headers[0].end(), render(counts)))
    for start, end, replacement in sorted(edits, reverse=True):
        text = text[:start] + replacement + text[end:]
    return text, counts


def check(text):
    match = HEADER_RE.search(text)
    if not match:
        raise ValueError("global count header not found")
    updated, counts = write(text)
    actual = tuple(int(n) for n in match.groups())
    expected = (counts["phases_checked"], counts["phases_total"],
                counts["subtasks_checked"], counts["subtasks_total"])
    return counts, updated == text, actual, expected


def self_test():
    sample = (
        "Header **0/2 phases fully checked; 0/3 phase subtasks checked.**\n"
        "- [x] **Phase 1 — one.**\n"
        "  - **Subtasks: 2/2 checked.** Reference text retained.\n"
        "  - [x] **P1.01** — proof\n"
        "  - [ ] **P1.02** — next\n"
        "- [ ] **Phase 2 — two.**\n"
        "  - **Subtasks: 0/1 checked.**\n"
        "  - [x] **P2.01** — proof\n"
    )
    _, ok, _, expected = check(sample)
    assert not ok and expected == (1, 2, 2, 3)
    updated, counts = write(sample)
    assert "**1/2 phases fully checked; 2/3 phase subtasks checked.**" in updated
    assert "- [ ] **Phase 1" in updated and "- [x] **Phase 2" in updated
    assert "**Subtasks: 1/2 checked.** Reference text retained." in updated
    assert write(updated)[0] == updated and check(updated)[1]
    for bad in (sample.replace("P1.02", "P1.01"), sample.replace("P2.01", "P1.03"),
                sample.replace("[ ] **P1.02", "[?] **P1.02")):
        try:
            derive(bad)
        except ValueError:
            pass
        else:
            raise AssertionError("invalid task accepted")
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
        if updated != text:
            path.write_text(updated, encoding="utf-8")
        print(render(counts))
        return
    counts, ok, actual, expected = check(text)
    print(render(counts))
    if not ok:
        print(f"derived views drift (header={actual}, derived={expected}); "
              "run python3 tools/plan_counts.py --write", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()

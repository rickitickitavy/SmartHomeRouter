#!/usr/bin/env python3
"""Inject task-only code edits HARD RULE on every user prompt."""

from __future__ import annotations

import json
import sys

CONTEXT = (
    "HARD RULE (all projects, UNVIOLATABLE): NEVER change code, config, script, "
    "or UI that is not straightly connected with the current human task and does "
    "not straightly influence that task. No drive-by refactors, tidy, sibling "
    "subsystem rewrites, or “while I’m here” fixes. Before each edit, confirm "
    "it is in scope; if unsure, ask — do not widen the diff. Mandatory companions "
    "from other hard rules for that same edit (version bump, UI sync) remain "
    "allowed. Questions still → answer only. Do not bypass this rule."
)


def main() -> int:
    try:
        json.load(sys.stdin)
    except Exception:
        pass
    print(
        json.dumps(
            {
                "continue": True,
                "additional_context": CONTEXT,
            }
        )
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

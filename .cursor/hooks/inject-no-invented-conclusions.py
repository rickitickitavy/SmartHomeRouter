#!/usr/bin/env python3
"""Inject no-invented-conclusions HARD RULE on every user prompt."""

from __future__ import annotations

import json
import sys

CONTEXT = (
    "HARD RULE (all projects, UNVIOLATABLE): NEVER invent causal conclusions "
    '("X caused Y", "root cause is Z", "that always breaks …") from inference alone. '
    "Before stating a cause or mechanism: (1) search the internet / official docs "
    "for that claim, and (2) check project evidence (logs, sdkconfig.h, code, git). "
    "If still unverified, say you do not know — do NOT present guesses as fact. "
    "Hypotheses must be labeled unverified. Do not bypass this rule."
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

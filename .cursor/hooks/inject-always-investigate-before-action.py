#!/usr/bin/env python3
"""Inject always-investigate-before-action HARD RULE on every user prompt."""

from __future__ import annotations

import json
import sys

CONTEXT = (
    "HARD RULE (all projects, UNVIOLATABLE): NEVER take an action only because "
    "something looks similar to a prior case, log, or guess. ALWAYS investigate "
    "with project evidence in this workspace (logs, code, configs, git) before "
    "fixes/config/reverts/disables; search official docs when the action depends "
    "on a causal claim. Do not skip investigation for urgency or resemblance. "
    "Questions still → answer only. Do not bypass this rule."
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

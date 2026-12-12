#!/usr/bin/env python3
"""Claude Code PreToolUse bridge for the DSH project guard.

The DSH `@deepseek-ai/dsh-hooks-claude-code` plugin runs this script for every
tool call. It maps the hook payload onto the same checks as
`.dsh/hooks/guard.py` and answers in Claude Code's `hookSpecificOutput` schema:

    {"hookSpecificOutput": {
       "hookEventName": "PreToolUse",
       "permissionDecision": "deny" | "ask",
       "permissionDecisionReason": "..."
    }}

Allow is signalled by exit 0 with no output (the bridge does not pre-approve on
"allow"). Any malformed input or internal error fails open, matching Cursor's
hook behavior for unrelated tools.
"""

from __future__ import annotations

import json
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import guard  # noqa: E402  (same directory)

EDIT_TOOLS = frozenset(
    {
        "write",
        "edit",
        "multi_edit",
        "str_replace_editor",
        "notebook_edit",
    }
)


def project_root(start: str) -> Path:
    """Nearest ancestor (or the start itself) that holds DSH fragile-zone data."""
    path = Path(start).expanduser()
    try:
        path = path.resolve()
    except OSError:
        return Path.cwd()
    for candidate in (path, *path.parents):
        if (candidate / ".dsh" / "fragile-zones.json").is_file():
            return candidate
        if (candidate / ".git").exists():
            return candidate
    return path


def extract_paths(tool_input: dict) -> list[str]:
    paths: list[str] = []
    for key in ("file_path", "path", "filePath", "target_notebook"):
        value = tool_input.get(key)
        if isinstance(value, str) and value.strip():
            paths.append(value)
    edits = tool_input.get("edits")
    if isinstance(edits, list):
        for edit in edits:
            if isinstance(edit, dict):
                for key in ("file_path", "path"):
                    value = edit.get(key)
                    if isinstance(value, str) and value.strip():
                        paths.append(value)
    return paths


def emit(decision: str, reason: str) -> None:
    payload = {
        "hookSpecificOutput": {
            "hookEventName": "PreToolUse",
            "permissionDecision": decision,
        }
    }
    if reason:
        payload["hookSpecificOutput"]["permissionDecisionReason"] = reason
    print(json.dumps(payload, ensure_ascii=False))


def main() -> int:
    try:
        raw = sys.stdin.read()
        payload = json.loads(raw) if raw.strip() else {}
        if not isinstance(payload, dict):
            return 0

        event = payload.get("hook_event_name") or "PreToolUse"
        if event != "PreToolUse":
            return 0

        tool_name = str(payload.get("tool_name") or "")
        tool_input = payload.get("tool_input") or payload.get("input") or {}
        if not isinstance(tool_input, dict):
            tool_input = {}

        cwd = (
            payload.get("cwd")
            or os.environ.get("CLAUDE_PROJECT_DIR")
            or os.getcwd()
        )
        root = project_root(str(cwd))
        guard.configure_root(str(root))

        if tool_name == "bash":
            command = str(tool_input.get("command") or "")
            result = guard.bash_decision(command, str(cwd))
        elif tool_name in EDIT_TOOLS:
            result = guard.edit_decision(extract_paths(tool_input))
        else:
            return 0

        permission = result.get("permission")
        if permission == "deny":
            emit("deny", result.get("message", ""))
        elif permission == "ask":
            emit("ask", result.get("message", ""))
        return 0
    except Exception:
        # Fail open: an unreadable payload must not brick every tool call.
        return 0


if __name__ == "__main__":
    raise SystemExit(main())

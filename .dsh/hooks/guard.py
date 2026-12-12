#!/usr/bin/env python3
"""Project guard for DeepSeek Harness (replaces the Cursor hooks).

Ported from:
  .cursor/hooks/block-master-develop-git.py
  .cursor/hooks/block-git-rollback.py
  .cursor/hooks/ask-before-firmware-upload.py
  .cursor/hooks/fragile-zones-guard.py

DSH has no project-level pre-tool hooks, so these checks are a mandatory
procedural gate: run this script before the guarded action and obey the result.

Usage:
  python3 .dsh/hooks/guard.py bash "<exact shell command>" [--cwd PATH]
  python3 .dsh/hooks/guard.py edit <path> [<path> ...]
  python3 .dsh/hooks/guard.py event [--cwd PATH]     # JSON event on stdin
  python3 .dsh/hooks/guard.py status

Exit codes: 0 allow, 2 deny, 3 ask, 1 usage/IO error.

`event` mode always exits 0 and prints a Cursor-compatible decision, so the
script can be reused by a future hook adapter without changes.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ZONES_PATH = ROOT / ".dsh" / "fragile-zones.json"
ALLOW_PATH = ROOT / ".dsh" / "fragile-zones.allow"

PROTECTED = frozenset({"master", "develop", "main"})


def configure_root(root: str | None) -> None:
    """Point zone/allow lookups at another project root (used by the CC bridge)."""
    global ROOT, ZONES_PATH, ALLOW_PATH
    if root is None:
        return
    ROOT = Path(root).expanduser().resolve()
    ZONES_PATH = ROOT / ".dsh" / "fragile-zones.json"
    ALLOW_PATH = ROOT / ".dsh" / "fragile-zones.allow"
EDIT_TOOL_NAMES = frozenset(
    {
        "Write",
        "write",
        "StrReplace",
        "str_replace",
        "Edit",
        "edit",
        "Delete",
        "delete",
        "EditNotebook",
        "MultiEdit",
        "multi_edit",
    }
)

EXIT_ALLOW = 0
EXIT_DENY = 2
EXIT_ASK = 3


# --------------------------------------------------------------------------
# Decisions
# --------------------------------------------------------------------------


def decision(permission: str, message: str = "") -> dict:
    payload: dict[str, str] = {"permission": permission}
    if message:
        payload["message"] = message
        payload["user_message"] = message
        payload["agent_message"] = message
    return payload


def emit(payload: dict, *, hook_mode: bool = False) -> int:
    print(json.dumps(payload, ensure_ascii=False))
    if hook_mode:
        return 0
    return {"allow": EXIT_ALLOW, "deny": EXIT_DENY, "ask": EXIT_ASK}[payload["permission"]]


# --------------------------------------------------------------------------
# Git checks (block-master-develop-git.py)
# --------------------------------------------------------------------------


def current_branch(cwd: str | None) -> str | None:
    try:
        result = subprocess.run(
            ["git", "rev-parse", "--abbrev-ref", "HEAD"],
            cwd=cwd or str(ROOT),
            capture_output=True,
            text=True,
            timeout=5,
            check=False,
        )
    except Exception:
        return None
    if result.returncode != 0:
        return None
    name = (result.stdout or "").strip()
    if not name or name == "HEAD":
        return None
    return name


def is_git_commit(command: str) -> bool:
    return bool(
        re.search(r"(?:^|[;&|]\s*|&&\s*)git(?:\s+-C\s+\S+)?\s+commit\b", command)
    )


def is_git_push(command: str) -> bool:
    return bool(
        re.search(r"(?:^|[;&|]\s*|&&\s*)git(?:\s+-C\s+\S+)?\s+push\b", command)
    )


def push_targets_protected(command: str) -> bool:
    for name in PROTECTED:
        if re.search(rf"(?:^|\s)(?:origin/)?{name}(?:\s|:|$)", command):
            return True
        if re.search(rf":(?:refs/heads/)?{name}\b", command):
            return True
    return False


def git_decision(command: str, cwd: str | None) -> dict:
    branch = current_branch(cwd)

    if is_git_commit(command) and branch in PROTECTED:
        return decision(
            "deny",
            f"Hard rule: never commit on `{branch}`. Create/switch to a feature "
            "branch first. This cannot be overridden.",
        )

    if is_git_push(command):
        if branch in PROTECTED:
            return decision(
                "deny",
                f"Hard rule: never push while on `{branch}`. Push from a feature "
                "branch only. This cannot be overridden.",
            )
        if push_targets_protected(command):
            return decision(
                "deny",
                "Hard rule: never push to master/develop/main. Push the feature "
                "branch and open a PR. This cannot be overridden.",
            )

    return decision("allow")


# --------------------------------------------------------------------------
# Rollback checks (block-git-rollback.py)
# --------------------------------------------------------------------------

GIT_PREFIX = r"(?:^|[;&|]\s*|&&\s*)git(?:\s+-C\s+\S+)?"


def rollback_reason(command: str) -> str | None:
    if re.search(rf"{GIT_PREFIX}\s+restore\b", command):
        return "git restore"
    if re.search(rf"{GIT_PREFIX}\s+reset\b", command):
        return "git reset"
    if re.search(rf"{GIT_PREFIX}\s+revert\b", command):
        return "git revert"
    if re.search(rf"{GIT_PREFIX}\s+clean\b", command):
        return "git clean"

    if re.search(
        rf"{GIT_PREFIX}\s+(?:checkout|switch)\b[^\n;|&]*?(?:--force|-f|--discard-changes)\b",
        command,
    ):
        return "git checkout/switch -f (discards changes)"

    if re.search(rf"{GIT_PREFIX}\s+checkout\b", command):
        if re.search(rf"{GIT_PREFIX}\s+checkout\b[^\n;|&]*?\s--\s+\S+", command):
            return "git checkout -- <paths> (path restore)"
        if re.search(
            rf"{GIT_PREFIX}\s+checkout\b[^\n;|&]*?(?:--patch|-p)\b", command
        ):
            return "git checkout -p (hunk restore)"

    if re.search(rf"{GIT_PREFIX}\s+switch\b", command):
        if re.search(
            rf"{GIT_PREFIX}\s+switch\b[^\n;|&]*?(?:--discard-changes|-f|--force)\b",
            command,
        ):
            return "git switch -f (discards changes)"

    return None


def rollback_decision(command: str) -> dict:
    reason = rollback_reason(command)
    if reason:
        return decision(
            "deny",
            "Hard rule: NEVER use git for rollback "
            f"({reason}). Edit files forward and commit; do not "
            "restore/reset/revert/clean or path-checkout. This cannot be "
            "overridden.",
        )
    return decision("allow")


# --------------------------------------------------------------------------
# Firmware upload checks (ask-before-firmware-upload.py)
# --------------------------------------------------------------------------


def is_firmware_upload(command: str) -> bool:
    cmd = command or ""
    if not cmd.strip():
        return False

    if re.search(r"\b(?:pio|platformio)\b", cmd):
        if re.search(
            r"(?:^|[;&|]\s*|&&\s*)(?:\S+\s+)*(?:-t|--target)\s+upload(?:fs)?\b", cmd
        ):
            return True
        if re.search(r"\brun\b.*\bupload(?:fs)?\b", cmd):
            return True

    if re.search(r"\besptool(?:\.py)?\b", cmd) and re.search(
        r"\b(?:write_flash|erase_flash|erase_region)\b", cmd
    ):
        return True

    if re.search(r"\bidf\.py\b", cmd) and re.search(r"\bflash\b", cmd):
        return True

    if re.search(r"\barduino-cli\b", cmd) and re.search(r"\bupload\b", cmd):
        return True

    return False


def upload_decision(command: str) -> dict:
    if not is_firmware_upload(command):
        return decision("allow")
    return decision(
        "ask",
        "Hard rule: ask before firmware upload. Approve only if you want this "
        "flash/upload to run on the device now.\n"
        f"Command: {command}",
    )


# --------------------------------------------------------------------------
# Fragile zones (fragile-zones-guard.py)
# --------------------------------------------------------------------------


def load_zones() -> list[dict]:
    if not ZONES_PATH.is_file():
        return []
    try:
        data = json.loads(ZONES_PATH.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return []
    return list(data.get("zones") or [])


def load_allows() -> set[str]:
    if not ALLOW_PATH.is_file():
        return set()
    allowed: set[str] = set()
    try:
        lines = ALLOW_PATH.read_text(encoding="utf-8").splitlines()
    except OSError:
        return set()
    for raw in lines:
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        allowed.add(line)
    return allowed


def resolve_hard_paths(zones: list[dict]) -> dict[str, str]:
    """Map relative hard path -> zone id (first owner wins for messaging)."""
    by_id = {zone.get("id"): zone for zone in zones if zone.get("id")}
    path_to_zone: dict[str, str] = {}

    def add_zone(zone_id: str, seen: set[str]) -> None:
        if zone_id in seen:
            return
        seen.add(zone_id)
        zone = by_id.get(zone_id)
        if zone is None:
            return
        for included in zone.get("includesZones") or []:
            add_zone(str(included), seen)
        for rel in zone.get("hardPaths") or []:
            path_to_zone.setdefault(str(rel).replace("\\", "/"), zone_id)

    for zone_id in by_id:
        add_zone(str(zone_id), set())
    return path_to_zone


def normalize_repo_path(raw: str | None) -> str | None:
    if not raw:
        return None
    text = str(raw).strip().replace("\\", "/")
    if not text:
        return None
    path = Path(text)
    try:
        if path.is_absolute():
            resolved = path.resolve()
            return str(resolved.relative_to(ROOT.resolve())).replace("\\", "/")
    except Exception:
        pass
    while text.startswith("./"):
        text = text[2:]
    prefix = str(ROOT.resolve()).replace("\\", "/").rstrip("/") + "/"
    if text.startswith(prefix):
        text = text[len(prefix) :]
    return text.lstrip("/")


def edit_decision(paths: list[str]) -> dict:
    path_to_zone = resolve_hard_paths(load_zones())
    allows = load_allows()

    for raw in paths:
        rel = normalize_repo_path(raw)
        if not rel:
            continue
        zone_id = path_to_zone.get(rel)
        if zone_id is None:
            continue
        if zone_id in allows or rel in allows:
            continue
        return decision(
            "deny",
            f"Fragile zone `{zone_id}` is frozen. Refusing edit to `{rel}`. "
            "Ask the human for approval, then add "
            f"`{zone_id}` or `{rel}` to .dsh/fragile-zones.allow "
            "(see docs/FRAGILE_ZONES.md).",
        )
    return decision("allow")


# --------------------------------------------------------------------------
# Combined checks
# --------------------------------------------------------------------------


def bash_decision(command: str, cwd: str | None) -> dict:
    command = command or ""
    if not command.strip():
        return decision("allow")

    for check in (
        lambda: rollback_decision(command),
        lambda: git_decision(command, cwd),
        lambda: upload_decision(command),
    ):
        result = check()
        if result["permission"] != "allow":
            return result
    return decision("allow")


def event_decision(payload: dict, cwd: str | None) -> dict:
    command = str(payload.get("command") or "")
    if command:
        return bash_decision(command, cwd or payload.get("cwd"))

    tool_input = payload.get("tool_input") or payload.get("input") or {}
    if not isinstance(tool_input, dict):
        tool_input = {}
    tool_name = str(payload.get("tool_name") or payload.get("toolName") or "")
    if tool_name and tool_name not in EDIT_TOOL_NAMES:
        return decision("allow")
    candidates = [
        tool_input.get("path"),
        tool_input.get("file_path"),
        tool_input.get("filePath"),
        tool_input.get("target_notebook"),
        payload.get("path"),
    ]
    paths = [
        normalize_repo_path(item if isinstance(item, str) else None)
        for item in candidates
    ]
    return edit_decision([p for p in paths if p])


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------


def read_stdin_json() -> dict:
    try:
        return json.load(sys.stdin)
    except Exception:
        return {}


def status() -> int:
    branch = current_branch(None)
    zones = load_zones()
    allows = load_allows()
    data = {
        "root": str(ROOT),
        "branch": branch,
        "protected_branch": branch in PROTECTED,
        "zones": [zone.get("id") for zone in zones],
        "allowed": sorted(allows),
        "zones_file": str(ZONES_PATH),
        "allow_file": str(ALLOW_PATH),
    }
    print(json.dumps(data, indent=2, ensure_ascii=False))
    return EXIT_ALLOW


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument(
        "--root",
        default=None,
        help="project root for .dsh/fragile-zones.* (default: this script's repo)",
    )
    sub = parser.add_subparsers(dest="mode", required=True)

    bash = sub.add_parser(
        "bash", parents=[common], help="check a shell command before running it"
    )
    bash.add_argument("command")
    bash.add_argument("--cwd", default=None)

    edit = sub.add_parser(
        "edit", parents=[common], help="check file paths before editing them"
    )
    edit.add_argument("paths", nargs="+")

    event = sub.add_parser(
        "event", parents=[common], help="Cursor-compatible JSON event on stdin"
    )
    event.add_argument("--cwd", default=None)

    sub.add_parser("status", parents=[common], help="show branch, zones and allow entries")

    args = parser.parse_args(argv)
    configure_root(args.root)

    if args.mode == "bash":
        return emit(bash_decision(args.command, args.cwd))
    if args.mode == "edit":
        return emit(edit_decision(args.paths))
    if args.mode == "event":
        return emit(event_decision(read_stdin_json(), args.cwd), hook_mode=True)
    if args.mode == "status":
        return status()
    parser.error(f"unknown mode {args.mode!r}")
    return 1


if __name__ == "__main__":
    raise SystemExit(main())

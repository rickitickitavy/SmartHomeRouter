# DSH hooks for this project

These scripts replace the Cursor hooks under `.cursor/hooks/`:

| Cursor hook | DSH equivalent |
|---|---|
| `block-master-develop-git.py` | `guard.py bash` (protected-branch check) |
| `block-git-rollback.py` | `guard.py bash` (rollback check) |
| `ask-before-firmware-upload.py` | `guard.py bash` (firmware upload check) |
| `fragile-zones-guard.py` | `guard.py edit` (fragile-zone check) |
| `inject-*.py` (`beforeSubmitPrompt`) | policies moved into `AGENTS.md` |

## Usage

```bash
# shell action
python3 .dsh/hooks/guard.py bash "git commit -m 'fix: thing'"
python3 .dsh/hooks/guard.py bash "pio run -e esp32-p4-host -t upload"

# file action
python3 .dsh/hooks/guard.py edit src/main.cpp data/index.html

# inspect branch / zones / allow entries
python3 .dsh/hooks/guard.py status
```

Exit codes:

- `0` — `{"permission":"allow"}`: proceed.
- `2` — `{"permission":"deny"}`: stop. Do not bypass with `git -C`, shell
  redirects, a different tool, or a rewritten command.
- `3` — `{"permission":"ask"}`: ask the human and wait for explicit approval of
  that exact action in the same turn.

The `bash` check accepts `--cwd PATH`; it defaults to the repository root.

## Event mode (future hook adapter)

`guard.py event` reads a Cursor-style JSON object from stdin and writes a
Cursor-compatible decision. It always exits `0`, like a real hook:

```bash
printf '%s' '{"command":"git push origin master"}' \
  | python3 .dsh/hooks/guard.py event
```

| Payload | Check |
|---|---|
| `{"command": "..."}` | combined `bash` check |
| `{"tool_name": "Write", "tool_input": {"path": "..."}}` | fragile-zone check |
| unknown payload / unreadable JSON | allow (fail-open, as Cursor hooks did) |

This mode exists so a future DSH hook plugin can reuse the same logic without a
rewrite.

## Automatic bridge (installed)

The DSH profile now mounts `@deepseek-ai/dsh-hooks-claude-code`:

| Piece | Location |
|---|---|
| Profile patch row | `~/.dsh/profiles/dsh-tui/cordis.patch.yml` |
| Bridge config (Claude Code format) | `.dsh/claude-hooks.json` |
| Hook command | `python3 ${CLAUDE_PROJECT_DIR}/.dsh/hooks/claude_hook.py` |
| Envelopes | `PreToolUse` for `bash`, `write`, `edit` |

The bridge answers with Claude Code's `hookSpecificOutput.permissionDecision`
(`deny` or `ask`); allow is exit 0 with no output. It runs the same checks as
`guard.py`.

The plugin is **process-level**: it reads `configPath` once at DSH startup, so
**restart DSH** after changing the profile or hook config. Until the restarted
session loads the bridge — and in any project without the bridge config — keep
running the manual guard. `AGENTS.md` makes that mandatory; the bridge is an
enforcement layer, not a replacement for the instructions.

## Implementation notes

- Root is resolved from the script location: `.dsh/hooks/guard.py` →
  repository root (`parents[2]`), so it works from any cwd. `--root` overrides
  it (the Claude Code bridge passes the session project root).
- Zones: `.dsh/fragile-zones.json`; temporary approvals:
  `.dsh/fragile-zones.allow`.
- Regexes are ported unchanged from the Cursor scripts, including `git -C`
  handling and protected push refspecs.
- Missing or unreadable zone/allow files fail open (no zones), matching the
  Cursor guard's behavior for unrelated tools.
- `claude_hook.py` strips the payload to the tool name/args, maps `bash` to the
  command checks and `write`/`edit` to the fragile-zone check, and fails open
  on malformed input.

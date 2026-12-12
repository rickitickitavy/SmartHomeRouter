# DeepSeek Harness project configuration

This directory is the DSH-native conversion of the project's Cursor AI setup
(`.cursor/`). Cursor files are kept unchanged for collaborators who still use
Cursor; keep the two copies in sync when a shared rule changes.

## What DSH loads automatically

| Path | Loaded as | Notes |
|---|---|---|
| `AGENTS.md` (repo root) | Project instructions | Replaces `.cursor/rules/*.mdc`; loaded every session. |
| `.dsh/skills/<name>/SKILL.md` | Project skills | `all-projects`, `web-ui`, `zigbee-ap-mode`, `project-guards`. |
| `.agents/skills/<name>/SKILL.md` | Project skills (shared root) | OpenSpec 2.3 skills installed by `openspec init --tools dsh`. |
| `.dsh/hooks/guard.py` | Manual guard | Replaces Cursor hooks; run before guarded actions (see below). |

DSH also scans user-global `~/.dsh/skills` and `~/.agents/skills`, but this
conversion deliberately stays project-local.

## Cursor → DSH mapping

| Cursor asset | DSH equivalent | Status |
|---|---|---|
| `.cursor/rules/all-projects-hard.mdc` and 17 other rules (`alwaysApply: true`) | `AGENTS.md` sections 1–10 | Converted; all rules were always-on in Cursor, so they are always-on here. |
| `.cursor/hooks/block-master-develop-git.py` | `.dsh/hooks/guard.py bash` protected-branch check | Ported; automatic via bridge. |
| `.cursor/hooks/block-git-rollback.py` | `.dsh/hooks/guard.py bash` rollback check | Ported; automatic via bridge. |
| `.cursor/hooks/ask-before-firmware-upload.py` | `.dsh/hooks/guard.py bash` upload check (`ask`) | Ported; automatic via bridge. |
| `.cursor/hooks/fragile-zones-guard.py` | `.dsh/hooks/guard.py edit` fragile-zone check | Ported; automatic via bridge. |
| `.cursor/hooks/inject-*.py` (`beforeSubmitPrompt`) | `AGENTS.md` hard-rule text | No runtime injection needed: `AGENTS.md` is always present. |
| `.cursor/hooks.json` | `AGENTS.md` “Guard checks” table + `.dsh/claude-hooks.json` + `.dsh/hooks/README.md` | Rewired to the guard, with automatic execution through the profile bridge. |
| `.cursor/hooks/gate-behavior-change-edits.md` | `AGENTS.md` §2 (no unilateral behavior) + `project-guards` skill | Documentation-only gate in Cursor; now in instructions. |
| `.cursor/skills/all-projects/SKILL.md` | `.dsh/skills/all-projects/SKILL.md` | Ported, hook references updated. |
| `.cursor/skills/web-ui/SKILL.md` | `.dsh/skills/web-ui/SKILL.md` | Copied unchanged. |
| `.cursor/skills/zigbee-ap-mode/SKILL.md` | `.dsh/skills/zigbee-ap-mode/SKILL.md` | Copied unchanged. |
| `.cursor/skills/openspec-*/SKILL.md` | `.agents/skills/openspec-*` (OpenSpec 2.3) | Replaced by newer generated skills; Cursor copies remain for Cursor. |
| `.cursor/commands/opsx-*.md` | `openspec-*` skills | OpenSpec 2.0+ installs skills instead of command files. |
| `.cursor/fragile-zones.json` / `.allow` | `.dsh/fragile-zones.json` / `.allow` | Copied; keep in sync. |
| `.cursor/fragile-zones.allow.example` | `.dsh/fragile-zones.allow.example` | Copied. |
| `.cursor/README.md` | `.dsh/README.md` (this file) + `.dsh/hooks/README.md` | Split by audience. |

No Cursor MCP server config, environment file, or other settings existed in
`.cursor/`, so nothing else needed conversion.

## Guard usage

The profile bridge runs these checks automatically after a DSH restart. The
manual form remains the fallback, and the way to inspect a decision:

```bash
python3 .dsh/hooks/guard.py bash "<exact command>"   # git, upload, rollback
python3 .dsh/hooks/guard.py edit <path> [...]        # file edits
python3 .dsh/hooks/guard.py status                   # branch/zones/allow
```

Exit `0` allow, `2` deny, `3` ask. See `.dsh/hooks/README.md` for the full
contract and event mode.

## Maintenance

- **Rules**: edit `AGENTS.md` first, then mirror the behavior in
  `.cursor/rules/*.mdc` if Cursor users are affected. All Cursor rules were
  `alwaysApply: true`, so no glob scoping is lost.
- **Fragile zones**: update `.dsh/fragile-zones.json` and
  `.cursor/fragile-zones.json` together; same for the allow files.
- **Skills**: `.dsh/skills/` is the DSH source. OpenSpec regenerates
  `.agents/skills/` — do not hand-edit those.
- **Verification**: `python3 .dsh/hooks/guard.py status`, then start a new DSH
  session and confirm `AGENTS.md` and the four skills are listed.

## Automatic hook bridge

`@deepseek-ai/dsh-hooks-claude-code@0.2.2-rc.5` is installed in the `dsh-tui`
profile and mounted by `~/.dsh/profiles/dsh-tui/cordis.patch.yml`:

- config: `.dsh/claude-hooks.json` (Claude Code hook format)
- command: `python3 ${CLAUDE_PROJECT_DIR}/.dsh/hooks/claude_hook.py`
- event: `PreToolUse` for `bash`, `write`, and `edit`
- decisions: `deny` / `ask` from the same checks as `.dsh/hooks/guard.py`

The plugin is process-level: it reads `configPath` once at DSH startup, so
**restart DSH** after profile edits. Until the restarted session loads the
bridge, the manual guard in `AGENTS.md` is the enforcement path.

Scope note: `configPath` is absolute to this repository and the command relies
on `${CLAUDE_PROJECT_DIR}`. Sessions opened in a project without this bridge
config log a failing hook and fail open; use the manual guard there, or add a
bridge config for that project.

The profile install also added the plugin's runtime peers (`dsh-llm`,
`dsh-hook-protocol`, `cordis`, `dsh-error`) to the profile dependencies.

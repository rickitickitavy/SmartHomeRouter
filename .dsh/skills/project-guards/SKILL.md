---
name: project-guards
description: >-
  Use before guarded actions in this repo: git commit/push or any rollback,
  firmware upload/flash, and any edit to a fragile zone. Runs the DSH guard
  that replaces the old Cursor hooks and explains the approval flow.
---

# Project guards (DSH)

DSH has no project-level pre-tool hooks, so this skill is the mandatory
operational gate that replaces Cursor's `beforeShellExecution`, `preToolUse`,
and `beforeSubmitPrompt` hooks. The always-on rules are in `AGENTS.md`.

> The `dsh-tui` profile now mounts `@deepseek-ai/dsh-hooks-claude-code`, which
> runs this check automatically for `bash`/`write`/`edit` after DSH restarts.
> Until then, and whenever the bridge is not active, run the guard yourself as
> described below.

## Run the guard first

```bash
# before git commit / push / any rollback / any firmware upload
python3 .dsh/hooks/guard.py bash "<exact command>"
echo $?

# before creating, editing, or deleting files
python3 .dsh/hooks/guard.py edit <path> [<path> ...]
echo $?
```

Decisions:

| Exit | JSON | Action |
|---|---|---|
| 0 | `{"permission":"allow"}` | proceed |
| 2 | `{"permission":"deny"}` | stop; report the reason; do not work around |
| 3 | `{"permission":"ask"}` | ask the human for that exact action and wait |

Do not pass a shortened command to the guard and then run a different one.
Quote the command exactly. `--cwd` defaults to the repo root.

One-off Cursor-style JSON events also work:

```bash
printf '%s' '{"command":"git commit -m x"}' | python3 .dsh/hooks/guard.py event
```

## What is checked

- **Protected branches** — `git commit` on `master` / `develop` / `main`, and
  `git push` while on them or to a refspec naming them, is denied. Create a
  feature branch instead.
- **Rollback** — `git restore`, `reset`, `revert`, `clean`, path-form
  `checkout -- <paths>`, `checkout -p`, `checkout/switch -f` are denied. Edit
  forward and commit.
- **Firmware upload** — `pio`/`platformio` upload/uploadfs, `esptool`
  write/erase flash, `idf.py flash`, `arduino-cli upload` return `ask`. Builds
  are allowed.
- **Fragile zones** — hard-frozen paths are denied unless the zone id or path is
  listed in `.dsh/fragile-zones.allow`. The list is in
  `.dsh/fragile-zones.json`; the policy is in `docs/FRAGILE_ZONES.md`.

## Fragile-zone approval

1. Stop before editing. Name the zone id and why it is involved.
2. Wait for explicit human approval that names the zone id (for example
   `I approve fragile zone slave-spi-ota`).
3. Only when the human tells you to, add the zone id or path to
   `.dsh/fragile-zones.allow`. Never widen that file on your own.
4. Re-run the guard edit check and proceed within the approved scope.
5. Remove the temporary allow entry when the approved work is finished, unless
   the human said to keep it.

## Current state

The `allow` file currently lists `smtp-send`, `firmware-update-process`, and
`slave-spi-ota` from a 2026-11-26 approval. Re-check before assuming a zone is
still open: `python3 .dsh/hooks/guard.py status`.

## Limits

The profile bridge enforces this only after a DSH restart. In a session without
the bridge, the guard is advisory: it protects actions only when it is run.
Never skip it to save a step.

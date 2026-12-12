# Zigbee2MQTT gateway — DeepSeek Harness project instructions

This file is the DSH-native conversion of `.cursor/rules/*.mdc`, the Cursor
`beforeSubmitPrompt` policy injectors, and the Cursor hook policies. DSH loads
`AGENTS.md` automatically for sessions in this workspace.

- Source of truth for DSH: this file, `.dsh/`, and `.agents/skills/` (OpenSpec).
- `.cursor/` is kept unchanged for collaborators who still use Cursor. When a
  shared rule changes, update both copies.
- A profile-level Claude Code hooks bridge
  (`@deepseek-ai/dsh-hooks-claude-code`) runs the DSH guard automatically
  before `bash`, `write`, and `edit` tool calls once DSH restarts with the
  mounted profile (`~/.dsh/profiles/dsh-tui/cordis.patch.yml`). Until the
  bridge is active in a session, and whenever it is unavailable, the checks are
  mandatory procedural gates: see
  [Guard checks](#guard-checks-replaces-cursor-hooks) below. Run them yourself
  before the guarded action and obey the result.

---

## Guard checks (replaces Cursor hooks)

The installed DSH hooks bridge normally runs these checks automatically (after
a DSH restart; see [`.dsh/README.md`](.dsh/README.md)). Also run the guard
**before** the action it protects whenever the bridge is not active — for
example in a new session before the bridge loads, in another project that has
no bridge config, or when in doubt. Do not skip checks because the action looks
obviously safe.

| Before you… | Run |
|---|---|
| `git commit`, `git push`, any rollback command | `python3 .dsh/hooks/guard.py bash "<exact command>"` |
| `pio`/`platformio` upload, `esptool` write/erase, `idf.py flash`, `arduino-cli upload` | `python3 .dsh/hooks/guard.py bash "<exact command>"` |
| Editing/creating/deleting any file | `python3 .dsh/hooks/guard.py edit <path> [<path>…]` |

Interpretation:

- Exit `0`, `{"permission":"allow"}` → proceed.
- Exit `2`, `{"permission":"deny"}` → **stop**. Do not work around it (no shell
  redirects, no alternate tool, no `git -C`, no Python rewrite). Report the
  reason to the human.
- Exit `3`, `{"permission":"ask"}` → ask the human and wait for an explicit
  approval of that exact action in the same turn.

The guard reads `.dsh/fragile-zones.json` and `.dsh/fragile-zones.allow`.
A full explanation and the Cursor→DSH mapping are in [`.dsh/README.md`](.dsh/README.md).

---

## 1. Questions vs tasks (hard interaction contract)

- If the human asks **any question** (why, how, status, “does it work?”), you
  MUST only answer — no edits, no tool side effects, no restores, no git
  mutations. Never perform an action as a reaction to a question.
- An explicit task (“do X”, “fix Y”, “create Z”) allows action only within that
  request.
- When unsure whether a message is a question or a task, treat it as a question
  and answer only.
- NEVER restore a whole file without asking the human first.

## 2. Never invent or replace behavior (no unilateral change)

NEVER invent, reinterpret, replace, or “fix away” **product behavior on your own
authority** when the human did not ask for that change.

Stop, propose options, describe trade-offs, ask, and wait — only when **you**
would:

- Change behavior the human already described to something else they did not
  request.
- Pick a product-rule side they have not chosen (triggers, value-must-change vs
  rising-edge, re-fire, retry semantics, and similar).
- Add or redefine product semantics they never asked for.
- Resolve a conflict between your diagnosis and a human-stated rule by
  implementing your side; surface the conflict instead.

No extra “approve the behavior” step is needed when the human already directed
the change in this conversation: `/openspec-propose`-style requests, “write the
proposal”, “add X”, “fix Y”, “do this in the current change”, OpenSpec deltas
that encode their stated requirements, and clarifications they already answered.
Asking again for approval of their own request is wrong.

This rule does **not** block restoring behavior that already matches what the
human described, pure bugs with no product-rule ambiguity (when the intended
behavior is explicit), or formatting/renames with no semantic change.

## 3. Evidence before action (HARD, UNVIOLATABLE)

### 3.1 Always investigate before acting

**Forbidden**

- Taking any fix, config change, revert, disable, refactor, or other action only
  because a symptom, log line, name, or prior case **looks similar**.
- Pattern-matching (“this looks like X → do Y”) without checking **this** tree’s
  evidence for **this** request.
- Skipping investigation because the human is angry, urgent, or the fix “seems
  obvious”.

**Required before action**

1. Investigate with project evidence: logs, code paths, configs (`sdkconfig.h` /
   built artifacts when relevant), git history, and related docs in **this**
   workspace.
2. When the action depends on a causal claim or external mechanism, also search
   official docs/issues (same bar as 3.2).
3. Only then implement what the evidence supports — or say you do not know and
   ask.

Allowed without a full re-investigation: purely mechanical steps the human
already named specifically (“bump this macro to 5.0.27”, “add this exact bullet
to that rule file”), and continuing an investigation that already produced cited
evidence in **this** conversation for the same fault.

### 3.2 Never invent conclusions

NEVER invent, guess, or assert a **causal conclusion** (“X caused Y”, “root cause
is Z”, “that always breaks …”) from inference alone.

**Required before any causal claim**

1. Search the internet (official docs, ESP-IDF / PlatformIO / chip errata,
   issues, datasheets).
2. Check project evidence (logs, built `sdkconfig.h`, code paths, git history).
3. If still unverified → say you do **not** know and ask. Do not fill the gap
   with a confident story.

**Forbidden:** presenting speculation as fact; upgrading a guess into “always” /
“root cause” without cited evidence; blaming a change for a failure without
proof from search + project evidence.

**Allowed:** hypotheses explicitly labeled unverified; reporting what logs/code
show, without inventing why, until verified.

### 3.3 Task-only changes

NEVER change code, config, script, or UI that is **not straightly connected**
with the current human task **and** does **not straightly influence** that task.

**Forbidden:** drive-by refactors, renames, tidy, “while I’m here” fixes, adjacent
cleanups; expanding scope to sibling paths, sibling algorithms, or
“related-looking” modules the human did not name; restoring or rewriting a
second subsystem because the first one was touched (for example changing
master/host apply when the task was SPI-only, or the reverse).

**Required**

1. Before each edit, ask: does this change straightly connect to the stated
   task, or straightly influence the outcome the human asked for?
2. If no → do not edit it. Leave it alone even if it looks wrong or slow.
3. If unsure whether something is in scope → ask; do not widen the diff.

Allowed (still task-scoped): edits the human explicitly named or that are
required for the named outcome; mandatory companions already required by other
hard rules for that same edit (firmware build bump, operator/simple-user UI
sync); purely mechanical steps already specified.

## 4. Git safety

- NEVER run `git commit` or `git push` while HEAD is `master`, `develop`, or
  `main`. This applies **even if the human explicitly asks** to commit or push
  on the current protected branch.
- NEVER push a refspec that updates those branches (`origin master`,
  `HEAD:master`, `:develop`, and similar).
- If a commit is needed while on a protected branch: create/switch to a feature
  branch first, tell the human the branch name, commit there, and push that
  branch only. Open a PR for protected-branch changes.
- NEVER use git for rollback: `git restore`, `git reset`, `git revert`,
  `git clean`, path-form `git checkout -- <paths>`, `git checkout -p`, or
  `git checkout/switch -f/--force/--discard-changes`. Edit files forward and
  commit instead. Do not use shell redirects or alternate tools to bypass this.
- Guard: `python3 .dsh/hooks/guard.py bash "<git command>"` denies the above.

## 5. Firmware uploads and versions

### 5.1 Ask before any upload or flash

NEVER flash or upload firmware to a device without an **explicit human approval
for that upload** in the same turn.

Applies to:

- `pio` / `platformio` `-t upload`, `--target upload`, `uploadfs`
- `esptool` / `esptool.py` `write_flash` / `erase_flash` / `erase_region`
- `idf.py flash`
- `arduino-cli upload`

Build-only (`pio run` without an upload target) is allowed without asking. Even
if the human said “fix it” or “flash it” earlier, obtain a clear go-ahead before
the upload command runs. Guard: `guard.py bash "<upload command>"` returns
`ask`.

### 5.2 Split firmware identity

Firmware identity is split: `FIRMWARE_VERSION_HOST` and `FIRMWARE_VERSION_SLAVE`
(`MAJOR.MINOR.BUILD`, with a chip prefix in this tree) in `include/Defines.h`.
Do not re-unify them into one shared bump for both chips.

### 5.3 Version bump rules

- Every new OpenSpec proposal (`openspec-propose` skill, formerly
  `/opsx-propose`) MUST increase the **host** firmware version **build number**
  (third component) in `FIRMWARE_VERSION_HOST` during propose, before artifacts
  are finished — not during apply.
- Bump `FIRMWARE_VERSION_SLAVE` during propose **only** if the proposed change’s
  implementation will touch slave-side source; otherwise leave slave intact.
- EACH TIME you update project **host or shared** source code because the human
  asked you to (implement, fix, change behavior), increase
  `FIRMWARE_VERSION_HOST` **build** by 1 in the same request (for example
  `P4-5.0.144` → `P4-5.0.145`). Do not bump major or minor. An
  `openspec-apply-change` that writes host/shared source counts as a host bump
  even if propose already bumped host.
- EACH TIME you update project **slave** source code because the human asked you
  to, increase `FIRMWARE_VERSION_SLAVE` **build** by 1 in the same request. If
  the request did not change slave sources, leave slave intact.
- Skip version bumps only when the repo has no firmware version macros, or when
  the request edits only rules, skills, docs, or OpenSpec planning with no source
  change.

## 6. Fragile zones (hardest freeze)

Read and obey `docs/FRAGILE_ZONES.md`. The machine-readable list is
`.dsh/fragile-zones.json`; temporary approvals are `.dsh/fragile-zones.allow`.

Before any edit, if the task would change a **hard-frozen** path or clearly
alter an **influence** path for zones `slave-spi-ota`,
`firmware-update-process`, or `smtp-send`:

1. **STOP.** Do not edit, refactor, “quick fix”, or drive-by tidy those areas.
2. Tell the human which zone id is involved and why.
3. Wait for explicit approval that names the zone id (example:
   `I approve fragile zone slave-spi-ota`).
4. Only after approval, the human (or the human instructing you) may add the
   zone id or path to `.dsh/fragile-zones.allow`. Do **not** create or widen that
   allow file yourself unless the human explicitly told you to in the same turn.
5. A guard check denies hard-frozen path edits without an allow entry. Do not
   bypass it with shell redirects or another tool.

Zone scope:

- `slave-spi-ota` — SPI begin/chunk/end, ACK/retry/timeouts, slave apply drain.
- `firmware-update-process` — whole joined update (HTTP stage → slave SPI → host
  apply → reboot), includes `slave-spi-ota`.
- `smtp-send` — host lazy SMTP worker (CPU1/priority/mutex); PSRAM queue;
  `async_tcp` on CPU0; no core-WDT disable around TLS.

ADRs 0008 / 0003 / 0011 explain design; they do **not** lift this freeze.

## 7. Firmware upload gauge (HARD FREEZE, lab-proven 2026-12-07)

Do not bypass, “improve”, or reverse these contracts.

### Frozen UI (`data/index.html` `uploadFirmware`)

1. Upload-to-master bar = `xhr.upload.onprogress` only.
2. `firmwareHttpUploadActive` blocks `/api/update/status` from overwriting that
   bar during `POST /update`.
3. On HTTP 200: set the bar to 100%, then start the status poll for
   **slave/host apply** gauges only.
4. Do not drive the upload bar from server `uploadPercent` /
   `noteHttpBodyReceived` during the POST.

### Frozen host staging (`src/idf_host/HostFirmwareUpload.cpp`)

1. The multipart body MUST **stream** `httpd_req_recv` →
   `FIRMWARE_OTA.writeStaging` (Arduino `handleOtaUpload` pacing).
2. Do not restore absorb-entire-body-into-PSRAM-then-LittleFS for `/update`
   (that made the gauge fill too fast).
3. The async upload worker + LED3 hold around the body path may remain; they must
   not change the stream/gauge contracts above.

**Forbidden:** removing `xhr.upload.onprogress` / `firmwareHttpUploadActive`;
PSRAM-full-body absorb as the `/update` primary path; replacing this gauge with
status-JSON-only progress during POST; drive-by refactors of the frozen
`uploadFirmware` / stream staging paths.

**Allowed:** slave/host apply gauges from status **after** HTTP 200; an explicit
human override naming this freeze (`I approve changing
firmware-upload-xhr-progress`).

## 8. Product behavior defaults

### 8.1 All device kinds

When the human talks about Zigbee (or mixed) devices missing commands,
group/automation bursts, delivery, retries, pacing, or “not all devices received
the command”:

- Default scope is **ALL device kinds** (On/Off, covering, write-attr, cluster
  commands, multi-endpoint / multi-channel, and any other command path in the
  same radio/control stack) — not only On/Off switchers.
- NEVER propose, design, or implement a fix that applies **only** to On/Off (or
  any other single kind) unless the human **explicitly** says to limit the change
  to that kind.
- Examples of group/channel talk (“4 relays”, “4 channels of the same device”)
  are still **all kinds** unless they name a kind restriction.
- Do not offer “On/Off-only” options as the default path; if a kind-limited
  option exists, label it clearly as scoped and only use it after an explicit
  human choice.

### 8.2 Operator and simple-user UI stay in sync

Operator / base console live view is primarily `data/index.html`; simple-user
consoles are `data/user.html`; shared styles are often in `data/css/all.css`.

When fixing or changing console widget / binding / live-value / gauge /
connection / device-control display behavior:

- ALWAYS apply the same behavioral fix to **both** the operator page and the
  simple-user page unless the human **explicitly** scopes the change to one page.
- NEVER leave a fix only in `index.html` (or only in `user.html`) when the same
  rendering or live-value path exists on the other page.
- Before calling a console UI fix done, verify the matching helper/path on the
  other page (reportable param resolution, measurement formatting, gauge styles,
  connection overlay, and similar).
- Shared CSS in `data/css/all.css` that both pages use MUST stay consistent with
  both pages’ markup/classes.

### 8.3 Global settings export includes every feature

When adding or changing a **feature that has persisted configuration** (stores,
registries, lists, credentials, layouts, scenes, and similar), that config MUST be
included in the **global / common settings export and restore** path
(`GET /api/settings/export`, `POST /api/settings/restore`, Maintenance →
Export/Restore settings) **unless the human explicitly excludes it**.

Required:

1. Add the feature’s slice to settings **export** (same JSON shape the feature’s
   own store export uses when practical).
2. On settings **restore**, when that slice is present in the file, apply it with
   the same replace/merge semantics already used for peer entities (consoles,
   automations, cameras, …) unless the human specifies otherwise.
3. Update Maintenance Settings card hint / restore confirm copy so operators see
   the feature is included.
4. Document the exclusion in code comments and specs **only when** the human
   explicitly said to omit the feature (for example Wi-Fi).

Forbidden: shipping a new persisted feature store while leaving it out of global
export/restore by default; assuming “Maintenance already has a dedicated card”
means global export can skip the feature.

Allowed exclusions already in the product: Wi-Fi credentials / join settings
(never in export); other groups the human named as excluded.

If unsure whether something is “config”, treat durable operator data the UI can
edit as in-scope and ask only when product semantics conflict.

### 8.4 No pre-add of new entities

ALWAYS add a **new** entity to a list, collection, store, dropdown, cache, table,
or any other place **ONLY after the first successful Save**.

Why: if Add/create persists (or injects) the entity before Save, Cancel is not
enough — a page reload still shows the orphan, and the user cannot remove it via
Cancel.

Required pattern:

1. **Add** opens an editor with local/in-memory state only (empty name/defaults
   as designed).
2. **Cancel** discards that state. No create, no delete-of-placeholder, no list
   row.
3. **Save** is the first API/store write that inserts the entity; then refresh
   lists from the server/store.
4. Do not auto-generate placeholder names (`rule-1`, `Console`, etc.) just to
   create early.
5. Do not inject the unsaved name into other pickers, caches, or sibling
   dropdowns.

Forbidden: `Add → POST/create in store → open editor → Cancel/reload leaves
orphan in collection`.

### 8.5 New entity properties must survive the full life cycle

After adding any property to a persisted entity, you MUST follow its full life
cycle before saying it is added. Persistence alone is not enough.

**Persistence**

1. Single-item save and read — create/update one entity, persist, load that same
   entity back; the property round-trips.
2. List operations — list APIs, dumps, pull/replace, import/export, and any bulk
   sync keep the property (including after reboot or replacing the list from
   another source).

**UI (required)** — trace the property through every screen that shows that
entity, not only the place you just edited:

- Tables / lists — every visual table or list row (main entity table,
  search/found table, and any other list of the same entity).
- Dialogs — add, edit, settings, confirm, and any other dialog that opens that
  entity (readonly or editable as the design requires).
- Reload — after save and after reboot, those same tables and dialogs still show
  the stored value, not a blank/default.

Do not claim the property is added if any table or dialog omits it, or if the UI
shows a default after a correct save. Fix the gaps first.

**Readonly vs runtime (never confuse these)**

- **Readonly** means the operator cannot edit the value in the UI. It does not
  mean skip save, skip list/sync, skip SPI dump, or omit the field from JSON.
  IEEE, classified device type, and every other non-runtime attribute MUST still
  persist and reload after reboot.
- **Runtime-only** fields (RSSI, online/liveness, in-flight LED, last packet
  time, and similar live radio/link state) MUST NOT be stored as settings.
- After adding an entity field, ask: is it settings identity or live telemetry?
  If it is not telemetry, it MUST round-trip through save, list/sync (including
  host↔slave device dump), reboot, tables, and dialogs — even when the dialog
  marks it readonly.

## 9. Web UI conventions

Applies when writing or changing any web UI.

- **Recycle-bin remove buttons** — when a screen has many remove/delete controls
  (table rows, list rows, action rows, parameter rows), NEVER use text buttons
  labeled Remove/Delete/Remove row. ALWAYS use a small recycle-bin icon button
  (for example 🗑 with `.console-widget-delete-btn` or an equivalent compact icon
  button). Keep a confirm dialog before deleting persisted entities. A text
  Delete/Remove on a single primary dialog action (one footer button for the
  whole entity) is allowed when it is not a repeated per-row control.
- **Enabled controls are not gray** — NEVER gray any input, select, textarea, or
  button that is enabled and editable. Gray/muted/chrome-idle fills and muted
  text are reserved for `:disabled` / `.is-disabled` / `.is-busy` and
  `readonly` / `:read-only` controls only. Enabled controls use normal
  interactive colors (`--surface`, `--text`, `--border`, `--accent`). Style
  `textarea` the same as enabled text inputs — never leave browser-default gray
  fills on enabled textareas.
- **Checkbox click target is the square only** — a checkbox MUST toggle only
  when the operator clicks the checkbox square itself. Do not wrap the checkbox
  and its caption in a `<label>` (or otherwise bind caption clicks to the
  input). Checkboxes align **left** unless a layout explicitly asks otherwise;
  prefer `.field-check`. Do not put a lone checkbox as a stretched child of a
  column `.field` (browsers center the square in the full-width control).
- **Confirm before delete** — ask the human for confirmation before deleting any
  entity.
- **Button width** — never make a button the full page width or stretch it
  across its container. Use a mindful width (content plus comfortable padding).
- **Dialog dismissal** — always close a dialog when the user clicks outside it
  (on the overlay).
- **Unsaved dialog data** — always check whether the user changed data in a
  dialog. If they did, ask before closing without saving.

The `web-ui` skill in `.dsh/skills/web-ui/SKILL.md` carries the same conventions
with examples.

## 10. Build and tooling config discipline

NEVER edit build or tooling config files unless the human **explicitly** asked
for that file/kind of change, or there is a **proven** product failure that can
only be fixed there.

Do not touch without explicit ask / proven need:

- `platformio.ini` (including `monitor_speed`, `upload_speed`, env flags)
- `sdkconfig*`, `sdkconfig.defaults*`, `*_idf_defaults`
- Sticky / generated build sdkconfigs under `.pio/build/**`
- Other board/partition/cmake defaults the human did not name

Changing baud, SPIRAM, sockets, or flash options in those files because you
“think it helps” is forbidden.

**“Serial speed” / “UART baud” means port initialization in code.** When the
human says set Serial / UART / console speed (for example 921600):

- Change **code** port init only: `Serial.begin(...)`, `Serial0.begin(...)`, or
  the shared `SERIAL_CONSOLE_BAUD` (or equivalent) used at begin.
- Do NOT change `platformio.ini` `monitor_speed` or
  `CONFIG_ESP_CONSOLE_UART_BAUDRATE` / sdkconfig console baud unless the human
  explicitly names monitor/sdkconfig.

Allowed: edit those configs when the human names them, or after you showed
evidence the bug is only fixable there and the human approved that approach.

## 11. OpenSpec workflow in DSH

The OpenSpec skills are installed in `.agents/skills/` and are visible to DSH as
`openspec`, `openspec-propose`, `openspec-explore`, `openspec-apply-change`,
`openspec-update-change`, `openspec-sync-specs`, and
`openspec-archive-change`.

- Old Cursor commands map to skills: `/opsx-propose` → `openspec-propose`,
  `/opsx-explore` → `openspec-explore`, `/opsx-apply` →
  `openspec-apply-change`, `/opsx-update` → `openspec-update-change`,
  `/opsx-sync` → `openspec-sync-specs`, `/opsx-archive` →
  `openspec-archive-change`.
- Planning boundary: propose/explore/update create planning artifacts only. Do
  not start implementation in the same response; wait for a new human request,
  then use the apply skill.
- Every new proposal bumps `FIRMWARE_VERSION_HOST` build in `include/Defines.h`
  as described in 5.3, and bumps slave only if slave source will change.
- Keep `.cursor/commands/opsx-*.md` for Cursor; DSH does not need them.

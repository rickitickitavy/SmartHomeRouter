# Design

## Context

See `proposal.md` — Why. The current UI is the pre-Atlas console plus an **append-only**
Atlas layer:

- `data/index.html` on branch `master` (`33c0455`, the pre-Atlas tree) is 27,122 lines; current is 29,853. `data/user.html`
  grew from 5,547 to 6,944. `data/css/all.css` grew from 5,904 to 8,993 lines and
  `git diff master -- data/css/all.css` is **3,089 insertions / 0 deletions**, so
  original CSS lines 1–5904 are byte-identical and every Atlas rule lives in 5905–8993,
  gated by `html[data-ui="atlas"]` (hard-coded on `<html>` in both pages).
- The Atlas JavaScript is appended after the legacy scripts. Two layers matter:
  the shell/overview/palette/table layer (index only), and the **domain controls**
  overlay (`index.html` 28502–29011, `user.html` 5595–6100) that wraps
  `buildBindingRow` / `placeBuildDeviceRow` and **replaces**
  `window.buildConsoleGaugeElement`.
- The legacy renderers are still present and were measured identical to branch `master` (`33c0455`):
  `placeRenderGrid` (index 11927–12035), `renderConsoleGrid` (user 3200–3250),
  `placeBuildDeviceRow` gauge branch (index 11845–11886), `buildBindingRow` gauge branch
  (user 5085–5125), and the original `renderAutomationTable` with its `tr.onclick`
  (index 12716–12780).

The user chose to **keep the Atlas top bar** (breadcrumbs, global search, health chip,
theme button, avatar) and to remove only the product brand label and the language
switcher from the shell. So the change is surgical: restore original navigation, tables,
dialogs, feedback, and widget rendering, not the whole pre-Atlas stylesheet.

Evidence for each reported defect (read-only investigation, headless Chrome measurement):

| Note | Root cause |
|---|---|
| 1 Search / Low battery freeze | `applyFilter()` appends/removes `<tr.atlas-register-empty>` in `#deviceTableBody`, observed by a `childList` MutationObserver that calls `applyFilter()` again (index 28404–28412, 28479–28480). With zero matches this loops forever; measured 301 appends / 300 removals in ~0.7 s. |
| 2 Battery cell | `enhanceRows()` writes `Mains`/`—` and appends `%` (index 28363–28372). |
| 3 Path/location | Header is `Path` (index 25506); `enhanceRows()` rewrites `local`→`Direct` and `#N`→`Via N` (28359–28363). |
| 4 Row click / name text | Atlas `render()` binds only the name button and toggle, with no `tr` handler (index 28130–28163); it also replaces the header with `Automation / Group / Status / Last run / Runs` (28119–28120) and puts an `Automation` summary in the name cell (28088–28092). |
| 5 Status column width | `.atlas-automation-status { min-width:110px }` (all.css 8064–8067) plus auto table layout; measured 151 px vs a 58 px toggle. |
| 6 Columns | Same runtime 5-column replacement (28120). |
| 7 Trigger widths | Atlas caps `#automationEditDialog` at 1100 px and makes the body a 2-column grid with trigger in column 1 (all.css 8072–8104); field caps at 520 px / 10 rem (8131–8142). |
| 8 Channel width | `table-layout:fixed` params table with no Channel width (all.css 4699–4733) plus the narrower dialog. |
| 9 Scroll to top | The dialog focus trap re-runs `enhance()` on **every** `childList` mutation (index 28295–28298); a re-render drops focus to `<body>`, then the 80 ms timer focuses the first input (28269–28282), which scrolls `.automation-edit-body` to top. The `hidden` branch also refocuses stale `lastFocus` for any element, not only overlays (28287–28294). |
| 10 Plates vanish | Auto-hide is 10 s (1084–1106), but follow-up loaders hide success plates: hardware 3046–3058, date/time 3260–3262, interconnect `setInterconnectMessages("", "")` at the start of `loadInterconnect()` (9644) after showing the message (9715–9722); the 1 s automation poll clears `automationsSaveError` (12400–12404, 12209–12215). |
| 11 Read-only color | `.field input:read-only` (all.css 856–863, specificity 0,2,1) loses to the Atlas control rule `html[data-ui="atlas"] input[type="text"]…` (6523–6539, specificity 0,2,2). |
| 12/13/16–18/21–22 | Atlas nav markup and runtime: grouped rail (24970–24989), Overview section (25002–25017), `showMainSection("overview")` (1285), topbar brand and language (24971, 24997), account label (1268–1277). |
| 14 Scene footer | DOM order is already Save, Delete, Cancel (26942–26944); Atlas CSS makes Delete `margin-left:auto` and red (all.css 8791–8794), pushing Delete+Cancel to the right. |
| 15 Consoles/Place | Domain overlay bypasses gauge/icon builders (index 28792–28812, 28816–28836) and Atlas CSS adds row borders, replaces tracks, removes width caps (all.css 7192–7227, 7239–7242, 7500–7570, 7738–7771, 8706–8721, 8930–8951). |
| 19 Table parity | Atlas table typography/padding (6551–6573), responsive column hiding (7311–7362, 7404–7450), and runtime header replacement / secondary decorators. |
| 20 Language storage | `localStorage["miniha.lang"]` (index 29799, 29814; user 6890, 6905). |

## Goals / Non-Goals

**Goals**

- Restore the original operator navigation, Status entry point, table column sets/names,
  console widget presentation, dialog layout, and feedback behavior named in
  `ui-notes.txt`.
- Fix the three interaction failures that make the console unusable: the Devices filter
  freeze, the dialog scroll jump, and unreadable/instantly hidden plates.
- Keep the working Atlas top bar and RU/EN translation engine; only relocate and
  re-persist the language choice.
- Touch only `data/*.html`, `data/css/all.css`, and the host build number.

**Non-Goals**

- Rewriting or reverting the whole Atlas commit, removing the top bar, or redesigning
  anything not named in `ui-notes.txt`.
- Any C++/header change beyond `include/Defines.h` build number, any API change, any
  firmware-behavior change.
- New persisted server settings. The language cookie is client-only.
- Fixing Atlas features the notes do not mention (palette behavior, health chip, theme,
  avatar) except where they reference the removed Overview section.

## Decisions

**1. Delete the Atlas runtime layers instead of patching around them.**
For the shell, Status, automation table, and consoles, the legacy implementation is still
in both files. Patching the Atlas layer would leave two renderers fighting; removing the
Atlas layer restores the original code path that was already verified byte-identical to
branch `master` (`33c0455`). Concretely:

- Remove the Overview panel/button, `startOverview`/`loadOverview`/`renderOverview` and
  their ledger/dashboard markup, the Overview palette item and i18n label, and the
  `showMainSection("overview")` call; retarget the health chip and breadcrumb defaults to
  Status.
- Remove the Atlas status enhancement (summary strip + `<details>` wrapper) and the
  Atlas automation `render()`/header replacement so the legacy `renderAutomationTable`
  (with `tr.onclick`) runs.
- Remove the domain controls IIFE from both pages so the legacy gauge/icon/row builders
  and `attachHistoryOpen` are used again. Remove the console-specific Atlas CSS block
  (selectors for `.console-widget`, `.console-device-row`, `.console-device-list`,
  `.console-grid-view`, `.console-gauge`, `.domain-*`, `.atlas-domain-*`,
  `.is-whole-home`, the `:has()` three-column rule, and the editor-preview rules) so the
  base rules at all.css 2218–2294 / 2976–3135 / 3866–3905 win again. The base rules
  already encode the 10 cm cap, two-column fill, and full-width span required by
  `control-consoles`.
- Remove the secondary-register decorator only where it changes a table's column model;
  keep Atlas cell-label cosmetics that are not part of the notes.

**2. Keep the Atlas top bar and the i18n engine.**
The user explicitly chose to keep the top bar. Therefore:

- Keep `.atlas-topbar`, breadcrumbs, `#atlasSearchInput`, `#atlasHealth`,
  `#atlasThemeToggle`, `#atlasAvatar`, and the palette (still reachable from the top-bar
  search). Update `atlasCrumb` / `SECTION_LABELS` / palette labels for the restored
  section names and remove Overview.
- Remove `#atlasLangToggle` from the top bar and add one language control to the account
  tab. Keep `#loginLangToggle` and the simple-user `#userLangToggle`.
- Update `updateToggles()` / `init()` to include the new account control and to write/read
  the cookie. Remove the `localStorage` write/read; migrate an existing stored value once
  if no cookie exists (so current RU users keep their language).
- Keep `?lang=ru|en` override.

**3. Navigation markup is flat, but icons stay.**
Replace the grouped rail with a flat list in the original order. Keep the existing MDI
icons and `<span>` labels (the user kept the Atlas top bar, so icon chrome is acceptable);
remove the four `.atlas-rail-group` headings. Use the original labels:
Place, Status, Network, Devices, Automation, Cameras, Scenes, Consoles, Security,
Interconnection, System, account name. Remove `#atlasMoreBtn` from the rail; keep the
palette itself. The account tab keeps the `sidebar-account` class and user-name label.

**4. Status is the entry point.**
Remove the Overview section and make Status the statically active panel and the
`enterSignedInConsole` target. The status markup is already identical to the original
(only the active class and a hidden error line differ); the visible difference comes from
Atlas JS wrapping it, so removing that script restores note 0.

**5. Devices filter: make the empty-row mutation idempotent.**
`applyFilter()` must change the DOM only when the empty-row state actually changes:

```js
var oldEmpty = body.querySelector(".atlas-register-empty");
if (visible && oldEmpty) { oldEmpty.remove(); }
if (!visible && !oldEmpty) { appendEmptyRow(); }
```

plus ignore observer records caused by the filter itself (`observer.takeRecords()` before
a pass, or a guard flag), and debounce the `input` handler (~120 ms). The row text scan
stays O(rows); the register caps devices at a few hundred, so debouncing is sufficient.
Do not remove the observer: live WS upserts rebuild the table and still need the filter
reapplied (the `renderDeviceTable` wrapper covers that path too).

**6. Device cells: display the legacy semantics.**
Stop rewriting `local`→`Direct` and `#N`→`Via N`; rename the static header to
**Location**; battery shows `N%` when present and an empty string otherwise (remove
`Mains`/`—`). The other Atlas cell cosmetics (type label, RSSI dash) stay because the
notes do not ask for them.

**7. Automation table: drop the runtime replacement.**
Removing the Atlas `render` wrapper restores the 7-column legacy table and its row click,
which also removes the `Automation` header/summary and the 110 px Status column. No CSS
width override is needed once the 5-column table is gone; if the legacy Active column
still absorbs width, add a content-width rule for that column only.

**8. Automation editor: remove the Atlas dialog layout block.**
Delete the Atlas rules that cap `#automationEditDialog` at 1100 px, make
`.automation-edit-body` a 2-column grid, and cap inputs at 520 px / 10 rem inside
`.dialog-panel`. With those gone, the original full-screen panel and single-column body
apply, and the trigger/condition sections stack. For note 8 add a scoped rule on the
attached-parameters tables only: the Channel column gets a small fixed width (for example
`th:nth-child(2), td:nth-child(2) { width: 5rem }` with `white-space: nowrap`), leaving
the remaining columns the leftover width. Verify the e-mail and camera-attach tables,
which share the class but have different column counts.

**9. Focus trap: stop refocusing on re-render, never scroll.**
- Remove the `childList` → `enhance()` branch (28295–28298).
- In the `hidden` branch, restore `lastFocus` only when the mutated element is itself a
  `.dialog-overlay` (28287–28294).
- Focus with `{ preventScroll: true }` and clear `lastFocus` after restoring.
- Keep the existing 80 ms delay for the open path; do not re-run focus on row re-renders.

**10. Plates: show after the load, never hide on refresh.**
- Hardware/date-time/interconnect: remove the `hidden = true` in the corresponding
  loader; set the success text after the loader promise resolves (or make the loader not
  touch success plates).
- Interconnect: clear messages only at the start of a save, not at the start of
  `loadInterconnect()`.
- Automation 1 s poll: do not clear `automationsSaveError`; clear it when entering the
  section or before a new action.
- Keep the existing 10 s auto-hide (≥5 s as specified).

**11. Read-only styling: win the cascade.**
Add an Atlas-scoped rule **after** 6539 with equal-or-higher specificity:

```css
html[data-ui="atlas"] input:read-only,
html[data-ui="atlas"] input:disabled,
html[data-ui="atlas"] select:disabled,
html[data-ui="atlas"] textarea:read-only,
html[data-ui="atlas"] textarea:disabled {
    background: color-mix(in srgb, var(--bg) 72%, var(--muted) 28%);
    color: var(--muted);
}
```

Keep enabled controls on `--surface`/`--text`.

**12. Scene footer: DOM order plus cascade.**
Order the footer buttons Save, Cancel, then the rest with Delete last, and remove the
`nth-last-child(2)` `margin-left:auto` Atlas rule. Delete keeps its confirmation.

**13. Table parity: remove the Atlas table overrides.**
Remove the Atlas table typography/padding block and the responsive rules that hide
Devices columns (children 3, 4, 7) between 601–900 px. Keep the card restacking if it does
not hide columns. Restore the Devices header to the original seven columns plus the
Location rename. The other tables already have identical static headers; only runtime
decorators/headers need removing per decisions 1 and 7.

**14. Version and verification.**
Propose bumps the host build to `5.0.148`, apply to `5.0.149`, and follow-up rounds
to `5.0.150`–`S3-5.0.154` / `P4-5.0.154`; slave stays
`5.0.40`. Verification is manual in a real browser because there is no HTML build step:
operator (admin and non-admin), simple user, wide and narrow viewports, every table,
every dialog named in the notes, and the freeze/scroll/plate flows. Also run the host
build to prove the embedded UI still compiles and fits.

**15. Follow-up shell refinements (same change, second round).**
- Restore `<h1 class="sidebar-title"><span>Smart Home Router</span></h1>` on the
  operator page only; the existing `::before` tile is the product icon and remains in
  collapsed mode while the span hides. The simple-user page never renders it.
- Rail width becomes 174 px (75% of the Atlas 232 px). The Atlas shell is a CSS grid, so
  collapsed mode overrides both `.app-shell` `grid-template-columns: 4rem minmax(0,1fr)`
  and `.sidebar-nav` width; hiding `span` labels leaves the MDI icons. The collapse
  toggle and account tab form a `.sidebar-bottom` group pinned with `margin-top:auto`,
  so the toggle sits at the bottom-left a few pixels above the account tab and far from
  System; collapsed tab
  icons grow from 17 px to 22 px; `initTitles()` sets each tab's `title` from its label.
- The account tab markup keeps an icon plus `<span id="sidebarAccountLabel">` so the user
  name survives collapse and is updated through the span, not `textContent` on the whole
  button.
- Status: delete the Atlas `#section-status` grid/`display: contents` rules so the base
  two-column 24 rem stack and DOM order win, then set both stack gaps to `0.75rem` for
  the original small spacing.
- Dialog footers: use one `.dialog-action-danger` class for every Delete/Remove button,
  place it last with `margin-left: auto`, and put Cancel before it in confirmations.
- Atlas `.field` is a grid, so a `.btn` stretches to the column; `justify-self: start`
  restores content width. The simple-user Sign out button is built in JS and gets
  `btn-inline`; its language field is created inside `fillUserAccountPanel()` with its own
  click handler because the load-time toggle binding cannot see a later dynamic button.

**16. Top bar and global search.** The `#atlasHealth` chip and its 30 s health poll are
removed; only search, theme, and avatar remain in the action row. `.atlas-search` is
364 px wide (40% over 260 px) with `max-width: 40vw`, so it still fits narrower desktops.

**17. Global search palette.**
`#atlasSearchInput` and `#atlasPaletteInput` mirror each other; opening the palette seeds
it from the top-bar value. Items are built from every visible section, a static function
list (system/network sub-tabs and add actions), and six object lists fetched with
`Promise.all` on open (`/api/devices`, `/api/cameras`, `/api/automations`, `/api/scenes`,
`/api/consoles`, `/api/users`; a 403 users response is simply empty). Tokens split on
whitespace and must all appear in label + kind + keywords, so `Camera Gard` finds Garden.
Scoring boosts exact and prefix label matches, then item kind. Enter activates the
highlighted row; activation closes the palette, navigates, switches the system/network
sub-tab, and opens the object editor (camera, automation, scene, console, user) or the
device row. The search input no longer opens on `focus`, so restoring focus after a pick
cannot reopen the palette.

## Risks / Trade-offs

- **Single 30k-line page.** `data/index.html` has no bundler; each edit is a text change
  with no compiler. Verification must be behavioral, not just a diff check.
- **Atlas CSS block interdependencies.** Some removed selectors also style the kept top
  bar/palette (for example `.console-widget` in editor previews). Remove by selector and
  re-check computed styles; do not delete the whole 5905–8993 block.
- **Domain overlay is load-bearing for optimistic feedback.** Removing it drops the
  Atlas “Sending/Sent” note and dashboard head. That is the original behavior the notes
  ask for, but it is a visible behavior change on both pages and must be verified.
- **i18n MutationObserver.** The translator walks the DOM on mutations. Moving the
  switcher and adding a new account control must be reflected in `updateToggles()` and
  the init binding list, or the new control will not translate or update.
- **Cookie privacy/scope.** A first-party cookie on the device origin only; no server
  change. Clear it by choosing the other language; no export/restore impact.
- **Language migration.** Existing RU users have `localStorage["miniha.lang"]`. Read it
  once when no cookie exists and write the cookie, then stop using localStorage.

## Migration Plan

No data migration. On first load after the update: if `miniha.lang` cookie is absent and
`localStorage["miniha.lang"]` is `ru`/`en`, write the cookie from that value. Rollback is
a UI-only revert of the same files plus the build number.

## Open Questions

None blocking. The top-bar scope was resolved by the human (keep it). “Tab State” in note
0 is read as the **Status** tab; its content is already the original markup, so the fix is
removing the Atlas wrapper and making Status the entry point.

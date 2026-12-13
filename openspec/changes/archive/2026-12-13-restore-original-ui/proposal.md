# Proposal

## Why

The Atlas console redesign (`6939767` and `c58d3cf`) replaced the operator and simple-user
shell, table styling, dialog layouts, and console-widget rendering. Operators now report a
list of regressions against the UI they used before that redesign (`ui-notes.txt`): the
main navigation is grouped and ordered differently, Overview replaced the original Status
entry point, the product label and language switcher moved into the top bar, Devices search
and the Low-battery filter freeze the page, toasts disappear before they can be read,
read-only fields look editable, automation and scene dialogs are mis-laid-out, and Place /
Consoles no longer render gauges or correct widget widths.

The Atlas redesign is also the current code base for the theme, i18n engine, live polling
and data binding, so reverting the whole commit is neither safe nor intended. This change
restores **UI parity with the original console on branch `master` (`33c0455`)** for the surfaces named in
`ui-notes.txt`, and fixes the interactive failures those notes describe, without touching
firmware behavior.

## What Changes

- **Shell and navigation.** Remove the Atlas **Overview** section and the grouped
  (`Monitor` / `Control` / `Manage` / `Gateway`) rail headings, and the extra **More**
  rail entry. Flatten the rail and restore the labels and order: Place, Status, Devices,
  Automation, Cameras, Scenes, Consoles, Security, Network, Interconnection, System,
  and the account tab. Section headers match their tab labels (Place, Security). Rename Rooms to **Place** and put it first; the operator
  opens on **Status**. The Atlas top bar (breadcrumbs, global search, health chip, theme
  button, avatar) stays, with its Overview references retargeted to Status.
- **Identity and language.** Restore the short **Smart Home Router** label (with its icon) in the base
  operator sidebar only; the simple-user shell keeps no product label and the sign-in
  panel keeps its mark. Label the account tab with the signed-in user's name and move the operator
  language switcher from the top bar into that account tab; the simple-user switcher
  moves into its own user-name tab and out of the console toolbar. Persist the chosen
  language in a browser cookie instead of `localStorage`, and read it from the cookie on
  load on both pages.
- **Status content parity.** Status shows exactly the original panel content, group order,
  and column placement (the pre-Atlas status groups and rows), with a small 0.75 rem
  vertical gap between consecutive groups; no Atlas estate-dashboard cards remain.
- **Devices.** Make the Search field and the **Low battery** filter responsive again (they
  currently block/freeze the page). A battery cell shows a value or stays empty. Rename
  the **Path** column to **Location** and show `local` where the current UI shows `direct`.
- **Automation list.** Open the edit dialog on a row click, not only on the name text.
  Remove the literal "automation" text from the Name column, narrow the status/active
  column to its content, and keep exactly the original automation-table columns.
- **Automation editor.** Use the original field widths for the trigger (When) section.
  Trigger and condition are separate vertical blocks, not one row. Narrow the attached
  parameters table's **Channel** column as far as the content allows. Clicking buttons
  such as **Add action** must not scroll the viewport to the top.
- **Feedback and read-only styling.** Success/failure plates stay visible long enough to
  read (not ~0.1 s). Read-only fields are visually distinct from editable fields.
- **Dialog actions.** In every dialog footer, keep **Cancel** next to **Save** and put
  **Delete**/**Remove** last and visually separated from it; keep every delete
  confirmation. The Sign out control keeps its content width instead of stretching.
- **Navigation rail.** Make the rail 25% narrower (174 px) and add a bottom-left `<`/`>` toggle
  (immediately before the account tab) that collapses it to icon-only mode with 30% larger tab icons, keeps the
  product icon, shows tooltips for every tab, and expands it again.
- **Top bar.** Remove the “All online” estate-health chip from the top plate and widen the
  search field by 40% (260 px → 364 px, capped at 40vw).
- **Global search.** Turn the top search into a command palette over sections, functions
  (Update, Log, Hardware, Maintenance/backup, network sub-tabs, add actions) and objects
  (devices, cameras, automations, scenes, consoles, users) with token matching, a
  highlighted first match, arrow-key navigation, and Enter to open the target.
- **Simple-user toolbar.** Full screen button matches the console tab height.
- **Place and Consoles rendering.** Restore the pre-Atlas widget display logic on the
  operator Place/Consoles surfaces and the simple-user page: gauges render again, cells
  have no extra top/bottom rules or stray icons, cell sizes match the original, and
  non-full-width widgets keep their original width. Both pages stay in sync.
- **Global table parity.** Every table keeps exactly the original columns, header names,
  and column widths, except the Devices changes above.
- **Version.** Host build bumps `P4-5.0.147` / `S3-5.0.147` → `5.0.148` at propose time,
  `5.0.149` on apply, `5.0.150`–`5.0.154` for the follow-up refinements.

Explicitly **not** in this change:

- No C++, header, build-config, API, or firmware-behavior change other than the host
  version build number.
- No new persisted server setting: the language preference is a client cookie only, so
  global settings export/restore is unchanged.
- No change to firmware upload gauges, SPI/OTA, SMTP, MQTT, Zigbee, history, or auth
  boundaries. The frozen `uploadFirmware` gauge contract and the fragile zones stay
  untouched.
- No new UI feature beyond restoring the named original behavior.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `web-console`: main navigation, Status content, account/language placement and
  persistence, Devices filters/columns, automation list and editor layout, toast and
  read-only styling, scene editor footer, and table column parity.
- `control-consoles`: view-mode and Place console widget rendering parity (gauges, cell
  geometry, full-width behavior) on operator and simple-user pages.

## Impact

- **UI only**: `data/index.html`, `data/user.html`, `data/css/all.css` (plus `data/js/` if
  the restored rendering needs its existing helper). No `src/`, `include/` (except
  `include/Defines.h` build number), `sdkconfig*`, `platformio.ini`, or partition change.
- **No API/schema change**: all fixes use data and endpoints that already exist. The
  cookie preference is read/written in the browser only.
- **Firmware versions**: host `S3-5.0.154` / `P4-5.0.154` (propose 0.148, apply 0.149, follow-ups 0.150–0.154); slave `5.0.40` unchanged
  because no slave source is touched.
- **Risk**: `data/index.html` is a single ~30k-line page and both consoles share CSS and
  rendering helpers; verification must cover operator and simple-user pages, admin and
  non-admin roles, and every table named in `ui-notes.txt`.

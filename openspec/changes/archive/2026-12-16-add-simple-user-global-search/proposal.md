# Proposal

## Why

Simple users managing household consoles currently have no way to find a device, scene, camera, automation, or label inside their assigned consoles without opening tabs and scrolling. The operator console already has a global command palette, but the simple-user control page has no search at all, and its UI should stay minimal and phone-friendly at the bottom of the screen.

## What Changes

- **Simple-user bottom global search.** Add a global search field to the bottom edge of the simple-user control page (`data/user.html`).
  - The field is full width, sits at the bottom of the viewport, has no visible label, and shows only a localized **Search** placeholder (`Search` / `Поиск`).
  - The field uses the smallest practical height so it takes minimal vertical space.
- **Search scope limited to the user's consoles.** Search matches only content of active consoles assigned to the signed-in simple user (the layouts returned by `/api/consoles/mine`): console names, widget titles, device/automation/camera/scene labels, spacer text, composite text cells, and binding titles.
  - Do not search sections, functions, users, gateway settings, or devices/scenes/cameras that are not referenced by the user's assigned consoles.
  - Matching is case-insensitive, token-based, over all labels of each searchable item so a query such as `Camera Gard` finds a Garden camera label.
- **Results popup.** As the user types, show a results popup anchored above the bottom field.
  - The popup occupies at most half of the viewport height (`50vh` max) and scrolls internally when needed.
  - Results show the matched label and its kind/console context, support mouse/touch selection, first-result highlight, `ArrowUp`/`ArrowDown`, `Enter`, and close on selection, `Escape`, or click outside.
  - Selecting a result switches to that console tab, scrolls the matching widget/cell/binding into view, and briefly highlights it with the existing `.console-search-target` style. Choosing a console-name result switches to that console tab.
- **Per-user show/hide option in the account tab.** Add a **Show search** (`Показать поиск`) checkbox option inside the signed-in user-name/account tab.
  - The setting is client-side only and remembered per user in a browser cookie, defaulting to shown when no cookie value exists.
  - Unchecking hides the bottom field and closes any open popup; checking shows it again. The cookie value follows the signed-in user across reloads and sign-ins.
- **Localization.** Add Russian dictionary entries for the search placeholder, the account-tab option, result kinds, and empty-state text. Language switches update the field watermark and UI without reload.
- Bump host firmware build (`S3-5.1.04`/`P4-5.1.04` → `S3-5.1.06`/`P4-5.1.06`; propose bumped to `5.1.05`, apply bumps again). No slave firmware change.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `web-console`: simple-user control page gains a bottom full-width localized global search over assigned-console content, a half-viewport-height results popup with navigation/highlight, and a per-user cookie-backed **Show search** option in the account tab.

## Impact

- Simple-user web UI: `data/user.html` (markup, search logic, navigation/highlight hooks, account-tab option, cookie state, i18n dictionary) and shared `data/css/all.css` (bottom search field, results popup, account option styling; reuse `.console-search-target`).
- No host HTTP API changes: search reuses the existing signed-in `/api/consoles/mine`, `/api/devices`, `/api/cameras`, and `/api/scenes` read endpoints, with console layouts already restricted to assigned active consoles.
- No persisted server-side setting and no settings export/restore change; the show/hide preference is a client cookie only.
- Firmware version: `include/Defines.h` host build bump only.

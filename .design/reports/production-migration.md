# Production migration — Atlas operator console + RU/EN

Date: 2026-12-12
Direction: **Atlas** (selected by the product owner)
Host version: **5.0.138** (S3 and P4); RF/slave version **5.0.40** unchanged
Status: implementation complete, mock-verified. **No firmware build, flash or
hardware validation was performed.**

## 1. Scope

The two production surfaces were migrated together:

- `data/index.html` — operator/administrator console
- `data/user.html` — simple-user control page
- `data/css/all.css` — Atlas production token layer, shell, register, mobile and
  simple-user styles, plus a local Material Design Icons subset.

Everything is scoped with `data-ui="atlas"`. There is no development concept
switcher, no mock data branch, and no new API route.

## 2. What changed

### Application shell
- 232px Atlas rail with Monitor / Control / Manage / Gateway groups and semantic
  section icons.
- Sticky topbar with estate breadcrumb, command-palette search, live offline
  health, language switcher, theme switch and account avatar.
- Mobile: four primary destinations (Overview, Rooms, Devices, Automations) plus
  **More**, which opens the complete allowed-section palette. Account is reached
  from the avatar.
- **Overview** is the signed-in landing screen:
  - estate ledger: gateway version/uptime, Zigbee, MQTT, devices, history;
  - attention queue from offline devices, low battery and never-run rules;
  - first-appearance room register with active counts, alerts and activity bars;
  - newest activity from `/api/log`;
  - automation health from `/api/automations`.
- Command palette (`Ctrl/⌘K` or top search) searches sections and devices. It is
  role-filtered by the same hidden navigation buttons, moves focus into the
  dialog, traps Tab, restores focus and closes on Escape.
- Theme toggle uses the existing `/api/theme` path. The approved light-first
  theme is the document default; a signed-in user's saved theme still wins.

### Screens
All existing sections remain and keep their logic. Atlas presentation is applied
through the shared layer: Overview, Rooms/Place, Devices, Automations, Scenes,
Cameras, Consoles, Users/Security, Interconnect, Status, Network, System,
Account.

- Registers are denser, flat, tabular and use the Atlas accent for primary
  actions.
- Status cards are ledgers with restrained labels and tabular values.
- Forms use the same card/field rhythm and 13–14px input text.
- Dialogs use the Atlas sheet, backdrop and action order. Device edit and user
  edit were checked for both layout and translated labels.
- On phones the device register becomes readable rows (name, status, battery)
  rather than a compressed seven-column table; on tablets it keeps a compact
  table with secondary columns removed.
- The simple-user page shares the Atlas tokens, branded toolbar, language
  switcher and full-width console grid. Its existing command/visibility logic is
  untouched.

### Icons and offline behaviour
- The CDN Material Design Icons stylesheet was removed from both production
  pages.
- A local 154-glyph WOFF2 subset is embedded in `all.css` (base64), covering all
  production shell/device icons plus the new semantic shell icons. One family is
  used; no emoji, no mixed icon libraries and no decorative per-row icon boxes.
- This removes the previous LAN dependency on jsDelivr.

## 3. RU/EN language layer

Both pages include the same production i18n runtime.

- Languages: **English** and **Russian**.
- Switcher locations: login screen, operator topbar, simple-user toolbar.
- Initial language: explicit `?lang=ru|en`, otherwise saved preference in
  `localStorage["miniha.lang"]`, otherwise `navigator.language` (`ru*` → Russian,
  else English).
- Switching updates `<html lang>`, document title, visible text, placeholders,
  `title` and `aria-label` attributes without reloading.
- Translation covers navigation, topbar, overview, section titles, tables,
  common controls, forms, account, login, system/network tabs, dialogs, empty
  states, roles and frequent dynamic state strings. It uses a curated English →
  Russian dictionary plus plural/attention/last-seen patterns.
- Dynamic UI is translated through a MutationObserver, so newly rendered
  registers, dialogs and overview cards are covered. Switching back to English
  restores the original source text. Dynamic overview text is re-rendered on a
  language change so counts and health are not left in the previous language.
- **Not translated by design:** device/room/user/rule/console names (user data),
  raw system logs, protocol/class identifiers, and server error text. These are
  content, not interface chrome.
- Preference is local to the browser. No user-profile/API contract was changed.

Known boundaries: some long server messages and uncommon legacy labels may
remain English; the dictionary covers the normal operator and simple-user paths,
dialogs and state labels used in the product.

## 4. Preservation checklist

- [x] API endpoints, payloads and command paths unchanged.
- [x] Existing role checks and hidden navigation preserved; palette is filtered
      by the same hidden-button state. No new client-side privilege.
- [x] Destructive confirmations retained (users, scenes, restore, reboot).
- [x] Device commands, brightness/position, scene/console editors and history
      remain wired to the existing handlers.
- [x] Deep links/query parameters untouched; language uses an optional `lang`.
- [x] No feature removed; only navigation grouping/labels and presentation
      changed.
- [x] No mock data in production components; no dev routes linked.
- [x] Operator and simple-user pages updated together.
- [x] No `platformio.ini`/`sdkconfig` edit; no flash, no PlatformIO build.

## 5. Validation

| Check | Result |
|---|---|
| Production captures | **24** at 1920/1440/1280/834/390, light/dark, RU/EN, login, dialogs, palette, simple user; 0 page JS errors, 0 horizontal overflow. Login scenario emits expected 401 session-check console entries. |
| Accessibility | **21 axe checks, 0 violations** (both languages, all sections, mobile/tablet, device/user dialogs, palette, login, simple user). |
| Functional smoke | language switch + reload persistence; RU↔EN restoration; theme switch; palette search and device selection; device edit dialog; user add dialog; section navigation; simple-user panel. No page errors. |
| Mock acceptance | **16/16**, `dh mock:validate` **13/13**, no unexpected external hosts. |
| Production isolation | `git diff -- data include/Defines.h tools/local-preview` contains only the intended operator/user/CSS/firmware-version changes; no dev prototype references. |
| Build/hardware | **not performed** — toolchain absent; no hardware claim. |

Evidence:
- Global UX program: `reports/ux-program-completion.md`, `reports/ux-program-validation.md`
- `.design/screenshots/production/`
- `.design/reports/production-capture.json`
- `.design/reports/production-axe.json`
- `.design/reviews/production/before-after-*.png`
- screen notes in `.design/reports/screens/`

## 6. Known issues / follow-up

1. Two pre-existing duplicate IDs remain in the scene editor:
   `sceneZoneColorOnField`, `sceneZoneColorOffField`. They predate this
   migration and were left to avoid changing scene-editor logic in the same
   batch.
2. The production device detail is still the existing dialog; the Atlas
   prototype's persistent register inspector was not grafted on. This avoids
   duplicating command logic and preserves all existing edit paths.
3. Simple-user console widgets retain their existing widget/gauge visuals inside
   the Atlas tokens; they were not rebuilt as a new console engine.
4. Raw logs, protocol identifiers and server error strings remain in English.
5. Language is browser-local, not stored in the user profile.
6. No firmware build/flash/hardware verification.

## 7. Next

Run a hardware/build verification when the PlatformIO/ESP-IDF toolchain and a
board are available. If the product wants language persisted with the user
profile, that requires an explicit API/schema decision — it was not added here.

# UX audit — baseline

Date: 2026-12-12. Evidence: screenshots under `.design/screenshots/before/`,
axe + DOM reports under `.design/reports/`, source references. Severity uses
`policy/review-methodology.md`. "Verified" means observed in a render or DOM.

## Findings

| # | Severity | Finding | Evidence | Consequence |
|---|---|---|---|---|
| B1 | blocker | The device table does not adapt to phones: cells shrink to ~30 px, names break one character per line, battery/RSSI become vertical stacks, and the sidebar strip is clipped. | `before/mobile/default__devices.png`; 390×844 | A phone user cannot read or operate the device list, the primary control surface. |
| B2 | blocker | Icon glyphs depend on a public CDN. Offline, the stylesheet fails, `::before` resolves to `none`, and icon-only controls lose their only visible meaning. | DOM probe online vs offline (`::before` content `"󰕠"` vs `none`); `data/index.html:8`; `before/offline/` | On the product's normal LAN-only network, icon-only actions become blank controls. |
| H1 | high | Dialogs do not move focus. Opening "Search devices" leaves focus on the button behind the overlay; only one overlay declares `aria-modal`. | DOM probe: `activeElement=#addDeviceBtn` with `#searchDialog` open | Keyboard and screen-reader users operate an invisible surface; focus order escapes the modal. |
| H2 | high | Missing landmarks and names: no `<main>` on any of 21 states; `.console-switch` has no accessible name; `#wifiOtgEnabled`, `#memoryLogViewer`, `#updateCodeFile` are unlabeled; two tables have empty headers. | axe baseline: `landmark-one-main` 21, `button-name` 1 (critical), `label` 5 (critical), `empty-table-header` 2 | Screen-reader navigation is unreliable on every screen. |
| H3 | high | Permission-dependent data is fetched regardless of role. A member gets 403s for consoles, users and interconnect and sees empty admin screens. | `before/member/role-member__devices.png`; scenario smoke: `403 interconnect, consoles, users` | Roles see broken surfaces and console errors instead of a coherent experience. |
| H4 | high | Navigation is 12 flat items mixing daily control, configuration, diagnostics and account; no grouping, no current-context beyond a highlighted row. "Place" is an internal-sounding label. | `before/desktop/default__status.png`; route inventory | Users must learn the whole map to perform routine tasks; settings dominate. |
| H5 | high | Status is eight equal bordered cards (General, Devices, Free memory, MQTT, CPU, Network, Internal database, Connections), mostly low-level counters; there is no "what is wrong" or "what to do". | `before/desktop/default__status.png` | The owner cannot answer "is the house okay?" without reading every number. |
| H6 | high | Empty, loading and error states are not designed. Empty devices is a blank table with headers; a 500 on `/api/auth/me` shows the sign-in screen with no error text. | `before/empty/empty__devices.png`; `before/errors/error-server__bootstrap.png`; DOM `#loginError[hidden]` | Users cannot tell "nothing here yet" from "failed to load", and cannot recover. |
| H7 | high | Entity management and maintenance sprawl: System has 6 tabs, Maintenance stacks 8+ cards of prose and per-store export/restore buttons; destructive actions sit beside exports. | `before/desktop/default__system-maintenance.png` | High-consequence operations are hard to distinguish from routine file export. |
| H8 | high | The automation editor is effectively full-screen (1424×884 at 1440×900): General, Trigger, Condition and Actions are one long scroll, with Save/Cancel at the very bottom and no rule summary. | `before/dialogs/automation-editor.png`; DOM metrics | Creating or editing a rule requires scrolling through unrelated sections; mistakes are hard to spot. |
| M1 | medium | The device table shows raw enums (`enddevice`, `mqtt`), `0 dBm` for MQTT devices, a cryptic Router column (`local`, `#1`), and has no search, filter, sort or grouping. | `before/desktop/default__devices.png`; dense dataset 98 devices | Finding a device among dozens relies on visual scanning. |
| M2 | medium | Layout debt: `padding: 0 0.5cm 0 2cm` at CSS lines 113/779 creates a ~76 px inset; breakpoints mix `13cm`, `20.49cm`, `600px`, `900px`. | `data/css/all.css` | Content alignment is inconsistent and responsive behaviour is unpredictable. |
| M3 | medium | Destructive/far-reaching actions lack hierarchy: "Full restore" sits in the Devices action bar; reboot is two stacked confirmations; delete uses icon-only buttons in some tables. | `before/desktop/default__devices.png`; route inventory | Mis-click risk and unclear scope of effects. |
| M4 | medium | Place consoles waste desktop space (~45% empty at 1440 px) while remaining large on phones; gauges show state words (`CLOSED`) rather than quantities, and some values were `—` until the mock supplied `reportableValues`. | `before/desktop/default__place.png` | Low information density where space exists; ambiguous values. |
| M5 | medium | Terminology is inconsistent: "Place" vs "Consoles", "Interconnection" vs "pair", "Router" column for `routerId`, device `name`/`friendlyName` duplication. | route inventory; source | Users must translate internal vocabulary into their home. |
| M6 | medium | The same navigation loads admin-only endpoints on first paint, producing console errors for members and unnecessary requests. | scenario smoke report | Noise hides real failures and slows the app on a weak LAN. |
| M7 | medium | The user editor presents 14 permission checkboxes in a flat list with internal labels ("Console editor", "Other device control") and no explanation of what each flag unlocks. | `before/dialogs/user-editor.png`; 14 checkboxes counted | Administrators guess at privilege combinations; over-granting is likely. |
| M8 | medium | Pressing Escape immediately after opening a new automation raises the "unsaved changes" dialog even though the user typed nothing. | interaction probe; `#unsavedChangesDialog` intercepted navigation | A false warning trains users to discard blindly. |
| L1 | low | Focus styling is inconsistent: only 3 `:focus-visible` rules; many controls rely on the browser default; 209 inline `onclick` handlers. | CSS + DOM probe | Keyboard feedback varies; maintainability suffers. |
| L2 | low | The light theme accent is a saturated deep purple (`#290682`) while dark uses blue (`#6A9FD8`); no shared semantic role for accent. | `data/css/all.css` | Themes do not share a hierarchy; identity is generic. |

## What is working

- Dense status data is complete and honest once you know where to look.
- The permission model is real and granular.
- Console bindings support icons, gauges, titles and automation actions.
- The WebSocket live-update path exists and is wired to device mutations.
- Dark theme contrast is mostly adequate; axe found no color-contrast failures
  in the baseline states.
- The UI loads with zero page errors in all 30 scenarios.

## Baseline scorecard

Scores are heuristic signals with evidence, not proof. Visual dimensions were
reviewed on native screenshots.

| Dimension | Score | Evidence |
|---|---|---|
| Visual hierarchy | 4 | Status cards equal weight; page title duplicates nav. |
| Typography | 4 | One system family, weak scale, all-caps not used; numbers and labels similar weight. |
| Composition | 4 | Fixed sidebar + centered table with large dead zones; 2 cm inset. |
| Information architecture | 4 | 12 flat sections, settings dominate, "Place" unclear. |
| Task efficiency | 4 | 3–6 actions for routine control; no shortcuts/filters. |
| Visual consistency | 6 | Shared tokens and components, but radius/cards everywhere. |
| Accessibility | 3 | Landmark, label, dialog-focus and offline-icon failures. |
| Responsive behavior | 2 | Phone table unreadable; nav clipped. |
| Interaction quality | 5 | Clear buttons, but no sent/confirmed feedback and focus escapes modals. |
| Distinctiveness | 3 | Generic dark dashboard; could be any admin tool. |
| Product appropriateness | 5 | Functional for a technical owner, poor for a household. |
| Absence of generic AI aesthetics | 3 | Card grid, single blue accent, equal tiles, system font. |
| Data presentation | 4 | Raw enums, no last-seen/filter, meaningless RSSI for MQTT. |
| Empty state quality | 2 | Blank tables; no guidance. |
| Error state quality | 3 | Bootstrap failure silent; 403s produce empty screens. |
| Resilience to realistic content | 3 | Dense and long content break the phone layout. |
| **Mean** | **3.9** | Target ≥ 8.5; no dimension < 7. |

## Structural vs cosmetic

Requires structural change: B1, B2, H3, H4, H5, H6, H7, M1, M4.
Can be solved in the design system: H1, H2, M2, M3, M5, L1, L2.
Do not attempt a visual refresh alone: the mobile shell, navigation model and
status hierarchy are the redesign.

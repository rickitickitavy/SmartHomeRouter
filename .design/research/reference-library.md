# Captured reference library — second art-direction round

Captured 2026-12-12 from public, authorized pages. Screenshots are stored only
for internal design research and are never shipped.

| File | Source | What was actually observed |
|---|---|---|
| `references/approved/home-assistant-demo.png` | https://demo.home-assistant.io/ | Live public demo dashboard: badge row (temperature 10.5°, humidity 70.4%, Away), room sections across three columns, white tiles with icon chips, name + value, an inline brightness slider, climate steppers, sidebar icon rail, light neutral background. |
| `references/approved/apple-home-appstore.png` | https://apps.apple.com/us/app/home/id1110145103 | App Store product screenshots of the real Home app: status chips (Climate 68–72°, Lights 3 on, Security, Speakers & TVs, Water, Energy), camera row, scene pills with icons, room sections over a warm ambient wash, large "My Home" title, bottom tab bar. |
| `references/approved/ha-settings.png` | https://demo.home-assistant.io/ | Settings screen captured from the same public demo (navigation entry point). |
| `references/approved/unifi-appstore.png` | https://apps.apple.com/us/app/unifi/id1057750338 | App Store product screenshots of the real UniFi app: light cards on pale grey, blue accent, Ports/Flows/Activity tabs, traffic chart, dense port rows with status dots and chevrons, bottom tab bar. |
| `references/approved/linear-home.png`, `linear-product.png` | https://linear.app/ | Real embedded product UI on the public homepage: narrow left rail, breadcrumb + tabs, two-pane record, status/priority tokens, command window, 1 px borders, restrained radii. |
| `references/approved/raycast-ai.png`, `raycast-store.png` | https://www.raycast.com/ai, https://www.raycast.com/store | Real Raycast AI window: floating rounded window, search-first left list, conversation pane, keyboard hints, low-chrome dark surfaces; store cards for information hierarchy. |
| `references/approved/apple-home-marketing.png` | https://www.apple.com/home-app/ | Apple product composition: very large type, whitespace, device photography, strong section rhythm. |
| `references/approved/raycast-home.png` | https://www.raycast.com/ | Brand expression and hero; used for confidence/scale, not app structure. |
| `references/approved/unifi-wifi.png` | https://ui.com/wifi | UniFi hardware/product marketing; brand tone only, not UI structure. |

Unavailable: UniFi Network web dashboard (ui.com app pages return an error page
without an account); Mobbin/Refero/Pageflows (account-gated, not accessed).
No access control was bypassed.

## Concrete decisions to adapt

### Home control

| Observation | Source | Adaptation for Mini-HA |
|---|---|---|
| A badge row answers “is anything wrong?” before the room grid. | Home Assistant, Apple Home | A compact **home status strip**: climate, lights on, security, unreachable count, active exception. Tappable, not decorative. |
| Rooms are the primary grouping, each with a small number of device tiles. | Apple Home, Home Assistant | Room sections with a **room summary + 2–6 device rows**, not a wall of equal cards. |
| A device tile shows name, state and one direct control (toggle/slider/steppers). | Apple Home, Home Assistant | Each row/tile carries exactly one primary affordance; secondary controls in device detail. |
| Scenes are chips/pills with icons, separate from devices. | Apple Home | A scene row with a clear “Run” affordance, not a decorative carousel. |
| Warm ambient colour identifies a room, not the whole product. | Apple Home | A subtle per-room tint (CSS token) only inside the room header/tile; the product identity stays neutral. |
| Light mode is warm-neutral, not pure white. | Apple Home, HA | Porcelain/greige canvas, white surfaces, ink text; dark mode is a deep green-grey, not black. |

### Technical administration

| Observation | Source | Adaptation for Mini-HA |
|---|---|---|
| Persistent left rail + breadcrumb + tabs gives location without a second sidebar. | Linear | One rail (Home, Devices, Automations, System), a top breadcrumb, and tabs inside a section. No two-level sidebar. |
| Dense rows with status dots, values and chevrons are scannable. | UniFi, Linear | Device table with status dot, state, signal, last seen, and a row action; filters above the table. |
| A detail inspector keeps list context. | Linear | Selecting a device opens a right inspector; mobile uses a full-height sheet. |
| Tabs switch dimensions of the same object (Ports/Flows/Activity). | UniFi | Device detail: Overview / Controls / History / Technical. |
| Search and command are accelerators, not the only navigation. | Linear, Raycast | Persistent search field; ⌘K palette as a shortcut. |
| Cards are allowed when they group a real object. | UniFi | Health and summary objects use cards; tables remain tables. |

### Typography and colour

- Product UI uses a humanist/neutral sans (system UI on the appliance; no external
  font dependency). Numerals are tabular, but not all text is monospace.
- Monospace is reserved for identifiers, topics, logs and exact technical values.
- Uppercase is limited to small overlines or table headers; no all-caps chrome.
- One brand accent per concept; semantic colour only for state.
- Radii: 10–16 px for surfaces and controls, 999 px only for status pills.
- Elevation: a single soft shadow on floating surfaces; no glow.

## What to reject from the first round

- Amber-on-black industrial panels and terminal styling.
- Permanent telemetry strips across every screen.
- Two-level sidebar with mode rail + sub-rail.
- Hairline-only flatness as a style rule.
- Monospace text as the product voice.
- Oversized gauges and decorative technical telemetry.

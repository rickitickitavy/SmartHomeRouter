# Shared design engineering foundation — round 3

This foundation is intentionally **technical**, not visual. Hearth, Atlas and
Daylight keep separate palettes, type personalities, navigation and density.

## 1. Quality gates

| Gate | Requirement |
|---|---|
| Readability | Essential text ≥ 12px; body 14–15px; no essential 10px text |
| Contrast | WCAG AA for text and controls in both themes |
| Targets | 38–44px minimum for primary controls; 44px on touch layouts |
| Focus | Visible 2px focus ring on every interactive element |
| Keyboard | All actions reachable; dialogs trap and restore focus; Escape closes |
| State | Never colour alone: icon + label + shape |
| Motion | Short, purposeful; disabled under `prefers-reduced-motion` |
| Icons | Semantic registry only; single Phosphor family; no emoji UI |
| Responsive | 1920, 1440, 1280, 834 and 390 verified; no horizontal page overflow |
| Empty/error/loading | Every data screen has all three |
| Production isolation | All prototypes are under `.design/`; production `data/` untouched |

## 2. Typography

| Role | Hearth | Atlas | Daylight |
|---|---|---|---|
| Body | 15px / 1.55 | 14px / 1.5 | 15px / 1.5 |
| Secondary | 12.5–13.5px | 11.5–12.5px | 12–12.5px |
| Section | 19–20px | 14–15px surface heads | 22px brief / 15px board |
| Page | 30–32px | 26px | 32px |
| Controls | 13.5–15px | 12.5–13px | 13–15px |
| Numeric | tabular, 44–52px | tabular, 21–30px | tabular, 38–48px |
| Personality | Avenir Next, warm and human | system UI, tight and operational | system UI, editorial scale |
| Uppercase | only small overlines | table headers + rail groups only | only brief/section labels |

Rules:

- 10–11px is reserved for non-essential overlines/table headers, never for the
  only copy of an action, state or value.
- Numeric values align on tabular figures; do not justify values with spaces.
- Monospace is limited to IEEE addresses, topics, logs and exact identifiers.
- Line height is 1.4–1.55 for body; 1.1–1.25 for display.
- No marketing-scale headings inside product screens.

## 3. Spacing, shape, elevation

- Spacing scale: 4, 8, 12, 16, 24, 32, 48.
- Hearth: 18px major surfaces, 9px controls, one soft shadow.
- Atlas: 8px surfaces, 6px controls, 1px borders, minimal shadow.
- Daylight: 12px surfaces, 7–8px controls, one soft shadow.
- No nested cards unless the outer object is a real container and the inner is a
  control surface with a different role.

## 4. State semantics

| Semantic state | Icon | Text | Colour | Used for |
|---|---|---|---|---|
| healthy | `state.ok` | Online / Clear | green | available and nominal |
| warning | `state.warning` | Battery low / Weak signal / Needs review | amber | degraded but reachable |
| error | `state.error` | Leak / Failed | red | fault |
| offline | `state.offline` | Offline / Unreachable | red/neutral | no connection |
| disabled | `state.disabled` | Disabled / Paused | muted | not actionable |
| pending | `state.pending` | Pending / Loading | muted | in-flight |

A switch always has `role="switch"`, `aria-checked`, and visible On/Off copy in
its row; a device row never relies on a coloured dot alone.

## 5. Shared primitives

- `/__design/shared/foundation.css` — reset, focus, hidden, reduced motion,
  dialog structure, toast, sr-only.
- `/__design/shared/primitives.js` — accessible modal, confirm, rule dialog,
  toast.
- `/__design/shared/icons.js` + `phosphor-sprite.js` — semantic icons.
- `/__design/shared/device-icons.js` — device/room mapping.
- `/__design/shared/showcase.css` — development showcase layout only.

## 6. Per-concept URLs

| Concept | App | Components | Screens |
|---|---|---|---|
| Hearth | `/__proto/hearth/index.html` | `/__proto/hearth/components.html` | overview, rooms, devices, automations, device |
| Atlas | `/__proto/atlas/index.html` | `/__proto/atlas/components.html` | same |
| Daylight | `/__proto/daylight/index.html` | `/__proto/daylight/components.html` | same |
| Compare | `/__proto/compare/index.html` | — | all three, scenario/role/theme/viewport/round |
| Icons | `/__design/shared/icon-gallery.html` | — | sizes, states, device mapping |

All URLs are development-only and are not linked from production.

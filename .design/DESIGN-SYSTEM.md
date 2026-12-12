# Design system — shared foundation + concept-specific languages

Round 3 keeps three independent visual languages on one technical foundation.
There is **no final design system selection** yet; this document defines what is
shared and what remains concept-specific.

## Shared, enforced

| Area | Rule | Source |
|---|---|---|
| Accessibility | AA contrast, focus visible, 38–44px targets, no colour-only state | `shared/DESIGN-FOUNDATION.md` |
| Type roles | body 14–16, secondary 12–14, section 18–22, page 24–32, controls 14–16 | `shared/TYPOGRAPHY.md` |
| Icons | 101 semantic keys → 90 Phosphor symbols; single family; no custom SVG/emoji | `shared/ICON-SYSTEM.md` |
| Primitives | reset, focus, hidden, reduced motion, dialog, toast, sr-only | `shared/foundation.css`, `shared/primitives.js` |
| Device semantics | device/room type → semantic icon; status/battery/signal mapping | `shared/device-icons.js` |
| States | empty, loading, error, offline, warning, disabled on every data screen | prototypes |
| Production isolation | prototypes only under `.design/` | mock validation |

## Concept languages

### Hearth

| Token | Value |
|---|---|
| Canvas / surface | `#f2f0ea` / `#fffefb` |
| Text / muted / dim | `#18201b` / `#5e6861` / `#5f6962` |
| Brand / warm | `#245640` / `#8f531c` |
| Radius | 18px surfaces, 9px controls |
| Type | Avenir Next/system; 15px body, 32px page, 19–20px section |
| Density | comfortable, one room workspace per screen |
| Nav | top bar + room tabs + bottom bar on touch |
| Elevation | one soft shadow |

### Atlas

| Token | Value |
|---|---|
| Canvas / surface | `#f3f5f2` / `#ffffff` |
| Text / muted / dim | `#151c19` / `#5b6861` / `#5c6861` |
| Action / success / warning / danger | `#1d4ed8` / `#1e7548` / `#9b5d00` / `#a93a2e` |
| Radius | 8px surfaces, 6px controls |
| Type | system UI; 14px body, 26px page, 12.5px tables |
| Density | high; ledger, registers, inspector |
| Nav | persistent rail + breadcrumb + bottom bar on touch |
| Elevation | 1px borders, minimal shadow |

### Daylight

| Token | Value |
|---|---|
| Canvas / surface | `#f7f8f4` / `#ffffff` |
| Text / muted / dim | `#151b17` / `#59655d` / `#5f6b63` |
| Action / attention | `#2447e0` / `#b6432f` |
| Radius | 12px surfaces, 7–8px controls |
| Type | system UI; 15px body, 32px page, 22px brief |
| Density | context-first; centre controls, brief rail |
| Nav | index + top command search + bottom bar on touch |
| Elevation | one soft shadow |

## Primitives

| Primitive | Hearth | Atlas | Daylight |
|---|---|---|---|
| Device row | room row + switch | register row + inspector | selected row + inline switch |
| Light control | 52px value + slider + presets | 26px value + slider | 44px value + slider |
| Climate | 46px temp + stepper | 26px temp + facts | 40px temp + stepper |
| Status | icon + text | status icon + label | icon + value |
| Dialog | shared structural + concept tokens | same | same |
| Empty/error/loading | concept-specific illustration-free states | same | same |

## Patterns

- **Empty:** explain the next concrete action; never fabricate sample devices.
- **Loading:** spinner/skeleton with no layout shift; retain the page title.
- **Error:** state the failure, offer retry; no raw stack.
- **Dense:** tables at 12.5px with 44px rows; mobile cardification with labels.
- **Destructive:** confirmation dialog; mode controls suspend/disable.
- **Long content:** ellipsis in rows, wrap in facts, never widen the page.

## Responsive rules

| Breakpoint | Hearth | Atlas | Daylight |
|---|---|---|---|
| 1920 | max 1380 centred | max 1480 content | 3 columns |
| 1440 | two-column workspace | table + 340px inspector | 3 columns |
| 1280 | two-column workspace | table + inspector | 3 columns |
| 834 | bottom nav, single column | bottom nav, stacked ledger | no index/brief, single column |
| 390 | bottom nav, single column | bottom nav, cards | bottom nav, single column |

## Implementation status

Prototypes are working against the development mock. Production `data/` is
untouched. A final token/component package for production must be created only
after the human selects a direction.

_Implementation must consume the shared registry/tokens; do not copy raw icon
names or semantic colours into screens._

## Production Atlas implementation (selected direction)

The approved Atlas tokens are now the production operator and simple-user token
set, scoped with `html[data-ui="atlas"]`. The concept pages remain under
`.design/prototypes/` for reference and are not served by production.

- **Surfaces:** light canvas `#f3f5f2`, surface `#ffffff`, line `#dfe5e0`;
  dark canvas `#0f1513`, surface `#161e1b`, line `#2a3731`.
- **Action:** cobalt `#1d4ed8` (light) / `#8fadff` (dark); severity uses
  amber/red with text or icon semantics, never colour alone.
- **Type:** 26px page title, 14px section title, 12.5px table/body, 12–13px
  controls, 10–11px metadata/table labels. No body text below 12px.
- **Layout:** 232px rail, 56px topbar, 8px radius, 14px content gaps, estate
  ledger, two-column dashboard, register tables, sheet dialogs.
- **Icons:** local 154-glyph MDI subset; one family, no CDN, no emoji.
- **Responsive:** desktop rail; tablet/phone topbar + five-item bottom
  navigation; device table becomes a compact tablet register or phone cards.
- **Interaction primitives:** existing dialogs/forms are restyled, not replaced.
  Command palette is keyboard-first, role-filtered, focus-trapped and restores
  focus.
- **Language:** RU/EN runtime described in `reports/production-migration.md`.
  User data and raw logs remain in their authored language.

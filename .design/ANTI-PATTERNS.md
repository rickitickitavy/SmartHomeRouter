# Anti-patterns — Mini-HA router console

Review triggers specific to this product. Each must be justified or removed.

| Trigger | Why it is suspicious here | Acceptable when |
|---|---|---|
| Every status group in its own rounded card | the current Status screen does this; 8 equal cards hide priority | the group is a discrete object, not a section |
| Card inside card (widget inside panel inside section) | doubles borders on a small screen | never |
| Blue/purple accent as the only identity | current dark theme; indistinguishable from any admin tool | the product has a proven brand reason |
| Public CDN font or icon stylesheet | the gateway is used on a LAN with no internet (verified failure) | never; ship inline SVG/local fonts |
| Flat 12-item sidebar mixing control and settings | current IA; users must learn the whole map | the product genuinely has 12 peer-level tasks (it does not) |
| Admin endpoints fetched for every role | current behaviour; 403 noise and empty screens | never; load by capability |
| Raw protocol enums as user-facing labels (`enddevice`, `mqtt`) | current device table | a technical inspector view, clearly separated |
| `0 dBm` for a bus device | meaningless value presented as signal | never; show `bus`/`mains` |
| Table narrowed until words break per character | current 390 px device screen (verified) | never; use rows + sheet |
| Destructive action adjacent to export | current Devices bar: `Full restore` next to `Export` | the action is clearly separated and confirmed |
| Every state change animated | repeated control use | confirmation of a slow/async action |
| Decorative illustration on an operational screen | takes space from data | empty states that teach the first action |
| Placeholder-short names in screenshots | hides overflow defects | never in review |
| A plan that does not match the house | B's dependency | the plan is editable and clearly illustrative |
| Topology as the only way to turn on a light | C's trade-off | diagnostics mode, with a direct list alternative |

## Specific to the current implementation

- `padding: 0 0.5cm 0 2cm` (CSS 113/779) — arbitrary physical inset; do not carry it over.
- Breakpoints in `cm` — do not carry them over; use px tokens.
- 209 inline `onclick` handlers — new work should use delegated listeners.
- 35 custom overlays without focus management — new dialogs must use a primitive with focus trap and `Esc`.
- System/Maintenance prose stacked in 8 cards — split into task groups with one primary action.

## How to use

`dh-anti-ai-slop` scans screenshots and specs against this list; a finding needs
a screenshot, a user consequence, and a structural fix. A justified exception is
recorded in the review, not silently allowed.

## Persistent corrections from the global UX reengineering

- Do **not** use colored left-edge navigation strips or pseudo-element bars.
  Active navigation uses surface contrast, weight and icon color.
- Do **not** use arc/speedometer gauges for ordinary position, brightness,
  battery, temperature, humidity or signal. Use compact numeric readings or
  linear controls.
- Do **not** stretch short fields across a dialog. Inputs are content-aware;
  advanced fields are disclosed.
- Do **not** show a stale operational state as current when a device is offline.
  Availability and operational state are separate labels.
- Do **not** use raw `ON`/`OFF`/`OPEN`/`CLOSED` in operator or simplified views;
  use semantic labels in both languages.
- Do **not** treat a default screenshot as validation of every role.

# Typography audit — round 3

## What round 2 did wrong

- Body copy sat at 12–13px; sidebar labels at 10–11px; several essential states
  and values were 10.5px.
- Uppercase was used for navigation, section labels and telemetry, flattening
  hierarchy.
- Monospace/letter-spaced technical labels were the product voice.
- Muted grey was used for essential state text; axe found contrast failures in
  all three concepts before the first fixes.
- Values were inconsistent: some used 44px display figures, others 12px data.

## Round 3 standards (applied)

| Role | Range | Hearth | Atlas | Daylight |
|---|---|---|---|---|
| Body | 14–16 | 15 | 14 | 15 |
| Secondary | 12–14 | 12.5–13.5 | 11.5–12.5 | 12–12.5 |
| Section | 18–22 | 19–20 | 14–15 (surface) | 15 (board) / 22 (brief) |
| Page | 24–32 | 30–32 | 26 | 32 |
| Controls | 14–16 | 13.5–15 | 12.5–13 | 13–15 |
| Display numeric | — | 44–52 tabular | 21–30 tabular | 38–48 tabular |

- No essential copy below 12px. 10–11px only for overlines/table headers.
- Uppercase only for small overlines/table headers, never for primary nav.
- Monospace only for IEEE/topics/log lines.
- Text colours meet 4.5:1; `--dim` was darkened after axe checks in every
  concept. Muted text is never the only copy of an action.
- Tabular numbers for brightness, temperature, counts, signal, battery, time.
- Per-concept personality: Hearth uses Avenir Next for warmth; Atlas uses the
  system UI at 14px for operational density; Daylight uses the system UI with
  an editorial 32px room heading and a 22px brief heading.

## Verification

- Screenshots at 1920×1080, 1440×900, 1280×800, 834×1112 and 390×844 were
  reviewed at full resolution, not only contact sheets.
- Axe WCAG A/AA: 0 violations on 30 main-screen/viewport pairs and on the three
  component showcases.
- Remaining typography risks are documented in `reviews/round3-critique-*.md`
  (e.g. Atlas table headers remain 10.5px because they are non-essential and
  repeated).

> **Decision (2026-12-12):** Atlas was selected by the product owner and implemented in production. See `reports/production-migration.md`.

# Round 3 — refined concepts, deliverables and review gate

Date: 2026-12-12
Status: **concepts refined and ready for human review. No winner selected, no
merge, no production migration.**

## 1. What was delivered

| Deliverable | Location |
|---|---|
| Shared design engineering foundation | `.design/shared/DESIGN-FOUNDATION.md` |
| Typography audit and standards | `.design/shared/TYPOGRAPHY.md` |
| Central icon system (audit, registry, mapping) | `.design/shared/ICON-SYSTEM.md`, `icon-registry.json`, `icons.js`, `phosphor-sprite.js`, `device-icons.js` |
| Development icon gallery | `/__design/shared/icon-gallery.html` |
| Three component showcases | `/__proto/{hearth,atlas,daylight}/components.html` |
| Refined Hearth | `.design/prototypes/hearth/`, `/__proto/hearth/index.html` |
| Refined Atlas | `.design/prototypes/atlas/`, `/__proto/atlas/index.html` |
| Refined Daylight | `.design/prototypes/daylight/`, `/__proto/daylight/index.html` |
| Comparison environment | `/__proto/compare/index.html` |
| Round-2 preserved implementations | `.design/prototypes/_previous/` |
| Full-resolution captures | `.design/screenshots/round3/` |
| Before/after and equivalent sheets | `.design/reviews/round3/` |
| Independent reviews | `.design/reviews/round3-critique-{hearth,atlas,daylight}.md`, `round3-scorecard.md` |
| Capture evidence | `.design/reports/round3-capture-final.json` (116 captures, 0 page errors, 0 verified overflow) |
| Accessibility evidence | `.design/reports/round3-axe-final.json` (34 checks: 30 screens + 3 showcases + gallery), 0 violations |

## 2. Shared foundation

- WCAG AA, visible focus, 38–44px targets, keyboard dialogs, no colour-only state.
- Body 14–16px, secondary 12–14px, section 18–22px, page 24–32px, controls 14–16px.
- One icon family: Phosphor 2.1.1 (MIT), 101 semantic keys → 90 symbols, generated
  from one registry. MDI was evaluated but not mixed in; rationale in
  `shared/ICON-SYSTEM.md`.
- Shared primitives: reset/focus/dialog/toast; concept-specific CSS keeps
  identity, density, navigation and component appearance.

## 3. What changed in each concept

### Hearth
- Room workspace replaces the card grid: room title, status line, room tabs,
  large lighting control, climate, house access and house status.
- Context rail is filled; scene tiles state their affected devices.
- 15px body, 30–32px page; amber/dim contrast corrected.
- Tablet/mobile switch at 900px; device detail fallback fixed.
- Remaining: closest to consumer references; horizontal room tabs at tablet;
  no System entry; pairing stub.

### Atlas
- Light-first operations desk instead of a dark dashboard: five-cell estate
  ledger, attention queue, room register, activity and automation health.
- Management is separated from monitoring: dense device/rule registers with
  inspector; detail no longer duplicates “Used by”.
- Off/closed rows no longer show a green healthy check; status semantics fixed.
- Mobile wordmark and rail→bottom-nav at 900px.
- Remaining: admin-template gravity; activity stream is still technical; small
  table headers; mobile overview long; pairing stub.

### Daylight
- Direct control now leads: centre room control board, brief rail secondary.
- Room brief follows the selected room; device brief shows related rules/radio.
- Recent moved to the brief; host chatter filtered; brief times fixed.
- Cover slider targets the correct device; cover presets added.
- Strong cobalt action colour and coral severity; mobile header no longer
  crowded.
- Remaining: brief hidden below 1240; 340px rail tight; sparse openings on some
  rooms; pairing stub.

## 4. Two iterations

1. **Iteration 1** — new shell/visual language, five working screens, new icon
   system, type scale, scenarios and full viewport capture. Preserved in
   `screenshots/round3-iteration1/`.
2. **Iteration 2** — evidence-led refinements listed above, re-captured at all
   five viewports in `screenshots/round3/`, re-audited with axe.

Scores (not a selection): Hearth **8.3**, Atlas **8.7**, Daylight **8.6**.
See `reviews/round3-scorecard.md` for the per-dimension table and remaining
weaknesses. No previous recommendation is treated as approval.

## 5. How to review

Server (already used for captures):

```bash
cd /Users/dmitrijizgagin/Documents/deepseek-harness/default-workspace/SmartHomeRouter
MOCK_API_ENABLED=true python3 tools/local-preview/serve_mock.py --port 8787
```

Open:

- Hearth: http://127.0.0.1:8787/__proto/hearth/index.html
- Atlas: http://127.0.0.1:8787/__proto/atlas/index.html
- Daylight: http://127.0.0.1:8787/__proto/daylight/index.html
- Compare all three: http://127.0.0.1:8787/__proto/compare/index.html
- Hearth components: http://127.0.0.1:8787/__proto/hearth/components.html
- Atlas components: http://127.0.0.1:8787/__proto/atlas/components.html
- Daylight components: http://127.0.0.1:8787/__proto/daylight/components.html
- Icon gallery: http://127.0.0.1:8787/__design/shared/icon-gallery.html?__scenario=default
- Previous round 2: append `_previous/` before the concept, e.g.
  `/__proto/_previous/hearth/index.html`

Parameters:

- `?screen=overview|rooms|devices|automations|device`
- `?__scenario=default|dense|empty|domain-offline|domain-low-battery|content-stress|role-owner|role-manager|role-member|role-viewer|role-simple|role-technician|...`
- `&theme=light|dark`
- `&filter=offline`
- Comparison page also switches round, viewport, theme and scenario, and opens a
  full-size interactive frame.

## 6. Validation

- 116 captures: 5 screens × 3 concepts × 5 viewports + themes + 8 states +
  role/filter + dialogs + dev pages. 0 page errors; 0 verified horizontal
  overflow.
- Axe WCAG A/AA: 0 violations on 30 main-screen/viewport checks, 3 component
  showcases and the icon gallery (34 checks).
- Mock acceptance: 16/16; mock validation: 13/13; 30 scenarios; same datasets
  across concepts.
- Functional: real device commands, brightness/position, rule creation dialog,
  rule pause/arm, history, theme, ⌘K palette, filters, role-disabled controls.

## 7. Production isolation

- `git diff -- data include/Defines.h` is empty.
- No firmware version bump; no build attempted; no hardware claim.
- `__proto`/`__design` routes are development-only; no concept switcher or dev
  control exists in production `data/`.

## 8. Limitations

- Pairing is a dialog stub; rule creation writes to the mock. No real radio.
- Hearth has no System route; Daylight’s System is minimal; Atlas has a full
  System view.
- Daylight brief is hidden below 1240px by design; mobile retains the alert strip.
- Hearth room tabs can be horizontally clipped at tablet widths.
- All runtime evidence is mock-verified; no PlatformIO/ESP-IDF build or hardware.

## 9. Gate

Review the three implementations and decide. No direction is selected here.
Do not migrate production until explicit approval. After approval, the chosen
concept becomes the basis for the final design system and global redesign.

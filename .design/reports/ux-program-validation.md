# UX program validation

Date: 2026-12-12. Host: 5.0.138 working tree. Mock seed 42. **No build or flash.**

Visual references: four current views in each of `.design/screenshots/final/light/` and `.design/screenshots/final/dark/` (`overview.png`, `rooms.png`, `simple-user.png`, `automation-editor.png`). Bulk capture sets were removed from git and disk by request; the JSON evidence reports remain.

## Functional journeys exercised

| Journey | Result | Evidence |
|---|---|---|
| Read estate health | pass | Status summary `33 / 34` devices online, `28 / 29` Zigbee; overview attention |
| Find offline device | pass | Devices → Offline filter → 1 row; shows Offline + Last seen, not stale On |
| Search device | pass | Search box filters rows; mobile card layout |
| Control light | pass | POST `/api/devices/command` `{payload:"OFF"}`; pending/sent feedback |
| Set brightness | pass | domain slider posts `level=...` via same contract |
| Move cover | pass | scenario `domain-cover-mid` displays 43%/67%; slider posts `moveto=57` |
| Command failure | pass | scenario `domain-command-failed` shows “Command failed”; no success claim |
| Toggle automation | pass | POST `/api/automations/active` `{name, active}`; row updates and reloads |
| Open automation editor | pass | When/If/Then sections; Escape with no edits closes without false warning |
| Configure device | pass | Advanced disclosure; save request includes name and preserved configuration fields |
| Edit permissions | pass | grouped roles; Save/Delete/Cancel retained |
| Simple dashboard | pass | room controls, brightness/cover, RU/EN, 390/834/1440 |
| Language switch | pass | RU↔EN without reload; state labels update; persists via localStorage |
| Device search destructive separation | pass | Full restore not visible until More actions |
| Gallery | pass | development-only domain variants; no production route |

## Automated checks

- Final QA report: `reports/final-qa.md` (33 scenarios × 13 sections, all 33 dialogs, role routing, mobile).
- `tools/design-harness/ux-regression.mjs`: **23/23 pass**, 0 page errors, 0 overflow (`reports/ux-regression.json`).
- Axe: **33/33 checks, 0 violations** — all operator sections EN, key RU
  sections, mobile device/place/automation/status, device/user/automation
  dialogs, simple dashboard desktop/mobile and domain gallery
  (`reports/ux-program-axe.json`).
- Responsive sweep: 13 sections × 1440/834/390 × EN/RU = **78 section
  checks**, 0 horizontal overflow, 0 page errors
  (`reports/ux-program-responsive.json`).
- Mock acceptance: run after final scenario changes (expected 16/16).
- Mock scenario count: **33**.
- Language: RU overview/device/place load without loops; no console errors.
- Responsive: 1920/1440/1280/834/390; no horizontal document overflow.
- Commands verified from request payloads; no real device contacted.

## Visual validation

Native vision inspected full-resolution renders of:
- operator overview, devices, rooms, automations, status;
- simple dashboard desktop/mobile and RU;
- device editor closed/open advanced;
- automation editor;
- user permission groups;
- domain gallery.

Findings corrected during review: cover title collision, duplicate status label,
`[object Object]` unit bug, huge role card stretch, false offline `On`, filter
empty-row loop, language/status mutation loop, unlabeled dynamic selects.

## Not verified

- Independent visual critic ran as a separate subagent with actual image reads;
  its findings and dispositions are in `reviews/ux-program-critique.md`. The
  remaining limitations are the `pending`/`partial` items in the completion
  matrix, not absence of an independent review.
- Firmware build / flash / hardware.
- Production backend behavior beyond mock API.
- Formal user testing; no click-count claims.

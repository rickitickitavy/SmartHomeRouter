# Cognitive-load audit — post-Atlas program

| ID | Finding | Cause | Correction | Evidence |
|---|---|---|---|---|
| CL1 | Room consoles used giant arc gauges and label/value rows; covers looked like speedometers. | decorative visualization, not device semantics | linear position + Open/Stop/Close; compact lights/sensors | simple dashboard and Rooms before/after |
| CL2 | Three room cards occupied only part of the width; House stretched across the page. | fixed 10cm tracks + full-width hint | content-aware auto-fit grid, max reading width, full-width hint ignored on desktop | before `simple-user`; after captures |
| CL3 | Device register had no find/filter, raw enums, meaningless MQTT RSSI, and no offline context. | table reflected API fields | search + status filters; human type/path/status; offline + last seen; MQTT RSSI `—` | `devices` captures |
| CL4 | Status answered with eight equal technical cards. | implementation schema as IA | summary strip + collapsed diagnostics | `status` captures |
| CL5 | Automation list was a flat row of name/timer columns; rule meaning required opening editor. | list exposed storage fields | When/If/Then sentence, status toggle, last run, run count | `automation` captures |
| CL6 | Device editor was one long technical form; type/manufacturer/IEEE and advanced tables mixed with name/channels. | API-shaped form | two-column basic settings + Advanced disclosure with configured badge | device dialog captures |
| CL7 | User permissions were a flat checkbox list with internal labels. | flag schema as UI | Full access / Devices / Content / Accounts groups with helper text | user dialog capture |
| CL8 | Destructive restore sat next to export in the Devices bar. | all actions treated equally | primary Add remains; export/import/full restore in More actions | mobile/desktop register |
| CL9 | Rejected colored left-edge navigation accent persisted. | concept styling | removed inset/shadow/border strip; background/weight/icon state + aria-current | regression JSON |
| CL10 | Status vocabulary mixed availability and operation (`On` on an offline device; `off`/`local`). | server enums | offline status takes precedence with last seen; human labels; summary scope explicit | devices filter |
| CL11 | Automation editor's untouched open triggered unsaved warning. | baseline captured before render normalization | baseline reset after render; regression check | regression |
| CL12 | Dynamic automation selects were unlabeled. | generated controls | dynamic `aria-label` by editor section | axe 0 |

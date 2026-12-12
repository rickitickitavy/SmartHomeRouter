# User journeys and jobs

Sources: PRODUCT.md, permission model in `UserStore.h` / `WebConsole.cpp`,
and the running console. Steps count visible actions, not API calls.

## Personas

| Persona | Account | Flags | Real context |
|---|---|---|---|
| Owner | `dmitry` | admin | desk during setup; phone at night |
| Household manager | `anna` | control, monitor, edit consoles/scenes | phone, one hand, evening |
| Family member | `mira` | control, monitor, one console | phone, in her room |
| Guest | `guest` | monitor only, one console | phone, occasional |
| Technician | `service` | device management | laptop, on site |

## JTBD

1. **When the house feels wrong, I want to see what is offline or failing, so I
   can fix it before it matters.**
2. **When I walk into a room, I want to change the light without hunting for a
   device, so the house responds immediately.**
3. **When I add a device, I want to name it and place it in a room once, so every
   surface finds it later.**
4. **When I automate something, I want to read the rule as a sentence, so I can
   trust what will run.**
5. **When I hand the house to my family, I want a panel with only what they
   need, so they do not break the setup.**
6. **When something breaks, I want logs and radio health without leaving the
   console, so I can recover without a laptop.**

## Journey 1 — Turn off the living-room lights (manager, phone)

| # | Step | Current | Cost |
|---|---|---|---|
| 1 | Open `/user` or `/` | sign-in if session expired | 1 |
| 2 | Find the console tab | tabs at top of Place | 1 |
| 3 | Find the widget | scroll; widgets are large cards | 1–3 |
| 4 | Tap the light | icon cell / toggle | 1 |
| 5 | Confirm it changed | state text flips; no sent/confirmed distinction | 0 |

**Friction (verified visually):** the console occupies 2 columns on a 1440 px
screen with ~45% dead space, while the phone view still shows large widgets; a
phone user scrolls past the same chrome the desktop user sees. There is no
room-level "all off" on the console except a per-widget toggle.

**Hypothesis:** a room-first home surface with one-tap "all off" and a compact
device row reduces the journey to 2 actions. Test on `role-manager` at 390 px.

## Journey 2 — Find why a light did not turn on (owner, desk)

| # | Step | Current | Cost |
|---|---|---|---|
| 1 | Status | 8 cards; "Devices online 33/34" exists but is not linked | 1 |
| 2 | Devices | 34-row table, no filter; sort by eye | 1 + scan |
| 3 | Find the offline row | green dot column, no grouping | 1–3 |
| 4 | Open the device | configure dialog is attribute-oriented | 1 |
| 5 | Check radio/last seen | last seen not a column; RSSI is | 1 |
| 6 | Check logs | System → Log; separate navigation | 2 |

**Friction (verified):** status counts are not actionable; the device table has
no last-seen or offline grouping; logs are three levels away.

**Hypothesis:** an exception strip on the home surface (offline, low battery,
failed rule) linking to a filtered device list cuts this to 2–3 actions.

## Journey 3 — Add a Zigbee device (technician, laptop)

Current: Devices → Add device → Search → wait → select found row → Add → name
and room → Save. Roughly 6–8 actions, with pairing state in a modal and the
new device appearing in the table only after refresh.

**Friction:** search modal does not take focus (verified); no persistent
pairing status; no room selection during add (room is edited later).

**Hypothesis:** a pairing mode that stays visible in the shell and a one-step
"name + room" sheet reduces rework.

## Journey 4 — Create an automation (owner)

Current: Automation → add → edit dialog with trigger/condition/action sections →
save. The list shows names and active toggles, not the rule sentence or last run.

**Friction:** the rule is only readable by opening the editor; failure is not
surfaced.

**Hypothesis:** render each rule as "When X and Y → do Z", with last-run result
and an inline enable toggle; keep the editor but open it from the sentence.

## Journey 5 — Recover from a failed update (owner)

Current: System → Update → upload ZIP → two progress gauges → reboot prompts.
If the session/bootstrap fails, the user sees a bare sign-in screen.

**Friction (verified):** bootstrap failure has no explanation; the update path
is buried under System tabs; destructive confirmation is two dialogs.

**Hypothesis:** a maintenance surface that separates "update" from "restore"
and shows recovery steps inline.

## Cross-journey findings

- **Settings and operation share one navigation.** 8 of 12 sections are setup or
  maintenance; daily control has two (`Place`, `Consoles`).
- **Permissions are enforced by errors, not structure.** Members trigger 403s
  on admin-only fetches.
- **No global "what changed" surface.** Notifications exist in the data but are
  not a navigation destination.
- **The phone is an afterthought.** The journey that matters most is the one
  with the worst layout.

# Daylight — independent critique, round 3

**Method:** native vision on 1920×1080, 1440×900, 1280×800, 834×1112 and
390×844. References: Linear and Raycast for command/index patterns; Apple Home
and Home Assistant for direct controls. The timeline is secondary, not the
product.

## Reference decisions

| Decision | Reference | Adaptation |
|---|---|---|
| Command access | Raycast/Linear | Real ⌘K palette for devices, navigation and “all lights off” |
| Context index | Linear | Left index of rooms; selecting changes the centre and brief |
| Direct control first | Apple/HA | Lighting, climate and openings are in the centre; timeline is a rail |
| Brief language | none copied | A short human brief with attention, upcoming and recent; no generic greeting hero |
| Strong accent | Raycast/Linear confidence | Cobalt for action, coral only for attention |

## Iteration 1 findings

1. **Timeline dominated (high).** The first version was a chronological log with
   “Open” on every row; control was secondary. *Fixed:* the centre is now a room
   control board; recent activity moved to the brief and host chatter was
   filtered.
2. **Brief times overlapped (high).** The 17px grid column could not hold a time.
   *Fixed:* dedicated 40px time column for brief items.
3. **Room screen lied about the brief (medium).** It claimed the brief followed
   the selection but still showed the house brief. *Fixed:* a room brief with
   in-room devices and room-specific attention.
4. **Cover slider targeted the selected light (high, functional).** *Fixed:* the
   handler resolves the cover from the slider’s own id.
5. **Device detail repeated the same state in the brief (medium).** *Fixed:* the
   brief now shows related rules and radio facts on the detail screen.
6. **Mobile board header crowded (medium).** *Fixed:* “Open room” is removed on
   small screens and the header wraps.
7. **Openings panel underfilled (low).** *Fixed:* cover presets and lock action.
8. **Cautious colour (medium).** *Fixed:* cobalt is the primary action colour and
   coral carries severity; neither is decorative.

## Iteration 2 assessment

The screen now balances awareness and control. The room control board is the
first object; the brief rail supplies attention, schedule and recent activity
without competing. The real palette and room index make the concept the most
distinct of the three, while still using familiar device semantics. Rooms now
pair the room list with the same control board and a room brief.

**Scores:** hierarchy 8.8 · typography 8.7 · composition 8.5 · density 8.2 ·
consistency 8.6 · distinctiveness 8.8 · product appropriateness 8.5 → **8.6**.

## Remaining weaknesses

- **Brief disappears on tablet/mobile (medium).** Below 1240px the brief rail is
  hidden; the overview keeps its alert strip, but upcoming/recent are lost.
- **Right rail width (low).** 340px is tight for the three brief sections; long
  device names truncate.
- **Empty lower area (low).** On rooms with few covers the openings panel leaves
  whitespace; the control board remains the anchor.
- **Pairing (low, shared).** Stub; rule creation is real.
- **Global production fit (medium).** The three-column shell assumes desktop
  space; the mobile simplification is good but the brief-first identity weakens
  on small screens.

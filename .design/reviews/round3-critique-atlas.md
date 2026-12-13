# Atlas — independent critique, round 3

**Method:** native vision on 1920×1080, 1440×900, 1280×800, 834×1112 and
390×844. References: UniFi Network App Store UI, Linear public product UI, Apple
Home/HA for the home summary. No account-gated interfaces were accessed.

## Reference decisions

| Decision | Reference | Adaptation |
|---|---|---|
| Dense register | UniFi port rows | Device table with status, signal, battery, last seen |
| List + inspector | Linear two-pane | Table selects a record; inspector is persistent on desktop |
| Tabs for dimensions | UniFi Ports/Flows/Activity, Linear record tabs | Device detail Overview / History / Technical |
| Restrained shell | Linear rail + breadcrumb | Light rail, breadcrumb, one accent for action |
| Monitoring vs management | not copied | Overview is read-only status/attention; Devices is the management register |

## Iteration 1 findings

1. **Generic dark SaaS risk (high).** A near-black dashboard with cards and a
   sparkline read as a network template. *Fixed:* light-first operations desk,
   status ledger, room register and dense tables; the decorative sparkline was
   removed entirely.
2. **Off/closed states used a green check (high semantics).** *Fixed:* off
   devices use a power icon and muted colour; only available/active states use
   green.
3. **Duplicate “Used by” panel (medium).** Detail repeated the same relation in
   the main tab and the right rail. *Fixed:* the rail is maintenance only.
4. **Mock log leaked into Activity (medium).** *Fixed:* the synthetic log line is
   filtered; the rest remains a real host log.
5. **Mobile identity was a bare icon (low).** *Fixed:* compact Atlas wordmark.
6. **Default button outlines on device names (high).** *Fixed:* `.row-open` is
   reset to text, restoring the register rhythm.

## Iteration 2 assessment

The overview now behaves like an operations ledger: a five-cell estate status
strip, an attention queue, a room register, an activity stream and automation
health. The device register and inspector are the strongest screen: compact,
scannable and keyboard-resolvable, with status semantics that are readable
without colour. Light and dark both hold up; the light theme is the primary
identity, not an inversion.

**Scores:** hierarchy 9.0 · typography 8.5 · composition 8.6 · density 9.1 ·
consistency 9.0 · distinctiveness 7.6 · product appropriateness 9.0 → **8.7**.

## Remaining weaknesses

- **Template gravity (medium).** The shell is still recognizably an admin
  workspace. Its identity comes from the estate language, ledger and register
  density, not from a novel interaction model.
- **Activity noise (medium).** Host/slave log lines are accurate but not always
  meaningful to an owner; an operator will accept them, a household may not.
- **Small labels (low).** Rail groups and table headers are 10–10.5px; they are
  non-essential and repeated, but sit at the lower bound of the standard.
- **Mobile overview length (low).** The five-cell ledger stacks into a long
  column before attention; prioritising attention on mobile would be better.
- **Pairing (low, shared).** Stub; rule creation is real.

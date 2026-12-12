# Persistent UX rules — Mini-HA

The canonical enforcement copy is `.cursor/rules/ux-design-quality.mdc`. This
document explains the product-specific intent and the review workflow.

## Hierarchy

- **Level 1:** the current room/device state, availability, critical exceptions,
  and the common direct action.
- **Level 2:** selected-object details, recent activity, related rules, and
  secondary actions.
- **Level 3:** protocol identifiers, raw packet data, advanced MQTT, timers,
  diagnostic counters and destructive maintenance.

Level 3 is not "unimportant"; it is disclosed when the task requires it. Device
settings use an Advanced disclosure with a configured/non-default badge.

## Patterns chosen for this product

| Problem | Pattern |
|---|---|
| Daily room control | compact room cards with domain controls, no arc gauges |
| Curtains/blinds | Open/Stop/Close + linear position slider + percent |
| Light | explicit On/Off control + brightness slider when supported |
| Sensor | compact value + unit; no control |
| Lock | read-only state because no command contract was found |
| Device register | search + status filters + human status/type/path/battery |
| Automation list | named rule with When/If/Then sentence, toggle, last run, runs |
| Automation editor | two-column Rule / When / If / Then workspace with sticky actions |
| Device editor | two-column basic settings + collapsed Advanced technical settings |
| User permissions | task groups (Full access, Devices, Content, Accounts) |
| Status | five-cell summary + collapsed diagnostics |
| Simple user | room-first dashboard with direct controls, no admin chrome |

## Rejected aesthetics

- colored left navigation strips and rounded active pseudo-elements;
- decorative radial speedometers for ordinary numeric state;
- full-width short fields;
- generic "three equal cards" composition without content-aware sizing;
- full-width household containers that ignore the grid;
- raw enum labels where a user-facing state exists.

## Evidence bar

A screen is not done from a populated default screenshot. It needs the applicable
roles/states, full-resolution desktop/tablet/mobile review, axe, and a behavior
check. Unknowns go in the completion matrix as `blocked` or `pending`.

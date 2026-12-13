# Design

## Context

See proposal.md — Why.

- `hostProductBuildGatewayStatusJson()` (ESP-IDF host) and the Arduino
  `main.cpp` status builder both aggregate `InterconnectPeer::packetsOut/packetsIn`
  over paired peers. The Interconnection table reads the same runtime counters
  through `InterconnectStore::statusJson()`, which is why it shows values while
  the Status card does not when the key names disagree.
- Commit `43200dd` renamed the status keys together with the operator wording.
  A console page loaded before that build keeps its own JS (`repeaterPacketsTx`)
  and its own labels (“Repeater packets sent”) for the life of the tab, so only
  server-side compatibility can restore the numbers there.
- `/api/status` already sends `Cache-Control: no-store`; the HTML assets send
  `no-cache`. The stale page is an already-open tab, not a cache to purge.

## Goals / Non-Goals

**Goals:**

- Any console generation renders live extender packet totals.
- The UI reads both key spellings without changing displayed wording.

**Non-Goals:**

- Renaming or removing keys that older pages read.
- Changing what the counters aggregate (still the sum of peer In/Out).

## Decisions

1. **Emit both spellings from the server** (`extenderPackets*` plus the legacy
   `repeaterPackets*` aliases with identical values) in both host builders.
   Alternative: revert to the old keys only — rejected, that would break pages
   built from the current tree, which already read `extenderPackets*`.
2. **UI prefers the new key and falls back to the legacy one** rather than
   duplicating rows. Keeps one label and one element id per counter.
3. **Do not add a cache-busting mechanism.** The page already revalidates; the
   remaining case is a tab that was never reloaded, which no header can fix.

## Risks / Trade-offs

- [Duplicated status fields enlarge `/api/status`] → four small integers, no
  measurable effect on the document.
- [Someone reads the legacy alias after the rename] → values are identical to
  the new keys, so both readings agree.

## Migration Plan

Flash the host build. Old open tabs start showing numbers as soon as the new
firmware answers `/api/status`; a reload shows the “Extender” wording.

## Open Questions

None.

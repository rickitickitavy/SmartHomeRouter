# Proposal

## Why

The Status → Network card shows “Repeater/Extender packets sent” and
“… received” as `—` while the same peer counters are correct in the
Interconnection table (In/Out). The console page already open in a browser
reads the legacy status keys `repeaterPacketsTx` / `repeaterPacketsRx`, but the
rename shipped in `43200dd` renamed the status keys to `extenderPacketsTx` /
`extenderPacketsRx`, so a page loaded before that build finds neither key and
falls back to the dash. Operators also still see the old word “Repeater” for the
same reason — the tab was never reloaded.

## What Changes

- Keep the new `extenderPacketsTx` / `extenderPacketsRx` status fields and also
  emit the legacy aliases `repeaterPacketsTx` / `repeaterPacketsRx` with the same
  aggregated values, on both the ESP-IDF and Arduino host status builders.
  Additive JSON only — no existing key is removed or re-typed.
- Read either spelling in both consoles (operator `data/index.html` and
  simple-user `data/user.html`), preferring the new name, so any console
  generation shows live extender packet totals.
- Confirm the operator term is “Extender” everywhere in the UI. The rename is
  already in the tree; remaining “Repeater” sightings come from a page cached
  before the firmware update and disappear on reload.
- Bump `FIRMWARE_VERSION_HOST` build.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `router-interconnect`: the Status aggregate requirement (`Status API exposes
  aggregated extender packet totals`) additionally requires the legacy key
  aliases so consoles loaded before the rename keep rendering totals; and the
  existing Extender-role requirement is reinforced for UI wording.

## Impact

- `src/idf_host/HostProductApi.cpp`, `src/main.cpp` (status JSON builders)
- `data/index.html`, `data/user.html` (status card key fallback)
- `include/Defines.h` (host build bump)
- No interconnect API, protocol, or persisted-data change; no key is removed.

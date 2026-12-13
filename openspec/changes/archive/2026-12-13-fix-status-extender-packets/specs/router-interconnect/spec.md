# Spec Delta

## MODIFIED Requirements

### Requirement: Status API exposes aggregated extender packet totals
On Main, the gateway status (or interconnect status slice used by Status) SHALL expose aggregated **Extender packets sent** and **Extender packets received** as the sum of paired peers’ interconnect packets Out and packets In respectively. When role is Extender or there are no peers, both aggregates SHALL be 0. The same values SHALL also be emitted under the legacy field names `repeaterPacketsTx` and `repeaterPacketsRx`, so a console page loaded before the Repeater→Extender rename keeps rendering the totals.

#### Scenario: Aggregate from peers
- **WHEN** Main has peers with packetsOut 10 and 5 and packetsIn 3 and 2
- **THEN** status reports extender packets sent 15 and received 5 for Status Network

#### Scenario: Legacy console keeps showing totals
- **WHEN** a console page loaded before the rename reads `repeaterPacketsTx` / `repeaterPacketsRx` from `/api/status`
- **THEN** both legacy fields carry the same aggregated values as `extenderPacketsTx` / `extenderPacketsRx`

#### Scenario: Status card matches interconnection table
- **WHEN** the Interconnection table shows a peer with In 196 and Out 126 and it is the only paired peer
- **THEN** the Status Network card shows extender packets received 196 and sent 126 instead of a dash

## ADDED Requirements

### Requirement: Consoles read either aggregate field spelling
Both the operator and the simple-user console SHALL render the extender packet totals from `extenderPacketsTx` / `extenderPacketsRx` when present and SHALL fall back to the legacy `repeaterPacketsTx` / `repeaterPacketsRx` fields, showing a dash only when neither field is present.

#### Scenario: New field present
- **WHEN** `/api/status` carries `extenderPacketsTx` 126 and the page renders the Network card
- **THEN** the card shows 126

#### Scenario: Only legacy field present
- **WHEN** `/api/status` carries only `repeaterPacketsTx` 126
- **THEN** the card still shows 126

#### Scenario: Neither field present
- **WHEN** `/api/status` carries neither spelling
- **THEN** the card shows a dash

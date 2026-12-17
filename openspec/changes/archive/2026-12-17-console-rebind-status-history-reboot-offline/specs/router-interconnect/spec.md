# Spec Delta

## MODIFIED Requirements

### Requirement: Status API exposes aggregated extender packet totals
On Main, gateway status SHALL expose aggregated **Extender packets sent** and **Extender packets received** as the sum of paired peers’ packets Out and packets In (0 with no peers). On Extender, they SHALL report that Extender’s own interconnect packets sent to and received from Main instead of 0. The same values SHALL also be emitted under legacy names `repeaterPacketsTx` / `repeaterPacketsRx`.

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

### Requirement: Extender runtime Main exchange counters
An Extender SHALL track runtime-only counts of successful outgoing exchanges sent to its paired Main peer and accepted incoming exchanges received from that Main peer. These counters SHALL drive the Extender’s `extenderPacketsTx` / `extenderPacketsRx` status Network totals (and legacy aliases). They SHALL NOT be persisted or exported in settings and SHALL reset on boot or when the Main peer is cleared/re-paired.

#### Scenario: Extender counts Main traffic
- **WHEN** an Extender completes outgoing exchanges to Main and accepts incoming exchanges from Main during its current runtime
- **THEN** its runtime Main sent/received counters increase and are used for the Extender Network totals

#### Scenario: Counters are not persisted
- **WHEN** an Extender reboots or exports settings
- **THEN** its Main exchange counters start from runtime state and are not part of persisted interconnect settings

### Requirement: Rebind fallback cancel stops only the target Extender
When the operator cancels a rebind pairing fallback for a device owned by an Extender, Main SHALL send a peer-scoped `search_stop` exchange only to that Extender. It MUST NOT broadcast search stop to other paired Extenders or close an unrelated local search window.

#### Scenario: Peer-scoped stop
- **WHEN** Main cancels rebind fallback for a device with router id matching Extender A
- **THEN** Main sends `search_stop` only to Extender A and Extender A closes its join window

#### Scenario: Other peers and local search stay active
- **WHEN** another Extender or the local radio has an unrelated search window open during that cancel
- **THEN** that unrelated search window remains open

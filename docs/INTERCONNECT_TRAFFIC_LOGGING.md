# Interconnect LOG TRAFFIC

Each paired Extender entity on a Main router has its own **LOG TRAFFIC** boolean
setting (default **false**). It is managed only from Main:

- Interconnection → paired routers table: **Log traffic** column shows **On** / **Off**.
- Click a paired Extender row → paired-router dialog → **LOG TRAFFIC** checkbox →
  **Save**. A successful save closes the dialog.

Saving the value persists it on Main, pushes `logTraffic=1|0` to that Extender over
the existing interconnect `variable` exchange, and broadcasts updated live status.
The value is also re-pushed on Extender boot hello, Main boot/reconnect pushes, and
re-pair. The Extender persists its effective value locally; Main ignores inbound
`logTraffic` variables so peers cannot overwrite Main-owned settings. The setting is
included in interconnect export/import, global settings export/restore, and full
backup restore; files missing the field load it as false.

## Log output

When the flag is true for a Main–Extender pair, both ends emit INFO lines through the
normal host logger (System → Log ring, serial console, and full-log download). When
the flag is false, no new traffic lines are emitted for that pair. Main logs only
traffic attributable to that Extender (matched MAC, or source IP for rejected
inbound/cleartext traffic); unpaired/unknown sources are not attributed to a peer.

**One packet = one complete connection cycle**: connect → exchange → disconnect.
Each side emits **one** traffic line per cycle (initiator TX, listener RX), in both
directions. Internal handshake, request, reply, OK, and disconnect frames are not
logged as separate lines; the cycle result is included in that line. Packet counters
also count one per exchange cycle.

Format:

`Interconnect traffic dir=<TX|RX> peer=<name-or-mac> proto=<ask|pair|exchange> type=<name-or-id> len=<n> payload=<"text"|hex|-> [remote=<ip>] result=<ok|rejected> [reason=<reason>] [extra fields]`

Payload handling:

- If the payload is convertible to readable text (for example `zigbeeChannel=11`,
  `logTraffic=1`, firmware version, or identity name/version fields), the line
  shows only the quoted readable text — never a hex dump.
- Only payloads with no readable content are logged as hex.
- Rejected malformed/oversize packets log a bounded header/prefix.

Representative accepted samples:

```text
Interconnect traffic dir=TX peer=ExtenderA proto=exchange type=zigbee_packet len=4 payload=84010000 remote=192.168.0.25 result=ok
Interconnect traffic dir=RX peer=ExtenderA proto=exchange type=zigbee_packet len=4 payload=84010000 remote=192.168.0.10 result=ok
Interconnect traffic dir=TX peer=ExtenderA proto=exchange type=variable len=16 payload="zigbeeChannel=11" remote=192.168.0.25 result=ok
Interconnect traffic dir=RX peer=ExtenderA proto=exchange type=variable len=16 payload="zigbeeChannel=11" remote=192.168.0.10 result=ok
Interconnect traffic dir=TX peer=ExtenderA proto=ask type=identity len=18 payload="MainRouter|S3-5.1.18" remote=192.168.0.25 result=ok
```

Representative rejected samples:

```text
Interconnect traffic dir=RX peer=ExtenderA proto=exchange type=zigbee_packet len=288 payload=0104000c... remote=192.168.0.25 result=rejected reason=bad_aead
Interconnect traffic dir=RX peer=ExtenderA proto=exchange type=zigbee_packet len=14 payload=0104000c.. remote=192.168.0.25 result=rejected reason=oversize_payload
Interconnect traffic dir=TX peer=ExtenderA proto=exchange type=zigbee_packet len=4 payload=84010000 remote=192.168.0.25 result=rejected reason=peer_offline
Interconnect traffic dir=RX peer=ExtenderA proto=exchange type=variable len=3 payload="bad" remote=192.168.0.25 result=rejected reason=malformed_variable
```

Pairing identity/secret cycles show non-secret identity fields and redact the shared
secret:

```text
Interconnect traffic dir=TX peer=ExtenderA proto=pair type=pair_request len=0 payload=- remote=192.168.0.25 result=ok name=MainRouter mac=aa:bb:cc:dd:ee:ff port=10241 id=3 ch=15 secret=<redacted>
Interconnect traffic dir=RX peer=MainRouter proto=pair type=pair_request len=0 payload=- remote=192.168.0.10 result=ok name=MainRouter mac=aa:bb:cc:dd:ee:ff port=10241 id=3 ch=15 secret=<redacted>
```

Pairing/AEAD shared secret bytes are never logged. Rejected malformed or oversized
packets log a bounded header/prefix rather than unbounded bytes.

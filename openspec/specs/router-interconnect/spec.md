# router-interconnect Specification

## Purpose

Lets multiple gateways form a STAR interconnect: one Main aggregates Zigbee traffic from paired Extender hosts over short AEAD-protected TCP sessions so operators manage remote radios from a single console.

## Requirements

### Requirement: Network role is Main or Extender
The host SHALL persist an interconnect network role of `Main` or `Extender` and a router name of at most 32 characters. Role `Main` SHALL keep today’s single-gateway operator behavior for local Zigbee plus interconnect aggregation. Role `Extender` SHALL forward Zigbee radio traffic to the paired Main and SHALL NOT run Place, Devices, Automation, Cameras, Scenes, Consoles, Security, or full Maintenance/Hardware operator workflows. The term “Extender” replaces the former operator term “Repeater”; the pairing/exchange wire protocol is unchanged, and hosts SHALL still accept the legacy role text `Repeater` where a role string is parsed (persisted data, interconnect import, older operators) without changing behavior.

#### Scenario: Legacy role text accepted
- **WHEN** a role string `Repeater` arrives on the interconnect API or in an imported interconnect slice
- **THEN** the host treats it exactly as role `Extender` and reports the role as `Extender`

#### Scenario: Default role is Main
- **WHEN** interconnect settings have never been saved
- **THEN** network role is `Main`

#### Scenario: Name length enforced
- **WHEN** the operator saves a router name longer than 32 characters
- **THEN** the host rejects the save or truncates consistently so the stored name never exceeds 32 characters

### Requirement: Role change clears peers after double confirmation
Changing network role from Main to Extender or Extender to Main SHALL require two operator confirmations. After the second confirm, the host SHALL clear the paired-router table and peer secrets (including an Extender’s stored Main peer), then SHALL reboot to apply the new role.

#### Scenario: First confirm alone does not clear
- **WHEN** the operator changes role and accepts only the first confirm
- **THEN** the paired table is unchanged

#### Scenario: Second confirm clears peers and reboots
- **WHEN** the operator completes both confirms for a role change
- **THEN** all paired peer records and secrets are removed and the host schedules a restart

### Requirement: One TCP port for pairing and exchange
The host SHALL persist a single interconnect TCP port used for pairing and for all post-pair universal exchanges. Factory default SHALL be **10241**.

#### Scenario: Default port
- **WHEN** the interconnect port has never been saved
- **THEN** the stored port is 10241

### Requirement: Request queue windows interconnect sessions
Because one port serves all exchange traffic and either peer may initiate, the host SHALL queue interconnect jobs in a PSRAM queue of depth **1024**. When the queue is full, the host SHALL reject new jobs (not enqueue them). Pair-to-host SHALL NOT freeze other interconnect sessions; the listener SHALL demultiplex pairing versus universal exchange after the shared handshake.

#### Scenario: Burst is queued
- **WHEN** multiple Zigbee forwards are ready while a session is in flight
- **THEN** later work waits in the queue rather than opening unbounded parallel sessions

#### Scenario: Full queue rejects new
- **WHEN** the interconnect queue already holds 1024 jobs and another job is submitted
- **THEN** the new job is rejected and not enqueued

#### Scenario: Exchange during pairing wait
- **WHEN** Pair-to-host listen is active and a valid universal-exchange session arrives
- **THEN** the host handles that exchange without requiring pairing to finish first

### Requirement: Only pairing and universal exchange protocols
Interconnect SHALL use exactly two protocols: the pairing protocol, and the universal exchange protocol. The host SHALL NOT require TLS/SSL for either.

#### Scenario: Post-pair traffic uses universal exchange
- **WHEN** a paired Extender forwards a Zigbee packet or Main sends checkAlive
- **THEN** the session follows the universal exchange sequence, not a separate ad-hoc protocol

### Requirement: Pairing protocol establishes peer identity and secret
Extender SHALL listen on the interconnect port; Main SHALL connect and run the documented handshake and identity exchange, then both SHALL establish the shared AEAD secret. Main SHALL assign a unique non-zero 4-byte router id and persist the Extender only after the protocol completes successfully.

#### Scenario: Successful pair adds extender
- **WHEN** Main completes the full pairing protocol with a waiting Extender
- **THEN** Main stores that Extender’s name, MAC, IP, port, router id, and shared secret material

#### Scenario: Incomplete pair does not persist
- **WHEN** pairing is cancelled or times out before both OKs
- **THEN** Main does not add a new paired-router row

#### Scenario: Handshake sequence
- **WHEN** Main connects to a waiting Extender for pairing
- **THEN** both sides exchange the fixed handshake (`ImHere` / `copy`) before MAC/name and Main port/secret fields

### Requirement: Universal exchange sequence
A universal exchange SHALL be: TCP connect to the peer interconnect port; handshake `ImHere` / `copy`; a versioned header (`version`, `type`, `len`, nonce) then AEAD ciphertext of the payload at most **256** bytes with AAD bound to the peer MAC; receiver replies **`OK`**; initiator disconnects. Either paired peer MAY initiate. The receiver SHALL NOT send a typed reply body. v1 `version` SHALL be 1.

#### Scenario: Always OK
- **WHEN** a valid AEAD exchange message is accepted
- **THEN** the receiver replies with OK and no typed payload

#### Scenario: Bad AEAD rejected
- **WHEN** the AEAD tag is invalid
- **THEN** the receiver does not apply the payload as a successful exchange

#### Scenario: Oversize payload rejected
- **WHEN** an exchange payload length exceeds 256 bytes
- **THEN** the receiver rejects it without applying it as success

#### Scenario: Unknown version rejected
- **WHEN** the header version is not 1
- **THEN** the receiver rejects the session without applying the payload

### Requirement: Exchange type enum
Universal exchange `type` SHALL be one of: `just_booted` (1), `variable` (2), `check_alive` (3), `zigbee_packet` (4), `search_start` (5), `search_stop` (6), `rebind` (7), `rebind_result` (8). Value 0 is reserved. The host SHALL ignore or reject unknown types without applying them as success.

#### Scenario: Known type accepted
- **WHEN** a paired peer sends type `check_alive` with a valid AEAD blob
- **THEN** the receiver handles checkAlive and replies OK

### Requirement: Rebind exchanges for remote devices
For non-zero `router_id`, Main SHALL send `rebind` to that Extender; the Extender SHALL run local Zigbee rebind and return `rebind_result`. Main SHALL wait up to **30** seconds (same wait for local `router_id` 0 SPI rebind). Outcomes remain success, pairing fallback, or failure; the registry record SHALL stay.

#### Scenario: Remote rebind success
- **WHEN** the operator rebinds a Zigbee device on a paired Extender and local immediate bind succeeds
- **THEN** Main receives rebind_result success and the operator API reports immediate success

#### Scenario: Remote rebind targets only owning router
- **WHEN** the operator rebinds a registered device whose `router_id` matches one paired Extender
- **THEN** Main sends `rebind` only to that Extender and does not open search/rebind on other interconnect peers or the local radio

#### Scenario: Remote rebind fallback
- **WHEN** the Extender falls back to pairing-window rebind for that IEEE
- **THEN** Main receives rebind_result pairing fallback and keeps the registered record

#### Scenario: Rebind timeout
- **WHEN** no rebind_result arrives within 30 seconds
- **THEN** Main reports rebind failure and keeps the registered record

### Requirement: Re-pair same Extender by stored IP then MAC scan
Main SHALL offer **Re pair** for a paired Extender. Re-pair SHALL first attempt pairing to the stored IP/port and SHALL require the answering host MAC to match the stored MAC. If that address has no matching Extender, Main SHALL scan the subnet for the stored MAC and pair automatically when found. If neither path succeeds, re-pair SHALL fail and the peer row SHALL remain until the operator deletes it.

#### Scenario: Stored IP answers with matching MAC
- **WHEN** Re pair is started and the stored IP answers with the stored MAC while Pair to host is active
- **THEN** pairing completes and the same router id is kept

#### Scenario: Stored IP missing falls back to MAC scan
- **WHEN** Re pair cannot reach a matching Extender at the stored IP
- **THEN** Main scans the subnet for the stored MAC and pairs that host, or reports re-pair failed if not found

### Requirement: Re-pair with new keeps router id and device binds
Main SHALL offer **Re-pair with new** on a paired Extender card. That flow SHALL use the same Pair sequence (explicit IP or subnet scan with operator confirm). On success Main SHALL replace the peer’s MAC/IP/secret/name while keeping the same `router_id` and Zigbee channel so registered device binds to that router id stay valid.

#### Scenario: Replacement hardware keeps binds
- **WHEN** the operator completes Re-pair with new against a different MAC while Pair to host is active
- **THEN** the peer row shows the new MAC/IP and devices that stored that router id remain bound to it

### Requirement: Main verifies connecting Extender identity
When a host connects to Main for universal exchange, Main SHALL accept the session only if the peer matches a paired Extender (MAC/secret established at pairing).

#### Scenario: Unknown peer rejected
- **WHEN** an unpaired host connects to Main’s interconnect port for exchange
- **THEN** Main rejects the session without applying the payload

### Requirement: Extender pairing wait is timed and cancellable
On Extender, starting **Pair to host** SHALL listen on the interconnect port for at most **120** seconds, show a modal with countdown and **Cancel**, and blink the host RED status LED at **2 Hz**. The wait SHALL end on successful pairing, Cancel, or timeout.

#### Scenario: Timeout ends wait
- **WHEN** Extender pairing wait reaches 120 seconds with no successful pair
- **THEN** the modal closes, RED blink stops, and the pairing listen ends

#### Scenario: Cancel ends wait
- **WHEN** the operator presses Cancel during Extender pairing wait
- **THEN** the wait ends immediately without completing pairing

### Requirement: Main pairing supports IP and subnet scan
On Main, **Pair** SHALL open a dialog with optional IP, port (default 10241), **Start**, and **Cancel**. When IP is filled, Main SHALL run the pairing protocol toward that address. When IP is empty, Main SHALL scan the local subnet (skipping already-paired Extender IPs), attempt handshake-only discovery, and ask the operator to confirm each found router before running the full pairing protocol.

#### Scenario: Direct IP pair
- **WHEN** the operator enters an IP and port and presses Start
- **THEN** Main connects to that host and runs the full pairing protocol

#### Scenario: Scan finds and confirms
- **WHEN** IP is empty, Start is pressed, and a handshake-capable router is found
- **THEN** Main asks the operator whether that router is the intended peer before completing full pairing

#### Scenario: Operator declines found peer
- **WHEN** the operator answers no to a found peer during scan
- **THEN** Main continues scanning for the next candidate

### Requirement: Main shows paired routers table
When role is Main, Interconnection SHALL show a table of paired routers with Name, MAC, IP, Port, online indicator (green or gray), device count (devices bound to that router id), packets In, and packets Out, plus a **Pair** control below the table. The STAR SHALL allow at most **8** routers total (1 Main + at most **7** paired Extenders). While the Interconnection section is open, the host SHALL push peer live fields (online, packets In/Out, device count, and related status) over WebSocket `/ws/interconnect` so the table refreshes without a manual Reload.

#### Scenario: Online indicator
- **WHEN** a paired Extender answered the latest checkAlive within the configured interval window
- **THEN** its online indicator is green; otherwise it is gray

#### Scenario: Live table refresh on packet counters
- **WHEN** Interconnection is open on Main and a peer’s packets In or Out changes
- **THEN** the Extenders table updates those counts via `/ws/interconnect` without requiring Reset/Save

#### Scenario: Eighth extender rejected
- **WHEN** Main already has 7 paired Extenders and pairing would add another
- **THEN** Main refuses the new peer without dropping existing ones

#### Scenario: Device count non-zero
- **WHEN** Interconnection is open on Main and an Extender has two bound devices
- **THEN** that row’s device count shows 2

### Requirement: Extender shows Main peer status
When role is Extender and a Main has been paired, Interconnection SHALL show that Main’s IP, name, MAC, and online indicator (green or gray).

#### Scenario: Main online on Extender
- **WHEN** the Extender has received Main traffic or checkAlive within the expected interval
- **THEN** the Main online indicator is green

### Requirement: CheckAlive is Main to Extender only
Main SHALL persist checkAlive interval from **5** to **600** seconds (default **60**) and SHALL send `check_alive` exchanges to each paired Extender on that interval. Changing the interval on Main SHALL push it to all Extenders via `variable` exchanges.

#### Scenario: Interval change pushes to extenders
- **WHEN** an admin saves checkAlive interval 30 on Main with two paired Extenders
- **THEN** both Extenders store 30 and use it to judge Main liveness

#### Scenario: Out of range rejected or clamped
- **WHEN** the operator submits checkAlive interval 3 or 900
- **THEN** the host rejects the value or clamps it into 5–600 consistently

### Requirement: Zigbee search interval is Main-owned and shared
Main SHALL own zigbee search interval (search/permit-join window duration) and SHALL share it to Extenders via `variable` on change and after Main reboot. Extenders SHALL apply it for interconnect-driven search.

#### Scenario: Search interval shared after Main reboot
- **WHEN** Main reboots with paired Extenders
- **THEN** Main pushes zigbee search interval to each Extender again via variable exchanges

### Requirement: Zigbee channels are unique and Main-assigned
Every router in the STAR SHALL use a different Zigbee channel. Main SHALL assign each Extender a channel from **11–26** that is not used by Main or by any other paired Extender. Main SHALL set the Extender channel at pairing, on that Extender’s `just_booted`, and whenever Main recalculates assignments, via `variable`. The Extender SHALL apply the received channel locally. Main SHALL refuse pairing if no free channel remains.

#### Scenario: Pairing assigns distinct channel
- **WHEN** Main completes pairing with an Extender while Main uses channel 15 and another Extender uses 20
- **THEN** the new Extender receives a channel other than 15 and 20 in 11–26

#### Scenario: Boot refreshes channel
- **WHEN** a paired Extender sends just_booted
- **THEN** Main includes that Extender’s assigned Zigbee channel in the following variable pushes

#### Scenario: No free channel blocks pair
- **WHEN** all channels 11–26 that Main would use for a new peer are already taken by Main and existing Extenders
- **THEN** Main does not complete pairing for an additional Extender

### Requirement: Extender boot hello then Main variable push
When a paired Extender becomes ready after boot, it SHALL send a `just_booted` exchange including its host firmware version to Main. Main SHALL then push all Main-owned shared settings to that Extender using separate `variable` exchanges (not inside the hello session), including checkAlive interval, zigbee search interval, and that Extender’s Zigbee channel. An Extender SHALL retry this hello when it could not be queued, and SHALL replay it after Main becomes reachable again following an offline period, so a restarted Main re-pushes the shared settings.

#### Scenario: Boot triggers settings refresh
- **WHEN** Extender completes just_booted to Main
- **THEN** Main sends checkAlive interval, zigbee search interval, and Zigbee channel as variable exchanges and each is acknowledged with OK

#### Scenario: Hello replays after Main restart
- **WHEN** an Extender observed Main offline and Main then answers again
- **THEN** the Extender sends `just_booted` again and Main re-pushes the Main-owned shared settings as `variable` exchanges

### Requirement: Zigbee packet uses SPI-equivalent payload
A `zigbee_packet` payload SHALL use the same event format the host already parses from SPI Zigbee events. Main SHALL inject a received `zigbee_packet` into the same ingest path as a local SPI event. An Extender SHALL transmit a received command `zigbee_packet` on its local radio.

#### Scenario: Remote join reaches found path
- **WHEN** Extender forwards a join-shaped zigbee_packet during search and the IEEE is not registered on Main
- **THEN** Main’s found list includes that IEEE with that Extender’s router id

#### Scenario: Local SPI and socket same parser
- **WHEN** Main receives a zigbee_packet whose bytes match a local SpiEvtAttrReport layout
- **THEN** the host status/live pipeline updates as for the equivalent local SPI event

### Requirement: Extender forwards all non-duplicate Zigbee RX
An Extender SHALL forward every Zigbee packet from its local radio to Main as `zigbee_packet`, except duplicates. A duplicate SHALL mean the same IEEE, same SPI command id, and identical payload bytes as a packet already forwarded within a short rolling recent window. The Extender SHALL NOT require a known-device list from Main to filter forwards.

#### Scenario: Non-duplicate report forwarded
- **WHEN** the Extender receives a new Zigbee attribute report from a local device
- **THEN** it sends zigbee_packet to Main

#### Scenario: Duplicate suppressed
- **WHEN** the Extender sees the same IEEE, SPI command, and payload bytes again within the recent window
- **THEN** it does not forward that duplicate to Main

### Requirement: Main routes outbound Zigbee by router id
When Main must send a Zigbee command to a registered device, it SHALL use that device’s `router_id`. Value `0` SHALL mean the local radio. A non-zero id SHALL send a `zigbee_packet` to the matching paired Extender.

#### Scenario: Local device stays on SPI
- **WHEN** Main commands a device whose `router_id` is 0
- **THEN** the command is sent on the local host→slave Zigbee path

#### Scenario: Remote device uses interconnect
- **WHEN** Main commands a device whose `router_id` matches a paired Extender
- **THEN** Main sends zigbee_packet to that Extender and does not enqueue it as a local SPI target for that IEEE

### Requirement: Multi-router search uses search_start and forwarded packets
When Main starts device search, it SHALL open search on the local radio and send `search_start` to all paired Extenders. Found devices SHALL appear from local joins and from forwarded `zigbee_packet` joins; Main SHALL stamp the source router id. Main SHALL send `search_stop` to Extenders when search ends early or is stopped, using the existing exchange formats.

#### Scenario: Remote found via forwarded join
- **WHEN** an Extender’s radio joins an unregistered IEEE during Main-driven search and forwards zigbee_packet
- **THEN** Main’s found table includes that IEEE and identifies the source Extender

#### Scenario: Search start fans out over interconnect
- **WHEN** the operator starts device search on Main while paired Extenders exist
- **THEN** Main sends `search_start` (with the search window seconds) to every paired Extender in addition to opening the local radio search window, independent of whether the local slave link is currently ready

#### Scenario: Search stop fans out over interconnect
- **WHEN** device search ends or is stopped on Main
- **THEN** Main sends `search_stop` to every paired Extender as well as closing the local join window

### Requirement: Main-owned shared settings are applied on the ESP-IDF host
The ESP-IDF host SHALL register the interconnect `variable` apply handler and the local channel / permit-join / UTC-offset providers, so a paired Extender applies `zigbeeChannel`, `checkAliveSec`, `permitJoinOnBootSec`, and `timeZoneUtcOffsetMin` pushed by Main exactly as the Arduino host does, including reconfiguring its slave radio after a channel change.

#### Scenario: First pair receives settings
- **WHEN** an Extender completes pairing with Main without a reboot
- **THEN** the following `variable` exchanges (channel, checkAlive, search interval, UTC offset) are applied and persisted on the Extender and the channel change reconfigures the local radio

#### Scenario: Main reconnects push settings again
- **WHEN** an Extender's outbound exchange to Main fails and later succeeds again
- **THEN** Main re-pushes the shared settings to that Extender over the same `variable` exchanges

### Requirement: Router-scoped device commands use interconnect exchanges
On the host, a registered Zigbee device whose `router_id` matches a paired Extender SHALL send its Zigbee command through the `zigbee_packet` exchange to that Extender, and rebind SHALL use the `rebind` / `rebind_result` exchanges, instead of the local SPI link. Both the Arduino host and the ESP-IDF host SHALL register these interconnect route handlers.

#### Scenario: Remote device command reaches owning Extender
- **WHEN** Main commands a device whose `router_id` equals a paired Extender's router id and that Extender is online
- **THEN** Main enqueues a `zigbee_packet` exchange to that Extender and does not enqueue a local SPI command for that IEEE

#### Scenario: Remote rebind uses rebind exchange
- **WHEN** the operator rebinds a device owned by a paired Extender
- **THEN** Main sends `rebind` to that Extender, waits for `rebind_result` within the timeout, and reports its outcome

### Requirement: Interconnect settings export with global settings
Global settings export and restore SHALL include interconnect configuration (role, router name, port, checkAlive interval, zigbee search interval as owned by this host, paired-router identity fields needed to restore peering, excluding Wi‑Fi credentials). Restore SHALL fully replace the paired-router table from the interconnect slice when that slice is present.

#### Scenario: Export includes interconnect
- **WHEN** an admin exports settings on a Main with one paired Extender
- **THEN** the JSON includes interconnect settings and that paired router’s persisted identity fields

#### Scenario: Restore reapplies paired table
- **WHEN** an admin restores a file that contains interconnect paired routers different from the current table
- **THEN** the host fully replaces the paired table from that slice (peers absent from the file are removed)

### Requirement: Offline peer affects device command UX
When a device’s `router_id` refers to a paired Extender that is offline, Main SHALL present that device as interconnect-offline (distinct from local radio unknown) and SHALL NOT send Zigbee commands to it as if the Extender were reachable; the operator-facing result SHALL state the router is offline. Local `router_id` 0 devices SHALL keep today’s online rules.

#### Scenario: Command blocked when extender offline
- **WHEN** the operator commands a device whose Extender online indicator is gray
- **THEN** the command is not sent over interconnect and the UI/API indicates the router is offline

### Requirement: Orphan device router_id can be reassigned from Main
On Main, when a registered Zigbee device’s `router_id` refers to an Extender that is no longer paired, the operator MUST be able to change that device’s `router_id` to **local** (`0`) or to a currently paired Extender’s id through the device dialog Save path, without deleting the device. After Save, Zigbee command routing MUST use the new `router_id` (local radio for `0`, or the matching peer for a non-zero id) under existing interconnect command rules.

#### Scenario: Reassign orphan to local
- **WHEN** a registered device has `router_id` 4, peer 4 is unpaired, and the operator Saves with local selected
- **THEN** the device’s stored `router_id` is 0 and later commands use the local radio path

#### Scenario: Reassign orphan to another paired Extender
- **WHEN** a registered device is orphaned from `router_id` 4 and the operator Saves with paired Extender id 2 selected
- **THEN** the device’s stored `router_id` is 2 and later commands target peer 2 when that peer is online

### Requirement: Paired Extender device count reflects bound devices
On Main, each paired Extender’s live **device** count SHALL equal the number of registered Zigbee devices whose `router_id` matches that peer’s router id. The count SHALL update when devices are added, removed, or rebound so Status and the Interconnection paired table do not stay at zero while remote devices exist.

#### Scenario: Remote devices counted
- **WHEN** Main has a paired Extender with router id 3 and three registered devices with `router_id` 3
- **THEN** that Extender’s device count is 3 on the paired table and in interconnect status payloads

#### Scenario: Local devices excluded
- **WHEN** registered devices use `router_id` 0 and one Extender is paired
- **THEN** that Extender’s device count does not include those local devices

### Requirement: Status Interconnection exposes queue and peer versions
The gateway status / interconnect live payload used by Status SHALL expose interconnect queue used and depth and each paired peer’s last known host VERSION so the Status Interconnection widget can render them. Queue used/depth NEED NOT be the operator-facing placement on the Interconnection settings tab.

#### Scenario: Status can show queue
- **WHEN** Status polls while the interconnect queue holds 0 of 1024 jobs
- **THEN** the status/interconnect payload provides used 0 and depth 1024 for Status

#### Scenario: Peer version available
- **WHEN** a paired Extender has reported host version during checkAlive or hello
- **THEN** the peer live fields include that host version for Status

### Requirement: Interconnect import fully overrides paired table
Maintenance Interconnection import and the interconnect slice of global settings restore SHALL fully replace the paired-router table from the file (no MAC-authoritative keep). Absent peers are removed; new peers are added within the seven-Extender cap; channel conflicts trigger reassignment.

#### Scenario: Import fully replaces peers
- **WHEN** Main has two paired Extenders and an import lists only one different MAC set
- **THEN** after import the paired table matches the file (within cap) and the previous two peers are not kept solely because their MACs were already local

#### Scenario: Import adds within cap
- **WHEN** Main has one paired Extender and an import lists that peer plus additional peers within the seven-Extender limit
- **THEN** the resulting table matches the import set

### Requirement: Main pushes time zone offset to Extenders
When network role is Main and the operator saves a UTC time-zone offset (minutes from UTC, 30-minute steps), the host SHALL push that offset to all paired Extenders via the interconnect variable exchange (same Main-owned push path as other shared settings). An Extender SHALL apply the received offset to its local wall-clock / NTP configuration and SHALL NOT treat a conflicting local Hardware edit as authoritative.

#### Scenario: Save on Main updates paired Extenders
- **WHEN** Main saves timeZoneUtcOffsetMin 180 with two online paired Extenders
- **THEN** both Extenders receive and apply offset +180 minutes

#### Scenario: Boot hello refreshes offset
- **WHEN** a paired Extender completes just_booted with Main
- **THEN** Main includes the current UTC offset in the shared variable push to that peer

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

### Requirement: Shared-settings re-apply is change-gated and does not reset unchanged slave

When a host receives interconnect `variable` exchanges for Main-owned shared settings, it SHALL compare the received value with the current effective value and persist/apply only values that actually changed. This applies to both Main and Extender roles and preserves existing interconnect exchanges, payloads, ports, AEAD framing, and pairing.

#### Scenario: Identical channel push is a no-op

- **WHEN** an Extender already uses channel 11 and Main re-pushes `zigbeeChannel=11`
- **THEN** the Extender keeps channel 11, does not rewrite main settings for that value, and does not reset its local C6 slave

#### Scenario: Changed channel still applies once

- **WHEN** the Extender is on channel 11 and Main pushes `zigbeeChannel=15`
- **THEN** the Extender persists channel 15 and resets/reconfigures its local slave once for that change

#### Scenario: Identical other shared variables are a no-op

- **WHEN** an Extender receives `permitJoinOnBootSec`, `checkAliveSec`, or `timeZoneUtcOffsetMin` with values equal to its current settings
- **THEN** it does not persist redundant settings writes and its slave is not reset

#### Scenario: Main role is protected too

- **WHEN** a host operating in Main role receives a duplicate shared-variable exchange with no value change
- **THEN** it applies the same change-detection rule and does not trigger a slave reset

### Requirement: Extender reconnect hello does not accumulate duplicates

An Extender SHALL queue at most one reconnect `just_booted` replay hello per offline-to-online recovery instead of re-enqueueing a forced hello on every retry tick while Main is marked offline, while preserving the existing Main settings re-push behavior and wire format.

#### Scenario: Offline period queues one hello

- **WHEN** an Extender marks Main offline and remains offline for several seconds longer than the reconnect settle delay
- **THEN** at most one reconnect `just_booted` exchange is waiting in its outbound queue

#### Scenario: Main reconnect still gets settings push

- **WHEN** Main becomes reachable again after that offline period and drains the queued hello
- **THEN** Main still re-pushes the shared `variable` settings and the Extender applies only those values that changed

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

### Requirement: Per-Extender LOG TRAFFIC setting is Main-owned and persists

Main SHALL persist a separate boolean LOG TRAFFIC setting for each paired Extender entity, default false, and SHALL be its only writer. The setting SHALL round-trip through peer persistence, status/live JSON, interconnect and global settings export/restore, and full backup restore; same-router-id re-pair/replace SHALL preserve it, missing legacy fields SHALL load false, and peer removal SHALL clear it.

#### Scenario: New peer defaults false

- **WHEN** Main pairs a new Extender and reads that peer's settings
- **THEN** the peer's LOG TRAFFIC value is false

#### Scenario: Each Extender has its own value

- **WHEN** Main enables LOG TRAFFIC on Extender A while Extender B remains unchanged
- **THEN** status and export JSON show A's logTraffic true and B's false

#### Scenario: Value survives reboot and export/restore

- **WHEN** Main saves LOG TRAFFIC true for an Extender, reboots, and later restores settings from an export carrying that peer
- **THEN** the peer still reports LOG TRAFFIC true after reboot and after restore

#### Scenario: Legacy interconnect files default false

- **WHEN** Main imports an interconnect slice whose peer lacks a `logTraffic` field
- **THEN** that peer loads with LOG TRAFFIC false

#### Scenario: Re-pair keeps the entity setting

- **WHEN** Main re-pairs the same Extender or replaces it with new hardware while keeping the same router id
- **THEN** the peer's stored LOG TRAFFIC value is preserved

#### Scenario: Deleting the peer clears the setting

- **WHEN** Main deletes a paired Extender with LOG TRAFFIC true and later pairs that hardware again
- **THEN** the new peer record starts with LOG TRAFFIC false

### Requirement: Main pushes LOG TRAFFIC to the owning Extender

Main SHALL push a peer's LOG TRAFFIC value to that Extender only, using the existing `variable` exchange (`logTraffic=0|1`), on setting change, Extender boot hello, Main boot/reconnect settings push, and re-pair. The Extender SHALL apply and persist its effective value, default false when never received, persisting only when it changes. Main SHALL ignore inbound `logTraffic` variables.

#### Scenario: Change pushes only to target Extender

- **WHEN** Main saves LOG TRAFFIC true for Extender A while Extender B is paired
- **THEN** Extender A receives `logTraffic=1` and Extender B receives no logTraffic change

#### Scenario: Extender applies and persists the value

- **WHEN** an Extender receives `logTraffic=1` from its paired Main
- **THEN** it persists the effective value and logs interconnect traffic to and from Main, including after its own reboot

#### Scenario: Boot and reconnect push refresh the value

- **WHEN** an Extender sends `just_booted` or Main reconnects and re-pushes shared settings
- **THEN** Main includes that Extender's current `logTraffic` value in the variable push

#### Scenario: Offline Extender catches up after reconnect

- **WHEN** Main changes an offline Extender's LOG TRAFFIC value and that Extender later reconnects
- **THEN** the Extender receives and applies the current Main-owned value

#### Scenario: Identical value is a no-op

- **WHEN** an Extender already has effective LOG TRAFFIC true and Main pushes `logTraffic=1` again
- **THEN** it does not rewrite settings or reset its slave radio

#### Scenario: Main ignores inbound logTraffic variable

- **WHEN** a Main-role host receives a `logTraffic` variable exchange
- **THEN** no paired peer's Main-owned LOG TRAFFIC value changes

### Requirement: Interconnect API manages per-peer LOG TRAFFIC

The interconnect HTTP API SHALL provide an admin-only Main action to set one paired Extender's LOG TRAFFIC value by MAC and boolean, persist it, push it to that Extender, and broadcast updated live peer status. Non-admin requests, non-Main roles, missing/invalid values, and unknown MACs SHALL be rejected without changing state.

#### Scenario: Admin toggles a peer setting

- **WHEN** an admin on Main posts the LOG TRAFFIC action with a paired Extender's MAC and true
- **THEN** the response succeeds, the value is persisted, live status reports it, and the push is queued for that Extender

#### Scenario: Non-admin denied

- **WHEN** a signed-in non-admin user posts the LOG TRAFFIC action
- **THEN** the request is rejected and no peer value changes

#### Scenario: Invalid target or value rejected

- **WHEN** the MAC is not paired, the body lacks a boolean value, or the host role is Extender
- **THEN** the request is rejected and no state changes

### Requirement: Enabled LOG TRAFFIC logs every interconnect packet

When LOG TRAFFIC is true for a pair, Main (for traffic attributable to that Extender) and that Extender SHALL each emit one INFO log line per complete connection cycle (connect through exchange to disconnect), in both directions, not per internal frame. Lines SHALL include direction, peer, protocol/type, length, payload (readable text when convertible, else hex; bounded if malformed), and accepted/rejected reason. Key material MUST be redacted. When false, no lines are emitted.

#### Scenario: Readable payload is unfolded

- **WHEN** LOG TRAFFIC is true and a packet carries a payload convertible to readable text such as a `variable` value, firmware version, or identity fields
- **THEN** the log line shows the payload as quoted readable text only (no hex dump); hex is shown only when the payload is not convertible to readable text

#### Scenario: One line per connection cycle

- **WHEN** a connection cycle connects, completes its handshake and exchange, and disconnects
- **THEN** each side emits exactly one traffic line for that cycle, not separate handshake, request, reply, or OK lines

#### Scenario: Accepted exchange logged at both ends

- **WHEN** LOG TRAFFIC is true and Main sends a `zigbee_packet` exchange to Extender A
- **THEN** Main logs one TX line and Extender A logs one RX line with the cycle type, length, payload, and accepted outcome

#### Scenario: Extender-to-Main packet logged at both ends

- **WHEN** LOG TRAFFIC is true and Extender A forwards a local Zigbee event to Main
- **THEN** Extender A logs one TX line and Main logs one RX line for that exchange cycle

#### Scenario: Disabled pair emits no traffic log lines

- **WHEN** LOG TRAFFIC is false for a pair and they exchange packets
- **THEN** neither peer emits the new traffic log lines

#### Scenario: Main isolates enabled peers

- **WHEN** Extender A has LOG TRAFFIC true and Extender B has it false and both exchange packets with Main
- **THEN** Main logs traffic-line entries only for Extender A

#### Scenario: Secrets are redacted

- **WHEN** enabled traffic logging captures pairing, re-pair, or exchange key material
- **THEN** shared secret bytes never appear in the log line and are shown as redacted

### Requirement: Packet counters count connection cycles once

Each interconnect exchange connection cycle (connect through exchange to disconnect) SHALL count as one packet in both directions: the initiator increments packets Out once on success and the listener increments packets In once on accepted exchange, including forwarded Zigbee packets, without counting internal frames or double-counting a cycle.

#### Scenario: Main inbound Zigbee cycle counts once

- **WHEN** Main accepts a forwarded `zigbee_packet` exchange cycle from a paired Extender
- **THEN** that peer's packets In increases by exactly one for the cycle

#### Scenario: Both directions and Extender totals

- **WHEN** Main and its paired Extender complete an exchange cycle successfully
- **THEN** Main's packets Out and the Extender's Main packets In increase once, and in the reverse direction the Extender's Main packets Out and Main's peer packets In increase once

### Requirement: Rejected interconnect packets are logged when enabled

When LOG TRAFFIC is true for the pair, both peers SHALL log every rejected or failed interconnect connection cycle attributable to that peer as one rejected line per side, covering bad handshake, invalid version, oversize, bad AEAD, malformed/unknown payload, offline/queue-full drops, and connect/handshake/OK/timeout failures. Lines SHALL include direction, peer, bounded bytes, and reason; unattributable packets on Main are not logged under any peer.

#### Scenario: Bad AEAD on Main logged for enabled Extender

- **WHEN** LOG TRAFFIC is true for Extender A and an AEAD-invalid frame arrives from A
- **THEN** Main emits an RX rejected traffic line attributed to A with reason `bad_aead`

#### Scenario: Invalid version and oversize logged

- **WHEN** LOG TRAFFIC is true and a peer receives a frame with an unsupported version or oversized payload length
- **THEN** the receiver logs a rejected line with that reason and the bounded header/prefix bytes

#### Scenario: Outbound failure logged

- **WHEN** LOG TRAFFIC is true and an outbound exchange is rejected because the peer is offline, the queue is full, or connect/handshake/OK times out
- **THEN** the sender logs a rejected line with the failure reason

#### Scenario: Malformed application payload logged

- **WHEN** LOG TRAFFIC is true and an authenticated exchange has an unknown type or malformed payload
- **THEN** the receiver logs a rejected line with the malformed/unknown reason

#### Scenario: Unknown sender on Main is not attributed

- **WHEN** an unpaired source sends a rejected frame to Main and no enabled paired Extender matches its source address
- **THEN** Main emits no per-Extender LOG TRAFFIC line for that frame

### Requirement: Search commands are sent once per action with bounded failure retry
Main SHALL attempt one existing `search_start` or `search_stop` exchange per paired Extender per operator search action, regardless of cached online state. On transport failure only, it MAY retry that exchange at most two times, 1 s apart; it SHALL NOT use periodic timers or short retry bursts and SHALL NOT require or accept Extender search state. Wire types, payloads, AEAD, and OK SHALL remain unchanged.

#### Scenario: Stale offline flag still attempts search start
- **WHEN** the operator starts search on Main and a paired Extender is reachable but its cached online flag is false
- **THEN** Main still enqueues the existing `search_start` exchange for that Extender instead of dropping it as peer-offline

#### Scenario: Stale offline flag still attempts search stop
- **WHEN** search is stopped on Main and a paired Extender’s cached online flag is false
- **THEN** Main still enqueues the existing `search_stop` exchange for that Extender

#### Scenario: Failed delivery retries are bounded
- **WHEN** a Main search exchange fails at transport
- **THEN** Main retries the same existing exchange at most two times with a 1 s spaced delay and then stops retrying

#### Scenario: No periodic resend while active
- **WHEN** a master search session stays active
- **THEN** Main does not send additional `search_start` packets to Extenders on periodic ticks before the session ends

#### Scenario: Interconnect wire format unchanged
- **WHEN** Main sends search start or stop and an Extender receives it
- **THEN** the exchange uses the existing message types, payload bytes, AEAD session, and OK reply without any new field or state report

### Requirement: Extender obeys search commands with local reset sequence
On receiving `search_start`, an Extender SHALL execute a local close-join command, wait 0.5 s without blocking, then open its local join window for the requested seconds, regardless of its previously believed join state. On `search_stop` it SHALL cancel any pending open and close its local join window. If its local slave is not ready, the Extender SHALL keep one desired command pending and issue it once ready instead of dropping it or reporting state to Main.

#### Scenario: Search start obeys close-pause-open
- **WHEN** an Extender receives `search_start` with seconds 180 while its local join window may already be open
- **THEN** it sends a close command to its local slave, waits 0.5 s, and then sends an open command for 180 s

#### Scenario: Search stop cancels pending open
- **WHEN** an Extender receives `search_stop` while a search start reset sequence is still in its 0.5 s pause or while its local window is open
- **THEN** it cancels the pending open and closes its local join window

#### Scenario: Extender command retained until local slave ready
- **WHEN** `search_start` or `search_stop` arrives while the Extender’s local slave link or Zigbee start is not ready
- **THEN** the Extender keeps one desired local command and sends the close/open sequence once the existing slave-ready state allows it, without spamming repeated SPI frames

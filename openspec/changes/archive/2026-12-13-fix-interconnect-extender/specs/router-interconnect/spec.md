# Spec Delta

## MODIFIED Requirements

### Requirement: Main-owned shared settings are applied on the ESP-IDF host
The ESP-IDF host SHALL register the interconnect `variable` apply handler and the local channel / permit-join / UTC-offset providers, so a paired Extender applies `zigbeeChannel`, `checkAliveSec`, `permitJoinOnBootSec`, and `timeZoneUtcOffsetMin` pushed by Main exactly as the Arduino host does, including reconfiguring its slave radio after a channel change.

#### Scenario: First pair receives settings
- **WHEN** an Extender completes pairing with Main without a reboot
- **THEN** the following `variable` exchanges (channel, checkAlive, search interval, UTC offset) are applied and persisted on the Extender and the channel change reconfigures the local radio

#### Scenario: Main reconnects push settings again
- **WHEN** an Extender's outbound exchange to Main fails and later succeeds again
- **THEN** Main re-pushes the shared settings to that Extender over the same `variable` exchanges

### Requirement: Multi-router search uses search_start and forwarded packets
When Main starts device search, it SHALL open search on the local radio and send `search_start` to all paired Extenders. Found devices SHALL appear from local joins and from forwarded `zigbee_packet` joins; Main SHALL stamp the source router id. Main MAY send `search_stop` to Extenders when search ends early.

#### Scenario: Remote found via forwarded join
- **WHEN** an Extender’s radio joins an unregistered IEEE during Main-driven search and forwards zigbee_packet
- **THEN** Main’s found table includes that IEEE and identifies the source Extender

#### Scenario: Search start fans out over interconnect
- **WHEN** the operator starts device search on Main while paired Extenders exist
- **THEN** Main sends `search_start` (with the search window seconds) to every paired Extender in addition to opening the local radio search window, independent of whether the local slave link is currently ready

#### Scenario: Search stop fans out over interconnect
- **WHEN** device search ends or is stopped on Main
- **THEN** Main sends `search_stop` to every paired Extender as well as closing the local join window

### Requirement: Router-scoped device commands use interconnect exchanges
On the host, a registered Zigbee device whose `router_id` matches a paired Extender SHALL send its Zigbee command through the `zigbee_packet` exchange to that Extender, and rebind SHALL use the `rebind` / `rebind_result` exchanges, instead of the local SPI link. Both the Arduino host and the ESP-IDF host SHALL register these interconnect route handlers.

#### Scenario: Remote device command reaches owning Extender
- **WHEN** Main commands a device whose `router_id` equals a paired Extender's router id and that Extender is online
- **THEN** Main enqueues a `zigbee_packet` exchange to that Extender and does not enqueue a local SPI command for that IEEE

#### Scenario: Remote rebind uses rebind exchange
- **WHEN** the operator rebinds a device owned by a paired Extender
- **THEN** Main sends `rebind` to that Extender, waits for `rebind_result` within the timeout, and reports its outcome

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

### Requirement: Extender boot hello then Main variable push
When a paired Extender becomes ready after boot, it SHALL send a `just_booted` exchange including its host firmware version to Main. Main SHALL then push all Main-owned shared settings to that Extender using separate `variable` exchanges (not inside the hello session), including checkAlive interval, zigbee search interval, and that Extender’s Zigbee channel. An Extender SHALL retry this hello when it could not be queued, and SHALL replay it after Main becomes reachable again following an offline period, so a restarted Main re-pushes the shared settings.

#### Scenario: Boot triggers settings refresh
- **WHEN** Extender completes just_booted to Main
- **THEN** Main sends checkAlive interval, zigbee search interval, and Zigbee channel as variable exchanges and each is acknowledged with OK

#### Scenario: Hello replays after Main restart
- **WHEN** an Extender observed Main offline and Main then answers again
- **THEN** the Extender sends `just_booted` again and Main re-pushes the Main-owned shared settings as `variable` exchanges

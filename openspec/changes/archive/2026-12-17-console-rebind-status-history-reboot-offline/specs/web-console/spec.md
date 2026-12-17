# Spec Delta

## MODIFIED Requirements

### Requirement: Firmware Update warns before host reboot

When the host is about to restart after a successful firmware write, the Update card SHALL show a warning that the router will reboot, SHALL count down the 120-second wait, start probing the router 5 seconds after the wait begins, and poll in the background until a response carries a boot ID different from the baseline captured before the update or the 120-second wait expires. An HTTP answer with the old boot ID, a missing boot ID, or a network failure MUST NOT settle the wait as success.

#### Scenario: Router returns within wait

- **WHEN** the host restarts after firmware apply and a polling response carries a different `X-Router-Boot-Id` within the wait deadline
- **THEN** the Update card reports that the update finished successfully

#### Scenario: Router wait times out

- **WHEN** no response with a new boot ID arrives before the wait deadline expires
- **THEN** the Update card reports a wait timeout error

### Requirement: Update card hosts firmware progress inline

System → Update SHALL show firmware upload and joined-update progress on the Update card itself. The card SHALL include the three phase labels and percent bars (upload to master, RF firmware update, write on master), live status text, the post-host-write reboot wait (countdown and background boot-ID probing), and a way to clear the progress UI when the update is closeable. The console MUST NOT require a separate modal dialog overlay for these controls.

#### Scenario: Progress on the card

- **WHEN** the operator starts a firmware update from System → Update
- **THEN** phase percents and status text appear on the Update card without opening a modal overlay

#### Scenario: Reboot wait on the card

- **WHEN** the host is about to restart after a successful firmware write
- **THEN** the Update card shows the reboot warning, countdown, and boot-ID wait result on the card

### Requirement: Hardware history retention and slab size
System → Internal DB SHALL show Max History store days (1–60, default 7), History sweep interval minutes (1–120, default 10), Maximum history size in KiB (default **3072**), and **Entry size** as a hard choice of 128, 256, 384, 512, 768, 1024, 1536, or 2048 (default 1024). `/api/hardware` SHALL round-trip these fields, clamp out-of-range days, sweep interval, and maximum size to the firmware min/max, map an invalid Entry size to the nearest allowed choice (tie → 1024), and apply slab size and entry size at next boot. Only `isAdmin` SHALL use Internal DB for these settings. Hardware SHALL NOT host these history retention/slab fields after the move.

#### Scenario: Defaults on first open
- **WHEN** an admin opens Internal DB and history settings were never saved
- **THEN** days show 7, sweep interval shows 10, Maximum history size shows 3072, and Entry size shows 1024

#### Scenario: Out-of-range days clamp
- **WHEN** POST `/api/hardware` sends Max History store days `0` or `61`
- **THEN** the host stores the firmware minimum or maximum and does not respond 400 for that field

#### Scenario: Invalid entry size snaps
- **WHEN** POST `/api/hardware` sends Entry size `300`
- **THEN** the host stores the nearest allowed size and does not respond 400 for that field

### Requirement: Status Network shows extender packet totals
Status **Network** SHALL add **Extender packets sent** and **Extender packets received**. On Main these are sums of peer packets Out / In; in role Extender they SHALL be that Extender’s own interconnect packets sent to and received from its Main peer instead of 0. Both Status pages MUST match and values MUST come from the gateway status API.

#### Scenario: Summed peer counters on Main
- **WHEN** Status is open on Main with two paired Extenders whose packets Out are 10 and 5 and packets In are 3 and 2
- **THEN** Network shows Extender packets sent 15 and Extender packets received 5

#### Scenario: No peers
- **WHEN** Status is open on Main with no paired Extenders
- **THEN** Network shows Extender packets sent 0 and Extender packets received 0

## ADDED Requirements

### Requirement: Maintenance reboot shows a reboot wait dialog
After the second Maintenance reboot confirmation is accepted and the reboot request is sent, the operator console SHALL show a blocking wait-for-reboot dialog with the same 120-second countdown, 5-second probe start, status, success/error result, and Close pattern as the firmware-update reboot wait. The dialog SHALL appear on both Main and Extender roles. Success SHALL require observing a new `X-Router-Boot-Id` from the router; responses with the old boot ID MUST NOT settle the dialog.

#### Scenario: Confirmed reboot opens wait dialog
- **WHEN** an admin confirms both Maintenance reboot prompts
- **THEN** the reboot wait dialog appears with the countdown and waiting status instead of only updating a hidden Update card

#### Scenario: Old boot answers keep dialog waiting
- **WHEN** the router still responds with the pre-reboot boot ID while saving its internal database before reset
- **THEN** the reboot wait dialog stays in the waiting state

#### Scenario: New boot settles dialog
- **WHEN** a polling response after the reboot carries a different `X-Router-Boot-Id`
- **THEN** the dialog shows the reboot success result with Close available

#### Scenario: Reboot wait timeout
- **WHEN** no response with a new boot ID arrives before the wait deadline expires
- **THEN** the dialog shows the wait timeout error with Close available

#### Scenario: Extender role keeps reboot wait
- **WHEN** an admin confirms Maintenance reboot on an Extender
- **THEN** the same reboot wait dialog is shown and confirmed by a new boot ID

### Requirement: Extender Status Network shows its sent and received packets
On an Extender, Status **Network** SHALL show that Extender’s own interconnect packets sent to and received from Main in the Extender packets sent / Extender packets received rows, on both operator and simple-user pages. Before any exchange they SHALL show 0 / 0. The Status Interconnection widget SHALL remain unchanged (queue, paired router labels, online dot, and version only).

#### Scenario: Extender shows own traffic
- **WHEN** an Extender has sent 12 exchanges to Main and received 20 exchanges from Main
- **THEN** Status Network shows Extender packets sent 12 and Extender packets received 20

#### Scenario: Extender before traffic
- **WHEN** an Extender is paired but has not exchanged packets with Main yet
- **THEN** Status Network shows Extender packets sent 0 and Extender packets received 0

#### Scenario: Interconnection widget restored
- **WHEN** Status is open on Main or Extender
- **THEN** the Interconnection widget shows only its original queue/router/online/version rows and no per-router sent/received counters

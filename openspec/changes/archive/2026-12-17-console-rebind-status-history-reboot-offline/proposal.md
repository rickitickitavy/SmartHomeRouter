# Proposal

## Why

The console has several operational gaps that produce stale or misleading UI after common actions:

1. Cancelling a device edit dialog after a rebind pairing fallback leaves the target Extender searching.
2. The Status Interconnection widget does not show packets sent/received for Extenders (or the Main peer on an Extender).
3. History retention cannot be set above 20 days.
4. Confirming Maintenance reboot gives no visible reboot-wait UI, unlike the firmware update flow.
5. Reboot waits treat any HTTP answer as proof of reboot, so a host still saving its internal DB can look “back” before it actually resets.
6. The blocking Disconnected modal appears too eagerly after tab switches/network blips, and actions attempted during a brief disconnect are lost instead of replayed.

## What Changes

- **Cancellable rebind fallback.** Closing/cancelling the device edit dialog that started a rebind pairing fallback stops permit-join on that device’s router only (local or the owning Extender), without deleting the device record or stopping search on other routers. A rebind still in flight when the dialog closes cancels its fallback as soon as the fallback result arrives.
- **Extender packets sent/received in Status Network.** The Status Network widget (not Interconnection) shows Extender packet totals: on Main as the sum of paired Extenders' packets Out/In, and on an Extender as that Extender's own interconnect traffic sent/received with Main instead of 0. The Interconnection widget stays unchanged.
- **History retention up to 60 days.** Max History store days accepts and clamps the range 1–60 (default 7) in firmware, Internal DB UI, settings export/restore and native history stubs.
- **Maintenance reboot wait dialog.** After the two Maintenance reboot confirmations, the operator console shows a blocking wait-for-reboot dialog with the same countdown/status/result pattern as the firmware update reboot wait, including on Extenders.
- **Boot-ID-based reboot confirmation.** The host generates a random boot ID once per boot and returns it as an HTTP response header on every response. Before triggering a Maintenance reboot or starting a firmware update, the console asks the router for the current boot ID. Reboot wait starts probing 5 seconds after the restart/update finishes and allows up to 120 seconds; it succeeds only when a response carries a different boot ID, and responses with the old ID (or no ID) are ignored as “not rebooted yet”. This applies to both Maintenance reboot and firmware-update reboot waits.
- **Graceful short disconnects for simple users.** On the simple-user control page only, the blocking Disconnected modal appears only after the page has been active and continuously disconnected for more than 5 seconds. During a shorter disconnect/reconnect window, the same animated reconnecting icon appears as an overlay on the full-screen button without blocking the page. Simple-user control actions (device/covering/group commands and assigned automation/console actions) are retained in memory as coalesced desired-state intents per target and sent once connectivity returns; repeated taps collapse to the latest desired state, avoiding a generic HTTP replay queue. The operator console keeps its existing disconnect modal behavior.

## Capabilities

### New Capabilities

- `router-boot-id`: Random per-boot host identity returned as an HTTP response header on every response, consumed by the console to verify that a `reboot` or firmware-update restart actually happened before reporting success.

### Modified Capabilities

- `zigbee-device-rebind`: Cancelling/dismissing the device dialog after a pairing-fallback rebind stops that target router’s search only.
- `router-interconnect`: Status extender packet totals on an Extender role report that Extender's Main-peer interconnect traffic instead of 0; Main aggregation is unchanged.
- `historical-data`: Max History store days supports up to 60 days.
- `web-console`: Status Network shows Extender packets sent/received on an Extender too (Interconnection widget unchanged); Internal DB days range becomes 1–60; Maintenance reboot shows a reboot-wait dialog; update and Maintenance reboot waits confirm a new `router-boot-id`; simple-user page gets the 5-second disconnect grace, short-disconnect inline icon, and coalesced pending control intents.
- `console-connection-overlay`: On the simple-user page the Disconnected modal requires >5 seconds of active-page disconnection; shorter interruptions show an animated reconnect icon over the full-screen button; simple-user control actions coalesce as pending desired-state intents until restored; operator behavior is unchanged; reboot waits (including Maintenance) are exempt.

## Impact

- Console UI: `data/index.html`, `data/user.html`, `data/css/all.css` (rebind cancel, restored Interconnection widget, reboot wait dialog, boot-ID wait, simple-user 5s disconnect behavior, inline reconnect icon, coalesced pending control intents).
- Host HTTP: boot ID generation at host boot and response header injection for all responses; `GET /api/devices/rebind/cancel` (or equivalent authenticated cancel path); targeted interconnect search stop; per-peer/Main packet counters in interconnect status; history retention max 60 in `include/Defines.h` and matching bounds; firmware version host build bump (`S3-5.1.07` / `P4-5.1.07`), slave unchanged.
- No joined firmware ZIP format, slave SPI OTA, firmware apply order, or slave source changes.

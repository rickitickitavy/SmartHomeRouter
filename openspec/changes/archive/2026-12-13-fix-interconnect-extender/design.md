# Design

## Context

See proposal.md — Why.

- `RouterInterconnect` (shared `src/RouterInterconnect.cpp`) already owns the
  pairing protocol, the universal exchange, `just_booted` / `variable` /
  `search_start` handling and the outbound queue. It is compiled for the ESP-IDF
  host unchanged; the only things missing are product callbacks the Arduino
  host supplies in `src/main.cpp` (`setVariableApplyHandler`, the three
  providers, `setApplyZigbeeChannelHandler`, `setRemoteSpiCommandHandler`,
  `setRemoteRebindHandler`) and the `interconnectBroadcastSearch` call in the
  device-search start/stop path.
- `src/main.cpp` (Arduino host) is not built by any current PlatformIO env and
  stays as the parity reference. The ESP-IDF host entry points are
  `hostInterconnectMainBegin()` (after Wi-Fi is up) and `hostServicesUpdate()`
  (pump from the host service task).
- Old repeaters inside the deployed network speak the same exchange protocol,
  so enum values, payload layouts, AEAD framing, header version, port defaults
  and pairing handshake must not move.

## Goals / Non-Goals

**Goals:**

- The ESP-IDF host behaves exactly like the Arduino host for interconnect
  (settings apply, search fan-out, remote commands/rebinds, Main reconnect
  replay) while the wire protocol stays byte-identical.
- Operator term “Extender” everywhere in the console/specs, legacy `Repeater`
  role text still accepted.

**Non-Goals:**

- Changing `InterconnectMsgType`, payload formats, AEAD AAD/nonce layout, header
  version, queue semantics, pairing steps or timeouts for on-wire exchanges.
- Querying Main on the extender connection (would require a new exchange type or
  an extra byte on an existing request type — that is a protocol change; the
  package must stay compatible with stock firmware).
- Reworking the subnet-scan semantics or the re-pair flows.

## Decisions

1. **Register handlers once in `hostInterconnectMainBegin()`** with function-
   pointer/lambda callbacks, mirroring `src/main.cpp` semantics line for line
   (`atoi` + the same ranges, `saveMain(false)`, slave `setSettingsSource`,
   `resetSlaveSynchronous` for channel apply). Alternatives: a new
   `HostInterconnectCallbacks.cpp` — rejected, no additional separation value
   and it would duplicate registration.
2. **Apply a received `zigbeeChannel` from the host service task**, not from the
   interconnect queue worker: the Arduino host defers it to its main loop
   (`hostZigbeeApplyPending`). The handler only sets the pending flag; the
   pump resets the slave and, on Main, re-pushes variables, matching Arduino.
3. **Reuse `broadcastSearch()` on `RouterInterconnect`** for the fan-out instead
   of duplicating the loop in `HostDeviceSearch.cpp` (the same exchange call the
   Arduino `interconnectBroadcastSearch` makes). The ESP-IDF search start sends
   it before the local readiness check so a not-ready local slave cannot suppress
   the extender search window.
4. **Reconnect replay = re-send `just_booted` after Main comes back.** The
   extender already treats any successful outbound exchange as “Main alive”
   (`pumpQueue`), so the host pump watches `mainOnline`: offline→online with a
   3 s settle delay queues a forced `just_booted`; Main answers with the same
   `variable` pushes it sends on boot. This changes no wire format and wakes a
   restarted Main that lost its boot push. A `just_booted` that could not be
   queued stays retryable instead of being marked sent.
5. **Rename only the term.** Identifiers keep `INTERCONNECT_MAX_REPEATERS` and
   the `interconnect...Repeater...` DOM ids/status keys where they are not
   operator-visible across releases; role strings `Main`/`Extender` are new on
   input but `Repeater` is still accepted by every role parser. The persisted
   role is stored as a numeric enum, so stored data needs no migration.

## Risks / Trade-offs

- [A stale old-P4 console or automation script saves role `Repeater`] → every
  parser accepts both spellings and always reports `Extender`.
- [Extender applies a channel and resets its slave while forwarding] → same as
  the Arduino host; the reset path is the existing `resetSlaveSynchronous` used
  by search fallback.
- [Main reconnect replay could spam `just_booted` during flapping Wi-Fi] → the
  replay only fires on an offline→online transition with a 3 s settle delay, and
  the enqueue is subject to the existing queue-depth rule.
- [Interconnect route handlers returning false] → command path reports failure as
  before; offline extenders are still blocked with the existing “router offline”
  reason.

## Migration Plan

- Flash the new host build (S3/P4 share `FIRMWARE_VERSION_HOST` build). Old
  extenders keep working: no exchange format changed.
- Rollback: previous firmware pairs with the same extenders; no persisted data
  or API shape changed.

## Open Questions

None.

# Design

## Context

Log sequence: STA ASSOC_LEAVE → rebind armed → GOT_IP → “Rebinding web console” → `AsyncTCP begin(): bind error: -8` → “Web console rebound on port 80” (false success). Console dead; MQTT/ICMP can still work.

`WebConsole::rebind()` today: `server.end(); delay(50); server.begin();` with no bind check. lwIP **-8 = ERR_USE** (address in use): port 80 not free yet after `end()`.

## Goals / Non-Goals

**Goals**

- After STA rebind, HTTP on port 80 answers on the current STA IP.
- If `begin()` fails bind, retry with settle delay; log failure clearly; do not claim rebound success on failure.
- Rebind still only from host loop / `runPendingStaWebRebind`.

**Non-Goals**

- SoftAP-only redesign.
- Changing MQTT bind.
- Slave / SPI / OTA.

## Decisions

1. Keep `end()` + `begin()` as the rebind mechanism; strengthen release/retry.
2. Retry `begin()` a few times with increasing delay when bind fails.
3. Log explicit failure if all retries fail; never log success after a failed bind.
4. Do not call rebind from Wi-Fi event callbacks.

## Open Questions

- None for propose; apply may tune retry count/delay from observed settle time.

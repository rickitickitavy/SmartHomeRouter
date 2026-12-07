# Proposal

## Why

`fix-slave-reboot-reconfigure` was meant so the slave asks for full config **only if the host did not configure it** after slave SPI-ready (so joint boot can finish first; abnormal slave-only reboot still recovers). The shipped design/code instead **always** sends `CONFIG_REQUEST` after **10s** even when settings already arrived, causing a redundant reconfigure on every healthy boot. This fix gates the request on still-unconfigured and lengthens the wait to **15s**.

## What Changes

- Gate the slave 15s timer: enqueue `SpiEvtConfigRequest` **only if** this boot has **not** yet received host configure (`SET_SETTINGS` / settings accepted) when the deadline fires.
- If settings arrive within the 15s window, cancel/skip the request (no `CONFIG_REQUEST`, no second configure on healthy joint boot).
- Keep host handling of `CONFIG_REQUEST` as today (normal settings + store publish when a request does arrive).
- Correct the `host-slave-spi` requirement that currently mandates an unconditional request after 10s; deadline becomes **15s**.

## Capabilities

### New Capabilities

- (none)

### Modified Capabilities

- `host-slave-spi`: slave full-config request is conditional on still being unconfigured at the 15s deadline.

## Impact

- Slave: `InterChipSlave` timer / settings-received flag (fragile-zone influence: `slave-spi-ota` / `firmware-update-process` — named approval required at apply).
- Host: no behavior change unless a request is sent; optional clearer skip log on slave only.
- Propose bumps: host **4.3.28**, slave **4.2.12**.

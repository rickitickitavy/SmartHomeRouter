# Proposal

## Why

After STA disconnect and GOT_IP, `WebConsole::rebind()` runs (`server.end()` / `begin()`), but AsyncTCP logs **`bind error: -8`** (lwIP **ERR_USE**: port 80 still in use). The code still logs “Web console rebound” and the console stays unreachable. This is separate from Hosted-arm rebind; the classic rebind path fires but listen bind fails.

## What Changes

- Make STA web rebind reliably re-listen on port 80 after Wi-Fi change: ensure the prior listen is released, retry `begin()` if bind fails, and do not claim success when bind failed.
- Keep rebind execution on the normal host loop (not from Wi-Fi event tasks).
- Preserve first-boot `begin()` and SoftAP behavior unless a shared bug is proven.

## Capabilities

### New Capabilities
- *(none)*

### Modified Capabilities
- `web-console`: rebind after STA IP must leave HTTP reachable; bind failure must be handled (retry / report), not ignored.

## Impact

- Host `WebConsole::rebind` / Wi-Fi rebind path; host version **4.6.19**.
- No slave changes; no fragile SPI/OTA zones.

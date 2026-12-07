# Tasks

- [ ] 1. Harden `WebConsole::rebind()`: after `end()`, settle and retry `begin()` on bind failure; log real success/failure
- [ ] 2. Confirm rebind still only runs from host loop / `runPendingStaWebRebind` (not Wi-Fi event task)
- [ ] 3. Host version **4.6.19** (apply bumps if needed); slave unchanged; smoke STA disconnect/reconnect → console HTTP works

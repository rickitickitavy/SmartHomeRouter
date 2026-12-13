# Proposal

## Why

The ESP32-P4 host reboots repeatedly during normal operation, and every reboot destroys
the evidence needed to fix it. The interrupt watchdog (`CONFIG_ESP_INT_WDT_TIMEOUT_MS=300`,
`CONFIG_ESP_INT_WDT_CHECK_CPU1=y`) fires because CPU1 stops running its 1 kHz SysTick tick
hook for more than 300 ms; stage 1 (600 ms) then produces a silent
`rst:0x7 (HP_SYS_HP_WDT_RESET)`, and the panic handler's own 10 s RTC watchdog truncates or
kills the dump (`rst:0x10 (CHIP_LP_WDT_RESET)`).

Observed on the lab unit at 5.0.145 while 20 MQTT clients were publishing to the embedded
broker every 2–3 s:

```text
2026-12-12 15:00:37 [host] INFO: Zigbee status collect requested after server-born
Guru Meditation Error: Core  1 panic'ed (Interrupt wdt timeout on CPU1).
MEPC : 0x4ff03110  RA : 0x4ff06ade  ...  MCAUSE : 0x00001018  MHARTID : 0x00000001
...
rst:0x7 (HP_SYS_HP_WDT_RESET),boot:0xf (SPI_FAST_FLASH_BOOT)
Core0 Saved PC:0x4ff00106   Core1 Saved PC:0x4ff00106
...
rst:0x10 (CHIP_LP_WDT_RESET),boot:0xf (SPI_FAST_FLASH_BOOT)
E (311) esp_image: Image hash failed - image is corrupt
E (312) boot: OTA app partition slot 1 is not bootable
```

Resolved against the matching build: `MCAUSE 0x1018` is `PANIC_RSN_INTWDT_CPU1`
(`(1<<12) | ETS_INT_WDT_INUM`, `ETS_INT_WDT_INUM=24`), `MEPC 0x4ff03110` is the
`tick_hook` prologue in `esp_system/int_wdt.c`, `RA 0x4ff06ade` is
`esp_vApplicationTickHook`, and `Saved PC 0x4ff00106` is `_panic_handler`. So the records
say "CPU1 did not tick" and nothing about *what held CPU1*.

The application cannot answer that today, and it is not for lack of a bug in a known
place: there are no long critical sections in `src/`, `include/`, or `components/`
(every `portENTER_CRITICAL` body is a flag or a ≤256 B copy), no
`portDISABLE_INTERRUPTS`, and no `vTaskSuspendAll`. The evidence channels that could name
the culprit are all missing or wasted:

- A panic dump is cut at ~600 ms (IWDT stage 1) or at 10 s (panic-handler RTC watchdog),
  so the interesting section may never appear.
- Coredump-to-flash is already enabled into a 64 KB `coredump` partition
  (`sdkconfig:2656-2668`, `partitions/host_p4_32MB.csv`), but nothing in the firmware ever
  reads it back, and the operator cannot retrieve it.
- No boot code logs the reset reason or how long the previous boot lasted, so a silent
  `rst:0x7` is indistinguishable from a software restart without a hand-annotated log.
- Nothing records which phase was in flight (flash write, SD transaction, TLS, broker
  fan-out) when the core went quiet.

Without that data the next fix would be guesswork, which is not acceptable for a device
that drops every Zigbee automation while it reboots.

## What Changes

- **Boot forensics.** Every host boot logs the reset reason (`esp_reset_reason()` plus the
  raw per-core ROM reason) and the previous boot's last known uptime, read from
  RTC-retained memory.
- **RTC-retained breadcrumb ring.** A fixed, lock-free ring in `RTC_NOINIT_ATTR` memory
  records short phase markers (code + argument + monotonic timestamp) at candidate long
  operations. Markers never log and never allocate, so they cost ~1 µs and add no UART or
  log-ring volume. The previous boot's ring is printed once on the next boot.
- **CPU1 liveness recorder.** A minimal CPU1-pinned heartbeat task and a CPU0-pinned
  monitor sample the heartbeat every ≤50 ms; when CPU1 has not advanced for a threshold
  well below the 300 ms watchdog (default 120 ms), the monitor records a stall episode
  {start, end, gap, breadcrumbs at onset} into RTC memory and counts episodes. It logs
  nothing while the stall is in progress.
- **One-shot interrupt inventory.** At boot, print the registered interrupt list with
  level and owning core, so a level ≥2 handler on CPU1 (the only software mechanism that
  can block level-1 SysTick) becomes visible without a debugger.
- **Crash-dump retention and retrieval.** Never erase or consume the `coredump` partition
  during normal boot; report availability and size in the host diagnostics API and expose
  an operator-only download so the dump can be decoded offline against the firmware ELF
  with the matching build. The existing `E (311) esp_image … slot 1 is not bootable`
  fallback behavior is unchanged.
- **Operator surface.** System → Maintenance shows the last restart (reason, uptime, stall
  episodes) and a download control when a crash dump exists. This is an `isAdmin` surface;
  the simple-user console has no Maintenance diagnostics by product design, so no
  simple-user twin is added.

Explicitly **not** in this change:

- No change to any watchdog timeout, panic mode, partition table, or `sdkconfig` value.
- No fix for the stall itself. The change makes the next occurrence self-documenting; the
  behavior fix follows in a separate change once the recording names the culprit.
- No change to MQTT broker semantics, SD/history behavior, firmware upload/apply, SMTP, or
  SPI — nothing in the frozen `slave-spi-ota`, `firmware-update-process`, or `smtp-send`
  zones is edited by this change, including breadcrumb insertion.
- No new persisted setting. Diagnostics are always on and bounded; nothing is added to
  settings export/restore.

## Capabilities

### New Capabilities

- `host-crash-forensics`: Records and reports why a host boot ended — reset reason,
  previous uptime, pre-panic CPU1 stall episodes with breadcrumbs, one-shot interrupt
  inventory, and retention plus offline decodability of the flash crash dump — with a
  bounded, allocation-free, non-logging recording path.

### Modified Capabilities

- `web-console`: System → Maintenance gains a read-only last-restart diagnostics card and,
  when a crash dump exists, an operator-only download control. Existing Maintenance
  export/restore, theme, and admin gating requirements are unchanged.

## Impact

- **Code**: new `src/idf_host/HostCrashForensics.cpp` + `include/HostCrashForensics.h`;
  the host source list in `src/CMakeLists.txt`; call sites for breadcrumbs in
  `HistoryStore` persist/restore, `SdCardStorage` mount/unmount/transaction,
  `FullBackup`, the in-house broker pump in `include/idf_compat/PicoMQTT.h`, `CameraStore`
  fetch and `HostMqttProduct` status collect; boot wiring in `src/idf_host/app_main.cpp`;
  diagnostics JSON + coredump route in `src/idf_host/HostProductApi.cpp` and
  `src/idf_host/HostHttpServer.cpp`; Maintenance card in `data/index.html` (+
  `data/css/all.css` if a new class is needed).
- **Bounded resources**: ~2–4 KB of RTC-retained RAM for the ring and stall records, one
  small CPU1 task (10 ms cadence, high priority, ~1 KiB stack) and one small CPU0 monitor
  task (50 ms cadence); no per-event heap allocation, no per-event logging.
- **Log volume**: ~2 lines per boot plus one ~4 KB interrupt inventory once per boot;
  steady-state log rate and the `/api/log` ring are effectively unchanged.
- **APIs**: new `GET /api/diagnostics/coredump` (operator-only) and diagnostics fields in
  the existing status payload; no existing route or JSON field changes.
- **Firmware versions**: host build bumps to `S3-5.0.146` / `P4-5.0.146` at propose time.
  Slave `5.0.40` unchanged — no slave source is touched.

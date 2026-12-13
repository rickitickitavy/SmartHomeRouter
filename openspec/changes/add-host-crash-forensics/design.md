# Design

## Context

See `proposal.md` — Why for the observed panic chain and why the current firmware cannot
name the culprit. Design-relevant constraints from this tree:

- Interrupt watchdog: `CONFIG_ESP_INT_WDT_TIMEOUT_MS=300`, `CHECK_CPU1=y`
  (`sdkconfig.esp32-p4-host:2559-2561`); stage 0 interrupt at 300 ms, stage 1 reset at
  600 ms (`components/esp_system/int_wdt.c:120-122`). CPU1 only sets
  `int_wdt_cpu1_ticked`; CPU0 feeds the timer only when that flag is set (`:104-127`).
- Panic handler arms the RTC/LP watchdog for 10 s and never feeds it
  (`components/esp_system/port/panic_handler.c:225-227`), which is why dumps are truncated.
- App code holds no long interrupt-disabled windows, so the recorder must not assume the
  stall comes from this repository's code; it must record the phase, not a verdict.
- Frozen zones (`slave-spi-ota`, `firmware-update-process`, `smtp-send`) must not be
  edited, including by breadcrumb insertion; their outer call sites are also excluded to
  keep the influence surface untouched.
- Both host builds (S3, P4) share `HOST_IDF_SRCS` in `src/CMakeLists.txt:45-125`; the
  forensics module is host-side and is compiled for both, so S3 gets the same diagnostic
  value. The slave image is untouched.

## Goals / Non-Goals

**Goals:**

- A restart produces a self-describing record: reset cause, previous uptime, stall
  episodes with the phase in flight, and a retrievable crash dump.
- Recording is allocation-free, log-free, fixed-size, and cheap enough (~1 µs per mark)
  to leave in permanently.
- The operator can retrieve the evidence through the existing console session, without
  a serial console attached and without decoding by hand.
- Diagnostic code cannot itself alter watchdog, panic, storage, or network behavior.

**Non-Goals:**

- Diagnosing *or fixing* the stall. This change only makes the next occurrence readable.
- Task-level backtrace capture from the peer core on stall (see Decisions).
- Any change to `sdkconfig`, partition table, panic mode, or watchdog timeouts.
- Any new persisted setting, and therefore any global export/restore change.
- A simple-user console surface: Maintenance diagnostics are `isAdmin` only by design, so
  `data/user.html` is intentionally untouched.

## Decisions

**1. Retained memory (`RTC_NOINIT_ATTR`) instead of NVS/LittleFS.**
A reset must not depend on flash writes, and writing flash on every breadcrumb is both slow
and wear-inducing. RTC-retained RAM survives software and watchdog resets, is lost on
power-on (desired), and needs no filesystem. Layout (fixed, versioned, checksummed):

| Field | Size |
|---|---|
| magic + layout version + checksum + boot counter | 16 B |
| last known uptime ms, last reset reason raw codes, flags | 24 B |
| breadcrumb ring: 64 × {u16 code, u16 arg, u32 t_ms} | 512 B |
| stall episodes: 8 × {u32 start_ms, u32 end_ms, u16 gap_ms, u16 last_code, u16 count} | 64 B |
| phase context: last 8 breadcrumb codes at onset | 16 B |

Total ≈ 640 B in RTC memory — small enough to be free on both hosts.
*Alternatives considered:* NVS ring (flash wear, slow, unbounded), PSRAM buffer (lost on
every reset — useless), UART-only logging (requires a host attached; truncated dumps).

**2. Seqlock-free ring guarded by one portMUX critical section.**
Breadcrumbs are written from several tasks (`hostSvc`, `hostSpi`, HTTP handler). A single
`portMUX_TYPE` critical section around a 64-entry ring write is a few hundred nanoseconds,
far below anything the watchdog cares about, and avoids a torn record. The monitor reads
the ring head under the same lock when it snapshots a stall.
*Alternatives considered:* lock-free seqlock (more code, no measurable gain at this
frequency), per-task rings (larger, worse).

**3. CPU1 heartbeat as a task, monitored from CPU0.**
A CPU1-pinned task at high priority wakes every 10 ms and increments a plain
`volatile uint32_t` in internal RAM. If CPU1 cannot run its tick hook, it also cannot run
that task, so the counter freezes — which is exactly the condition the interrupt watchdog
punishes. A CPU0-pinned monitor samples every 25 ms and records an episode when the counter
is unchanged for 120 ms (40 % of the watchdog timeout, so it fires before the panic and can
be re-read after a reset).
*Alternatives considered:* reading `int_wdt_cpu1_ticked` directly (it is cleared by CPU0's
feed, so it does not measure a stall window reliably); `esp_timer` callback (runs on the
CPU0 timer task — cannot observe CPU1); `uxTaskGetSystemState` sampling (heavy, and the
peer core's *current* task is not reported by FreeRTOS on this port).

**4. Record the phase, not a verdict.**
The recorder stores breadcrumb codes and durations; it does not classify the cause. The
boot report prints facts ("stall 340 ms at 00:12:07.412, in flight: HIST_PERSIST_START").
Interpretation stays with the operator/next change, which keeps this change honest and
avoids building a diagnosis into firmware that the evidence may later contradict.

**5. One-shot interrupt inventory at boot.**
Printing the registered interrupt table once per boot reveals whether a level ≥2 handler
owns CPU1 — the only software mechanism that can block level-1 SysTick. It is printed from
the boot report path (after the logger is ready) and guarded by a process-wide "already
printed" flag so re-initialisation cannot repeat it.

**6. Crash dump: retain, report, download — never consume.**
Availability comes from the coredump partition's own on-flash metadata
(`esp_core_dump_image_get`) rather than from a boot-time side effect. The download route
reads the partition in bounded chunks through `esp_partition_read` and streams it as
`application/octet-stream` with an attachment filename that includes the firmware version,
so the operator knows which ELF to use. Nothing in the change erases the partition; a new
panic overwrites it, which is the desired retention rule.

**7. Status payload extension instead of a second JSON document.**
The diagnostics object rides on the existing status response
(`diagnostics: {resetReason, resetReasonRaw, lastUptimeMs, stallCount, worstGapMs,
lastEpisodes[], coredump: {present, size}}`), which keeps the console's existing polling
loop as the only fetch. The dump itself needs a separate route because it is binary.

**8. Boot order: early validate, late report.**
`hostForensicsEarlyInit()` runs as the first statement of `app_main`, before slave reset
and filesystem bring-up, so a slow or failing init cannot destroy the record. The report
(previous-boot summary, reset cause, interrupt inventory) is printed from
`hostForensicsReportBoot()` after logging/product init, so lines appear in a readable order
and cannot be lost to an uninitialised logger.

## Risks / Trade-offs

- **Retained memory is power-on-lossy** → Mitigation: the boot report distinguishes
  "no valid record" from "records present", and the reset-cause line is still printed.
- **Heartbeat task creation could fail under extreme memory pressure** → Mitigation: detect
  the failure, log it once, disable stall recording, and keep breadcrumbs working (they
  need no task).
- **The monitor could log in a tight loop while a stall persists** → Mitigation: the
  monitor never logs while stalling; it records into retained memory and prints only from
  the next boot's report. Episodes are capped at 8, each logged once.
- **A 120 ms threshold could miss short stalls** → Accepted: 300 ms is the failure line;
  120 ms leaves 180 ms of margin to record before the panic, which is the point.
- **`CONFIG_ESP_COREDUMP_CHECK_BOOT=y` boot-time inspection may print or clear state** →
  Mitigation: the change does not rely on boot-time coredump processing; availability is
  read from the partition on demand, and the task list includes verifying the dump survives
  repeated reboots.
- **Breadcrumb call sites add churn to shared files** → Mitigation: one `mark(code, arg)`
  call at entry/exit of named operations only, no refactoring, no signature changes; frozen
  zones stay untouched.
- **`esp_intr_dump` output is verbose (~4 KB)** → Mitigation: once per boot behind a
  process-wide flag; expected size is documented in the proposal's log budget.

## Migration Plan

- No data migration: no persisted setting, no file format, no protocol change.
- Deploy: build and flash the host image; the first boot reports "no previous record".
  After the next restart the record is populated.
- Rollback: revert the change; the retained area is ignored by older firmware, and the
  coredump partition and HTTP surface return to their previous state. No user data to undo.
- Verification on the bench: force a reset path (software restart, then a deliberate stall
  such as a temporary busy loop in a test build) and confirm the next boot reports it; issue
  a dump download and decode it against the built ELF.

## Open Questions

- Whether a later behavior change should target the P4 Wi-Fi/`esp_hosted` SDIO path, the
  broker fan-out, or something else — deliberately left to the follow-up change once the
  recorder produces evidence.

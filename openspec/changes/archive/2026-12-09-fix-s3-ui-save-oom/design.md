# Design

## Context

See proposal.md — Why. Observed product symptoms on S3: every UI Save shows an Out of memory plate; Status rows are all **—**.

Project + lab evidence (this change):

- IDF host Save/list paths return `507` / `Out of memory` when `PsramJsonBuffer` fails (`HostProductCrud.cpp` `sendJsonBuffer`, `readBodyPsram`).
- `GET /api/status` does the same when `hostProductBuildGatewayStatusJson` / buffer alloc fails (`HostHttpServer.cpp` `handleGatewayStatusGet`). First failing call on lab: `gateway_status.reserve` (Status JSON).
- Status UI (`data/index.html` / `data/user.html` `applyGatewayStatus`) used **—** whenever payload fields are missing — so a failed status poll looked like “empty Status”.
- `PsramJsonBuffer` prefers SPIRAM; `requireExternalMemory()` / large buffers do not fall back to internal heap (`PsramJsonBuffer.h`).
- Sticky `sdkconfig.esp32-s3-host` initially had `# CONFIG_SPIRAM is not set` (built `sdkconfig.h` lacked `CONFIG_SPIRAM`) while `BOARD_HAS_PSRAM=1`.
- Lab on **5.0.138** after `CONFIG_SPIRAM=y` only: `freeSPIRAM=0 largestSPIRAM=0 failsafeLatched=0` with ~50–58 KiB free internal — failsafe not the cause; PSRAM heap still empty because `# CONFIG_SPIRAM_BOOT_HW_INIT is not set` (ESP-IDF: `SPIRAM_BOOT_INIT` depends on `SPIRAM_BOOT_HW_INIT`).
- P4 already sets `CONFIG_SPIRAM_BOOT_HW_INIT` + `CONFIG_SPIRAM_BOOT_INIT` in `sdkconfig.esp32-p4-host_idf_defaults`.
- Low-memory fail-safe trips on **internal** heap ≤ threshold — distinct from 507 JSON OOM; unchanged by this change.

Official ESP-IDF: PSRAM must be initialized at boot to join the capability allocator; use `heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)` when diagnosing large-alloc failures once SPIRAM is present.

## Goals / Non-Goals

**Goals:**
- Make ordinary S3 Saves and Status usable again.
- Measure allocator state on OOM paths; fix what the measurements show (here: enable SPIRAM boot init, not a history clamp).
- Keep operator + simple-user Status synchronized for error presentation.
- Preserve history streaming / no-second-full-copy contracts on P4/S3.

**Non-Goals:**
- Inventing a root cause without S3 logs / build evidence.
- Changing low-memory fail-safe trip semantics (lab showed failsafeLatched=0).
- Slave / SPI / fragile zones.
- Clamping history size unless later lab shows contiguous SPIRAM pressure after boot init works.

## Decisions

1. **Measure before choosing the consumer to shrink**  
   On 507 JSON OOM (status + Save), log free internal heap, free SPIRAM, and largest SPIRAM free block via `hostLogJsonAllocOom(where)`. Boot log after `historyStore.begin`.  
   **Lab outcome:** zeros for SPIRAM → fix registration/init, not history clamp.

2. **S3 PSRAM must boot-init into the heap (primary fix)**  
   Enable for S3 (board `esp32-s3-devkitc1-n16r8`, OCT@80M):
   - `CONFIG_SPIRAM=y`
   - `CONFIG_SPIRAM_BOOT_HW_INIT=y`
   - `CONFIG_SPIRAM_BOOT_INIT=y`
   - `CONFIG_SPIRAM_USE_MALLOC=y` (+ ALWAYSINTERNAL / RESERVE_INTERNAL as on P4 pattern)  
   Delivered via new `sdkconfig.esp32-s3-host_idf_defaults`, `platformio.ini` SDKCONFIG_DEFAULTS for S3, and sticky `sdkconfig.esp32-s3-host`.  
   **Why:** Espressif Kconfig: without HW/boot init, `CONFIG_SPIRAM` alone leaves `MALLOC_CAP_SPIRAM` empty — matches lab `freeSPIRAM=0`.

3. **Status UX when API is 507**  
   Retain last successful payload and show a `save-error` banner (`statusFetchError`) on both `index.html` and `user.html`.

4. **P4 must not regress**  
   S3-only sdkconfig defaults; shared host source (logs/UI) must still build and run on P4.

5. **History clamp deferred**  
   Only if post-boot-init lab still shows insufficient largest SPIRAM for Status/Save.

6. **S3 large static HTTP bodies (web inaccessible)**  
   Lab after SPIRAM fix: ICMP and `/api/status` OK; `GET /` returned headers then stalled (~88 KiB of 183 KiB under 5 s client timeout). Built S3 had `CONFIG_LWIP_TCP_SND_BUF_DEFAULT`/`WND`=**5760**; P4 already uses **65535** for large SoftAP/STA transfers.  
   Fix (S3-only): set those lwIP TCP defaults to **8192** in S3 idf_defaults + sticky (above 5760, below P4’s 65535); enable `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP` (match P4); chunk `sendGzipAsset` and scene-bake JPEG with `httpd_resp_send_chunk` + short yield on `BOARD_HOST_S3` only. P4 keeps single `httpd_resp_send` for assets/bake.

7. **S3 STA boot `ESP_ERR_WIFI_STATE` abort (IDF 5.5)**  
   Lab on **5.0.140**: `startSta` applied config, `wifi_start` → `STA_START` → `connect`, then `beginStaJoin` → `set_config` while connecting → `ESP_ERROR_CHECK` abort reboot loop. Espressif 5.5 breaking change: `esp_wifi_set_config` fails with `ESP_ERR_WIFI_STATE` during connect.  
   Fix: apply config once before `wifi_start`; connect only from `STA_START`; reconnect path disconnects/retries set_config without abort; skip periodic reconnect during boot join.

## Risks / Trade-offs

- **[Risk] Wrong consumer clamped** → Mitigation: diagnostics first; lab showed SPIRAM size 0, so init first.  
- **[Risk] Status last-good stale after fail-safe reboot** → Acceptable; reboot clears it.  
- **[Risk] Sticky sdkconfig drifts again** → Defaults file + comments; sticky must keep BOOT_HW_INIT + TCP windows.  
- **[Trade-off] Smaller history on S3** → Not applied unless evidence after init.  
- **[Trade-off] Chunked Transfer-Encoding on S3 assets** → Valid with Content-Encoding gzip; browsers handle it.

## Migration Plan

- Forward-only host **5.0.141+** (propose started at 5.0.137; apply + lab iterations).  
- Flash S3 host; confirm no Wi-Fi set_config abort, `After history begin: … freeSPIRAM=` non-zero, browser loads console at STA IP, Status/Save succeed.

## Open Questions

- None for root cause. Lab acceptance (task 5.1) after flash of **5.0.141**.

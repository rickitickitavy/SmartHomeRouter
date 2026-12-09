# Tasks

## 1. Diagnose S3 allocator pressure

- [x] 1.1 On S3 (lab or captured log), reproduce a failing UI Save and a Status poll; record free internal heap, free SPIRAM, and largest SPIRAM free block at failure, plus whether low-memory fail-safe latched — verify by serial/log lines (add temporary or permanent diagnostic logs on 507 JSON paths if missing)
- [x] 1.2 Map which `PsramJsonBuffer` call fails first (request body vs response vs `hostProductBuildGatewayStatusJson`) — verify by code path + log tag/message

## 2. Restore Save and Status allocation headroom

- [x] 2.1 Implement the evidence-backed fix so ordinary S3 Saves and `GET /api/status` succeed without 507 under normal configs above the low-memory threshold — including S3 IDF PSRAM enable **and** `CONFIG_SPIRAM_BOOT_HW_INIT` + `CONFIG_SPIRAM_BOOT_INIT` (defaults + sticky + `platformio.ini`); verify Save + Status on S3 after flash; confirm P4 still builds and Status/Save still work
- [x] 2.2 On remaining JSON OOM, log free heap, free SPIRAM, and largest SPIRAM free block — verify by forcing a tiny alloc fail in a unit/host fixture or by reading the log path in code review
- [x] 2.3 Fix S3-only web console inaccessibility: raise S3 `CONFIG_LWIP_TCP_SND_BUF_DEFAULT` / `CONFIG_LWIP_TCP_WND_DEFAULT` (above default 5760; not P4's 65535), chunk gzip asset sends on `BOARD_HOST_S3`, then set TCP to **8192**, enable `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`, and chunk scene-bake JPEG sends — verify `GET /` and bake images complete; P4 path unchanged
- [x] 2.4 Fix S3 STA boot abort: do not `esp_wifi_set_config` / second `connect` while STA is already connecting after `wifi_start` (IDF 5.5 `ESP_ERR_WIFI_STATE`); single connect from `WIFI_EVENT_STA_START`; never `ESP_ERROR_CHECK`-abort on set_config — verify boot reaches HTTP without reboot loop
- [x] 2.5 IDF Repeater parity with Arduino: load interconnect before devices; skip device list + history slab + operator store loads; empty registry push sends SPI RESET (no device ENTRY push); skip MQTT broker/client, automation/email/history/camera ticks on Repeater — verify boot logs `Device list skipped on Repeater` / `History store skipped on Repeater` / `Slave device registry cleared` and no `Pushed N device(s)`

## 3. Status UI when status API fails

- [x] 3.1 When status poll gets HTTP 507 / Out of memory (or equivalent), show an operator-visible error or retain last-good values instead of blanking every row to **—** with no indication — verify on both `data/index.html` and `data/user.html`

## 4. Build and validate

- [x] 4.1 Confirm `FIRMWARE_VERSION_HOST` is at least `5.0.144` with built S3 `sdkconfig.h` defining `CONFIG_SPIRAM`, `CONFIG_SPIRAM_BOOT_HW_INIT`, `CONFIG_SPIRAM_BOOT_INIT`, `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`, and TCP SND/WND **8192**; `openspec validate fix-s3-ui-save-oom --strict` passes; `pio run -e esp32-s3-host` succeeds

## 5. Lab acceptance

- [ ] 5.1 On S3 after flash of host **5.0.144+**: boot without Wi-Fi set_config abort loop; browser opens console at STA IP; Status shows live Free memory (not all **—**); Hardware or Devices Save completes without Out of memory plate; serial shows non-zero `freeSPIRAM`; on Repeater role also confirm no device push / no history slab; console with 2 bake images should not drop internal free heap ~36 KiB as on 5.0.143
- [x] 5.2 Confirm low-memory fail-safe still trips only on internal heap ≤ threshold (no unintended change) unless evidence required otherwise

## Workflow follow-up

- After apply and lab check: `/opsx-sync` then `/opsx-archive`
- Commit including `plan.txt` when changed; never commit `dependencies.lock`

## Apply notes (in this change)

- **OOM root cause (build + lab):** sticky/build S3 lacked usable SPIRAM heap — first `# CONFIG_SPIRAM is not set`, then `CONFIG_SPIRAM=y` without `CONFIG_SPIRAM_BOOT_HW_INIT` → lab `freeSPIRAM=0` / Status `gateway_status.reserve` 507 on **5.0.138**.
- **Web inaccessible (S3-only, after SPIRAM fix):** ping + `/api/status` OK; `GET /` stalled mid-gzip (~88/183 KiB under 5 s); S3 TCP windows 5760 vs P4 65535.
- **STA abort (5.0.140 lab):** `set_config` while connecting after `wifi_start`+`STA_START` connect → IDF 5.5 `ESP_ERR_WIFI_STATE` + `ESP_ERROR_CHECK` reboot loop.
- **Fix (all in this change):** SPIRAM boot-init + S3 TCP **8192** + `SPIRAM_TRY_ALLOCATE_WIFI_LWIP` + S3 chunked gzip + chunked scene-bake JPEG + S3 STA single-connect / safe set_config; OOM logs; Status last-good + banner; IDF Repeater skip devices/history/Main ticks + empty registry RESET; host **5.0.144**.
- OOM where tags: `gateway_status` / `gateway_status.reserve` / `readBodyPsram.*` / `sendJsonBuffer`.

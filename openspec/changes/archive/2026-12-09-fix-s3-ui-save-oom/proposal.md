# Proposal

## Why

On the ESP32-S3 host, ordinary console Saves show an **Out of memory** feedback plate, and Status shows every parameter as **—** (em dash) instead of live values. Lab-facing product impact: the UI is unusable for configuration and monitoring. Code shows both Save responses and `GET /api/status` return HTTP **507** with body `Out of memory` when `PsramJsonBuffer` allocation fails (`sendJsonBuffer` / `handleGatewayStatusGet`); the Status page then falls back to **—** for missing payload fields.

Apply + lab evidence for this change:

1. Sticky/build S3 `sdkconfig` had `# CONFIG_SPIRAM is not set` while `BOARD_HAS_PSRAM=1` and Status/Save use `requireExternalMemory()` → SPIRAM heap never existed.
2. After enabling `CONFIG_SPIRAM` alone (host **5.0.138**), lab still logged `JSON OOM where=gateway_status.reserve freeSPIRAM=0 largestSPIRAM=0` because sticky left `# CONFIG_SPIRAM_BOOT_HW_INIT is not set` (so `CONFIG_SPIRAM_BOOT_INIT` never took effect). ESP-IDF registers PSRAM into the heap only when boot HW/init run.

## What Changes

- Restore S3 console usability: typical UI **Save** operations MUST succeed without an Out of memory plate under normal registered-device / settings loads (not requiring exotic empty configs).
- Restore Status: gateway status polling MUST deliver real values so Status rows are not stuck on **—** solely because status JSON could not be allocated.
- Enable S3 PSRAM in IDF correctly: `CONFIG_SPIRAM` **and** `CONFIG_SPIRAM_BOOT_HW_INIT` + `CONFIG_SPIRAM_BOOT_INIT` (OCT@80M for `esp32-s3-devkitc1-n16r8`), via `sdkconfig.esp32-s3-host_idf_defaults` + sticky `sdkconfig.esp32-s3-host`, wired from `platformio.ini`.
- Fix S3-only web console inaccessibility after SPIRAM restore: raise S3 lwIP TCP send/window defaults to **16384** (above default 5760; not P4’s 65535) and chunk gzip static asset sends on S3 so ~180 KiB `index.html.gz` completes (lab: ping + `/api/status` OK, `GET /` stalled mid-body under short timeout; P4 finished in under 1 s).
- Add host diagnostics on JSON OOM paths (free internal heap, free SPIRAM, largest SPIRAM free block; distinct `where=` tags) plus a boot log after history begin.
- Status UX: on HTTP 507 / Out of memory, show an operator-visible error and retain last-good values on both operator and simple-user pages (not blank all-**—**).
- Keep P4 behavior correct; do not regress the history streaming / slab-already-in-PSRAM contracts from `history-restore-stream`.
- Fix S3 STA boot reboot loop under IDF 5.5 (`esp_wifi_set_config` while connecting → `ESP_ERR_WIFI_STATE` abort).
- Host firmware build through **5.0.141** (apply iterations); slave unchanged.

## Capabilities

### New Capabilities
<!-- none -->

### Modified Capabilities
- `web-console`: Status and Save must remain usable on S3 when PSRAM/heap pressure would otherwise yield silent **—** / Out of memory plates for ordinary operations; Status API OOM must be distinguishable from empty telemetry.
- `runtime-heap-allocation`: On ESP32-S3, PSRAM MUST be boot-initialized into the heap allocator; the host MUST keep enough allocatable SPIRAM for ordinary console Save bodies and gateway Status JSON after history and other PSRAM consumers are up.

## Impact

- Build/config (S3): `sdkconfig.esp32-s3-host_idf_defaults`, sticky `sdkconfig.esp32-s3-host`, `platformio.ini` SDKCONFIG_DEFAULTS for S3.
- Code (host): `hostLogJsonAllocOom`, IDF CRUD/`/api/status` OOM logs, history-begin allocator log, Status UI on `data/index.html` + `data/user.html`.
- No slave / SPI / fragile-zone involvement.

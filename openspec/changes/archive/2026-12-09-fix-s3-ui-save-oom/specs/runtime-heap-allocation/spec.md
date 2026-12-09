# Spec Delta

## ADDED Requirements

### Requirement: ESP32-S3 PSRAM boot-initialized into the heap
On ESP32-S3 host builds that declare board PSRAM (`BOARD_HAS_PSRAM`), the IDF configuration MUST enable `CONFIG_SPIRAM` together with `CONFIG_SPIRAM_BOOT_HW_INIT` and `CONFIG_SPIRAM_BOOT_INIT` so external RAM is registered with the capability allocator at startup. `CONFIG_SPIRAM` alone MUST NOT be treated as sufficient.

#### Scenario: SPIRAM heap non-zero after boot
- **WHEN** an S3 host with octal PSRAM has completed startup with the product S3 IDF defaults
- **THEN** `heap_caps_get_free_size(MALLOC_CAP_SPIRAM)` (and largest free block) are greater than zero under normal boot (not a deliberate SPIRAM-ignore / no-PSRAM hardware case)

#### Scenario: Status JSON allocates after history begin
- **WHEN** an S3 host has completed history `begin` with the stored Maximum history size and an admin opens Status
- **THEN** `GET /api/status` can allocate its JSON buffer and returns success (not 507 Out of memory) under ordinary configs above the low-memory threshold

#### Scenario: Save body allocates under same headroom
- **WHEN** the same S3 host posts a typical Hardware or device Save body within existing size caps
- **THEN** the host can allocate the request/response JSON buffers without 507 Out of memory

### Requirement: Contiguous SPIRAM headroom for console JSON on S3
After history begin and normal PSRAM consumers on ESP32-S3 (with SPIRAM boot-initialized), the host MUST keep enough contiguous SPIRAM for ordinary Save and Status `PsramJsonBuffer` documents (prefer largest free SPIRAM block). If a setting would leave those UI paths unable to allocate, the host MUST refuse/clamp it or fail the consumer with an explicit log that names free SPIRAM / largest free block when practical.

#### Scenario: Insufficient headroom is explicit
- **WHEN** a setting change would leave Status/Save JSON unable to allocate despite SPIRAM being boot-initialized
- **THEN** the host rejects or clamps that change (or fails the large consumer) with a logged reason that names free SPIRAM / largest free block when practical

### Requirement: JSON OOM paths log allocator hints
When a console Save or Status path cannot allocate its `PsramJsonBuffer` (or equivalent SPIRAM JSON buffer), the host MUST log free internal heap, free SPIRAM, and largest SPIRAM free block, with a path tag that identifies which allocation failed (e.g. status reserve vs body reserve vs response).

#### Scenario: Status reserve failure is tagged
- **WHEN** `hostProductBuildGatewayStatusJson` cannot reserve its external JSON buffer
- **THEN** the host log includes that failure with free internal heap, free SPIRAM, largest SPIRAM free block, and a where tag naming the status path

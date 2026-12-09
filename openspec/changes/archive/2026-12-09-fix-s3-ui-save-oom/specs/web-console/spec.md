# Spec Delta

## ADDED Requirements

### Requirement: S3 console HTML assets must transfer completely over STA
On ESP32-S3, `GET /` / `index.html` (and other embedded gzip console assets) MUST complete under ordinary STA conditions so a browser can open the console. Small JSON APIs succeeding while the main HTML body stalls mid-transfer is forbidden as the sole failure mode for “console inaccessible”.

#### Scenario: Index gzip completes on S3 STA
- **WHEN** an S3 host is associated in STA with a reachable IPv4 address and a client requests `GET /`
- **THEN** the full gzip body is delivered (HTTP success) within a normal browser load window — not a permanent hang after partial bytes

### Requirement: Ordinary console Save must not fail solely for Out of memory on S3
On ESP32-S3, ordinary admin Saves within existing body size caps MUST succeed without HTTP 507 / an Out of memory plate when free internal heap is above the low-memory threshold. Extreme-config OOM MAY still fail but MUST log free heap, free SPIRAM, and largest SPIRAM free block when practical.

#### Scenario: Typical hardware or devices Save succeeds on S3
- **WHEN** an S3 admin with a normal registered-device list saves Hardware or a device parameter form and free internal heap is above the configured low-memory threshold
- **THEN** the Save completes without an Out of memory plate

#### Scenario: Save OOM logs allocator hints
- **WHEN** a console Save path cannot allocate its request or response JSON buffer
- **THEN** the host log includes that allocation failure with free internal heap and free SPIRAM (and largest SPIRAM free block when practical)

### Requirement: Status shows live values when the gateway status API succeeds
When `GET /api/status` (or `/api/gateway/status`) returns a successful JSON status payload, Status on both the operator page and the simple-user page MUST render the payload’s numeric and string fields instead of em dashes. Em dash placeholders remain only for fields the payload omits or marks unavailable (as today for absent PSRAM, etc.).

#### Scenario: Successful status poll fills Free memory
- **WHEN** Status is open and a successful status payload includes free heap/PSRAM figures
- **THEN** Free memory rows show those figures rather than **—**

#### Scenario: Status API OOM is distinguishable from empty telemetry
- **WHEN** the status endpoint fails with Out of memory / HTTP 507
- **THEN** the console MUST NOT look like a successful empty status solely by filling every row with **—** without any error indication (operator-visible error, banner, or retained last-good values are acceptable)

## MODIFIED Requirements

### Requirement: Status Memory shows free RAM and PSRAM
The Status Memory card MUST be titled to reflect free memory (for example **Free memory** or group title **Memory** with row labels **Free RAM** / **Free PSRAM**). Values MUST show free heap/PSRAM in kB and free percent of total (not used amounts). When PSRAM is absent, PSRAM MUST show as unavailable (em dash or equivalent), not zero used. The Free memory group MUST also show the action/command FIFO busy count (pending element count) from gateway status. Operator Status and simple-user Status MUST both show that busy count. On ESP32-S3, Free memory MUST stay populated whenever status JSON allocates successfully above the low-memory threshold (blank all-**—** Status from status JSON OOM alone is forbidden).

#### Scenario: Free heap displayed
- **WHEN** the operator opens Status and the host reports free heap
- **THEN** the Memory card shows free RAM in kB and free percent, not used heap

#### Scenario: Free PSRAM when present
- **WHEN** PSRAM is present
- **THEN** the Memory card shows free PSRAM in kB and free percent

#### Scenario: Queue busy count in Free memory
- **WHEN** Status is open and three elements are pending in the action/command FIFO
- **THEN** Free memory shows busy count 3 on the operator page and on the simple-user Status view

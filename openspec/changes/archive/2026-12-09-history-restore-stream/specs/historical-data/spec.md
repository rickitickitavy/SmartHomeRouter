# Spec Delta

## ADDED Requirements

### Requirement: History restore streams from the durable snapshot file
When restoring a history snapshot from the active durable store into the already-allocated PSRAM slab, the host MUST NOT require a second contiguous allocation the size of the entire snapshot file. Restore MUST stream (or use only bounded working buffers) while validating header/CRC and loading series and pages under existing shrink/skip rules. In-memory import MAY keep a buffered apply path.

#### Scenario: Large SD snapshot restores without full-file alloc
- **WHEN** SD persist is active, boot has allocated the history slab, and a valid SD `snapshot.bin` is larger than available contiguous free PSRAM for a second full copy (on the order of many megabytes) but fits the slab after normal shrink rules
- **THEN** the host restores that snapshot into PSRAM and does not fail solely with a full-file allocation error

#### Scenario: Large LittleFS snapshot same rule
- **WHEN** LittleFS is the active snapshot store and a valid LittleFS snapshot cannot be absorbed as one contiguous buffer but fits the slab under shrink rules
- **THEN** the host restores that snapshot without requiring a second full-file allocation

#### Scenario: Corrupt streamed snapshot still rejected
- **WHEN** streaming restore detects a bad magic/version, truncated layout, or payload CRC mismatch
- **THEN** the host rejects the restore, does not treat the outcome as a successful keep-file restore, and leaves durable-file delete-after-restore rules unchanged (no successful-restore delete of a durable keep-file)

### Requirement: Large history persist succeeds without a second full snapshot buffer
When writing a history snapshot to the active durable store (SD or LittleFS) for periodic backup or pre-reboot flush, and the live store already occupies PSRAM such that a second contiguous allocation the size of the snapshot cannot be obtained, the host MUST still complete a successful streaming (or bounded-buffer) persist when the backend can accept the write. Buffered full-snapshot build MAY remain for small/legacy paths but MUST NOT be required for large-store success.

#### Scenario: Large SD persist without buffered full copy
- **WHEN** SD persist is active, the live history snapshot payload is larger than available contiguous free PSRAM for a second full copy, and the card can accept the write
- **THEN** the host writes the snapshot via streaming/bounded buffers and does not fail solely because a full buffered snapshot allocation failed

#### Scenario: Large LittleFS persist same rule
- **WHEN** LittleFS is the active snapshot store and a second full-snapshot contiguous allocation cannot be obtained but flash can accept the write
- **THEN** the host persists via streaming/bounded buffers without requiring that full buffered allocation for success

## MODIFIED Requirements

### Requirement: History restore and persist failures log detailed reasons
When history restore or persist rejects, skips, or aborts, the host SHALL log a distinct reason with the decisive fields for that path. Silent failure without a reason log is forbidden for these paths. When restore cannot proceed because a streaming/bounded path is unavailable and a buffered full-file fallback also cannot allocate, the host SHALL log the file length (and free-heap/SPIRAM hints when practical) rather than only a generic failure. When Full backup or persist cannot allocate a buffered full snapshot, the host SHALL log the needed byte length and free SPIRAM/heap hints (as today’s `buildSnapshot` warning does) rather than failing silently.

#### Scenario: CRC mismatch is explicit
- **WHEN** a snapshot file fails payload CRC validation
- **THEN** the host log reports CRC failure with enough detail to distinguish it from a missing file

#### Scenario: Series skipped for capacity is explicit
- **WHEN** restore cannot place a series’ pages into the current slab or entry size and skips that series
- **THEN** the host log reports that series was skipped and why (capacity/alloc)

#### Scenario: Full-file fallback OOM logged with length
- **WHEN** buffered full-file restore allocation fails for a snapshot of length N
- **THEN** the host log includes that allocation failure and N

#### Scenario: Buffered snapshot build OOM logged with length
- **WHEN** a buffered full-snapshot build for persist or Full backup fails to allocate N bytes
- **THEN** the host log includes that allocation failure, N, and free SPIRAM/heap hints when practical

### Requirement: Full backup history member does not DRAM-stage the archive
When Full backup includes historical data, the host SHALL stream history sample bytes into the ZIP member (`history/snapshot.bin` or equivalent) without copying that history payload into internal DRAM solely as ZIP staging, and without assembling the finished multi-member ZIP around it in RAM. The host MUST NOT require a second contiguous allocation the size of the entire history snapshot (PSRAM or DRAM) as the member source when the live history slab already holds those samples; streaming/bounded-buffer encode from the slab (or streaming from a durable snapshot file with bounded buffers) is required for large stores. Omitting history when Include historical data is off SHALL remain unchanged.

#### Scenario: History included without DRAM ZIP entry copy
- **WHEN** Full backup runs with Include historical data on and the history store has samples
- **THEN** those samples appear in the ZIP and the host does not keep a DRAM duplicate of the history payload for ZIP entry storage while also holding a finished archive buffer

#### Scenario: History omitted still omits member
- **WHEN** Full backup runs with Include historical data off
- **THEN** the ZIP omits history sample members as today

#### Scenario: Large history included without second full snapshot alloc
- **WHEN** Full backup runs with Include historical data on and the live history snapshot payload is larger than available contiguous free PSRAM for a second full copy (lab class: need ~8.6 MiB with ~6.6 MiB free)
- **THEN** the ZIP still contains `history/snapshot.bin` (or equivalent) and the host does not fail solely with a buffered full-snapshot allocation error

### Requirement: History persist quiesces ingest
While the host is building or writing a history snapshot to flash (LittleFS) or SD—including periodic backup, pre-reboot flush, and the Full backup history-encode path that streams the live slab to the durable snapshot before packing the ZIP member—the host SHALL NOT append new history samples via the live ingest paths. Ingest SHALL resume only after that persist/encode attempt finishes (success or failure). Samples that arrive during the quiesce window SHALL be skipped (no series create, no page write). A separate unbounded async ingest queue is not required for this behavior. After the durable snapshot file exists, streaming that file into the ZIP MAY continue without keeping ingest quiesced.

#### Scenario: Append skipped during snapshot write
- **WHEN** a periodic flash or SD history save is in progress and a historized live value changes beyond deadband
- **THEN** the host does not append a new history record until after the save attempt completes

#### Scenario: Persist failure still resumes ingest
- **WHEN** a history snapshot write fails after ingest was quiesced
- **THEN** live history appends are allowed again afterward (subject to the normal trustworthy-clock and restored-floor rules)

#### Scenario: Full backup history encode quiesces ingest
- **WHEN** Full backup Include historical data is encoding the live history slab into the durable snapshot for the ZIP member
- **THEN** live history appends are skipped until that encode finishes, then ingest may resume while the ZIP streams the already-written file

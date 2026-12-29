# historical-data Specification

## Purpose

Stores recent device main-state and reportable attribute history in host PSRAM, optionally snapshots filled pages to LittleFS across host restarts, and exposes Home Assistant–like charts so operators and household users can review past values.

## Requirements

### Requirement: History lives in host PSRAM with optional LittleFS snapshot
The host SHALL keep the live historical sample store in PSRAM (fixed page slab as today). History SHALL NOT be stored on the slave. The host MAY write a LittleFS snapshot of filled entries and data pages solely to survive host restarts. Settings, config, and other durable stores on LittleFS/EEPROM SHALL take priority over history snapshots: the host MUST NOT displace, truncate, or endanger those stores to make room for history, and MUST skip or shrink a history snapshot when free space or write reliability would put config at risk.

#### Scenario: Planned reboot restores samples
- **WHEN** the host has history samples in PSRAM, a known host restart path runs (including Maintenance reboot and host firmware-update restart), the snapshot write succeeds, and the host boots again with unchanged history size settings
- **THEN** history query APIs return the restored samples after boot

#### Scenario: No snapshot means empty store
- **WHEN** the host boots and no valid history snapshot is present on LittleFS
- **THEN** the history store initializes empty until new samples arrive (same as today’s cold start)

#### Scenario: Config wins over history snapshot
- **WHEN** LittleFS free space is at or below the reserved headroom needed for settings/config durability
- **THEN** the host skips or aborts the history snapshot write and still completes the restart without corrupting config

### Requirement: Flush history before known host restarts
Before every known host restart path that still runs application code—including Maintenance `/api/reboot` via `SettingsManager` pending restart, host restart after joined firmware apply, and any other host `ESP.restart()` / restart-request path in host firmware—the host SHALL attempt to flush all filled history entries and data pages from PSRAM to the **active** history snapshot store (LittleFS when SD persist is inactive; SD when SD persist is active). Empty series and free slab slots NEED NOT be written. Failure to snapshot MUST NOT block the restart indefinitely; the host MAY log and proceed.

#### Scenario: Maintenance reboot flushes
- **WHEN** an admin posts `/api/reboot` and the pending restart is about to call `ESP.restart()`
- **THEN** the host attempts a history snapshot to the active store before restarting

#### Scenario: Firmware host restart flushes
- **WHEN** host firmware apply schedules a host restart through the existing restart-request path
- **THEN** the host attempts a history snapshot before that restart

#### Scenario: SD path flush on reboot
- **WHEN** SD persist is active and a known host restart path runs with history samples
- **THEN** the host attempts the snapshot to SD (not LittleFS)

### Requirement: Best-effort flush on unexpected host reset when possible
When the host still has a chance to run flush logic before an unexpected reset (for example brownout/critical paths that still execute application handlers), it MAY attempt the same LittleFS snapshot. That attempt MUST remain secondary to config/settings integrity and MUST NOT introduce long blocking writes that risk watchdog or config loss. Hard power cuts with no CPU run time NEED NOT leave a snapshot.

#### Scenario: Unexpected path with time to flush
- **WHEN** a host fault path still runs application code long enough to write and LittleFS has config-safe free space
- **THEN** the host may write a history snapshot before reset

### Requirement: Boot restore shrinks when capacity decreased
After allocating the PSRAM slab with the **current** Maximum history size (KiB) and Entry size, if a snapshot exists the host SHALL load it into that slab. If the snapshot’s page count or entry layout does not fit the current sizes, the host SHALL shrink: drop the oldest data pages first until pages fit the new slab, and shrink or drop entry directories so each series fits the new Entry size (discarding excess newest-side page records that no longer fit, and throwing away any data pages those discarded records referenced). Corrupt or incompatible snapshots SHALL be discarded and the store SHALL start empty.

#### Scenario: Smaller slab drops oldest pages
- **WHEN** a snapshot was taken with a larger Maximum history size and boot uses a smaller KiB setting so not all pages fit
- **THEN** the host restores only the newest-fitting pages and drops the oldest overflow pages

#### Scenario: Smaller entry size trims page directory
- **WHEN** a snapshot was taken with a larger Entry size and boot uses a smaller Entry size so a series’ page ring no longer fits
- **THEN** the host shrinks that entry to the new max page-record count, drops the overflow (oldest) page records, and releases those pages

### Requirement: Delete snapshot after successful restore
After the host successfully restores a **LittleFS** snapshot into PSRAM (including after any required shrink), it SHALL delete the LittleFS snapshot so a later boot does not reload stale data — **except** when S3 **persist historical on internal flash** is ON, in which case the host SHALL leave the LittleFS snapshot in place after successful restore. If restore fails, the host MAY delete a corrupt LittleFS snapshot; it MUST NOT leave a half-applied PSRAM store paired with an unread LittleFS snapshot that would double-apply on the next boot, and it MUST NOT delete a durable snapshot after a failed or incomplete restore that never produced a coherent PSRAM store. When the **SD** history persist path is active, the host SHALL restore from SD without deleting the SD snapshot after success (see SD restore requirement).

#### Scenario: Snapshot removed after load
- **WHEN** boot restores a valid **LittleFS** snapshot into PSRAM and S3 persist historical on internal flash is OFF (or the host is not using S3 flash persist)
- **THEN** the LittleFS snapshot file(s) are removed before normal operation continues

#### Scenario: Flash persist keeps LittleFS snapshot after load
- **WHEN** boot restores a valid **LittleFS** snapshot into PSRAM and S3 persist historical on internal flash is ON
- **THEN** the LittleFS snapshot file(s) are not removed after restore

#### Scenario: SD snapshot kept after load
- **WHEN** SD persist is active and boot restores a valid SD snapshot into PSRAM
- **THEN** the SD snapshot file is not deleted solely because restore succeeded

#### Scenario: Failed restore does not pretend success for delete-after-restore
- **WHEN** LittleFS restore fails validation or does not produce a coherent PSRAM store
- **THEN** the host does not apply delete-after-restore as if restore succeeded

### Requirement: History restore logs load summary and per-series detail
When the host restores a history snapshot into PSRAM (LittleFS or SD), it SHALL log a restore summary (series/pages/values and overall start/last when present) and per-series detail (identity, pages, values, start/last) in the host System log.

#### Scenario: Successful large restore logs totals and series
- **WHEN** boot restores a valid snapshot that contains multiple series with many pages
- **THEN** the host log includes overall series/pages/values and start/last times, plus one detail line (or equivalent) per restored series with pages, values, and start/last times

#### Scenario: Empty or missing snapshot is logged
- **WHEN** boot finds no snapshot or an empty store after restore
- **THEN** the host log states that history restored empty (or that no snapshot was present) rather than staying silent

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

### Requirement: Failed or incomplete restore must not discard the only good snapshot
If restore cannot apply a snapshot completely enough to trust the in-PSRAM store (header/CRC/size failure before apply, or apply aborts without a coherent store), the host SHALL NOT delete the durable LittleFS/SD snapshot solely as a “successful restore” side effect. Corrupt files MAY still be discarded when the host has determined the file itself is unusable. Partial series skips that still leave a coherent store MAY count as successful restore under existing shrink rules, but SHALL be logged.

#### Scenario: Header reject keeps file when persist expects keep-or-retry
- **WHEN** snapshot header or CRC validation fails before PSRAM is replaced
- **THEN** the host does not treat the outcome as a successful restore that deletes a keep-after-restore durable file

#### Scenario: Coherent shrink restore may delete when product rules require delete-after-restore
- **WHEN** persist-OFF LittleFS restore loads a coherent (possibly shrunk) store successfully
- **THEN** delete-after-restore may still remove the LittleFS snapshot as today

### Requirement: History uses a fixed page slab
The host SHALL reserve a contiguous PSRAM slab of 4096-byte pages whose total size is the configured Maximum history size in kibibytes (1024-byte KiB). History data pages and free slots SHALL come only from that slab. The host SHALL NOT return history pages to the general SPIRAM heap allocator.

#### Scenario: Page comes from slab
- **WHEN** a series needs a new history page and the slab has a free slot
- **THEN** the host assigns a 4096-byte slot from the slab without a general-heap 4096-byte malloc for that page

### Requirement: Series entry metadata and first page at boot
For each historized series after settings load (or when history is newly enabled and saved), the host SHALL allocate that series’ entry metadata and its first history data page from PSRAM. Entry metadata SHALL hold overall start/last times, oldest/newest page indices, and per-page start/last times plus slab address.

#### Scenario: Enabled series gets entry and page
- **WHEN** the host finishes loading settings that enable history on one reportable attribute
- **THEN** that series has entry metadata and one allocated empty data page ready for samples

### Requirement: Entry size configures page directory capacity
Each series entry SHALL be exactly the configured Internal DB Entry size bytes (256, 512, 1024, 2048, or 4096). Max page records per entry SHALL be `(EntrySize - 12) / 12`.

#### Scenario: Entry size bounds page ring
- **WHEN** Entry size is 256
- **THEN** that series’ page directory holds at most 20 page records

### Requirement: Fixed record layout inside a page
Each history data page SHALL begin with a header that includes recordsCount (uint16), blockLength (uint8 value length without the datetime), and one reserved byte. Each record SHALL be datetime (uint32 seconds since 2010-01-01 00:00:00 UTC) followed by a fixed-length value of blockLength bytes. Strings SHALL pad with 0x00 to blockLength or truncate to blockLength. All records in one page SHALL share the same blockLength.

#### Scenario: Append uses recordsCount
- **WHEN** a page has recordsCount N and blockLength B
- **THEN** the next record is written at header size plus N times (4 + B) bytes and recordsCount becomes N + 1

### Requirement: History append waits for trustworthy wall clock
The host SHALL NOT append any new history sample while the wall clock is not trustworthy. Trustworthy means a real date/time has been established from NTP sync, from a usable retained RTC after reboot, or from an allowed operator manual set. Until then the host SHALL skip the value (no series create, no page write).

#### Scenario: Skip before any real time
- **WHEN** the host has not yet received a trustworthy wall clock and a historized live value arrives
- **THEN** the host does not append a history record for that value

#### Scenario: Append after trustworthy time
- **WHEN** NTP (or allowed manual set / usable retained RTC) has established a trustworthy wall clock and a historized value changes beyond deadband
- **THEN** the host may append a history record stamped with that clock

### Requirement: History append respects restored newest sample floor
After the host loads history from flash and/or SD into PSRAM (if any data exists), it SHALL determine the latest sample timestamp across all devices and series. While the internal wall clock is strictly less than that floor, the host SHALL NOT append any new history sample (mode suspended for wrong date). Empty history SHALL use only the trustworthy-clock rule (no floor).

#### Scenario: Clock behind restored history
- **WHEN** restored history’s newest sample is newer than the current wall clock and a live value arrives
- **THEN** the host does not append a new history record

#### Scenario: Clock catches up past floor
- **WHEN** the wall clock becomes trustworthy and is at least the restored newest sample time and a historized value changes beyond deadband
- **THEN** the host may append a new history record

#### Scenario: Empty store has no floor
- **WHEN** no history samples were restored and the wall clock is not yet trustworthy
- **THEN** the host still skips appends under the trustworthy-clock rule

### Requirement: History ingest mode for Status
The host SHALL expose history ingest mode on the gateway status API as one of: `suspended: no date` (no trustworthy clock yet), `suspended: wrong date` (clock set but still behind the restored newest sample floor), or `active` (append allowed). Mode SHALL update when clock trust or the floor comparison changes.

#### Scenario: No date mode
- **WHEN** no trustworthy wall clock is available
- **THEN** status reports history ingest mode `suspended: no date`

#### Scenario: Wrong date mode
- **WHEN** a wall clock exists but is strictly less than the restored newest sample floor
- **THEN** status reports history ingest mode `suspended: wrong date`

#### Scenario: Active mode
- **WHEN** the wall clock is trustworthy and not behind the restored floor (or history was empty)
- **THEN** status reports history ingest mode `active`

### Requirement: Sample only on change beyond deadband
When a live value arrives for a historized series, the host SHALL append a sample only if it differs from the last stored value by at least the series epsilon (change-only + deadband). For string series, any inequality versus the last stored string SHALL append (no numeric deadband). For bool or exact discrete state series with epsilon >= 0, any state change SHALL append. The host SHALL NOT append when history ingest is not `active` (no trustworthy wall clock, or clock behind the restored newest sample floor), and SHALL NOT append while history persist has quiesced ingest for a snapshot write.

#### Scenario: Float within deadband ignored
- **WHEN** the last stored float is 20.0, epsilon is 0.5, and a report of 20.3 arrives
- **THEN** the host does not append a new history record

#### Scenario: Float beyond deadband stored
- **WHEN** history ingest is `active`, persist is not quiescing ingest, the last stored float is 20.0, epsilon is 0.5, and a report of 20.6 arrives
- **THEN** the host appends one new record with that value

#### Scenario: Change ignored while suspended
- **WHEN** history ingest is `suspended: no date` or `suspended: wrong date` and a historized value changes beyond deadband
- **THEN** the host does not append a new history record

#### Scenario: Change ignored while persist quiesced
- **WHEN** history ingest would otherwise be `active` but a snapshot persist is in progress and a historized value changes beyond deadband
- **THEN** the host does not append a new history record

### Requirement: Device main-state history is per channel
When device-level history is enabled for a channel on a multichannel device, the host SHALL store one series per enabled channel for that device’s state. Enablement SHALL be evaluated per channel using that channel’s saved choice, while the configured threshold/min-change SHALL be shared by the selected channels of the device row. For window-covering (and similar position actuators) the stored value SHALL be position only. For on/off-class actuators the stored value SHALL be the on/off state per channel. Single-channel devices keep the existing single enable and threshold behavior.

#### Scenario: Two-channel on/off
- **WHEN** a two-channel on/off device has history enabled for channels 1 and 2 and channel 2 turns on
- **THEN** only the channel-2 main-state series receives a new sample

#### Scenario: Only selected channel records
- **WHEN** a two-channel on/off device has history enabled for channel 1 only and channel 2 turns on
- **THEN** no new sample is appended to the channel-2 series

#### Scenario: Shared threshold applies per selected channel
- **WHEN** a two-channel measurement device has history enabled for both channels with threshold 0.5 and channel 2 reports a change of 0.3
- **THEN** channel 2 does not append a sample, and channel 1 continues to use the same threshold

### Requirement: Age sweep removes oldest outdated pages
On the configured History sweep interval, the host SHALL purge history pages whose lastDate is older than Max History store days. Sweep SHALL start at the oldest page of each series. Purging SHALL update the series entry start time and oldest-page index and return the page slot to the slab free list.

#### Scenario: Outdated oldest page freed
- **WHEN** Max History store days is 7 and a series’ oldest page lastDate is more than 7 days before now
- **THEN** that page slot is freed and the series entry no longer references it

### Requirement: New page allocation reclaims when needed
Before allocating a new page for a series, the host SHALL purge outdated pages for that series when any exist. If the slab has no free page, the host SHALL purge the globally oldest data page across all series (ties prefer the series with more pages) until a slot is available or no reclaimable page remains; a full series page ring still purges that series’ oldest page first. Creating a new series SHALL also reclaim a globally oldest page when the slab is full instead of failing. A series whose last page is reclaimed SHALL keep its entry metadata and acquire a page again when new data arrives, starting its page ring correctly. On success the host SHALL take the freed slab page, write the new sample or start the new series entry, and append a page record at the newest end.

#### Scenario: Full slab reclaims oldest
- **WHEN** the slab has no free page and at least one oldest page can be purged
- **THEN** the host frees that page and allocates the new page for the incoming sample

#### Scenario: New series reclaims on full slab
- **WHEN** the slab is full and a newly enabled or reporting series needs its first page
- **THEN** the host evicts the globally oldest data page, creates the series entry/page, and stores its value instead of failing

#### Scenario: New data pushes globally oldest page
- **WHEN** the slab is full with pages from several series and a series needs a new page
- **THEN** the host evicts the page with the oldest lastDate across all series and gives that slot to the requesting series

#### Scenario: Series with reclaimed last page recovers
- **WHEN** a series’ only page is reclaimed while its entry still exists and a new value arrives
- **THEN** the entry remains and reacquires a page starting from a clean ring

### Requirement: History query API for charts
The host SHALL expose an authenticated history query API that returns samples for one series over a time range, suitable for chart rendering, with a bounded maximum point count of **256** (downsample or truncate as needed; default and clamp MUST NOT exceed 256). Numeric series SHALL be chartable as a step-held line; binary/state series SHALL be chartable as colored state bands. It SHALL also return optional bounded before/after context samples within the same 256-point cap.

#### Scenario: Range query returns points
- **WHEN** a signed-in user requests history for an enabled series over the last day and samples exist
- **THEN** the API returns a time-ordered list of samples within the requested range up to the point bound

#### Scenario: Client may request up to 256 points
- **WHEN** the client passes `maxPoints=256`
- **THEN** the host returns at most 256 samples for that query

#### Scenario: Over-limit maxPoints is clamped
- **WHEN** the client passes `maxPoints` greater than 256
- **THEN** the host still returns at most 256 samples
### Requirement: History query returns boundary context samples
The history query API SHALL accept optional `before` and `after` integer query parameters (default 0, clamped to 0–64). It SHALL return up to `before` immediate stored samples strictly earlier than `from` and up to `after` immediate stored samples strictly later than `to`, in ascending time order together with the in-range samples for the same series. The returned total MUST NOT exceed `maxPoints`, context samples count toward that bound, and no sample is duplicated or fabricated.

#### Scenario: One context sample each side
- **WHEN** a signed-in user requests history with `before=1` and `after=1` and the store has samples on both sides of the requested range
- **THEN** the response includes the nearest sample strictly before `from`, the in-range samples, and the nearest sample strictly after `to`, ordered by time

#### Scenario: Smooth window context count
- **WHEN** a request asks for `before=4` and `after=4` and at least four stored samples exist on each side
- **THEN** the response includes exactly the four immediate samples before `from` and the four immediate samples after `to`

#### Scenario: Context respects point cap
- **WHEN** the range samples plus context samples exceed `maxPoints`
- **THEN** the response contains at most `maxPoints` points in ascending time order, including the requested boundary context within that cap

#### Scenario: Absent context or old clients
- **WHEN** the request omits `before`/`after`, or the store has no samples on one side of the range
- **THEN** no context is invented on the missing side and the remaining samples are returned as before

### Requirement: Binding click opens that series history
When a user activates a console binding (including gauge or name) whose bound parameter maps to a historized series, the console SHALL open the history chart for that bound series. The same behavior SHALL apply on the operator console and the simple-user console.

#### Scenario: Gauge opens reportable history
- **WHEN** a user clicks a gauge bound to a historized temperature reportable
- **THEN** the history UI shows that temperature series, not another attribute of the same device

### Requirement: SD persist path when MicroSD is usable
On the P4 host, when boot finds a usable MicroSD card (probe/mount succeeds, including after format-if-needed), the host SHALL use the SD card as the durable history snapshot store (same snapshot contents as the existing LittleFS flush). While that SD path is active, the host SHALL NOT write history snapshots to LittleFS. “Active” means the card was accepted at boot, not that it stays mounted. When no usable SD is found, the host SHALL keep the existing LittleFS snapshot behavior.

#### Scenario: Usable SD uses SD for snapshots
- **WHEN** P4 boot accepts a usable MicroSD card and history has samples
- **THEN** the next history persist writes the snapshot to SD, not LittleFS

#### Scenario: No SD keeps LittleFS
- **WHEN** P4 boot finds no usable SD (or non-P4 host)
- **THEN** history persist and restore continue to use LittleFS as today

### Requirement: SD history save uses a 3-step commit
When writing history snapshot data to SD, the host SHALL use this commit order and SHALL NOT remove or replace the previous normal files until every temp write has succeeded:

1. Write all snapshot data to temporary files (leave existing normal files untouched).
2. If and only if every temp write succeeded, remove the old normal files.
3. Rename each temporary file to its normal name.

If step 1 fails, the host SHALL leave the previous normal files intact and SHALL NOT proceed to steps 2–3. After the save session (success or failure), the host SHALL unmount and free mount RAM as elsewhere.

#### Scenario: Failed temp write keeps old snapshot
- **WHEN** an SD history save cannot finish writing a temporary file
- **THEN** the previous normal snapshot file remains and is not deleted

#### Scenario: Successful save replaces via rename
- **WHEN** an SD history save writes the temporary snapshot completely
- **THEN** the host removes the old normal file and renames the temporary file to the normal name

### Requirement: Periodic SD history backup
When the SD history persist path is active, the host SHALL write a full history snapshot to SD on the configured Internal DB interval (minutes). The payload SHALL match the pre-reboot snapshot. Each save SHALL mount (if needed), write with the 3-step commit (temp → remove old → rename), then unmount and free mount RAM. The interval SHALL be at least 5 and at most 600 minutes; factory default SHALL be 60. Changing the interval SHALL apply without requiring a reboot for the next countdown cycle.

#### Scenario: Interval backup runs
- **WHEN** SD persist is active, the interval is 60, and 60 minutes elapse since the last successful SD snapshot (or since boot if none yet)
- **THEN** the host writes a history snapshot to SD and then unmounts, freeing mount RAM

#### Scenario: Interval bounds
- **WHEN** an admin saves an SD backup interval of 4 or 601
- **THEN** the host rejects the value and keeps the previous interval

### Requirement: SD restore keeps the snapshot file
When the SD history persist path is active and boot restores a valid snapshot from SD into PSRAM, the host SHALL leave that snapshot file on the card (SHALL NOT delete it after successful restore). After the restore session, the host SHALL unmount and free mount RAM. Corrupt SD snapshots MAY still be discarded or ignored so a bad file does not loop forever.

#### Scenario: Boot restore leaves SD file
- **WHEN** SD persist is active and boot successfully restores history from the SD snapshot
- **THEN** the SD snapshot file remains on the card after restore and the filesystem is unmounted afterward

### Requirement: Status exposes time before next SD save
When the SD history persist path is active, the gateway status API SHALL expose the remaining time until the next scheduled SD history backup so Status can show **time before save**. When SD persist is not active, that field SHALL be omitted or null and Status SHALL NOT show a misleading countdown.

#### Scenario: Countdown while SD active
- **WHEN** SD persist is active and 10 minutes remain before the next backup
- **THEN** the status API reports that remaining time for Internal database

### Requirement: Status exposes real on-SD history size
When the SD history persist path is active and a history snapshot file exists on the card, the gateway status API SHALL expose the **real size** of that stored history data in kibibytes (1024-byte KiB), based on the actual file size(s) on SD (not the in-PSRAM slab usage). The host SHALL capture and remember that size when it reads or writes the snapshot during an existing mount session (boot restore/read or save). Status MUST NOT remount SD solely to measure that size. When no snapshot is on the card yet, the size SHALL be zero or omitted as specified for the UI. Status SHALL label this figure **on-SD size** under Internal database.

#### Scenario: Size after save
- **WHEN** SD persist is active and a successful save wrote a 200 KiB snapshot file
- **THEN** Internal database can show on-SD size 200 kB from cache without another mount

#### Scenario: Size after boot restore
- **WHEN** boot restores from an existing SD snapshot during the restore mount session
- **THEN** the cached on-SD history size reflects that file’s real size for later Status polls

### Requirement: S3 persist historical on internal flash
On the ESP32-S3 host, Internal DB settings SHALL include **persist historical on internal flash** (boolean; factory default **true** when no SD card is present). Persist MAY be ON only when **Maximum history size** is ≤ **4096 KiB** and no usable SD card is present. When size is set above 4096 KiB, or when a usable SD card is present, the host SHALL automatically set persist to **false** and save that with history/hardware settings. The control SHALL be available for Main and Extender roles when shown (not role-hidden solely for Extender).

#### Scenario: Default persist on S3
- **WHEN** an S3 host loads settings with no prior persist flag stored, Maximum history size is ≤ 4096 KiB, and no SD card is present
- **THEN** persist historical on internal flash is true

#### Scenario: Default false when size already over gate
- **WHEN** an S3 host loads settings with no prior persist flag and Maximum history size is greater than 4096 KiB
- **THEN** persist historical on internal flash is false

#### Scenario: Size gate blocks ON
- **WHEN** Maximum history size is 8192 KiB and the operator attempts to enable persist on internal flash
- **THEN** the host rejects or forces persist off so persist remains false

#### Scenario: Raising size auto-turns persist OFF
- **WHEN** persist is ON and Maximum history size is changed to a value greater than 4096 KiB
- **THEN** the host sets persist to false and saves settings accordingly

#### Scenario: SD present forces persist OFF
- **WHEN** a usable SD card is present at boot
- **THEN** persist historical on internal flash is false

### Requirement: S3 flash persist mode behavior
When S3 persist historical on internal flash is ON, the host SHALL use LittleFS as the durable history snapshot store with periodic saves and keep-after-restore. When persist is OFF, the host SHALL keep the existing reboot-path LittleFS flush and delete-after-restore behavior (no durable periodic flash persist).

#### Scenario: Persist ON uses durable LittleFS path
- **WHEN** persist is ON on an S3 host
- **THEN** history uses LittleFS with periodic interval saves and does not delete the snapshot after a successful boot restore

#### Scenario: Persist OFF keeps one-shot LittleFS path
- **WHEN** persist is OFF on an S3 host
- **THEN** history keeps reboot-path LittleFS flush and deletes the snapshot after a successful boot restore

### Requirement: S3 flash persist periodic save interval
When S3 persist historical on internal flash is ON, the host SHALL write a full history snapshot to LittleFS on the configured Internal DB interval (minutes). The payload SHALL match the pre-reboot snapshot format. The interval SHALL be at least **30** and at most **600** minutes; factory default SHALL be **120**. Changing the interval SHALL apply without requiring a reboot for the next countdown cycle. When persist is OFF, this periodic LittleFS interval save SHALL NOT run.

#### Scenario: Default interval
- **WHEN** persist is ON and the flash backup interval was never saved
- **THEN** the effective interval is 120 minutes

#### Scenario: Interval elapsed
- **WHEN** persist is ON, the interval is 120, and 120 minutes elapse since the last successful LittleFS snapshot (or since boot if none yet)
- **THEN** the host writes a full history snapshot to LittleFS

#### Scenario: Persist off skips periodic save
- **WHEN** persist is OFF
- **THEN** the host does not run the flash persist interval save cycle

### Requirement: S3 flash persist keeps snapshot after boot restore
When S3 persist historical on internal flash is ON and boot restores a valid LittleFS history snapshot into PSRAM, the host SHALL leave that snapshot file on internal flash (SHALL NOT delete it after successful restore). When persist is OFF, after a successful LittleFS restore the host SHALL continue to delete the LittleFS snapshot as today. Corrupt LittleFS snapshots MAY still be discarded so a bad file does not loop forever.

#### Scenario: Persist ON keeps files
- **WHEN** persist is ON and boot successfully restores history from the LittleFS snapshot
- **THEN** the LittleFS snapshot file(s) remain on internal flash

#### Scenario: Persist OFF deletes after restore
- **WHEN** persist is OFF and boot successfully restores a LittleFS snapshot into PSRAM
- **THEN** the LittleFS snapshot file(s) are removed before normal operation continues

### Requirement: Status time before save for S3 flash persist
When S3 persist historical on internal flash is ON, the gateway status API SHALL expose the remaining time until the next scheduled LittleFS history backup so Status can show **time before save**. When persist is OFF, that flash-persist countdown field SHALL be omitted or null and Status SHALL NOT show a misleading countdown for flash persist.

#### Scenario: Countdown when persist ON
- **WHEN** persist is ON and 15 minutes remain before the next flash backup
- **THEN** status exposes a remaining-time value operators can show as time before save

### Requirement: Status exposes real on-flash history size
When S3 persist historical on internal flash is ON, the gateway status API SHALL expose the **real** LittleFS history snapshot size in KiB (file size on flash, not PSRAM slab). The host SHALL cache that size during existing restore/save sessions. Status MUST NOT open LittleFS solely to measure size. Missing snapshot → zero or omitted; persist OFF → omitted or null. Status SHALL show this under **Internal database**.

#### Scenario: Cached size after save
- **WHEN** persist is ON and a successful save wrote a 200 KiB LittleFS snapshot
- **THEN** Internal database can show On-flash history size 200 kB from cache without another filesystem open solely for size

#### Scenario: Cached size after boot restore
- **WHEN** persist is ON and boot restore reads a snapshot file of known length
- **THEN** the cached on-flash history size reflects that file’s real size for later Status polls

### Requirement: Seed live cache from last history sample after boot restore
After the host restores a valid history snapshot into PSRAM (LittleFS or SD) and has synced historized series to the device map, for each series that has a last stored sample the host SHALL copy that sample into the host runtime live-value cache used by device-list and console APIs. Seeding SHALL NOT append a new history record. Seeding SHALL NOT run when no last sample exists for that series.

#### Scenario: Reportable series seeds console live value
- **WHEN** boot restores a snapshot whose temperature reportable series has a last sample `21.5` and Place shows that binding
- **THEN** the live reading shows `21.5` (formatted as today) before any new Zigbee/MQTT report for that attribute

#### Scenario: Empty series stays absent
- **WHEN** a historized series exists after restore but has no stored samples
- **THEN** the live cache for that attribute remains empty until a real report arrives

#### Scenario: Seed does not append history
- **WHEN** the host seeds live cache from a restored last sample
- **THEN** the series sample count does not increase solely because of that seed

### Requirement: History seed is not a status trigger
Applying a history-seeded live value SHALL NOT be treated as a device status-change event for automations or other status-path listeners. A later real report SHALL update the live cache and follow normal history append and automation rules.

#### Scenario: Seed does not fire automations
- **WHEN** an active automation listens for a change on an attribute that was seeded from history after reboot
- **THEN** that seed alone does not evaluate or enqueue the automation’s actions

### Requirement: Flash persist auto-off when SD card present
On boot (and whenever the host detects a usable SD card that activates the SD history path), if S3 persist historical on internal flash is ON, the host SHALL set persist to OFF, save that setting, and SHALL NOT keep flash persist active while SD is present. The console SHALL hide the persist-historical-on-internal-flash control while SD is present.

#### Scenario: Boot with SD disables flash persist
- **WHEN** an S3 host boots with a usable SD card present and flash persist was previously ON
- **THEN** flash persist is OFF after boot reconcile and Status/Internal DB do not treat flash persist as active

#### Scenario: Control hidden with SD
- **WHEN** an admin opens System → Internal DB on an S3 host with SD present
- **THEN** persist historical on internal flash is not shown

### Requirement: Full backup may include history samples
When Maintenance Full backup runs with **Include historical data** enabled, the host SHALL include the persisted historical samples (the durable history store contents as kept for this board—LittleFS and/or SD according to current persist mode) in the Full backup ZIP. When that option is off, the ZIP SHALL omit history samples. History retention/slab settings remain part of the settings JSON slice as with Export settings.

#### Scenario: History option on packs samples
- **WHEN** Full backup runs with Include historical data on and the history store has samples
- **THEN** the ZIP contains those samples for restore

#### Scenario: History option off omits samples
- **WHEN** Full backup runs with Include historical data off
- **THEN** the ZIP does not contain history sample payloads

### Requirement: Full restore history replace or wipe
When Full restore imports historical data from a ZIP that contains history samples, the host SHALL replace the on-board history store with that payload. When Full restore does not import historical data, or the ZIP has no history samples, the host SHALL wipe the on-board history store so no pre-restore samples remain.

#### Scenario: Import replaces history
- **WHEN** Full restore imports historical data from a ZIP that includes samples
- **THEN** the history store matches the backup samples after restore

#### Scenario: No history import wipes store
- **WHEN** Full restore runs without importing historical data
- **THEN** the history store is empty after restore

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

### Requirement: History retention supports up to 60 days
The host SHALL accept a **Max History store days** value from **1** through **60** (factory default **7**). Values below 1 SHALL clamp to 1 and values above 60 SHALL clamp to 60. The age sweep SHALL purge pages older than the configured value, including values up to 60 days, without truncating the retention window at the former 20-day maximum.

#### Scenario: 60 days accepted
- **WHEN** the operator saves Max History store days as 60
- **THEN** the stored and reported value is 60

#### Scenario: Above 60 clamps
- **WHEN** a save or restore supplies Max History store days 61 or greater
- **THEN** the host stores 60 instead of rejecting or keeping the old value

#### Scenario: Below 1 clamps
- **WHEN** a save or restore supplies Max History store days 0 or less
- **THEN** the host stores 1

#### Scenario: Sweep uses full 60-day window
- **WHEN** Max History store days is 60, the wall clock is trustworthy, and a page’s lastDate is 45 days old
- **THEN** the age sweep does not purge that page

#### Scenario: Page older than 60 days purged
- **WHEN** Max History store days is 60 and a page’s lastDate is more than 60 days old
- **THEN** the age sweep purges that page

### Requirement: History query returns binary ON/OFF duration summary
The authenticated history query SHALL return an optional `binarySummary` with non-negative integer `onSeconds` and `offSeconds` for a binary series over `[from, to]`, integrated from all stored records rather than only capped points. A boolean series, or a string series whose covering states all map to ON/OFF, is binary. When no valid state covers the range, omit or null `binarySummary`.

#### Scenario: Exact totals beyond the point cap
- **WHEN** a binary series has more than 256 state changes inside the requested range and the client requests `maxPoints=256`
- **THEN** `binarySummary.onSeconds` and `binarySummary.offSeconds` reflect every stored transition in the range, not only the returned points

#### Scenario: Two-state string series is binary
- **WHEN** a string series covering the range contains only binary states such as `LEAK`/`DRY` or `OPEN`/`CLOSED`
- **THEN** the response includes `binarySummary` with the corresponding ON and OFF totals

#### Scenario: Multi-state string has no ON/OFF summary
- **WHEN** a string series contains a state outside the binary vocabulary within the range, such as `IDLE`
- **THEN** the response omits or nulls `binarySummary`

#### Scenario: No stored state has no summary
- **WHEN** the series has no stored sample at or before the requested range end
- **THEN** the response omits or nulls `binarySummary`

### Requirement: Binary duration boundaries use stored state
For binary totals, the latest stored sample at or before `from` SHALL provide the state at range start, even when older than requested boundary context. Each state holds until the next change, and the last known state holds through `to`. Before the first known sample no state is assumed, so that time MUST NOT be added to either total. A sample exactly at `from` applies from `from`; a sample exactly at `to` applies only at `to`.

#### Scenario: Constant state fills the range
- **WHEN** a binary series changed to ON before the range and has no sample inside the range
- **THEN** `binarySummary` reports `offSeconds` as zero and `onSeconds` equal to the full range length

#### Scenario: Pre-history time is excluded
- **WHEN** the first stored binary sample occurs inside the range and no earlier sample exists
- **THEN** time before that first sample is not counted as ON or OFF

#### Scenario: State change at range boundary
- **WHEN** a binary sample at `from` is OFF and a later sample at `to` is ON
- **THEN** the interval before the `to` sample is counted as OFF and no time after `to` is counted

### Requirement: Numeric history can request binary threshold totals
When a numeric history query supplies a finite `binaryThreshold` parameter, the host SHALL compute `binarySummary` by treating each stored sample as ON when its value is greater than or equal to the threshold and OFF otherwise, matching console **as logical** conversion. Returned points and `valueType` remain unchanged. An absent or non-finite threshold MUST NOT produce a numeric `binarySummary`.

#### Scenario: Threshold conversion is exact
- **WHEN** a numeric series is queried with `binaryThreshold=10` over a range with many threshold crossings
- **THEN** `binarySummary` totals time at values `>= 10` as ON and values `< 10` as OFF using all stored records in the range

#### Scenario: Value equal to threshold is ON
- **WHEN** a numeric sample's value equals the requested `binaryThreshold`
- **THEN** that sample is treated as ON

#### Scenario: No threshold means no numeric summary
- **WHEN** a numeric series is queried without `binaryThreshold` or with a non-finite value
- **THEN** the response does not include a numeric `binarySummary`

### Requirement: Binary sensor main-state history records binary tokens
For main-state history of non-position, non-measurement device types, the host SHALL accept ON tokens `on`, `open`, `true`, `leak`, and `1`, and OFF tokens `off`, `closed`, `false`, `dry`, and `0` (trimmed, case-insensitive), recording them as boolean true/false samples. Values outside this vocabulary MUST NOT append main-state history. Binary reportable and user-data fields keep recording booleans as before.

#### Scenario: Leak sensor main state records both states
- **WHEN** an IAS Zone binary sensor with main-state history enabled reports `LEAK` and later `DRY`
- **THEN** its boolean main-state history stores an ON sample for `LEAK` and an OFF sample for `DRY`, and history queries can report their durations

#### Scenario: Contact sensor main state records open and closed
- **WHEN** a binary sensor with main-state history enabled reports `OPEN` and later `CLOSED`
- **THEN** those reports are stored as ON and OFF boolean history samples

#### Scenario: Unknown main state is ignored
- **WHEN** a non-binary main-state report such as `MOVING` arrives for a device whose main-state history series is boolean
- **THEN** the host does not append a history sample for that report

### Requirement: Reportable history is per endpoint/channel
For multichannel devices, reportable-attribute history SHALL be keyed and stored per endpoint/channel as well as per cluster/attribute. When a reportable row has history enabled for a channel, a report from that endpoint SHALL append to that endpoint’s series using the row’s shared threshold/min-change. Reports from an endpoint whose channel is not selected MUST NOT append to that row’s history.

#### Scenario: Same attribute on two endpoints
- **WHEN** a two-channel sensor reports the same cluster/attribute with value A from endpoint 1 and value B from endpoint 2 and both channels are selected
- **THEN** channel 1 and channel 2 receive separate series samples (A and B) and querying one channel does not return the other channel’s points

#### Scenario: Endpoint not selected
- **WHEN** a reportable row has save history selected for channel 1 only and endpoint 2 reports a change beyond the threshold
- **THEN** no sample is appended for channel 2

#### Scenario: Single threshold shared by channels
- **WHEN** a multichannel reportable row has one threshold value and both channels are selected
- **THEN** both channels apply that same threshold and no per-channel threshold is required

### Requirement: Collected samples survive history setting changes
Disabling save history for a channel or reportable row, or changing the per-channel selection, SHALL stop new samples for unselected channels/rows but SHALL NOT delete, drop, or omit already collected samples for those series. Existing series SHALL remain queryable and SHALL remain included in durable snapshots, Full backup, and restore until removed by normal age/slab eviction or explicit device deletion.

#### Scenario: Turn channel off keeps old history
- **WHEN** channel 2 has stored samples and the operator unchecks channel 2 save history and saves the device
- **THEN** channel 2 receives no new samples but its previously stored samples remain in RAM, persist snapshots, and history queries

#### Scenario: Persist after disabling channel
- **WHEN** a snapshot is written after a channel was disabled
- **THEN** that snapshot still contains the disabled channel’s previously collected series and samples

#### Scenario: Restart after disabling channel
- **WHEN** the host restarts after disabling a channel and restoring its snapshot
- **THEN** the disabled channel’s previously collected samples are still available under that channel

### Requirement: History snapshot format remains compatible
The history snapshot format version, header layout, series-header layout, and page layout SHALL remain the existing version-1 format. Adding per-channel history selection MUST NOT require rewriting or migrating existing snapshot files. Existing snapshots SHALL restore with all previously collected series and samples intact. Legacy reportable series stored without an endpoint (channel 0) SHALL be preserved and associated with channel 1 without losing samples.

#### Scenario: Existing snapshot restores unchanged
- **WHEN** the host boots with a valid version-1 snapshot written before this feature, including per-channel device state series and reportable series with channel 0
- **THEN** the snapshot restores successfully and all previously collected samples remain available

#### Scenario: Persist stays version 1
- **WHEN** history is persisted after per-channel reportable history is recorded
- **THEN** the snapshot is still written in version-1 format with the endpoint stored in the existing channel field

#### Scenario: Legacy reportable series preserved as channel 1
- **WHEN** a pre-upgrade reportable series has channel 0 samples and the upgraded host restores it
- **THEN** those samples remain preserved and are exposed under channel 1 (or as the legacy channel-1 alias) without being discarded

### Requirement: Legacy history enable settings expand per channel
A pre-upgrade device record or reportable row with no explicit per-channel selection SHALL keep its previous meaning: if its stored history epsilon enables history, every channel of that multichannel device SHALL be treated as enabled; if disabled, every channel SHALL be treated as disabled. When the operator saves an explicit per-channel selection, the explicit selection SHALL govern future samples while previously collected samples remain preserved under the previous requirement.

#### Scenario: Legacy enabled device loads all channels checked
- **WHEN** a multichannel device has legacy history epsilon `0.5` and no per-channel selection and the operator opens its edit dialog
- **THEN** every channel checkbox is checked with the single threshold `0.5`

#### Scenario: Legacy enabled reportable row loads all channels checked
- **WHEN** a multichannel device has a reportable row with legacy epsilon `0` and no per-channel selection and the operator opens its edit dialog
- **THEN** that row shows every channel checkbox checked

#### Scenario: Legacy disabled stays off
- **WHEN** a device or reportable row has legacy epsilon `-1` and no per-channel selection
- **THEN** all channels load as not selected and history stays off for new samples

### Requirement: History query supports reportable channel selection
The history query SHALL accept an optional `channel`/endpoint selector for reportable series as well as device state series. When a reportable series is requested for a channel, the response SHALL return only that channel’s series, with a legacy channel-0 reportable series treated as channel 1 when no explicit channel-1 series exists.

#### Scenario: Query reportable channel 2
- **WHEN** a signed-in user requests history for a reportable series with channel 2
- **THEN** the API returns only the endpoint-2 series points

#### Scenario: Query legacy reportable data as channel 1
- **WHEN** a signed-in user requests history for a legacy channel-0 reportable series using channel 1
- **THEN** the API returns the preserved legacy points as channel 1 data

# Spec Delta

## MODIFIED Requirements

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

## ADDED Requirements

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

# Proposal

## Why

History samples stamped before a trustworthy wall clock (NTP, retained RTC after reboot, or operator set) land with wrong dates and can corrupt the history datetime index and charts. Today `HistoryStore` only rejects times below a fixed Unix floor (`kSaneUnixFloor`); that is not enough when restored history is newer than a still-wrong clock, or when NTP has not synced yet. Operators also need a clear Status mode for the Internal database and a System place to set date/time when NTP is unavailable, with time zone editable outside Hardware clutter.

## What Changes

- **Gate history writes** until wall clock is trustworthy: skip all new history values while there is no real date/time; after loading flash/SD history, compute the latest sample timestamp across all devices/series and refuse any new append while internal clock is strictly less than that floor; keep skipping until real time is established (NTP sync, usable retained RTC, or allowed manual set).
- **Status → Internal database** shows current history ingest **mode**: `suspended: no date`, `suspended: wrong date`, or `active` (operator and simple-user Status both).
- **Use onboard RTC** on ESP32-S3 and ESP32-P4 when present: after soft reboot/update, retained RTC may supply a usable clock; when NTP succeeds, update system time (and thus RTC-backed timekeeping) from NTP.
- **System → Date and Time** tab (admin): move **Time zone** here (always editable on Main as today; Repeater remains Main-owned / read-only as today). Allow **manual date/time update only when NTP is not accessible** (not synced / unreachable). Time zone remains always editable regardless of NTP.
- Host firmware build bump to **5.0.110** (propose). Slave unchanged.

## Capabilities

### New Capabilities

- (none)

### Modified Capabilities

- `historical-data`: Trustworthy-clock gate for all history appends; boot floor from latest restored sample; expose ingest mode for Status.
- `web-console`: System Date and Time tab; move time zone UI off Hardware; Status Internal database mode row; APIs for manual clock when NTP unavailable.
- `host-esp-idf`: Host RTC / SNTP integration — retain/use RTC after reboot where the SoC supports it; apply NTP into system time/RTC when sync succeeds (S3 and P4).

## Impact

- `HistoryStore` / host history begin+restore+note* paths; status JSON keys for history mode.
- Host Wi-Fi/SNTP bring-up (`HostWifiS3` / `HostWifiP4`) and any shared time helper; optional `settimeofday` on NTP sync callback.
- Operator `data/index.html` System tabs + Hardware/Internal DB; Status Internal database; simple-user Status parity for mode; `/api/hardware` and new or extended datetime API; settings export still includes time zone.
- Both host SoCs (S3 and P4); no slave Zigbee change.

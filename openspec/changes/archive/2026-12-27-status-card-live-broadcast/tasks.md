# Tasks

## 1. Status minimum broadcast interval setting

- [x] 1.1 Add `statusBroadcastMinIntervalMs` constants (reserved offset 30, range 100–10000 ms, default 1000 ms) and SettingsManager getter/setter/clamp plus `applyDefaults()` initialization; verify fresh defaults, old settings with zero reserved bytes return default 1000, stored values round-trip, and out-of-range stored values clamp to default/range.
- [x] 1.2 Expose `statusBroadcastMinIntervalMs` in GET/POST `/api/hardware`, settings export, settings restore, and full backup/restore (`HostProductApi.cpp` and `HostFullRestore.cpp`); verify GET/POST round-trip, POST outside 100–10000 returns 400, restore clamps out-of-range values to 100–10000, export includes the field, and a restore file omitting the field keeps the stored value/default.
- [x] 1.3 Add the **Status min interval broadcast (ms)** field in System → Hardware immediately after **WS live broadcast rate limit (ms)**, with load/save wiring and 100–10000 default 1000 UI constraints/hint; verify Save/Reset round-trip, enabled field styling, hidden on Extender, and Russian/English label text where the console translation map is used.

## 2. Host Status pure-broadcast service

- [x] 2.1 Make `/ws/status` push an unsolicited full snapshot on connect/reconnect without a client request and broadcast changed-only top-level `patch` envelopes automatically to all open `/ws/status` clients on the configured minimum interval, coalescing changes between broadcasts and sending no patch when nothing changed; verify two clients receive identical changed-field broadcasts, unchanged fields are omitted, cadence follows the setting (for example 1000 ms and 5000 ms), and reconnect gets a fresh full snapshot.
- [x] 2.2 Keep Status collection off the httpd worker and preserve the bounded asynchronous per-client sender, pending coalescing, and fail-close behavior; verify a stalled Status client is closed without blocking another Status client, HTTP requests, ping/pong, or other WebSocket routes, and `/api/status` + `/api/gateway/status` keep their cached compatible field set.
- [x] 2.3 Keep historical storage read-only and untouched; verify no changes to `HistoryStore` source/settings/slab/persistence and no edits to slave source.
- [x] 2.4 Skip Status collection and build while no `/ws/status` client is subscribed; verify idle ticks perform no status collection, a connecting client resumes collection and receives the unsolicited snapshot, and `/api/status` serves only the cached snapshot when no client is subscribed.
- [x] 2.5 Measure the Status minimum broadcast interval from completed builds/broadcasts so varying build duration cannot compress patch spacing below the configured value; verify consecutive Status builds/broadcasts are separated by at least `statusBroadcastMinIntervalMs` and both host builds succeed.

## 3. Operator and simple-user Status UI

- [x] 3.1 Update the operator Status card in `data/index.html` to open `/ws/status` and listen passively (ping/pong liveness only, no data request, no `GET /api/status` timer), apply unsolicited snapshots and changed-field patches in place, keep last-good values and error indication on disconnect, reconnect with snapshot, and close on leaving Status; verify with base/admin operator sessions on the Status section.
- [x] 3.2 Update the simple-user account/Status card in `data/user.html` with the identical passive socket, snapshot/patch in-place merge, disconnect/last-good, visibility recovery, and leave-tab close behavior; verify a simple user and an operator see the same values/cadence on both pages without card rebuild flicker.

## 4. Integration verification

- [x] 4.1 When the implementation source changes land during apply, bump `FIRMWARE_VERSION_HOST` build by 1 in `include/Defines.h`, leave `FIRMWARE_VERSION_SLAVE` at `5.0.41`, build both host environments (`pio run -e esp32-s3-host -e esp32-p4-host`), and verify no new warnings/errors and both host version strings report the bumped build.
- [ ] 4.2 Run settings export/restore and full backup/restore checks with the new `hardware.statusBroadcastMinIntervalMs` field present, absent, and out-of-range, and verify the Hardware field is hidden on Extender while the stored setting still round-trips/restores.
- [ ] 4.3 Verify Status live broadcast end to end on the lab device with multiple Status clients: snapshot on open/reconnect, changed-only patches at the configured interval, no UI data requests, no `/api/status` polling, preserved Status content/formatting, and no httpd freeze or history/slave side effects.

## Workflow follow-up

- Archive the change after implementation and lab verification are complete.
- Do not flash/update the gateway without explicit human approval.

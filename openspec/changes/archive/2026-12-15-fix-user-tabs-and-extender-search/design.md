# Design

## Context

- Simple-user and operator pages share `data/css/all.css` and both use `html[data-ui="atlas"]`. The Atlas rule `html[data-ui="atlas"] .tab-btn` sets tab labels to `12px` and outranks the generic `.user-console-tabs .tab-btn` rule. On the simple-user page (`data/user.html`) the only tabs are the assigned-console buttons and the account/Status button, all rendered as `.tab-btn` inside `#consoleTabs` (`div.user-console-tabs`) within `.user-console-toolbar`.
- On the ESP-IDF host, `RouterInterconnect` stamps the peer `routerId` on incoming `zigbee_packet` frames and calls the inject handler. `src/idf_host/app_main.cpp` stores that value in `s_hostSpiInjectRouterId` for the duration of `onHostSpiEvent(frame)`, which calls `hostDeviceSearchOnSpiEvent(frame)`. `src/idf_host/HostDeviceSearch.cpp` currently discards it: it calls `FoundDeviceList::noteJoin(..., 0)` for joins and `noteIdentity(..., 0)` for attribute reports, so saved found entries carry `routerId: 0` and the UI renders `local`. The Arduino path (`src/main.cpp`) already passes `hostSpiInjectRouterId` to both calls.
- On the ESP-IDF host, `HostProductCrud.cpp` resolves a new device's `routerId` only from the request body (else `0` on create), while the Arduino `WebConsole.cpp` falls back to `foundDevices->routerIdForIeee(ieee)` for a new device and removes the found entry after save. The operator UI's `openParameterDialog()` also does not pass the found row's `routerId` into `fillParameterDialog()`, so the add dialog shows `Main router` and a normal Extender save sends no `routerId`.
- Shared `data/css/all.css` already defines the Atlas red danger style on `.btn-danger` (light `#b5483c`, dark `#f09184`, tinted border on surface, filled hover). The automation editor footer Delete is `btn btn-secondary btn-danger dialog-action-danger`; `#parameterDeleteBtn` (via an ID rule) and `#userDeleteBtn` also render red. Most other visible Delete/Remove buttons omit `btn-danger`: `#interconnectPeerDeleteBtn`, `#sceneDeleteBtn`, `#cameraDeleteBtn` (with a stray light-theme `#f09184` override), the console editor Delete, `#consoleDeviceRemoveBtn`, the console-spacer Remove, and the device/user/camera/automation/console confirm Delete buttons (`btn-primary dialog-action-danger`). The shared `#appConfirmDialog` confirm button (`#appConfirmOk`) is always `btn-primary`, including when opened with confirmLabel `Delete` or `Remove` (paired-router delete, scene delete, console-widget delete, automation-action remove, composite-row remove, composite-cell remove).

## Goals / Non-Goals

**Goals:**
- Simple-user tab labels in `#consoleTabs` render at 21.6px (`1.35rem`), an 80% increase over the current 12px.
- A Zigbee found entry from an Extender reports that Extender's router id on the ESP-IDF host for both join and attribute/identity reports.
- Saving a found device on the ESP-IDF host keeps the found entry's router id when the request does not override it.
- The add-device parameter dialog shows the found device's owning Extender rather than `Main router`.
- Every visible-text Delete/Remove action button (including shared confirmations for Delete/Remove) uses the same red danger style as the automation editor Delete button; non-destructive confirmations stay primary.

**Non-Goals:**
- Changing operator console tabs or any other tab bar font size.
- Changing the interconnect wire protocol, peer router-id allocation, or `found`/device JSON field names.
- Reworking the orphan-router selection behavior or the router dropdown for existing devices.
- Restyling icon-only recycle-bin remove controls; they keep their compact neutral chrome as in the automation editor rows.
- Changing dialog action order, confirmation text, or destructive semantics.
- Touching slave firmware or persisted device schemas.

## Decisions

### 1. Scope the font-size rule to the simple-user tab strip
Add a rule in `data/css/all.css` for `html[data-ui="atlas"] .user-console-toolbar .user-console-tabs .tab-btn` with `font-size: 1.35rem` (21.6px). This selector is more specific than the Atlas `.tab-btn` rule and only matches the simple-user tab strip; operator tabs use other chrome and stay at 12px. Keep existing single-line/nowrap/overflow-x behavior and the flex `min-height: 44px`; do not introduce a fixed max height so larger labels are not clipped.

Alternative considered: adding a class to `data/user.html` and styling all tabs under it. That requires markup churn and could accidentally affect other tabs later; the existing `.user-console-toolbar .user-console-tabs` container already uniquely identifies the simple-user tab strip.

### 2. Pass the active inject router id into the ESP-IDF search handler
Change `hostDeviceSearchOnSpiEvent` to accept the source `routerId` parameter (defaulting to `0` only if needed for callers, with the single ESP-IDF caller in `app_main.cpp` passing `s_hostSpiInjectRouterId`). Pass that same value into both `FoundDeviceList::noteJoin` and `FoundDeviceList::noteIdentity`. `noteIdentity` assigns `slot->routerId = routerId`, so passing the source id on attribute reports as well as joins is required; otherwise a later report would reset a previously stamped Extender id to `0`.

Alternative considered: reading the id through a new global getter from `HostDeviceSearch.cpp`. Passing the parameter keeps the injection scope explicit in `app_main.cpp` and mirrors the Arduino `main.cpp` data flow.

### 3. Inherit found router id on ESP-IDF device save
Add small `HostDeviceSearch` helpers to query a found IEEE's `routerId` and remove a found entry (wrapping the existing `FoundDeviceList` methods). In `HostProductCrud.cpp`, when creating a new device, use the request body's `routerId` if present (preserving the existing explicit override/orphan control behavior), otherwise copy `foundDevices->routerIdForIeee(ieee)`, matching `WebConsole.cpp`. Remove the found entry after a successful save. This keeps the saved record bound to the Extender even though the new-device dialog does not submit a hidden `routerId`.

### 4. Show the found device's router in the add dialog
In `data/index.html`, include `routerId: found && found.routerId ? found.routerId : 0` in the device object passed by `openParameterDialog()` to `fillParameterDialog()`. The existing `setDeviceRouterControls()` and `/api/interconnect` lookup already render the peer name (or `#id`) for nonzero ids, so the dialog shows the Extender instead of `Main router` without new UI controls.

### 5. Use one `.btn-danger` danger style for every Delete/Remove action
Make `.btn-danger` (with `dialog-action-danger` for footer separation) the single source of danger styling and apply it to all static visible-text Delete/Remove buttons: add `btn-danger` to `#parameterDeleteBtn`, `#interconnectPeerDeleteBtn`, `#cameraDeleteBtn`, `#sceneDeleteBtn`, the console editor Delete, `#consoleDeviceRemoveBtn`, and the console-spacer Remove; switch the device/user/camera/automation/console confirm Delete buttons to `btn btn-secondary btn-danger dialog-action-danger` matching the automation editor Delete; keep `#userDeleteBtn` and the automation editor Delete as-is. Remove the special `#parameterDeleteBtn`/`#userDeleteBtn`/`#cameraDeleteBtn` red overrides from CSS so `.btn-danger` alone governs both themes and hover. For `openAppConfirmDialog`, accept a `danger: true` option, set `#appConfirmOk` to `btn btn-secondary btn-danger dialog-action-danger` when true and reset to `btn btn-primary` otherwise, and pass `danger: true` from the six Delete/Remove callers (paired-router delete, scene delete, console-widget delete, automation-action remove, composite-row remove, composite-cell remove). Styling follows the explicit option/class, not translated button text.

Alternative considered: adding more ID selectors for red color. Rejected because it already drifted (`#cameraDeleteBtn` uses the dark red in light theme and confirm buttons were missed); a shared class keeps future Delete/Remove buttons consistent.

## Risks / Trade-offs

- [CSS rule loses to another Atlas selector] → Use the same `html[data-ui="atlas"]` prefix plus both container classes; verify with browser computed style on both `user.html` and `index.html`.
- [Larger labels clip or push the fullscreen button] → `user-console-tabs` has no max height and scrolls horizontally; verify on narrow and wide viewports after the change.
- [Found entry cleared before Save] → Saving from the add dialog keeps the search session active while polling is stopped; the Arduino path already depends on the same found-list lifetime. If search is stopped first, the previous fallback to `0` applies just as before.
- [Remote attribute report overwrites join router id] → Both `noteJoin` and `noteIdentity` receive the same passed source id from `HostDeviceSearch`; no shared `FoundDeviceList` behavior change is needed.
- [Shared confirm dialog keeps danger class after a Delete action] → Set/remove the danger classes on every `openAppConfirmDialog` call so non-destructive confirmations always reset to primary.
- [Danger styling missed on a Delete/Remove label] → Audit every visible text label matching Delete/Remove in `data/index.html` and `data/user.html` plus dynamic confirm labels; verify computed style in light and dark themes.

## Migration Plan

1. Apply UI CSS/JS changes (tab typography, found-device router display, Delete/Remove danger classes/confirm option) and ESP-IDF host search/registration changes.
2. Build the host env(s) to catch compile errors; flash only with explicit approval, then verify a remote Extender join appears with its router id in Search, the add dialog shows the Extender, and the saved device keeps that router id after reboot.
3. Rollback is code-only; no persisted format or API change.

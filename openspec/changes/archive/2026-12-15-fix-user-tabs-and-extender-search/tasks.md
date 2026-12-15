# Tasks

## 1. Simple-user tab typography

- [x] 1.1 Add a scoped rule in `data/css/all.css` for the simple-user console tab strip (`html[data-ui="atlas"] .user-console-toolbar .user-console-tabs .tab-btn`) setting `font-size: 1.35rem` (21.6px); verify in the browser that simple-user console and account tabs compute to 21.6px while operator tabs stay 12px
- [x] 1.2 Verify the larger tab labels stay single-line, horizontally scrollable, and unclipped at narrow and wide viewports, with the fullscreen button aligned beside the strip

## 2. ESP-IDF host found-device router attribution

- [x] 2.1 Change `hostDeviceSearchOnSpiEvent` to accept the source router id and update its ESP-IDF caller in `src/idf_host/app_main.cpp` to pass `s_hostSpiInjectRouterId`; verify the build compiles and the single call site passes the injected id
- [x] 2.2 Pass the received router id into both `FoundDeviceList::noteJoin` and `FoundDeviceList::noteIdentity` in `src/idf_host/HostDeviceSearch.cpp`; verify a remote join and a later remote attribute report both leave the found entry's non-zero `routerId` in `/api/devices/found`

## 3. ESP-IDF device registration and add-dialog display

- [x] 3.1 Add `HostDeviceSearch` helpers to read a found IEEE's router id and remove a found entry, and use the found router id as the new-device fallback in `src/idf_host/HostProductCrud.cpp` when the save body omits `routerId`, removing the found entry after save; verify the path mirrors the Arduino `WebConsole.cpp` behavior and the host build compiles
- [x] 3.2 Pass the found row's `routerId` from `openParameterDialog()` into `fillParameterDialog()` in `data/index.html`; verify the add-device dialog shows the Extender name (or `#id`) instead of `Main router` for a found Extender device

## 4. Delete/Remove danger button styling

- [x] 4.1 Apply `btn-danger` to every static visible Delete/Remove button in `data/index.html` (parameter/device, device confirm, paired-router, user, user confirm, camera, camera confirm, automation delete confirm, scene, console editor, console confirm, console-binding Remove, console-spacer Remove) using `btn btn-secondary btn-danger dialog-action-danger` for footer/confirm actions; verify every such button renders the same red style as the automation editor Delete button in light and dark themes
- [x] 4.2 Extend `openAppConfirmDialog` with a danger option that styles `#appConfirmOk` as `btn btn-secondary btn-danger dialog-action-danger` for Delete/Remove confirmations and resets to `btn btn-primary` for Continue/Change role/Import; pass the danger flag from all Delete/Remove callers (paired-router delete, scene delete, console-widget delete, automation-action remove, composite-row remove, composite-cell remove) and verify no danger class leaks between dialogs
- [x] 4.3 Remove the special `#parameterDeleteBtn`/`#userDeleteBtn`/`#cameraDeleteBtn` red overrides so `.btn-danger` is the single danger style; verify `.dialog-action-danger` separation remains, non-destructive confirm buttons stay primary, and icon-only recycle-bin controls keep their existing chrome

## 5. Integration checks

- [x] 5.1 Build the host firmware env(s) without uploading and verify `FIRMWARE_VERSION_HOST` reports `S3-5.0.159` / `P4-5.0.159` while `FIRMWARE_VERSION_SLAVE` remains `5.0.40`
- [ ] 5.2 After explicit approval to flash, run a Main device search with a paired Extender and verify: the found table shows the Extender router id (not `local`), the add dialog shows that Extender, and the saved device retains the Extender router id after reboot
- [ ] 5.3 Verify in the browser that simple-user tabs are 80% larger than before, operator tabs are unchanged, every Delete/Remove action button is red like the automation editor Delete across the audit list, and device search/save still works on the operator page only

## Workflow follow-up

- Archive the change after implementation and review are complete.

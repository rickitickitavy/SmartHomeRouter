# Proposal

## Why

Three console issues make the simple-user page harder to read, the operator search flow mislead about where a Zigbee device belongs, and destructive actions inconsistent:

1. Simple-user console tabs use the 12px Atlas tab typography, which is too small for the household control screen. The request is to make those tab names 80% larger.
2. During Zigbee device search, a device joining through a paired Extender is shown as `local` in the found-devices table. The ESP-IDF host search path drops the source router id when it records join and attribute reports, and does not inherit the found entry's router id when the device is registered, even though the existing specs require both.
3. Only the automation editor's **Delete** button reads as destructive (red danger styling). Other **Delete** and **Remove** action buttons use primary accent or neutral secondary styling, so destructive actions are not consistently recognizable.

## What Changes

- Increase simple-user console tab label font size by 80% from the current 12px Atlas size to 21.6px (`1.35rem`). The change is scoped to the simple-user page (`data/user.html`), including the assigned-console tabs and the account/Status tab; operator console tabs stay unchanged.
- Preserve the source router id for found Zigbee devices on the ESP-IDF host: pass the interconnect injection router id into the found-device search handler for both join and attribute/identity events so `/api/devices/found` reports the Extender's router id instead of `0`.
- Copy a found device's source router id into the new registered device record when the operator saves it on the ESP-IDF host, matching the Arduino host path so the saved device stays bound to that Extender and appears with the Extender rather than `local`.
- Show the found device's owning router in the device parameter dialog when adding it, so the operator sees the Extender before saving.
- Make every visible-text **Delete** or **Remove** action button red like the automation editor's **Delete** button: device, user, camera, automation, scene, console, console-binding, and console-spacer dialog footers; their confirmation dialogs; and the shared confirmation dialog whenever its confirm action is Delete or Remove. Non-destructive confirmations (Continue, Change role, Import) keep primary styling. Icon-only recycle-bin controls keep their existing compact chrome.
- Bump `FIRMWARE_VERSION_HOST` build to `5.0.159` (propose bumped `5.0.157` → `5.0.158`; apply bumps `5.0.158` → `5.0.159`, S3-5.0.159 / P4-5.0.159). `FIRMWARE_VERSION_SLAVE` is unchanged because no slave source changes.

## Capabilities

### New Capabilities
- None.

### Modified Capabilities
- `control-consoles`: Simple-user console tab labels are 80% larger than the current Atlas tab size, scoped to the simple-user page.
- `device-registry`: Found Zigbee entries on the ESP-IDF host carry the source Extender router id across join/identity events, expose it to the found table, and copy it into the registered device on Save.
- `web-console`: Every visible Delete/Remove action button, including shared confirmations for Delete/Remove actions, uses the red danger styling of the automation editor Delete button.

## Impact

- `data/css/all.css` (simple-user tab styling, shared danger/delete button styling), `data/index.html` (found-device parameter dialog router display, Delete/Remove button classes, shared confirm dialog styling, automation/dialog markup).
- `src/idf_host/HostDeviceSearch.cpp`, `include/HostDeviceSearch.h`, `src/idf_host/app_main.cpp`, `src/idf_host/HostProductCrud.cpp` (found-list router id capture and registration inheritance).
- `include/Defines.h` (host build bump only).
- No API shape change, no saved-format change, no slave firmware change, and no interconnect wire-protocol change.

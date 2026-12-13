# Screen inventory

Each screen is a job, not a panel. States are the ones the product can actually
produce; the mock covers them (see `mock/scenario-matrix.md`).

## Sign-in (`loginOverlay`)

- **Job:** prove identity; know why sign-in failed.
- **Primary action:** sign in.
- **States:** idle, pending, invalid credentials, blocked account, server error.
- **Data:** `/api/auth/login`, `/api/auth/me`.
- **Observed defects:** a 500 on `/api/auth/me` shows the sign-in screen with no
  error text (verified, `error-server`).

## Place (room consoles)

- **Job:** control devices in a room with one tap; scan the house.
- **Primary action:** toggle/dim/open a bound device or run an automation.
- **States:** console tabs, per-widget states, offline/stale value, no consoles,
  pending command, command failure.
- **Data:** `/api/consoles/mine`, `/api/devices`, `/ws/devices`,
  `/api/consoles/run-action`.
- **Observed defects:** low density on desktop (2-column widgets in a 1440 px
  frame, ~45% empty), permission errors for members, gauges show state words,
  no room-level summary.

## Status

- **Job:** answer "is the gateway healthy?" in one look.
- **Primary action:** none (read-only); navigate to the failing subsystem.
- **States:** healthy, degraded, low memory, history stopped, slave lost.
- **Data:** `/api/status`, `/api/history`.
- **Observed defects:** 8 equal bordered cards with no priority; 7 of 8 are
  memory/CPU/packet counters aimed at a developer; no "what should I do".

## Devices

- **Job:** find a device, inspect it, command it, add/remove it.
- **Primary action:** open a device (row), or add a device.
- **States:** populated, empty, dense (98), offline, low battery, pairing,
  filtered (none exists), permission-restricted.
- **Data:** `/api/devices`, `/api/device-types`, `/api/devices/{command,configure,
  rebind,search,found}`, `/api/devices/store`, `/ws/devices`.
- **Observed defects:** empty state is a blank table with headers (verified);
  mobile collapses to ~30 px columns and breaks words per character (verified);
  no search/filter/sort; raw enums; MQTT rows show `0 dBm`; actions sit in a
  bottom bar including `Full restore`.

## Automation

- **Job:** understand what runs automatically; create/edit a rule; see failures.
- **Primary action:** create or edit a rule.
- **States:** list, active/inactive, never-run, last-run failure, editor,
  validation error, delete confirm, no automations.
- **Data:** `/api/automations*`.
- **Observed defects:** list is a flat set of rows without the trigger →
  condition → action summary; last-run status is not prominent; admin-only writes
  are not explained to non-admin users.

## Cameras

- **Job:** check a stream/snapshot; add or test a camera.
- **States:** online, offline, disabled, discovering, test running, test failed,
  empty.
- **Data:** `/api/cameras*`, `/api/cameras/media`.
- **Observed defects:** permission-dependent visibility; empty list treatment;
  test progress is a separate polling surface.

## Scenes

- **Job:** navigate the house spatially; bind a device to a floor-plan pin.
- **Primary action:** open a plan / place a pin.
- **States:** plan with pins, empty plan, edit mode, zone edit, bind overlay,
  bake pending, load error.
- **Data:** `/api/scenes*`, `/api/devices`.
- **Observed defects:** editor is a dense toolbar over a 3D canvas; icons come
  from the CDN (offline failure); keyboard access to the canvas is undefined.

## Consoles

- **Job:** compose a panel for a household member.
- **States:** list, editor, device picker, spacer, delete confirm, unsaved
  changes.
- **Data:** `/api/consoles*`, `/api/users`.
- **Observed defects:** entity management shares the same flat navigation as
  daily use; no preview of the resulting panel.

## Security

- **Job:** manage accounts and permissions.
- **States:** list, create/edit user, blocked user, last-admin protection,
  delete confirm, permission error.
- **Data:** `/api/users*`, `/api/auth/me`.
- **Observed defects:** a flat form of ten checkboxes; no explanation of what
  each flag unlocks; non-admin sees a 403-driven empty screen.

## Interconnection

- **Job:** pair routers, see peer health.
- **States:** standalone, main with peers, repeater, pairing, queue depth.
- **Data:** `/api/interconnect*`, `/ws/interconnect`.
- **Observed defects:** admin-only section still fetched for members; empty
  table header.

## System (6 tabs)

- **Job:** diagnose, update, configure hardware/time, inspect DB, back up.
- **Primary action:** varies by tab; Update is the highest-consequence action.
- **States:** log idle/live/error, update idle/uploading/applying/reboot,
  hardware saved/error, backup running/success/failure.
- **Observed defects:** 8+ stacked cards of explanatory prose in Maintenance;
  export/restore for every entity in one column; destructive actions next to
  exports; unlabeled log textarea and file input.

## Account

- **Job:** change theme, sign out.
- **Observed defects:** theme is also a global concept but only reachable here;
  account is rendered as a nav item rather than a user menu.

## Simple-user page (`user.html`)

- **Job:** use the consoles assigned to me, nothing else.
- **States:** consoles, no consoles, disconnected overlay, read-only (monitor
  only), pending command.
- **Observed defects:** admin is redirected to `/`; shared styles mean any
  operator layout change can silently affect this page. Must be verified in
  every redesign pass.

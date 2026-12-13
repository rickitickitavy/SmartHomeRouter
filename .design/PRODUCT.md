# Product — Mini-HA router console

## What it is

A LAN-only web console embedded in the firmware of a two-chip smart-home
gateway (ESP32-P4 host + ESP32-C6 Zigbee coordinator). It is opened from a
phone or laptop on the local network to check the gateway, control Zigbee and
MQTT devices, arrange them into rooms and consoles, build automations, watch
cameras and maintain the box. There is no cloud account and no internet
requirement in normal use.

## Who uses it

| Persona | Context | Primary job | Constraints |
|---|---|---|---|
| Owner / admin (`dmitry`) | Desk or phone at home; also remote via LAN | health, setup, firmware, users, restore | all permissions; accepts density |
| Household manager (`anna`) | Phone, one hand, evening | daily control, scenes, consoles | no device/user management; expects speed |
| Family member (`mira`) | Phone, in a room | control her room's devices | assigned console only; monitor + control |
| Guest (`guest`) | Phone, occasional | view state, maybe a light | monitor only; no controls |
| Service technician (`service`) | Laptop, on-site | add/repair devices, radio diagnostics | device management, no users/consoles |

The screen is often used in dim rooms, at 360–430 px wide, with a sleeping
device and a slow radio. It is also used on a 1440 px laptop during setup.

## Jobs to be done

1. **"Is the house okay?"** — gateway health, radio, broker, devices offline,
   low batteries, leaks, failed rules.
2. **"Turn this on/off / dim / open."** — direct control with confirmation that
   the command reached the device.
3. **"Make this happen automatically."** — trigger → condition → action, without
   a programming language.
4. **"Find the device."** — among 30–100 devices across rooms and transports.
5. **"Give the household a simple panel."** — consoles that hide complexity.
6. **"Recover or maintain the box."** — firmware, backup/restore, logs, users.

## Product truths design must respect

- **Offline is normal.** The console must render and function without any
  internet: no CDN fonts/icons, no remote avatars, no third-party scripts.
- **Device state is uncertain.** Offline, stale, last-seen, optimistic and
  failed commands are distinct states; a green dot is not proof.
- **Permissions are real.** Admin, edit flags, `controlDevices`, `monitor`,
  `isBlocked`, per-console assignment, last-admin protection.
- **Destructive actions exist.** Device removal, user deletion, restore,
  reboot, firmware update. They need consequences, not just "Are you sure?".
- **The binary is the product.** The UI is gzipped into the firmware image;
  payload growth has a real cost. Design cannot assume a bundler or a CDN.
- **Two surfaces must stay coherent.** Operator console (`index.html`) and
  simple-user consoles (`user.html`) share device semantics and styling.
- **802.15.4 is slow and lossy.** Commands can take seconds; the interface must
  show sent/confirmed/failed honestly.

## Non-goals

- A cloud dashboard, account signup, or multi-tenant SaaS.
- Replacing the USB CLI or MQTT control paths.
- Inventing device capabilities the firmware does not have.
- A marketing site inside the console.

## Success signals

| Signal | Verification |
|---|---|
| A household member can turn off all lights in ≤ 3 actions from a phone | scripted journey in mock mode |
| The owner can see offline/low-battery/failed-rule state in one screen | screenshot + DOM |
| Every screen works offline (CDN blocked) | capture with `--offline-icons` |
| No critical/serious axe violation on primary screens | axe report |
| Dense 98-device dataset does not break tables or mobile | dense scenario |
| Firmware image size does not grow materially | build size comparison before merge |

_Owner: dh-product-audit. Source: README, source tree, OpenSpec specs, ADRs,
and the running console against the mock._

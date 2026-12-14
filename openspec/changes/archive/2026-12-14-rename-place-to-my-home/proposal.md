# Proposal

## Why

The main navigation entry was labeled **Place** in English and translated to
Russian as «Комнаты» (rooms), which misstates what the section is: the home view
for the signed-in user's console. Operators asked for the English label **My
home** and the Russian translation «Мой дом».

## What Changes

- Rename the visible English label **Place** → **My home** on the operator
  console: sidebar entry, section heading, section `aria-label`, the widget-title
  tooltip (“Show widget name in My home”), and the atlas section-label map.
- Russian translations in both consoles: `"My home": "Мой дом"`; the old
  `"Place": "Комнаты"` becomes `"My home": "Мой дом"` with a `"Place": "Мой дом"`
  fallback. The `"Rooms": "Комнаты"` mapping stays unchanged.
- Internal section id (`place`), DOM ids, routes, and visibility rules are
  unchanged.
- Bump `FIRMWARE_VERSION_HOST` build.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `web-console`: the main-navigation sidebar-order requirement names the first
  entry **My home** (internal section id `place`).

## Impact

- `data/index.html`, `data/user.html`
- `openspec/specs/web-console/spec.md`
- `include/Defines.h` (host build bump)
- No API, protocol, route, or persisted-data change.

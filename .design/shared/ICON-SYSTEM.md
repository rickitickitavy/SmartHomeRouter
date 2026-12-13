# Icon system — audit, decision and registry

## Audit of round 2

The refined concepts replace a hand-built inline icon set:

- ~30 hand-authored 20×20 SVG paths with a single stroke weight and no optical
  grid; sizes 14–24 were produced by scaling the same geometry.
- Device semantics were inconsistent (`device.strip` used a lightning glyph,
  leak and humidity shared a drop, scene controller looked like a plug).
- Every device row placed the icon inside a rounded tinted container, even when
  the container carried no interaction or grouping meaning.
- No emoji were used as interface icons, but some icons were decorative and did
  not communicate state.
- The archived round-2 prototypes retain this set for comparison only.

## Decision

**Phosphor Icons 2.1.1 (regular), MIT.** 101 semantic keys map to 90 unique
symbols. All are rendered from one 256×256 viewBox at 14/16/18/20/24px through
the shared registry; no icon is stretched, and no screen picks a library name
directly.

Material Design Icons was evaluated for IoT coverage (blinds, curtains, motion,
water leak). It was **not integrated**: Phosphor already covers the product
semantics through `rows` (blind), `arrows-horizontal` (curtain),
`person-simple-run` (motion), `umbrella` (leak), `drop` (humidity) and
`lightbulb-filament` (strip). Adding MDI would mix two fill languages for a
small vocabulary gain. If a future device type has no honest Phosphor
equivalent, add a documented single MDI exception to the registry; do not mix
ad hoc.

## Rules

- Screens use semantic keys: `device.light`, `state.offline`, `nav.devices`.
- Device/room mapping lives in `device-icons.js`; screens do not branch on
  models or names.
- Sizes: 14–16 inline/table, 18–20 rows/navigation, 24 detail header, 28–34
  empty/feature only.
- One family, one weight (regular). State is communicated by semantic colour,
  text and shape, never by swapping icon libraries or distorting weights.
- Containers are only used for the product mark. Rows use a bare icon.
- The icon gallery at `/__design/shared/icon-gallery.html` renders every key at
  16/20/24/32 with active/inactive/warning/offline variants, plus the actual
  mock device mapping.

## Device mapping (selected)

| Application type | Key | Phosphor |
|---|---|---|
| Ceiling / bulb | `device.light` | lightbulb |
| Floor / desk lamp | `device.lamp` | lamp |
| Pendant | `device.pendant` | lamp-pendant |
| LED strip | `device.strip` | lightbulb-filament |
| Plug / socket | `device.plug` / `device.socket` | plug / plugs-connected |
| Thermostat / TRV | `device.thermostat` / `device.trv` | thermometer-simple / thermometer-hot |
| Curtains / blinds | `device.curtain` / `device.blind` | arrows-horizontal / rows |
| Lock / door | `device.lock` / `device.door` | lock-simple / door |
| Camera / motion / contact | `device.camera` / `device.motion` / `device.contact` | video-camera / person-simple-run / door-open |
| Temperature / humidity / leak / air | `device.temperature` / `device.humidity` / `device.leak` / `device.air` | thermometer / drop / umbrella / wind |
| Gateway / repeater / router | `device.gateway` / `device.repeater` / `device.router` | cpu / cell-tower / hard-drives |
| Zigbee / MQTT / Wi-Fi | `network.zigbee` / `network.mqtt` / `network.wifi` | broadcast / plugs-connected / wifi-high |

The registry is the source of truth: `icon-registry.json` → `build_icons.mjs` →
`phosphor-sprite.js`, `icons.js`, `icon-gallery.html`.

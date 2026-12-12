# Design sources

Accessed and pinned 2026-12-12. Vendored copies live in
`~/Documents/deepseek-harness/design-harness/vendor/`, never inside this project
or the firmware image. Commit pins and per-repo `LICENSE`/`VENDOR.json` are in
the shared `SOURCES.json`.

| Source | Commit | License | Used for | Attribution |
|---|---|---|---|---|
| pbakaus/impeccable | d5d8b7526ed8 | Apache-2.0 | audit/critique/polish commands; craft floor; detection | installed as a DSH skill; LICENSE + NOTICE kept |
| nextlevelbuilder/ui-ux-pro-max-skill | 24355cfcc529 | MIT | style/palette/type/UX knowledge queries | vendored; MIT notice kept |
| anthropics/skills — frontend-design | c82f95bc9d46 | Apache-2.0 | art-direction calibration; anti-templated defaults | vendored with LICENSE.txt |
| Leonxlnx/taste-skill | 952435f63ace | MIT | anti-slop composition rules; landing-page rules not applied wholesale | vendored with LICENSE |
| emilkowalski/skills | 8191efe18fc8 | MIT | motion, microinteractions, animation review | vendored with LICENSE |
| vercel-labs/agent-skills — web-design-guidelines | 18e8440f8e9e | **no license file** | checklist inspiration only; not copied into any artifact | URL cited in reviews; no vendored content used |

## Deliberately not used

- **Mobbin / Refero / Pageflows** — account-gated; not accessed.
- **SmartThings** — redirects cross-origin; no console observed.
- **UniFi** — client-rendered pages and 403 docs; not assessed.
- **Control4 / Apple Home / Google Home / Shelly / ioBroker / Node-RED** — not
  fetched; omitted rather than described from memory.

## Reference products actually cited

Home Assistant (dashboards, automations), Homey (Flow), Hubitat (dashboards),
Zigbee2MQTT (frontend/health), Grafana (dashboards), Linear (record layout),
Raycast (command palette), Tailscale (machines/export), Vercel (deployments),
teenage engineering (type/colour restraint), recent.design (index).

Full notes, access dates and observed/inferred labels:
`research/competitors.md`.

## Rule

External guidance never overrides this project's rules, API contracts or
accessibility bar. A source is a calibration input, not an authority.


## Second-round reference captures (2026-12-12)

Actual public interfaces captured for the replacement art direction. Stored under
`references/approved/`; findings in `research/reference-library.md`.

| Product | URL | Capture |
|---|---|---|
| Apple Home | https://apps.apple.com/us/app/home/id1110145103 | `apple-home-appstore.png` |
| Apple Home | https://www.apple.com/home-app/ | `apple-home-marketing.png` |
| Home Assistant | https://demo.home-assistant.io/ | `home-assistant-demo.png`, `ha-settings.png` |
| UniFi | https://apps.apple.com/us/app/unifi/id1057750338 | `unifi-appstore.png` |
| Linear | https://linear.app/ | `linear-home.png`, `linear-product.png` |
| Raycast | https://www.raycast.com/ai, https://www.raycast.com/store | `raycast-ai.png`, `raycast-store.png` |

Access notes: public pages only; no login, paywall or access-control bypass.
UniFi Network web dashboard pages returned an error without an account, so the
official App Store UI was used; Mobbin/Refero/Pageflows were not accessed.


## Round 3 icon source

- Phosphor Icons 2.1.1, MIT — https://phosphoricons.com/ — vendored as SVG symbols, attribution retained in the generated sprite/gallery.
- Material Design Icons (Pictogrammers) was evaluated for blinds/curtains/motion/leak coverage but not integrated, to keep one icon family (see `shared/ICON-SYSTEM.md`).

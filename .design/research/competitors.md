# Reference study — Mini-HA router console

Scope: a LAN-only ESP32 gateway console (Zigbee + MQTT, rooms, automations, 3D floor plan, ONVIF, RBAC), used on phones as often as desktop. Public pages only, fetched 2026-12-12 (live consoles sit behind logins, so UI evidence is docs screenshots and embedded mocks); gated galleries skipped; claims are tagged **OBSERVED** (seen on the page or its screenshot) or **INFERRED**. No screenshots or copy are stored here.

## A. Smart-home control and open-source dashboards

### 1. Home Assistant — Dashboards · [home-assistant.io/dashboards](https://www.home-assistant.io/dashboards/) · docs · 5/5
**OBSERVED:** left sidebar (dashboard list; Settings/Notifications/profile pinned bottom), top toolbar with page title and one tab per view, a badges row, then sections of cards. Four view types (masonry, panel, sections, sidebar); visibility can be admin-only; sidebar order is saved per user. The docs' demo screenshot shows a `#fafafa` canvas, white ~12 px-radius cards, pale-blue active nav row, blue primary button, amber `#fec107` for an "on" light. State is two-level: badge chips (10.5 °C, 70.4 %, "Away") above tiles whose first line is the name and second line the value ("70 %", "Open · 100 %").
**Borrow:** badge strip as the "is anything wrong?" layer; tile = name + one value; per-user and admin-only views.
**Avoid:** the card grid as the only representation of 100+ devices; it fragments scanning.

### 2. Home Assistant — Automations · [home-assistant.io/docs/automation](https://www.home-assistant.io/docs/automation/) · docs · 5/5
**OBSERVED:** automations are triggers → conditions → actions in a visual editor, with building blocks (wait, choose, repeat) for branching, targets selectable by area, floor, label or device, a YAML editor for options the UI does not expose, and trace-based testing that records a run step by step.
**INFERRED:** the editor shows these as stacked, collapsible step blocks rather than a canvas.
**Borrow:** a fixed three-part grammar; area/floor/label targeting instead of entity pickers; a trace view as the debug surface.
**Avoid:** hiding YAML-only capability — LAN users self-diagnose and will hit the ceiling.

### 3. Homey — Flow & Advanced Flow · [homey.app/de-de/features/flow](https://homey.app/de-de/features/flow/) · marketing · 4/5
**OBSERVED (page served in German):** top nav Produkte / Funktionen / Apps / Entdecken / Support; IA separates Devices, Apps, Flow ("einfache Regeln"), Advanced Flow ("komplexe Automatisierungen"), Energy, Insights, Dashboards and Moods — moods and long-term history are top-level products, not settings, and simple and advanced rules are two separate surfaces.
**Borrow:** split simple rule-building from complex logic; treat scenes and history as destinations, not settings.
**Avoid:** consumer-magazine megamenu; two automation editors with separate data models.

### 4. Hubitat — Dashboard · [hubitat.com/home-automation/dashboard](https://hubitat.com/home-automation/dashboard) · marketing · 3/5
**OBSERVED:** a "grid-based tile interface" at phone, tablet and desktop sizes; tiles resized and rearranged, font size, tile and text colours changed, custom styles applied. Dashboards are assignable per user, restrictable, shared by link or QR code; a new one can be auto-laid-out from selected devices.
**Borrow:** per-user dashboard assignment (maps to RBAC); "generate a layout, then edit" instead of a blank canvas.
**Avoid:** unbounded per-tile colour and CSS overrides — they yield unmaintainable, low-contrast dashboards.

### 5. Loxone · [loxone.com/enen](https://www.loxone.com/enen/) · marketing · 2/5
**OBSERVED:** five-group mega-nav; full-bleed hero carousel (six slides, headline + "Learn more"); editorial bands built from large architectural photography, short declarative headlines and three icon-plus-claim blocks ("It just works", "One system", "Made for you"). No console UI is shown publicly.
**Borrow:** one claim per band; photography as proof of installed context.
**Avoid:** using Loxone as a UI model; it says nothing about a 40-device Zigbee mesh.

### 6. Zigbee2MQTT — Frontend · [zigbee2mqtt.io/guide/configuration/frontend](https://www.zigbee2mqtt.io/guide/configuration/frontend.html) · docs · 5/5
**OBSERVED:** a web UI served from the appliance (port 8080, optional token auth and HTTPS); two packages — legacy `zigbee2mqtt-frontend` and the redesigned `zigbee2mqtt-windfront`, which also serves several instances; a `notification_filter` of regexes hides noisy alerts. Health ships as structured state: OS load/memory, process uptime, MQTT connected/queued/published, per-device leave count, network-address changes and messages/second.
**Borrow:** that health vocabulary (queue depth, leave count, last seen) as diagnostics source; hideable notification classes.
**Avoid:** raw topic payloads as the primary UI — this audience tolerates detail, not unlabelled JSON.

### 7. Grafana — Dashboards · [grafana.com/docs/grafana/latest/visualizations/dashboards](https://grafana.com/docs/grafana/latest/visualizations/dashboards/) · docs · 4/5
**OBSERVED:** a dashboard is panels "organized and arranged into one or more rows or tabs"; panels query and transform a data source; variables make queries and panel titles dynamic; annotations, library panels, dashboard links and snapshots are separate concerns.
**INFERRED:** density is governed by row/tab grouping plus a global time range, not by card size.
**Borrow:** tabs when a wall of panels grows long; variables as a "which room / which protocol" filter; annotations for "what changed at 21:04".
**Avoid:** panel-level query editing in a household console — the operator wants the answer, not the query.

## B. Dense operational interfaces

### 8. Linear · [linear.app](https://linear.app/) · marketing with embedded product UI · 4/5
**OBSERVED:** the homepage mock is real DOM text: left rail (Home, Issues, Documents, Pulse, workspace switcher), breadcrumb Product → Trip summary, tabs Overview / Activity / Signals / Issues, rows carrying a status pill ("In Progress"), priority ("High"), assignee, date and project label; the issue body sits beside the list. Composition: a centred three-line sentence-case headline above the product frame; Inter in the page source.
**Borrow:** breadcrumb + tab + record layout that keeps context visible; one status and one priority token per row; monochrome shell so colour means state.
**Avoid:** activity feeds that outrank the entity; marketing whitespace inside operational screens.

### 9. Raycast · [raycast.com](https://www.raycast.com/) · marketing · 3/5
**OBSERVED:** hero "Your shortcut to everything"; nav Store / Pro / AI / iOS / Windows / Teams / Enterprise; the hero graphic is a rendered keyboard (esc, F1–F12, full QWERTY), making the keyboard the brand object; below, a filterable extension grid (Productivity, Engineering, Design, Writing) where each card is icon + name + one-line description + preview.
**Borrow:** command palette as the fast path to a device by name; one-line capability statements on cards.
**Avoid:** launcher-only navigation — a phone has no keyboard, so the palette must be an accelerator.

### 10. Tailscale — Machines & export · [tailscale.com/docs/…/export-list](https://tailscale.com/docs/features/access-control/device-management/how-to/export-list.md) · docs · 4/5
**OBSERVED:** the admin console's Machines page has a Filter control and a download icon top-right opening an "Export devices data to CSV" dialog that offers all devices or the filtered subset; columns include device name, user, client version and last seen. Documented limits: point-in-time only, no column selection, columns may change.
**Borrow:** filter-then-export with an explicit scope choice; "last seen" as a first-class column.
**Avoid:** CSV as the only bulk action — pairing and firmware updates need in-place multi-select.

### 11. Vercel — Deployments · [vercel.com/docs/deployments](https://vercel.com/docs/deployments.md) · docs · 4/5
**OBSERVED:** Project → Deployments is the list; a deployment opens a detail page with a sidebar section (Resources: middleware, static assets, functions with runtime, size, regions), a collapsible "Deployment Summary", a three-dot menu jumping to Logs, Analytics, Speed Insights or Observability, and states READY / PROMOTED / ROLLING.
**Borrow:** object → detail → related-views navigation; a summary that stays collapsed until asked; explicit lifecycle states instead of a generic "status".
**Avoid:** six observability destinations for one appliance; that split only works at platform scale.

## C. Composition and typography calibration

### 12. Recent (ex-godly.website) · [recent.design](https://recent.design/) · index · 2/5
**OBSERVED:** `godly.website` now redirects to `recent.design`. Filters All / Web / Interface / Branding / Motion / Illustration / Posters / Print; a masonry feed of large poster tiles with author avatars, "20 slides" badges, an inline sponsor and a jobs widget.
**Borrow:** filter-row-over-masonry for a scenes gallery; generous single-image tiles; a slide-count badge for multi-view artefacts.
**Avoid:** inspiration-feed aesthetics as method; it flattens work into soft, oversized type.

### 13. teenage engineering · [teenage.engineering](https://teenage.engineering/) · product site · 3/5
**OBSERVED:** navigation reduced to lowercase words (product, instruments, audio, designs, store, now, guides, support). Inline SVG type is Univers Next Pro Thin at weight 200; declared colours are `#121114` near-black, `#c5c6cd` cool grey and `#ed2024` red at 40 % opacity.
**Borrow:** one typeface at extreme weight contrast; near-black, grey and a single red where red is the only alarm; terse lowercase labels.
**Avoid:** thin display weights below ~16 px on a phone in daylight; this restraint needs large type to survive.

## Synthesis

**Device state without card soup.** The strongest interfaces separate *presence*, *value* and *exception*. Home Assistant's badge row answers "is the house okay?" in one glance, then tiles carry name + one value. Linear and Vercel do the same at record level: one status token per row, everything else neutral. For Mini-HA: one canonical state per device (on / off / unreachable / stale), value as secondary text, colour only for exceptions, and a strip of counts instead of repeated cards.

**Large device tables on mobile.** Tailscale is the cleanest model: filter, then a scoped export, with "last seen" as a column. On a phone the table should collapse to a two-line row (name + room; state + signal), with a sticky filter and count bar, a per-row overflow menu and a detail sheet — not horizontal scroll. Home Assistant's view types show the alternative: "sections" for a wall tablet, a dense list for a phone.

**Automation builders that stay scannable.** Home Assistant's trigger → condition → action grammar with explicit building blocks (choose, wait, repeat) is the right skeleton; its trace view is the right debugger. Homey's Flow/Advanced Flow split confirms simple and complex rules should not share one canvas. Render each automation as a readable sentence with counts ("3 triggers · 2 conditions · 4 actions"), expand steps in place, and show last-run result on the row.

**Health and diagnostics vs daily control.** Zigbee2MQTT publishes health with exactly the fields an operator needs (MQTT queue, per-device leave count, messages/sec); Vercel keeps Logs and Observability out of the deployment list; Home Assistant hides Settings behind admin. Mini-HA needs two densities and two permissions: *Control* (rooms, scenes, cameras) and *System* (mesh, MQTT, firmware, logs), diagnostics one tap away but never mixed into the room view.

**Where the category is generic.** Rounded white cards on near-white, pastel icon chips, one accent, photography-led marketing, "calm home" copy — Home Assistant, Hubitat and Loxone converge there. A distinctive direction sits in the *instrument* register: monospaced IEEE addresses and MQTT topics, signal quality as data, plan-view 3D as the spatial index rather than wallpaper, amber/green/red only for exceptions, tables as a legitimate primary view. teenage engineering's restraint is the calibration; Linear's monochrome shell is the discipline.

## Unavailable / not verified
- **Mobbin, Refero, Pageflows** — account-gated; not accessed.
- **SmartThings** — smartthings.com redirects cross-origin to samsung.com; no console screens observed.
- **Ubiquiti UniFi** — product pages render client-side with no readable body text; help.ui.com returned HTTP 403. Not assessed.
- **Control4, Apple Home, Google Home, Shelly, ioBroker, Node-RED** — not fetched; omitted rather than described from memory.

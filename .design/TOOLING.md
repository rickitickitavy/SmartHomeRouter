# Tooling — Mini-HA router design harness

## Environment (verified 2026-12-12)

| Capability | Tool | Version | Entry point | Verified by |
|---|---|---|---|---|
| Harness | DeepSeek Harness | desktop/web session | skills in `~/.dsh/skills` | skills listed in session catalog |
| Mock backend | Python stdlib server | Python 3.9.6 | `tools/local-preview/serve_mock.py` | 29 scenarios opened; 97/97 API operations mapped |
| Browser automation | Playwright | 1.57.0 | `tools/design-harness/capture.mjs` | baseline 21 states desktop + 21 mobile, 0 page errors |
| Accessibility | axe-core | 4.11.0 | injected in `capture.mjs` | baseline 31 desktop / 53 mobile; prototypes 0 |
| Visual regression | pixelmatch + pngjs | 7.1.0 / 7.0.0 | `visual-diff.mjs` | screenshot determinism verified by sha256 |
| Design criticism | Impeccable | 0.1.46+engine | `~/.dsh/skills/impeccable` | skill loads; `impeccable detect` available |
| Design intelligence | ui-ux-pro-max | 2.15.0 | vendored search script | product/typography queries return results |
| Art direction | anthropic frontend-design | c82f95b | vendored reference | read and used for direction briefs |
| Anti-slop | taste-skill | 952435f | vendored reference | rule extraction, landing-page rules rejected |
| Motion | emilkowalski/skills | 8191efe | vendored reference | motion review checklist |
| Web interface review | vercel-labs/agent-skills | 18e8440 | reference only (no license) | rules used as checklist inspiration, not copied |
| Vision | native model vision | current route | `read_image` | known-content PNG described correctly |

## Verified results

- Mock acceptance: **16/16** checks (`reports/mock-acceptance.json`).
- Baseline: 21 states at 1440×900 and 21 at 390×844, plus 6 dialog states; 0 page errors.
- Concepts: 3 directions × 3 screens × 3 viewports (1440, 768, 390) + 12 dense/content-stress captures; **0 axe A/AA violations**; 0 page errors.
- Production isolation: all checks pass (`mock/production-isolation.md`).
- Native vision: concept captures reviewed image-by-image (2026-12-12).

## Browser tooling coverage

| Requirement | How | Verified |
|---|---|---|
| Navigate | `page.goto`, section clicks | yes |
| DOM inspection | `page.evaluate`, locators | yes |
| Screenshots | `page.screenshot` | yes |
| Responsive viewports | 390×844, 768×1024, 1440×900 | yes |
| Interaction | clicks, form fill, dialogs | yes |
| Console errors | `page.on('console')` | yes (none in baseline) |
| Network inspection | `page.on('response')`, mock diagnostics | yes |
| Accessibility | axe-core (WCAG 2.0/2.1 A/AA + best practice) | yes |
| Visual regression | pixelmatch diff report | yes |
| Mock scenarios | `?__scenario=` + `/__mock` API | yes |
| Mock auth | scenario user + `mock_session` cookie | yes |
| Deterministic screenshots | fixed seed, clock, viewport, animations off | yes |

## Commands

```bash
# development environment
cd /Users/dmitrijizgagin/Documents/deepseek-harness/default-workspace/SmartHomeRouter
~/Documents/deepseek-harness/design-harness/bin/dh dev:mock

# separate terminal
dh status
dh design:audit
dh mock:validate
dh mock:coverage
```

Browser scripts can be run directly:

```bash
cd tools/design-harness
node capture.mjs --viewport 390x844 --scenario dense --sections devices,place
node smoke.mjs
node capture_prototypes.mjs
node visual-diff.mjs --before ../../.design/screenshots/before/desktop --after ../../.design/screenshots/after/latest
```

## Deliberate non-installations

| Tool | Decision | Reason |
|---|---|---|
| Playwright MCP | not wired | deterministic scripted capture is required; interactive MCP cannot produce reproducible sets and adds per-turn tool context. Equivalent capabilities verified through the CLI. |
| Chrome DevTools MCP | not wired | same; Playwright covers console, network, screenshots, performance timing basics. |
| Figma MCP | not installed | no Figma sources or design tokens in the repo. |
| shadcn MCP | not installed | vanilla HTML/CSS/JS embedded in firmware; shadcn would force a framework migration. |
| Context7 | not installed | dependency facts are answered from the pinned PlatformIO/ESP-IDF tree; no measured gap. |
| Storybook | not installed | no bundler/component build; prototypes are static files served by the mock. |

## Security and privacy

- Mock server binds `127.0.0.1` by default, refuses to start without
  `MOCK_API_ENABLED=true`, and refuses production-looking environments.
- Impeccable telemetry is **off**; no account is signed in.
- No credentials are stored in `.design/`. Demo passwords are synthetic and
  documented in `mock/authentication.md`.
- No product source or screenshots are sent to external providers. Vision runs
  in the primary model session.


## Round 3 additions

- `@phosphor-icons/core@2.1.1` (dev dependency) for the shared sprite.
- `tools/design-harness/build_icons.mjs` generates the sprite, registry module and gallery.
- Development routes: `/__design/shared/icon-gallery.html`, `/__proto/<concept>/components.html`, `/__proto/compare/index.html`.
- No new runtime dependency was added to production `data/`.

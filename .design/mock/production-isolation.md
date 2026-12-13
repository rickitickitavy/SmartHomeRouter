# Production isolation verification

Generated 2026-12-12T16:06:46+00:00.

| Check | Result | Detail |
|-------|--------|--------|
| no mock markers in data/index.html | PASS |  |
| no mock markers in data/user.html | PASS |  |
| no mock markers in data/css/all.css | PASS |  |
| no mock markers in src/WebConsole.cpp | PASS |  |
| no mock markers in src/main.cpp | PASS |  |
| no mock markers in scripts/embed_web_assets_idf.py | PASS |  |
| mock server exists outside data/src | PASS |  |
| mock server requires MOCK_API_ENABLED | PASS |  |
| no upstream egress client in mock | PASS |  |
| unhandled API operations fail closed | PASS |  |
| mock modules compile | PASS |  |
| mock cookie is dev-named (mock_session) | PASS |  |
| mock responds with mock marker | PASS |  |

## Why this is enough

- The mock lives only under `tools/local-preview/`; the firmware image embeds
  `data/index.html` and `data/css/all.css`, neither of which references it.
- The server refuses to start without an explicit `MOCK_API_ENABLED=true`
  and refuses to start when NODE_ENV/ENVIRONMENT/APP_ENV says production.
- No handler proxies upstream: unknown `/api/*` operations return 501 and are
  recorded, so mock mode fails closed instead of leaking to a real gateway.
- Mock authentication uses its own `mock_session` cookie and never touches
  firmware session storage or the real `/api/auth` implementation.

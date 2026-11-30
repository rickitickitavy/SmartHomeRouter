# Proposal

## Why

On Place / simple-user console open, Plan (and Custom) scene bake images randomly return HTTP 404 from `/api/scenes/bake` even though the bake file exists. Opening the same URL via the browser “Load image” action succeeds. Camera scene cells are unaffected. The failure is intermittent under a parallel bake-request burst against LittleFS-backed responses.

## What Changes

- Serve Plan and Custom bake GETs via a buffered `readBakeImage` response (no long-lived LittleFS `send` for plan).
- Pace bake image `src` assignment in shared `SceneKit.mountSceneCell` and retry once on load error.
- Leave Camera scene snapshot loading unchanged.
- Host firmware build bump for the host/shared edits.

## Capabilities

### New Capabilities

- (none)

### Modified Capabilities

- `scenes`: Concurrent console open MUST reliably serve existing plan/custom bake images (no random 404 while the file exists).
- `web-console`: Place and simple-user scene cells MUST pace bake loads and retry once; both pages stay synchronized via shared `scene.js`.

## Impact

- Host: `src/WebConsole.cpp` bake GET; `data/js/scene.js` (shared by `index.html` and `user.html`); `include/Defines.h` host build.
- No slave changes.
- No scene store schema migration.

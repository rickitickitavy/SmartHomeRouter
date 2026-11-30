# Tasks

## 1. Host bake GET

- [x] 1.1 Serve Plan and Custom `/api/scenes/bake` via `readBakeImage` + chunked response (remove live LittleFS `send` for plan)

## 2. Shared scene-cell UI

- [x] 2.1 In `data/js/scene.js` `mountSceneCell`, enqueue bake `img` loads with a short gap and one error retry (cache-bust on retry only)
- [x] 2.2 Confirm Place (`index.html`) and simple-user (`user.html`) both use `SceneKit.mountSceneCell` so behavior stays synchronized; leave Camera path unchanged

## 3. Version / build

- [x] 3.1 Bump `FIRMWARE_VERSION_HOST` build and verify host Arduino build for the active board env

# Design

## Context

Plan bakes live on LittleFS; Custom images on SD. Custom bake GET already buffered via `SceneStore::readBakeImage`. Plan used `LittleFS.exists` + `request->send(LittleFS, path)`, which under many simultaneous Place cells produced intermittent 404 with no firmware log. Camera cells use snapshot URLs and were fine.

## Goals / Non-Goals

**Goals:**
- Eliminate random bake 404 when several plan/custom cells open together.
- Keep stable bake URLs (no cache-bust on every remount); allow bust only on retry.
- Keep operator and simple-user behavior aligned through `SceneKit`.

**Non-Goals:**
- Changing bake file paths, scene kinds, or Camera refresh.
- Raising HTTP socket limits as the primary fix.

## Decisions

1. **Unify bake GET on buffered read** — Plan and Custom both use `readBakeImage` + chunked Async response so LittleFS/SD files are not held open for the full HTTP transfer.
2. **UI queue (~80 ms) + one retry (~160 ms)** — Stagger `img.src` assignment for bake cells; on `onerror`, one cache-busted retry. Camera path untouched.
3. **No product change to bake URL contract** — Still `GET /api/scenes/bake?id=…`.

## Risks / Trade-offs

- [Risk] Concurrent buffered reads still briefly open LittleFS → Mitigation: UI stagger + short-lived open/read/close vs streaming file response.
- [Risk] PSRAM spike if many large bakes buffer at once → Mitigation: stagger; product bake sizes are modest plan JPEGs / ≤1 MiB custom.

## Migration Plan

- Flash host with bumped build; no settings wipe required.

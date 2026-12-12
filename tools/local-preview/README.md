# Local preview of the web console

`data/index.html` normally talks to the ESP32 firmware. This folder contains a
tiny mock backend so the console can be opened in a browser on a laptop without
a board, PlatformIO, or a flashed image.

```bash
python3 tools/local-preview/serve_preview.py            # http://127.0.0.1:8765/
python3 tools/local-preview/serve_preview.py --port 9000
```

Sign in with **any** non-empty user name and password (`admin` / `admin` works).
The preview always signs you in as the admin demo account.

What is mocked:

- REST endpoints used by the console (`/api/auth/*`, `/api/status`,
  `/api/devices`, `/api/consoles`, `/api/automations`, `/api/scenes`,
  `/api/cameras`, `/api/users`, `/api/wifi`, `/api/mqtt`, `/api/zigbee`,
  `/api/hardware`, `/api/log`, ...) with a handful of demo devices and one
  console.
- WebSocket endpoints `/ws/devices`, `/ws/consoles`, `/ws/interconnect`
  (handshake + ping/pong only, no pushes).

What does not work: pairing, firmware update, camera streams, history, and any
save — writes are acknowledged but not persisted. Conversations with real
hardware still require flashing the boards.

The script uses only the Python standard library and serves files straight from
`data/`, so editing `data/index.html` and refreshing the page is enough.

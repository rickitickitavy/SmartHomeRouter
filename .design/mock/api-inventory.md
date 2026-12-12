# Mock API coverage

Generated 2026-12-12T11:45:36+00:00 from `tools/local-preview/mock/contract.py` and the running server.

| Metric | Value |
|--------|-------|
| Declared operations | 97 |
| Server route registrations | 98 |
| Implemented (contract match) | 97 |
| Coverage | 100.0% |
| Unhandled at runtime | 0 |

## Runtime unhandled operations

None. Every requested operation mapped to a handler.

## Declared operations

| Method | Path | Access | Permission | Screens |
|---|---|---|---|---|
| GET | `/api/auth/me` | user | — | shell |
| POST | `/api/auth/login` | none | — | login |
| POST | `/api/auth/logout` | user | — | shell |
| POST | `/api/auth/touch` | user | — | shell |
| GET | `/api/status` | user | — | status |
| GET | `/api/version` | user | — | status |
| GET | `/api/theme` | user | — | shell |
| POST | `/api/theme` | user | — | shell |
| GET | `/api/devices` | user | — | devices/place |
| POST | `/api/devices` | user | addDevices | devices |
| DELETE | `/api/devices` | user | removeDevices | devices |
| GET | `/api/devices/store` | admin | — | maintenance |
| GET | `/api/devices/found` | user | — | devices |
| POST | `/api/devices/command` | user | controlDevices | consoles/place |
| GET | `/api/devices/configure` | user | editDevices | devices |
| POST | `/api/devices/configure` | user | editDevices | devices |
| POST | `/api/devices/rebind` | user | editDevices | devices |
| POST | `/api/devices/search` | user | addDevices | devices |
| POST | `/api/devices/search/stop` | user | addDevices | devices |
| GET | `/api/device-types` | user | — | devices |
| GET | `/api/consoles` | user | editConsoles | consoles |
| GET | `/api/consoles/mine` | user | — | user page |
| GET | `/api/consoles/item` | user | — | consoles/place |
| GET | `/api/consoles/store` | user | editConsoles | maintenance |
| POST | `/api/consoles` | user | editConsoles | consoles |
| POST | `/api/consoles/update` | user | editConsoles | consoles |
| DELETE | `/api/consoles` | user | editConsoles | consoles |
| POST | `/api/consoles/restore` | user | editConsoles | maintenance |
| POST | `/api/consoles/run-action` | user | controlDevices | consoles |
| GET | `/api/automations` | user | — | automation |
| GET | `/api/automations/item` | admin | — | automation |
| GET | `/api/automations/active` | user | — | consoles/place |
| GET | `/api/automations/store` | admin | — | maintenance |
| POST | `/api/automations` | admin | — | automation |
| POST | `/api/automations/update` | admin | — | automation |
| POST | `/api/automations/active` | admin | — | automation |
| DELETE | `/api/automations` | admin | — | automation |
| POST | `/api/automations/restore` | admin | — | maintenance |
| GET | `/api/scenes` | user | — | scenes/place |
| GET | `/api/scenes/item` | user | — | scenes |
| GET | `/api/scenes/view` | user | — | scenes |
| GET | `/api/scenes/store` | user | editScenes | maintenance |
| POST | `/api/scenes` | user | editScenes | scenes |
| POST | `/api/scenes/update` | user | editScenes | scenes |
| DELETE | `/api/scenes` | user | editScenes | scenes |
| GET | `/api/scenes/bake` | user | — | scenes |
| POST | `/api/scenes/restore` | user | editScenes | maintenance |
| GET | `/api/cameras` | user | — | cameras |
| GET | `/api/cameras/item` | user | — | cameras |
| GET | `/api/cameras/store` | admin | — | maintenance |
| GET | `/api/cameras/media` | user | — | cameras |
| POST | `/api/cameras` | admin | — | cameras |
| POST | `/api/cameras/update` | admin | — | cameras |
| DELETE | `/api/cameras` | admin | — | cameras |
| POST | `/api/cameras/restore` | admin | — | maintenance |
| GET | `/api/cameras/discover` | admin | — | cameras |
| POST | `/api/cameras/discover/start` | admin | — | cameras |
| POST | `/api/cameras/discover/stop` | admin | — | cameras |
| POST | `/api/cameras/discover/clear` | admin | — | cameras |
| POST | `/api/cameras/test` | admin | — | cameras |
| GET | `/api/cameras/test/status` | admin | — | cameras |
| POST | `/api/cameras/test-snapshots` | admin | — | cameras |
| GET | `/api/users` | user | editUsers | security |
| POST | `/api/users` | user | editUsers | security |
| POST | `/api/users/update` | user | editUsers | security |
| DELETE | `/api/users` | user | editUsers | security |
| GET | `/api/wifi` | admin | — | network |
| POST | `/api/wifi` | admin | — | network |
| GET | `/api/mqtt` | admin | — | network |
| POST | `/api/mqtt` | admin | — | network |
| GET | `/api/zigbee` | admin | — | network |
| POST | `/api/zigbee` | admin | — | network |
| GET | `/api/hardware` | admin | — | system |
| POST | `/api/hardware` | admin | — | system |
| GET | `/api/datetime` | user | — | system |
| POST | `/api/datetime` | admin | — | system |
| GET | `/api/email` | admin | — | network |
| POST | `/api/email` | admin | — | network |
| GET | `/api/interconnect` | admin | — | interconnect |
| POST | `/api/interconnect` | admin | — | interconnect |
| GET | `/api/interconnect/export` | admin | — | interconnect |
| POST | `/api/interconnect/import` | admin | — | interconnect |
| GET | `/api/slave-reset-pause` | admin | — | maintenance |
| POST | `/api/slave-reset-pause` | admin | — | maintenance |
| GET | `/api/history` | user | — | charts |
| GET | `/api/log` | user | — | system |
| GET | `/api/log/download` | user | — | system |
| GET | `/api/settings/export` | admin | — | maintenance |
| POST | `/api/settings/restore` | admin | — | maintenance |
| POST | `/api/full-backup` | admin | — | maintenance |
| POST | `/api/full-restore` | admin | — | maintenance |
| GET | `/api/update/status` | admin | — | system |
| POST | `/api/update` | admin | — | system |
| POST | `/api/reboot` | admin | — | maintenance |
| GET | `/ws/devices` | user | — | shell |
| GET | `/ws/consoles` | user | — | consoles |
| GET | `/ws/interconnect` | admin | — | interconnect |

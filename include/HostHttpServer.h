#pragma once

#if defined(BOARD_ROLE_HOST)

#include "esp_http_server.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool hostHttpBegin(void);
void hostHttpEnd(void);
// Stop + start listen with bind retries (STA/Hosted rebind). Safe from host service loop.
bool hostHttpRebind(void);
bool hostHttpIsRunning(void);

// Percent-decode query values (Arduino AsyncWebServer getParam parity).
// httpd_query_key_value leaves %3A etc. intact — breaks ieee=aa%3Abb%3A...
bool hostHttpQueryParam(httpd_req_t *request, const char *key, char *out, size_t outSize);

// Host-side live Status snapshot/diff service (/ws/status + cached HTTP status).
void hostHttpStatusServiceTick(void);

// Arduino WebConsole WS broadcast parity.
void hostHttpNotifyDeviceLiveChanged(const uint8_t ieee[8]);
// Flush coalesced /ws/devices upserts when wsBroadcastRateLimitMs allows.
void hostHttpPumpDeviceLiveBroadcasts(void);
void hostHttpBroadcastDevicesReload(void);
void hostHttpBroadcastConsolesReload(void);
void hostHttpBroadcastDeviceRemoved(const uint8_t ieee[8]);
void hostHttpBroadcastInterconnectLive(void);
int hostHttpActiveWebSocketCount(void);
// All open httpd client sockets (HTTP keep-alive + WebSocket), not WS-only.
int hostHttpActiveConnectionCount(void);

#endif

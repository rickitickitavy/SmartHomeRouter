#pragma once

#if defined(BOARD_ROLE_HOST)

#include <stdbool.h>
#include <stdint.h>

bool hostHttpBegin(void);
void hostHttpEnd(void);
// Stop + start listen with bind retries (STA/Hosted rebind). Safe from host service loop.
bool hostHttpRebind(void);
bool hostHttpIsRunning(void);

// Arduino WebConsole WS broadcast parity.
void hostHttpNotifyDeviceLiveChanged(const uint8_t ieee[8]);
void hostHttpBroadcastDevicesReload(void);
void hostHttpBroadcastConsolesReload(void);
void hostHttpBroadcastDeviceRemoved(const uint8_t ieee[8]);
void hostHttpBroadcastInterconnectLive(void);
int hostHttpActiveWebSocketCount(void);

#endif

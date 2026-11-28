#pragma once

// Arduino ESP-Hosted HAL surface used by FirmwareOta on BOARD_HOST_P4.
// Implemented in idf_host/EspHostedHalShim.cpp against espressif__esp_hosted.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool hostedIsInitialized(void);
bool hostedHasUpdate(void);
void hostedGetSlaveVersion(uint32_t *major, uint32_t *minor, uint32_t *patch);
bool hostedBeginUpdate(void);
bool hostedWriteUpdate(uint8_t *buf, uint32_t len);
bool hostedEndUpdate(void);
bool hostedActivateUpdate(void);

// Called from HostWifiP4 after successful esp_hosted_init().
void hostEspHostedMarkInitialized(bool ready);

#ifdef __cplusplus
}
#endif

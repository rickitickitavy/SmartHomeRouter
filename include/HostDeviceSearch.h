#pragma once

#if defined(BOARD_ROLE_HOST)

#include "PsramJsonBuffer.h"
#include "SpiProtocol.h"

#include <stdbool.h>

// Device search / found-list (permit-join over InterChipHost SPI).
void hostDeviceSearchBegin(void);
void hostDeviceSearchTick(void);
void hostDeviceSearchOnSpiEvent(const SpiFrame &frame, uint32_t routerId);
bool hostDeviceSearchStart(bool extendersOnly = false);
void hostDeviceSearchStop(void);
// Ordered local permit-join requests used by Main local search and Extender obedience.
void hostDeviceSearchRequestLocalOpen(uint8_t seconds);
void hostDeviceSearchRequestLocalClose(void);
bool hostDeviceSearchPairingActive(void);
PsramJsonBuffer hostDeviceSearchStatusJson(void);
uint32_t hostDeviceSearchRouterIdForIeee(const uint8_t ieee[8]);
void hostDeviceSearchForgetIeee(const uint8_t ieee[8]);
PsramJsonBuffer hostDeviceSearchFoundJson(void);

#endif

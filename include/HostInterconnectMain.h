#pragma once

#if defined(BOARD_ROLE_HOST)

#include "PsramJsonBuffer.h"

#include <stdbool.h>
#include <stdint.h>

class RouterInterconnect;

void hostInterconnectMainSetRouter(RouterInterconnect *router);
RouterInterconnect *hostInterconnectMainRouter(void);

// Product RouterInterconnect begin + Main pair / subnet scan.
void hostInterconnectMainBegin(void);
void hostInterconnectMainAppendStatusFields(PsramJsonBuffer *json);

bool hostInterconnectStartPairTo(const char *ip, uint16_t port);
bool hostInterconnectStartSubnetScan(uint16_t port);
bool hostInterconnectStartPairReplace(const char *ipOrNull, uint16_t port, uint32_t replaceRouterId);
bool hostInterconnectStartRePair(const uint8_t expectedMac[6]);
void hostInterconnectCancelSubnetScan(void);
bool hostInterconnectAcceptScanCandidate(void);
void hostInterconnectRejectScanCandidate(void);

// Tick-sourced milliseconds used by the interconnect reconnect/heartbeat logic.
uint32_t hostInterconnectNowMs(void);

// Apply a zigbeeChannel received from Main (slave settings push + radio reset)
// and replay the settings hello after a Main reconnect.
void hostInterconnectMainPumpPending(void);

bool hostInterconnectScanActive(void);
bool hostInterconnectScanHasCandidate(void);

#endif

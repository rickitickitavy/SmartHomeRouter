#pragma once

#if defined(BOARD_ROLE_HOST)

#include "DeviceTopicMap.h"

#include <stdbool.h>
#include <stdint.h>

void hostMqttProductBegin(void);
void hostMqttProductTick(void);
void hostMqttProductReloadFromSettings(void);
void hostMqttProductSubscribeDeviceCommands(void);

bool hostMqttProductClientEnabled(void);
bool hostMqttProductBrokerEnabled(void);
bool hostMqttProductClientConnected(void);
uint32_t hostMqttProductClientPacketsRx(void);
uint32_t hostMqttProductClientPacketsTx(void);
int hostMqttProductBrokerConnectionCount(void);
bool hostMqttProductBrokerListening(void);

void hostMqttProductPublishStatus(const char *payload);
void hostMqttProductPublishDevices(const char *json);
void hostMqttProductPublishDeviceState(
    const DeviceTopicEntry *entry,
    const char *message,
    uint8_t endpoint
);
bool hostMqttProductPublishDeviceCommand(
    const DeviceTopicEntry *entry,
    const char *message,
    uint8_t endpoint
);
bool hostMqttProductPublishServerBorn(void);

const char *hostMqttProductPermitJoinTopic(void);
const char *hostMqttProductConfigDeviceTopic(void);
const char *hostMqttProductServerBornTopic(void);

#endif

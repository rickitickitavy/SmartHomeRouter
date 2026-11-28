#pragma once

#if defined(BOARD_ROLE_HOST)

#include "PsramJsonBuffer.h"

#include <stdbool.h>
#include <stdint.h>

struct DeviceTopicEntry;

// Same algorithm as master applyRegisteredDeviceCommand (Zigbee path; MQTT transport is no-op).
void applyRegisteredDeviceCommand(DeviceTopicEntry *entry, const char *payload, uint8_t topicEndpoint);

// Manual device command path (ON/OFF/TOGGLE, covering, ZCL) over InterChipHost SPI.
// Scope: ALL Zigbee device kinds (same as master applyManualDeviceCommandImmediate).
// Also hosts a lightweight live cache (online / RSSI / battery / status) from SPI attr reports.
int hostDeviceApplyCommand(const char *ieeeText, const char *payload, int channel);

bool hostDeviceIsOnline(const uint8_t ieee[8]);
bool hostDeviceLastRssiDbm(const uint8_t ieee[8], int8_t *rssiDbmOut);
void hostDeviceNoteSeen(const uint8_t ieee[8]);
void hostDeviceNoteAttrReport(
    const uint8_t ieee[8],
    uint8_t endpoint,
    int8_t rssiDbm,
    const char *message
);
void hostDeviceAppendListTelemetry(const uint8_t ieee[8], PsramJsonBuffer &json);
void hostDeviceOnlineBegin(void);

// Push host Zigbee registry to the slave (SpiCmdSetDevice) so reports pulse as known.
void hostDeviceRegistryPushAll(void);
void hostDeviceRegistryUpsert(const uint8_t ieee[8]);
void hostDeviceRegistryDelete(const uint8_t ieee[8]);

#endif

#include "HostDeviceCommand.h"

#if defined(BOARD_ROLE_HOST)

#include "ActionCommandQueue.h"
#include "DeviceTopicMap.h"
#include "HostMqttProduct.h"
#include "HostProductApi.h"
#include "InterChipHost.h"
#include "Logger.h"
#include "SettingsManager.h"
#include "SpiProtocol.h"
#include "ZigbeeSpiProxy.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

extern ActionCommandQueue actionCommandQueue;

// Live online/status/reportable cache lives in ZigbeeSpiProxy (PSRAM-backed slots).
// Do not keep a second fat s_online[] in DIRAM .bss here.

static bool enqueueOnOff(const uint8_t ieee[8], const char *command, uint8_t endpoint) {
    const char *body = command != nullptr ? command : "";
    uint8_t payload[9 + SPI_DEVICE_MESSAGE_MAX];
    memcpy(payload, ieee, 8);
    payload[8] = endpoint;
    strncpy((char *)payload + 9, body, SPI_DEVICE_MESSAGE_MAX - 1);
    payload[8 + SPI_DEVICE_MESSAGE_MAX] = 0;
    const uint16_t length = (uint16_t)(9 + strlen((char *)payload + 9) + 1);
    return INTER_CHIP_HOST.tryEnqueue(SpiCmdZclOnOff, payload, length);
}

static bool enqueueWriteAttr(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint16_t attributeId,
    uint8_t dataType,
    uint32_t attributeValue
) {
    uint8_t payload[SPI_ZCL_WRITE_ATTR_LEN];
    if (!spiPackZclWriteAttr(
            payload,
            sizeof(payload),
            ieee,
            endpoint,
            clusterId,
            attributeId,
            dataType,
            attributeValue
        )) {
        return false;
    }
    return INTER_CHIP_HOST.tryEnqueue(SpiCmdZclWriteAttr, payload, SPI_ZCL_WRITE_ATTR_LEN);
}

static bool enqueueClusterCommand(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint8_t commandId,
    const uint8_t *cmdPayload,
    uint8_t payloadLength
) {
    uint8_t frame[SPI_MAX_PAYLOAD];
    if (!spiPackZclCommand(
            frame,
            sizeof(frame),
            ieee,
            endpoint,
            clusterId,
            commandId,
            cmdPayload,
            payloadLength
        )) {
        return false;
    }
    return INTER_CHIP_HOST.tryEnqueue(
        SpiCmdZclCommand, frame, spiZclCommandFrameLength(payloadLength)
    );
}

void applyRegisteredDeviceCommand(DeviceTopicEntry *entry, const char *payload, uint8_t topicEndpoint) {
    if (entry == nullptr || entry->transport == DeviceTransportMqtt) {
        return;
    }
    if (!INTER_CHIP_HOST.isNormal()) {
        LOGGER.warning("Device command skipped: SPI not ready");
        return;
    }
    String action = String(payload != nullptr ? payload : "");
    uint8_t commandEndpoint = topicEndpoint;
    if (DeviceTopicMap::usesPayloadParse(entry->channelCount)) {
        uint8_t parsedEndpoint = 0;
        String parsedAction;
        if (!DeviceTopicMap::parseChannelPayload(payload, &parsedEndpoint, &parsedAction)) {
            LOGGER.warning("Command ignored; expected ch-<ep>##ON");
            return;
        }
        commandEndpoint = parsedEndpoint;
        action = parsedAction;
    } else if (DeviceTopicMap::usesTopicSuffix(entry->channelCount) && commandEndpoint == 0) {
        commandEndpoint = 1;
    }

    {
        DeviceTopicMap::ZclWriteFields writeFields;
        if (DeviceTopicMap::parseFullControlBody(action.c_str(), commandEndpoint, &writeFields)
            && writeFields.hasWrite) {
            enqueueWriteAttr(
                entry->ieee,
                writeFields.endpoint,
                writeFields.clusterId,
                writeFields.attributeId,
                writeFields.dataType,
                writeFields.attributeValue
            );
            return;
        }
    }
    DeviceTopicMap::ZclCommandFields commandFields;
    if (DeviceTopicMap::parseZclCommandBody(action.c_str(), commandEndpoint, &commandFields)
        && commandFields.parsed) {
        enqueueClusterCommand(
            entry->ieee,
            commandFields.endpoint,
            commandFields.clusterId,
            commandFields.commandId,
            commandFields.payload,
            commandFields.payloadLength
        );
        return;
    }
    enqueueOnOff(entry->ieee, action.c_str(), commandEndpoint);
    if (commandEndpoint == 0) {
        commandEndpoint = 1;
    }
    if (action.equalsIgnoreCase("ON") || action.equalsIgnoreCase("OFF")) {
        ZIGBEE_SPI_PROXY.noteMqttState(
            entry->ieee,
            commandEndpoint,
            action.equalsIgnoreCase("ON") ? "ON" : "OFF"
        );
    }
}

void hostDeviceOnlineBegin(void) {
    ZIGBEE_SPI_PROXY.begin();
}

void hostDeviceNoteSeen(const uint8_t ieee[8]) {
    ZIGBEE_SPI_PROXY.noteSeen(ieee);
}

void hostDeviceNoteAttrReport(
    const uint8_t ieee[8],
    uint8_t endpoint,
    int8_t /*rssiDbm*/,
    const char *message
) {
    // Prefer ZIGBEE_SPI_PROXY.onSpiEvent for full RSSI/status; this is a fallback path.
    if (ieee == nullptr || message == nullptr) {
        return;
    }
    ZIGBEE_SPI_PROXY.noteMqttState(ieee, endpoint != 0 ? endpoint : 1, message);
}

bool hostDeviceIsOnline(const uint8_t ieee[8]) {
    return ZIGBEE_SPI_PROXY.isOnline(ieee);
}

bool hostDeviceLastRssiDbm(const uint8_t ieee[8], int8_t *rssiDbmOut) {
    return ZIGBEE_SPI_PROXY.lastRssiDbm(ieee, rssiDbmOut);
}

void hostDeviceAppendListTelemetry(const uint8_t ieee[8], PsramJsonBuffer &json) {
    ZIGBEE_SPI_PROXY.appendListTelemetry(ieee, json);
}

static bool enqueueRegistryFrame(uint8_t flags, const DeviceTopicEntry *entry) {
    if ((flags & SPI_DEVICE_SYNC_RESET) != 0) {
        const uint8_t resetFlags = SPI_DEVICE_SYNC_RESET;
        return INTER_CHIP_HOST.tryEnqueue(SpiCmdSetDevice, &resetFlags, 1);
    }
    if (entry == nullptr) {
        return false;
    }
    uint8_t payload[DeviceTopicMap::kDeviceSyncEntryLenWithNwk];
    const size_t length =
        DeviceTopicMap::packSyncPayload(payload, sizeof(payload), flags, entry);
    if (length == 0) {
        return false;
    }
    return INTER_CHIP_HOST.tryEnqueue(SpiCmdSetDevice, payload, (uint16_t)length);
}

void hostDeviceRegistryPushAll(void) {
    if (!INTER_CHIP_HOST.isNormal()) {
        return;
    }
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return;
    }
    DeviceTopicMap *topicMap = settings->deviceMap();
    int pushed = 0;
    int slotIndex = topicMap->nextUsedIndex(0);
    while (slotIndex >= 0) {
        DeviceTopicEntry *entry = topicMap->slotAt(slotIndex);
        if (entry != nullptr && entry->used
            && entry->transport != DeviceTransportMqtt
            && entry->routerId == 0) {
            if (enqueueRegistryFrame(SPI_DEVICE_SYNC_ENTRY, entry)) {
                pushed++;
            }
        }
        slotIndex = topicMap->nextUsedIndex(slotIndex + 1);
    }
    if (pushed == 0) {
        // Authoritative empty list (Repeater / no local Zigbee devices): clear leftover
        // slave rows; slave stays registry-not-ready so RX/TX work without a device list.
        const uint8_t resetFlags = SPI_DEVICE_SYNC_RESET;
        if (!INTER_CHIP_HOST.tryEnqueue(SpiCmdSetDevice, &resetFlags, 1)) {
            LOGGER.warning("Failed to queue slave device registry clear");
        } else {
            LOGGER.info("Slave device registry cleared (empty host list)");
        }
        return;
    }
    const uint8_t lastFlags = SPI_DEVICE_SYNC_LAST;
    if (!INTER_CHIP_HOST.tryEnqueue(SpiCmdSetDevice, &lastFlags, 1)) {
        LOGGER.warning("Device registry LAST sync frame dropped");
    }
    LOGGER.info(String("Pushed ") + String(pushed) + " device(s) to slave registry");
}

void hostDeviceRegistryUpsert(const uint8_t ieee[8]) {
    if (ieee == nullptr || !INTER_CHIP_HOST.isNormal()) {
        return;
    }
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return;
    }
    DeviceTopicEntry *entry = settings->deviceMap()->findByIeee(ieee);
    if (entry == nullptr || entry->transport == DeviceTransportMqtt || entry->routerId != 0) {
        return;
    }
    enqueueRegistryFrame(SPI_DEVICE_SYNC_ENTRY, entry);
}

void hostDeviceRegistryDelete(const uint8_t ieee[8]) {
    if (ieee == nullptr || !INTER_CHIP_HOST.isNormal()) {
        return;
    }
    DeviceTopicEntry deleted = {};
    memcpy(deleted.ieee, ieee, 8);
    deleted.used = 1;
    enqueueRegistryFrame(SPI_DEVICE_SYNC_DELETE, &deleted);
}

int hostDeviceApplyCommandImmediate(const char *ieeeText, const char *payload, int channel) {
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return 400;
    }
    DeviceTopicMap *topicMap = settings->deviceMap();
    uint8_t ieee[8];
    if (ieeeText == nullptr || !topicMap->parseIeee(ieeeText, ieee)) {
        return 400;
    }
    DeviceTopicEntry *entry = topicMap->findByIeee(ieee);
    if (entry == nullptr) {
        return 404;
    }
    String body = String(payload != nullptr ? payload : "");
    body.trim();
    if (body.length() == 0) {
        return 400;
    }
    uint8_t topicEndpoint = channel > 0 && channel <= 240 ? (uint8_t)channel : 0;
    if (entry->transport == DeviceTransportMqtt) {
        if (!hostMqttProductPublishDeviceCommand(entry, body.c_str(), topicEndpoint)) {
            return 503;
        }
        hostDeviceNoteSeen(ieee);
        return 200;
    }
    String wrapped;
    const char *applyPayload = body.c_str();
    if (DeviceTopicMap::usesPayloadParse(entry->channelCount)) {
        const uint8_t parsedEndpoint = topicEndpoint > 0 ? topicEndpoint : 1;
        wrapped = "ch-";
        wrapped += String((unsigned)parsedEndpoint);
        wrapped += "##";
        wrapped += body;
        applyPayload = wrapped.c_str();
        topicEndpoint = 0;
    } else if (DeviceTopicMap::usesTopicSuffix(entry->channelCount) && topicEndpoint == 0) {
        topicEndpoint = 1;
    }
    if (!INTER_CHIP_HOST.isNormal()) {
        LOGGER.warning("Device command skipped: SPI not ready");
        return 503;
    }
    applyRegisteredDeviceCommand(entry, applyPayload, topicEndpoint);
    hostDeviceNoteSeen(ieee);
    LOGGER.info(
        String("Device command applied ieee=") + String(ieeeText) + " body=" + body
    );
    return 200;
}

int hostDeviceApplyCommand(const char *ieeeText, const char *payload, int channel) {
    if (!actionCommandQueue.enqueueDeviceCommand(ieeeText, payload, channel)) {
        return 503;
    }
    return 200;
}

#endif

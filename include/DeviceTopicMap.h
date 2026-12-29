#pragma once

#include "GlobalSettings.h"
#include "SpiProtocol.h"
#include "UserDataPayload.h"
#include "ReportableData.h"
#include "HistoryChannelMask.h"
#include "DeviceCustomCommand.h"
#include "ZigbeeDeviceType.h"
#include "PsramJsonBuffer.h"
#include <Arduino.h>
#include <stddef.h>

struct DeviceTopicEntry {
    uint8_t ieee[8];
    char *friendlyName;
    char *stateTopic;
    char *commandTopic;
    char *availabilityTopic;
    UserDataFieldDef *userDataFields;
    uint8_t userDataFieldCount;
    DeviceCustomCommandDef *customCommands;
    uint8_t customCommandCount;
    ReportableDataDef *reportableData;
    uint8_t reportableDataCount;
    uint16_t shortAddr;
    uint8_t channelCount;
    uint8_t fullControl;
    uint8_t debug;
    uint8_t publishToMqtt;
    uint8_t zigbeeProtocol;
    uint8_t zigbeeType;
    uint8_t manufacturer;
    uint8_t transport;
    uint8_t used;
    uint32_t routerId;
    float historyEpsilon;
    uint16_t historyChannelMask;
    DeviceTopicEntry *next;
};

inline bool deviceHistoryEnabled(const DeviceTopicEntry *entry) {
    return entry != nullptr && entry->used && entry->historyEpsilon >= 0.0f;
}

inline bool deviceHistoryChannelEnabled(const DeviceTopicEntry *entry, uint8_t channel) {
    if (!deviceHistoryEnabled(entry)) {
        return false;
    }
    return historyChannelEnabled(entry->historyChannelMask, entry->channelCount, channel, true);
}

inline bool devicePublishesToMqtt(const DeviceTopicEntry *entry) {
    if (entry == nullptr || !entry->used) {
        return false;
    }
    if (clampDeviceTransport(entry->transport) == DeviceTransportMqtt) {
        return true;
    }
    return entry->publishToMqtt != 0;
}

inline bool deviceUsesExactMqttTopics(const DeviceTopicEntry *entry) {
    if (entry == nullptr || !entry->used) {
        return false;
    }
    return clampDeviceTransport(entry->transport) == DeviceTransportMqtt && entry->zigbeeProtocol != 0;
}

inline bool deviceUsesZigbeeMqttProtocol(const DeviceTopicEntry *entry) {
    // All MQTT device classes, including userData (cluster 0xFC00).
    return deviceUsesExactMqttTopics(entry);
}

inline const char *deviceTopicCStr(const char *value) {
    return value != nullptr ? value : "";
}

inline bool deviceTopicEmpty(const char *value) {
    return value == nullptr || value[0] == '\0';
}

class DeviceTopicMap {
public:
    DeviceTopicMap();
    ~DeviceTopicMap();

    DeviceTopicEntry *first();
    const DeviceTopicEntry *first() const;
    static DeviceTopicEntry *nextEntry(const DeviceTopicEntry *entry);

    static char *duplicateBoundedString(const char *source, size_t maxLen);
    static void clearEntryStrings(DeviceTopicEntry *entry);
    static void freeEntry(DeviceTopicEntry *entry);
    static bool cloneEntry(DeviceTopicEntry *destination, const DeviceTopicEntry *source);

    DeviceTopicEntry *findByIeee(const uint8_t ieee[8]);
    const DeviceTopicEntry *findByIeee(const uint8_t ieee[8]) const;
    DeviceTopicEntry *findByCommandTopic(const char *topic);
    DeviceTopicEntry *findByCommandTopic(const char *topic, uint8_t *topicEndpoint);
    DeviceTopicEntry *findByStateTopic(const char *topic);
    DeviceTopicEntry *findByStateTopic(const char *topic, uint8_t *topicEndpoint);
    DeviceTopicEntry *findByAvailabilityTopic(const char *topic);
    DeviceTopicEntry *upsert(
        const uint8_t ieee[8],
        const char *friendlyName,
        const char *stateTopic,
        const char *commandTopic,
        const char *availabilityTopic,
        uint8_t channelCount = DEVICE_CHANNEL_COUNT_DEFAULT
    );
    DeviceTopicEntry *upsertFromEntry(const DeviceTopicEntry *source, bool keepExistingFullControl);
    static uint8_t normalizeChannelCount(int raw);
    static bool usesPayloadParse(uint8_t channelCount);
    static bool usesTopicSuffix(uint8_t channelCount);
    static bool isUsableEndpoint(uint8_t endpoint);
    static String statePublishTopic(const DeviceTopicEntry *entry, uint8_t endpoint);
    static String commandPublishTopic(const DeviceTopicEntry *entry, uint8_t endpoint);
    static String statePublishPayload(const DeviceTopicEntry *entry, uint8_t endpoint, const char *message);
    static bool parseChannelPayload(const char *payload, uint8_t *endpoint, String *action);
    static uint8_t endpointFromProtocolBody(const char *body, uint8_t fallbackEndpoint);
    static String encodeZigbeeProtocolCommand(
        const DeviceTopicEntry *entry,
        const char *message,
        uint8_t endpoint
    );
    static String normalizeZigbeeProtocolStatus(const char *message);

    struct ZclWriteFields {
        uint16_t clusterId;
        uint16_t attributeId;
        uint32_t attributeValue;
        uint8_t endpoint;
        uint8_t dataType;
        bool parsedAny;
        bool hasWrite;
    };
    struct ZclCommandFields {
        uint16_t clusterId;
        uint8_t commandId;
        uint8_t endpoint;
        uint8_t payload[SPI_DEVICE_MESSAGE_MAX];
        uint8_t payloadLength;
        bool parsed;
    };
    static bool parseFullControlBody(const char *body, uint8_t mappedEndpoint, ZclWriteFields *fields);
    static bool parseZclCommandBody(const char *body, uint8_t mappedEndpoint, ZclCommandFields *fields);
    bool removeByIeee(const uint8_t ieee[8]);
    void clearAll();
    void replaceFrom(const DeviceTopicMap *source);
    void copyFullControlFrom(const DeviceTopicMap *source);
    void copyZigbeeTypeFrom(const DeviceTopicMap *source);
    void keepTransportEntriesFrom(const DeviceTopicMap *source, uint8_t transport);
    int slotIndex(const DeviceTopicEntry *entry) const;
    DeviceTopicEntry *slotAt(int index);
    int usedCount() const;
    int uniqueMqttTopicCount() const;
    int nextUsedIndex(int startIndex) const;

    String formatIeee(const uint8_t ieee[8]);
    bool parseIeee(const char *text, uint8_t ieee[8]);
    using OnlineFn = bool (*)(const uint8_t ieee[8]);
    using LastRssiFn = bool (*)(const uint8_t ieee[8], int8_t *rssiDbm);
    using ListTelemetryFn = void (*)(const uint8_t ieee[8], PsramJsonBuffer &json);

    PsramJsonBuffer listJson();
    PsramJsonBuffer listJson(OnlineFn isOnline);
    PsramJsonBuffer listJson(OnlineFn isOnline, LastRssiFn lastRssi);
    PsramJsonBuffer listJson(OnlineFn isOnline, LastRssiFn lastRssi, ListTelemetryFn telemetry);
    PsramJsonBuffer entryJson(const uint8_t ieee[8], OnlineFn isOnline, LastRssiFn lastRssi, ListTelemetryFn telemetry);
    PsramJsonBuffer listStoreJson();
    void replaceFromJson(const String &json);
    void replaceFromJson(const char *json);
    bool loadFromFile(const char *path);
    bool saveToFile(const char *path);

    static bool ieeeEqual(const uint8_t left[8], const uint8_t right[8]);
    static bool isUsableShortAddr(uint16_t shortAddr);
    /** Set last-known NWK short for ieee; clear the same short from other Zigbee rows. */
    bool applyLastKnownShort(const uint8_t ieee[8], uint16_t shortAddr);
    static constexpr size_t kDeviceSyncEntryLenWithNwk = SPI_DEVICE_SYNC_ENTRY_LEN + 2;
    static size_t packSyncPayload(uint8_t *out, size_t outMax, uint8_t flags, const DeviceTopicEntry *entry);
    static bool unpackSyncPayload(
        const uint8_t *in,
        uint16_t length,
        uint8_t *flags,
        DeviceTopicEntry *entry
    );

private:
    DeviceTopicEntry *head;
    DeviceTopicEntry *allocateEntry();
    void unlinkEntry(DeviceTopicEntry *entry);
    void assignEntryStrings(
        DeviceTopicEntry *entry,
        const char *friendlyName,
        const char *stateTopic,
        const char *commandTopic,
        const char *availabilityTopic
    );
};

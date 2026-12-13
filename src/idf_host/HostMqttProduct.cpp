#include "HostMqttProduct.h"

#if defined(BOARD_ROLE_HOST)

#include "Arduino.h"
#include "DeviceTopicMap.h"
#include "Defines.h"
#include "GlobalSettings.h"
#include "HostCrashForensics.h"
#include "HostDeviceCommand.h"
#include "HostProductApi.h"
#include "HostWifi.h"
#include "InterconnectStore.h"
#include "JsonField.h"
#include "WiFi.h"
#include "Logger.h"
#include "MqttBroker.h"
#include "MqttClient.h"
#include "SettingsManager.h"
#include "StatusRgb.h"
#include "UserDataPayload.h"
#include "ZigbeeDeviceType.h"
#include "ZigbeeSpiProxy.h"
#include "DeviceCustomCommand.h"
#include "ReportableData.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

#include <string.h>

// Faithful port of main.cpp MQTT object lifecycle + inbound message algorithms.
// Transport under MqttClient/MqttBroker is IDF (PubSubClient/PicoMQTT shims only).

static const char *kLogTag = "host_mqtt";

static MqttClient *s_mqttClient = nullptr;
static MqttBroker *s_mqttBroker = nullptr;
static bool hostZigbeeStatusCollectPending = false;
static unsigned long hostZigbeeBornCollectBootMs = 0;
static unsigned long hostZigbeeBornCollectLastMs = 0;
static bool hostZigbeeBornCollectBootDone = false;

static SettingsManager *settingsManager() {
    return hostProductSettingsManager();
}

static DeviceTopicMap *topicMap() {
    SettingsManager *sm = settingsManager();
    return sm != nullptr ? sm->deviceMap() : nullptr;
}

static MqttClient *mqttClient() {
    return s_mqttClient;
}

static void persistHostDeviceList() {
    SettingsManager *sm = settingsManager();
    if (sm != nullptr) {
        sm->saveDevicesJson();
    }
}

static void hostCollectZigbeeStatuses() {
    HostForensicsScope forensics(
        HOST_FORENSICS_ZIGBEE_STATUS_START,
        HOST_FORENSICS_ZIGBEE_STATUS_END
    );
    if (topicMap() == nullptr) {
        return;
    }
    int slotIndex = topicMap()->nextUsedIndex(0);
    while (slotIndex >= 0) {
        DeviceTopicEntry *entry = topicMap()->slotAt(slotIndex);
        slotIndex = topicMap()->nextUsedIndex(slotIndex + 1);
        if (entry == nullptr || !entry->used || entry->transport == DeviceTransportMqtt) {
            continue;
        }
        if (entry->zigbeeType == ZigbeeDeviceTypeOnOff) {
            continue;
        }
        uint8_t endpoints[DEVICE_CHANNEL_COUNT_MAX];
        uint8_t endpointCount = 0;
        if (entry->channelCount == DEVICE_CHANNEL_PARSE) {
            endpoints[0] = 1;
            endpointCount = 1;
        } else if (entry->channelCount >= 2) {
            endpointCount = entry->channelCount;
            for (uint8_t channel = 1; channel <= entry->channelCount; channel++) {
                endpoints[channel - 1] = channel;
            }
        } else {
            endpoints[0] = 1;
            endpointCount = 1;
        }
        for (uint8_t i = 0; i < endpointCount; i++) {
            const uint8_t endpoint = endpoints[i];
            if (entry->zigbeeType == ZigbeeDeviceTypeOnOff) {
                continue;
            }
            if (entry->zigbeeType == ZigbeeDeviceTypeIasZone) {
                ZIGBEE_SPI_PROXY.readAttribute(
                    entry->ieee,
                    endpoint,
                    kZigbeeClusterIasZone,
                    kZigbeeAttrIasZoneStatus
                );
            } else if (zigbeeDeviceTypeIsMeasurement(entry->zigbeeType)) {
                const ZigbeeDeviceTypeInfo *measurementType = zigbeeDeviceTypeInfo(entry->zigbeeType);
                if (measurementType != nullptr && measurementType->clusterId != kZigbeeDeviceTypeNoCluster) {
                    ZIGBEE_SPI_PROXY.readAttribute(
                        entry->ieee,
                        endpoint,
                        measurementType->clusterId,
                        0x0000
                    );
                }
            } else if (entry->zigbeeType == ZigbeeDeviceTypeWindowCovering) {
                ZIGBEE_SPI_PROXY.readAttribute(
                    entry->ieee,
                    endpoint,
                    kZigbeeClusterWindowCovering,
                    kZigbeeAttrCurrentPositionLiftPercentage
                );
                ZIGBEE_SPI_PROXY.readAttribute(
                    entry->ieee,
                    endpoint,
                    kZigbeeClusterWindowCovering,
                    kZigbeeAttrWindowCoveringMoveStatus
                );
            }
        }
        const uint8_t batteryEndpoint = endpointCount > 0 ? endpoints[0] : 1;
        ZIGBEE_SPI_PROXY.readAttribute(
            entry->ieee,
            batteryEndpoint,
            kZigbeeClusterPowerConfig,
            kZigbeeAttrBatteryPercentageRemaining
        );
    }
    LOGGER.info("Zigbee status collect requested after server-born");
}

static void applyDeviceConfigPayload(const char *payload) {
    String ieeeText;
    String friendlyName;
    String stateTopic;
    String commandTopic;
    String availability;
    if (!extractJsonString(payload, "ieee", ieeeText)) {
        LOGGER.error("config/device needs \"ieee\"");
        return;
    }
    extractJsonString(payload, "name", friendlyName);
    extractJsonString(payload, "state", stateTopic);
    extractJsonString(payload, "command", commandTopic);
    extractJsonString(payload, "availability", availability);
    int parsedChannels = DEVICE_CHANNEL_COUNT_DEFAULT;
    if (!extractJsonInt(payload, "channels", parsedChannels)) {
        parsedChannels = DEVICE_CHANNEL_COUNT_DEFAULT;
    }

    uint8_t ieee[8];
    if (!topicMap()->parseIeee(ieeeText.c_str(), ieee)) {
        LOGGER.error("Bad IEEE in config/device");
        return;
    }
    DeviceTopicEntry *existing = topicMap()->findByIeee(ieee);
    const bool isEdit = existing != nullptr && existing->used;
    DeviceTopicEntry *entry = topicMap()->upsert(
        ieee,
        friendlyName.c_str(),
        stateTopic.c_str(),
        commandTopic.c_str(),
        availability.c_str(),
        DeviceTopicMap::normalizeChannelCount(parsedChannels)
    );
    if (entry == nullptr) {
        LOGGER.error("Device map full");
        return;
    }
    bool parsedFullControl = false;
    if (extractJsonBool(payload, "fullControl", parsedFullControl)) {
        entry->fullControl = parsedFullControl ? 1 : 0;
    }
    bool parsedDebug = false;
    if (extractJsonBool(payload, "debug", parsedDebug)) {
        entry->debug = parsedDebug ? 1 : 0;
    }
    if (clampDeviceTransport(entry->transport) == DeviceTransportMqtt) {
        // Editable on create and later edit (unlike transport, which stays fixed).
        bool parsedZigbeeProtocol = false;
        if (extractJsonBool(payload, "zigbeeProtocol", parsedZigbeeProtocol)) {
            entry->zigbeeProtocol = parsedZigbeeProtocol ? 1 : 0;
        } else if (!isEdit) {
            entry->zigbeeProtocol = 0;
        }
    } else {
        entry->zigbeeProtocol = 0;
        bool parsedPublishToMqtt = false;
        if (extractJsonBool(payload, "publishToMqtt", parsedPublishToMqtt)) {
            entry->publishToMqtt = parsedPublishToMqtt ? 1 : 0;
        } else if (!isEdit) {
            entry->publishToMqtt = 0;
        }
    }
    String typeText;
    if (extractJsonString(payload, "type", typeText)) {
        entry->zigbeeType = zigbeeDeviceTypeFromJsonId(typeText.c_str());
    }
    userDataClearFieldDefs(&entry->userDataFields, &entry->userDataFieldCount);
    if (zigbeeDeviceTypeIsUserData(entry->zigbeeType)) {
        String fieldsSlice;
        if (extractJsonKeyedSlice(payload, "userDataFields", '[', fieldsSlice) && fieldsSlice.length() > 0) {
            userDataAssignFieldsFromJson(
                &entry->userDataFields,
                &entry->userDataFieldCount,
                fieldsSlice.c_str()
            );
        }
    }
    deviceCustomCommandClear(&entry->customCommands, &entry->customCommandCount);
    String customCommandsSlice;
    if (extractJsonKeyedSlice(payload, "customCommands", '[', customCommandsSlice)
        && customCommandsSlice.length() > 0) {
        bool customValid = true;
        if (!deviceCustomCommandAssignFromJson(
                &entry->customCommands,
                &entry->customCommandCount,
                customCommandsSlice.c_str(),
                &customValid
            )
            || !customValid
            || !deviceCustomCommandDefsValidForPath(
                    entry->customCommands,
                    entry->customCommandCount,
                    deviceCustomCommandPathIsZigbee(entry->transport, entry->zigbeeProtocol)
                )) {
            LOGGER.error("Invalid customCommands");
            deviceCustomCommandClear(&entry->customCommands, &entry->customCommandCount);
            return;
        }
    }
    reportableDataClear(&entry->reportableData, &entry->reportableDataCount);
    String reportableSlice;
    if (extractJsonKeyedSlice(payload, "reportableData", '[', reportableSlice)
        && reportableSlice.length() > 0) {
        reportableDataAssignFromJson(
            &entry->reportableData,
            &entry->reportableDataCount,
            reportableSlice.c_str()
        );
    } else if (!isEdit) {
        reportableDataAssignSeeded(
            &entry->reportableData,
            &entry->reportableDataCount,
            entry->manufacturer,
            entry->zigbeeType
        );
    }
    if (mqttClient() != nullptr) {
        mqttClient()->subscribeDeviceCommands();
    }
    persistHostDeviceList();
    if (!ZIGBEE_SPI_PROXY.enqueueDeviceUpsert(entry)) {
        LOGGER.error("Slave device change queue full");
        return;
    }
    LOGGER.info("Configured topics for " + ieeeText);
}

struct PendingWifiCommand {
    bool used;
    uint8_t ieee[8];
    uint8_t endpoint;
    char action[96];
};

static constexpr int kPendingWifiCommands = 8;
static PendingWifiCommand pendingWifiCommands[kPendingWifiCommands];
static portMUX_TYPE pendingWifiCommandMux = portMUX_INITIALIZER_UNLOCKED;

static bool enqueueWifiDeviceCommand(const DeviceTopicEntry *entry, const char *action, uint8_t endpoint) {
    if (entry == nullptr || action == nullptr || action[0] == '\0') {
        return false;
    }
    if (deviceTopicEmpty(entry->commandTopic)) {
        LOGGER.warning("WiFi command topic is empty");
        return false;
    }
    const uint8_t commandEndpoint = DeviceTopicMap::isUsableEndpoint(endpoint) ? endpoint : 1;
    String publishAction = String(action);
    if (deviceUsesZigbeeMqttProtocol(entry)) {
        publishAction = DeviceTopicMap::encodeZigbeeProtocolCommand(entry, action, commandEndpoint);
    }
    if (publishAction.length() == 0) {
        return false;
    }
    portENTER_CRITICAL(&pendingWifiCommandMux);
    PendingWifiCommand *slot = nullptr;
    for (int index = 0; index < kPendingWifiCommands; index++) {
        if (!pendingWifiCommands[index].used) {
            slot = &pendingWifiCommands[index];
            break;
        }
    }
    if (slot == nullptr) {
        slot = &pendingWifiCommands[0];
    }
    memset(slot, 0, sizeof(*slot));
    memcpy(slot->ieee, entry->ieee, 8);
    slot->endpoint = commandEndpoint;
    strncpy(slot->action, publishAction.c_str(), sizeof(slot->action) - 1);
    slot->used = true;
    portEXIT_CRITICAL(&pendingWifiCommandMux);
    return true;
}

static void pumpWifiDeviceCommands() {
    if (topicMap() == nullptr || mqttClient() == nullptr || !mqttClient()->isConnected()) {
        return;
    }
    for (int index = 0; index < kPendingWifiCommands; index++) {
        if (!pendingWifiCommands[index].used) {
            continue;
        }
        PendingWifiCommand pending;
        portENTER_CRITICAL(&pendingWifiCommandMux);
        pending = pendingWifiCommands[index];
        pendingWifiCommands[index].used = false;
        portEXIT_CRITICAL(&pendingWifiCommandMux);
        DeviceTopicEntry *entry = topicMap()->findByIeee(pending.ieee);
        if (entry == nullptr || entry->transport != DeviceTransportMqtt) {
            continue;
        }
        if (!mqttClient()->publishDeviceCommand(entry, pending.action, pending.endpoint)) {
            LOGGER.warning("WiFi command publish failed");
            continue;
        }
        mqttClient()->pumpNetwork();
    }
}

static void onMqttRawMessage(char *topic, byte *payload, unsigned int length) {
    if (s_mqttClient != nullptr) {
        s_mqttClient->onMessage(topic, payload, length);
    }
}

static void onMqttLogicalMessage(const char *topic, const char *payload);

static void onMqttBrokerLocalMessage(const char *topic, const char *payload) {
    if (s_mqttClient == nullptr || topic == nullptr) {
        return;
    }
    const char *body = payload != nullptr ? payload : "";
    s_mqttClient->onMessage(const_cast<char *>(topic), (byte *)body, (unsigned int)strlen(body));
}

static bool hostIsExtenderRole() {
    InterconnectStore *interconnect = hostProductInterconnectStore();
    return interconnect != nullptr
        && interconnect->settings().role == InterconnectRoleExtender;
}

static void reconcileMqttObjectsFromSettings() {
    SettingsManager *sm = settingsManager();
    DeviceTopicMap *map = topicMap();
    if (sm == nullptr || map == nullptr) {
        return;
    }
    GlobalSettings *settings = sm->getSettings();
    if (settings == nullptr) {
        return;
    }
    // Extender does not run MQTT client/broker (Arduino main.cpp loop parity).
    const bool extenderRole = hostIsExtenderRole();
    const MqttServerType serverType = settings->mqtt.serverType;
    const bool needClient = !extenderRole
        && (serverType == MqttServerTypeRemote || serverType == MqttServerTypeLocal);
    const bool needBroker = !extenderRole && serverType == MqttServerTypeLocal;

    if (!needBroker && s_mqttBroker != nullptr) {
        if (s_mqttClient != nullptr) {
            s_mqttClient->setLocalBroker(nullptr);
        }
        delete s_mqttBroker;
        s_mqttBroker = nullptr;
    }
    if (!needClient && s_mqttClient != nullptr) {
        delete s_mqttClient;
        s_mqttClient = nullptr;
        STATUS_RGB.setMqttConnected(false);
    }
    if (needBroker && s_mqttBroker == nullptr) {
        s_mqttBroker = new MqttBroker(sm);
        s_mqttBroker->setLocalMessageHandler(onMqttBrokerLocalMessage);
    }
    if (needClient && s_mqttClient == nullptr) {
        s_mqttClient = new MqttClient(sm, map);
        s_mqttClient->setMessageHandler(onMqttLogicalMessage);
        s_mqttClient->begin(onMqttRawMessage);
    }
    if (s_mqttClient != nullptr) {
        s_mqttClient->setLocalBroker(s_mqttBroker);
    }
    if (s_mqttBroker != nullptr) {
        s_mqttBroker->setLocalMessageHandler(onMqttBrokerLocalMessage);
        s_mqttBroker->reloadFromSettings();
    }
    if (s_mqttClient != nullptr) {
        s_mqttClient->reloadFromSettings();
    }
}

static String trimmedMqttText(const char *payload) {
    String body = String(payload != nullptr ? payload : "");
    body.trim();
    if (body.length() >= 2 && body.charAt(0) == '"' && body.charAt(body.length() - 1) == '"') {
        body = body.substring(1, body.length() - 1);
        body.trim();
    }
    return body;
}

static DeviceTopicEntry *findWifiStateEntry(const char *topic, uint8_t *topicEndpoint) {
    if (topicMap() == nullptr || topic == nullptr || topic[0] == '\0') {
        return nullptr;
    }
    DeviceTopicEntry *exact = topicMap()->findByStateTopic(topic, topicEndpoint);
    if (exact != nullptr && exact->transport == DeviceTransportMqtt) {
        return exact;
    }
    DeviceTopicEntry *best = nullptr;
    size_t bestLength = 0;
    int slotIndex = topicMap()->nextUsedIndex(0);
    while (slotIndex >= 0) {
        DeviceTopicEntry *entry = topicMap()->slotAt(slotIndex);
        slotIndex = topicMap()->nextUsedIndex(slotIndex + 1);
        if (entry == nullptr || entry->transport != DeviceTransportMqtt || deviceTopicEmpty(entry->stateTopic)) {
            continue;
        }
        if (deviceUsesExactMqttTopics(entry)) {
            continue;
        }
        const size_t mappedLength = strlen(entry->stateTopic);
        if (strncmp(topic, entry->stateTopic, mappedLength) != 0) {
            continue;
        }
        if (topic[mappedLength] != '\0' && topic[mappedLength] != '/') {
            continue;
        }
        if (mappedLength <= bestLength) {
            continue;
        }
        best = entry;
        bestLength = mappedLength;
        if (topicEndpoint != nullptr) {
            *topicEndpoint = 0;
            if (topic[mappedLength] == '/' && DeviceTopicMap::usesTopicSuffix(entry->channelCount)) {
                const int parsed = atoi(topic + mappedLength + 1);
                if (DeviceTopicMap::isUsableEndpoint((uint8_t)parsed)) {
                    *topicEndpoint = (uint8_t)parsed;
                }
            }
        }
    }
    return best;
}

static void applyWifiMqttState(const char *topic, const char *payload) {
    if (topicMap() == nullptr || topic == nullptr) {
        return;
    }
    uint8_t topicEndpoint = 0;
    DeviceTopicEntry *entry = findWifiStateEntry(topic, &topicEndpoint);
    if (entry == nullptr) {
        return;
    }
    String body = trimmedMqttText(payload);
    uint8_t statusEndpoint = topicEndpoint;
    if (deviceUsesZigbeeMqttProtocol(entry)) {
        statusEndpoint = DeviceTopicMap::endpointFromProtocolBody(body.c_str(), 1);
        body = DeviceTopicMap::normalizeZigbeeProtocolStatus(body.c_str());
    } else if (DeviceTopicMap::usesPayloadParse(entry->channelCount)) {
        uint8_t parsedEndpoint = 0;
        String parsedAction;
        if (DeviceTopicMap::parseChannelPayload(payload, &parsedEndpoint, &parsedAction)) {
            statusEndpoint = parsedEndpoint;
            body = trimmedMqttText(parsedAction.c_str());
        } else if (body.length() == 0) {
            LOGGER.warning("WiFi state ignored; expected ch-<ep>##payload");
            return;
        } else {
            statusEndpoint = 1;
        }
    } else if (statusEndpoint == 0) {
        statusEndpoint = 1;
    }
    if (body.length() == 0) {
        return;
    }
    if (entry->debug) {
        LOGGER.info("WiFi state " + String(topic) + " = " + body);
    }
    ZIGBEE_SPI_PROXY.noteMqttState(entry->ieee, statusEndpoint, body.c_str());
    if (mqttClient() != nullptr) {
        mqttClient()->notePacketReceived();
    }
}

static bool wifiAvailabilityIsOffline(const String &body) {
    String lower = body;
    lower.toLowerCase();
    return lower == "offline" || lower == "off" || lower == "0" || lower == "false" || lower == "unavailable";
}

static bool wifiAvailabilityIsOnline(const String &body) {
    String lower = body;
    lower.toLowerCase();
    return lower == "online" || lower == "on" || lower == "1" || lower == "true" || lower == "available";
}

static void applyWifiMqttAvailability(const char *topic, const char *payload) {
    if (topicMap() == nullptr || topic == nullptr) {
        return;
    }
    DeviceTopicEntry *entry = topicMap()->findByAvailabilityTopic(topic);
    if (entry == nullptr || entry->transport != DeviceTransportMqtt) {
        return;
    }
    const String body = trimmedMqttText(payload);
    if (wifiAvailabilityIsOffline(body)) {
        if (entry->debug) {
            LOGGER.info("WiFi availability " + String(topic) + " = " + body);
        }
        ZIGBEE_SPI_PROXY.noteMqttOffline(entry->ieee);
        return;
    }
    if (wifiAvailabilityIsOnline(body) || body.length() > 0) {
        if (entry->debug) {
            LOGGER.info("WiFi availability " + String(topic) + " = " + body);
        }
        ZIGBEE_SPI_PROXY.noteSeen(entry->ieee);
        if (mqttClient() != nullptr) {
            mqttClient()->notePacketReceived();
        }
    }
}

static void applyMeasurementMqttState(const char *topic, const char *payload) {
    if (topicMap() == nullptr || topic == nullptr) {
        return;
    }
    uint8_t topicEndpoint = 0;
    DeviceTopicEntry *entry = topicMap()->findByStateTopic(topic, &topicEndpoint);
    if (entry == nullptr
        || entry->transport == DeviceTransportMqtt
        || !devicePublishesToMqtt(entry)
        || !zigbeeDeviceTypeIsMeasurement(entry->zigbeeType)) {
        return;
    }
    const String body = trimmedMqttText(payload);
    if (body.length() == 0) {
        return;
    }
    uint8_t statusEndpoint = topicEndpoint;
    if (!DeviceTopicMap::isUsableEndpoint(statusEndpoint)) {
        statusEndpoint = 1;
    }
    if (entry->debug) {
        LOGGER.info("Measurement state " + String(topic) + " = " + body);
    }
    ZIGBEE_SPI_PROXY.noteMqttState(entry->ieee, statusEndpoint, body.c_str());
}


static void requestHostZigbeeStatusCollect() {
    hostZigbeeStatusCollectPending = true;
}

static void hostCollectZigbeeStatuses();

static void pumpHostZigbeeStatusCollect() {
    if (!hostZigbeeStatusCollectPending) {
        return;
    }
    if (mqttClient() != nullptr && mqttClient()->isSubscriptionReconcileActive()) {
        return;
    }
    hostZigbeeStatusCollectPending = false;
    hostCollectZigbeeStatuses();
}

static void onMqttLogicalMessage(const char *topic, const char *payload) {
    if (mqttClient() == nullptr || topic == nullptr) {
        return;
    }
    if (mqttClient()->serverBornTopic().length() > 0
        && strcmp(topic, mqttClient()->serverBornTopic().c_str()) == 0) {
        // Defer collect off the MQTT callback / subscribe-attach stack.
        requestHostZigbeeStatusCollect();
        return;
    }

    applyWifiMqttState(topic, payload);
    applyWifiMqttAvailability(topic, payload);
    applyMeasurementMqttState(topic, payload);

    if (strcmp(topic, mqttClient()->permitJoinTopic().c_str()) == 0) {
        String body = String(payload);
        body.trim();
        body.toLowerCase();
        if (body == "off" || body == "0" || body == "false" || body == "close") {
            ZIGBEE_SPI_PROXY.closeJoin();
            mqttClient()->publishStatus("join_closed");
            return;
        }
        int seconds = DEFAULT_PERMIT_JOIN_SEC;
        if (body == "on" || body == "true") {
            seconds = DEFAULT_PERMIT_JOIN_SEC;
        } else if (body.length() > 0) {
            seconds = body.toInt();
        }
        if (seconds <= 0) {
            ZIGBEE_SPI_PROXY.closeJoin();
        } else {
            ZIGBEE_SPI_PROXY.permitJoin((uint8_t)constrain(seconds, 1, 254));
        }
        mqttClient()->publishStatus("join_open");
        return;
    }

    if (strcmp(topic, mqttClient()->configDeviceTopic().c_str()) == 0) {
        applyDeviceConfigPayload(payload);
        return;
    }

    uint8_t topicEndpoint = 0;
    DeviceTopicEntry *entry = topicMap()->findByCommandTopic(topic, &topicEndpoint);
    if (entry == nullptr) {
        return;
    }
    if (entry->transport != DeviceTransportMqtt && !devicePublishesToMqtt(entry)) {
        return;
    }
    if (entry->transport == DeviceTransportMqtt) {
        uint8_t stateEndpoint = 0;
        if (findWifiStateEntry(topic, &stateEndpoint) == nullptr && mqttClient() != nullptr) {
            mqttClient()->notePacketReceived();
        }
    }
    applyRegisteredDeviceCommand(entry, payload, topicEndpoint);
}

void hostMqttProductBegin(void) {
    reconcileMqttObjectsFromSettings();
    hostZigbeeBornCollectBootMs = millis();
    ESP_LOGI(kLogTag, "MQTT product wiring began (MqttClient/MqttBroker)");
}

void hostMqttProductReloadFromSettings(void) {
    reconcileMqttObjectsFromSettings();
}

void hostMqttProductSubscribeDeviceCommands(void) {
    if (s_mqttClient != nullptr) {
        s_mqttClient->subscribeDeviceCommands();
    }
}

void hostMqttProductTick(void) {
    SettingsManager *sm = settingsManager();
    if (sm == nullptr) {
        return;
    }
    const bool wifiHasAddress = WiFi.localIP() != IPAddress((uint32_t)0);
#if defined(BOARD_HOST_P4)
    const bool sta = hostWifiIsStaConnectedP4() || hostWifiIsApModeP4();
#elif defined(BOARD_HOST_S3)
    const bool sta = hostWifiIsStaConnectedS3() || hostWifiIsApModeS3();
#else
    const bool sta = wifiHasAddress;
#endif
    (void)sta;
    const bool extenderRole = hostIsExtenderRole();
    if (!extenderRole) {
        if (s_mqttBroker != nullptr) {
            s_mqttBroker->dispatch(wifiHasAddress);
        }
        if (s_mqttClient != nullptr) {
            s_mqttClient->dispatch(wifiHasAddress);
            s_mqttClient->serviceBornAnnounce();
        }
    }
    pumpWifiDeviceCommands();
    pumpHostZigbeeStatusCollect();
    // Born-interval zigbee collect (same as main pumpHostZigbeeBornIntervalCollect).
    if (hostZigbeeBornCollectBootMs == 0) {
        hostZigbeeBornCollectBootMs = millis();
        return;
    }
    const unsigned long now = millis();
    const unsigned long intervalMs =
        (unsigned long)clampBornIntervalMin(sm->getSettings()->mqtt.bornIntervalMin) * 60UL * 1000UL;
    if (!hostZigbeeBornCollectBootDone) {
        if ((now - hostZigbeeBornCollectBootMs) < MQTT_BORN_BOOT_DELAY_REMOTE_MS) {
            return;
        }
        hostZigbeeBornCollectBootDone = true;
        hostZigbeeBornCollectLastMs = now;
        requestHostZigbeeStatusCollect();
        return;
    }
    if ((now - hostZigbeeBornCollectLastMs) >= intervalMs) {
        hostZigbeeBornCollectLastMs = now;
        requestHostZigbeeStatusCollect();
    }
}

bool hostMqttProductClientEnabled(void) {
    SettingsManager *sm = settingsManager();
    if (sm == nullptr) {
        return false;
    }
    const MqttServerType t = sm->getSettings()->mqtt.serverType;
    return t == MqttServerTypeRemote || t == MqttServerTypeLocal;
}

bool hostMqttProductBrokerEnabled(void) {
    return s_mqttBroker != nullptr && s_mqttBroker->isListening();
}

bool hostMqttProductClientConnected(void) {
    return s_mqttClient != nullptr && s_mqttClient->isConnected();
}

uint32_t hostMqttProductClientPacketsRx(void) {
    return s_mqttClient != nullptr ? s_mqttClient->packetsReceived() : 0;
}

uint32_t hostMqttProductClientPacketsTx(void) {
    return s_mqttClient != nullptr ? s_mqttClient->packetsSent() : 0;
}

int hostMqttProductBrokerConnectionCount(void) {
    return s_mqttBroker != nullptr ? s_mqttBroker->connectionCount() : 0;
}

bool hostMqttProductBrokerListening(void) {
    return s_mqttBroker != nullptr && s_mqttBroker->isListening();
}

void hostMqttProductPublishStatus(const char *payload) {
    if (s_mqttClient != nullptr) {
        s_mqttClient->publishStatus(payload);
    }
}

void hostMqttProductPublishDevices(const char *json) {
    if (s_mqttClient != nullptr && json != nullptr) {
        s_mqttClient->publishDevices(String(json));
    }
}

void hostMqttProductPublishDeviceState(
    const DeviceTopicEntry *entry,
    const char *message,
    uint8_t endpoint
) {
    if (s_mqttClient != nullptr) {
        s_mqttClient->publishDeviceState(entry, message, endpoint);
    }
}

bool hostMqttProductPublishDeviceCommand(
    const DeviceTopicEntry *entry,
    const char *message,
    uint8_t endpoint
) {
    if (entry == nullptr || entry->transport != DeviceTransportMqtt) {
        return false;
    }
    return enqueueWifiDeviceCommand(entry, message, endpoint);
}

bool hostMqttProductPublishServerBorn(void) {
    return s_mqttClient != nullptr && s_mqttClient->publishServerBornAnnounce();
}

const char *hostMqttProductPermitJoinTopic(void) {
    return s_mqttClient != nullptr ? s_mqttClient->permitJoinTopic().c_str() : "";
}

const char *hostMqttProductConfigDeviceTopic(void) {
    return s_mqttClient != nullptr ? s_mqttClient->configDeviceTopic().c_str() : "";
}

const char *hostMqttProductServerBornTopic(void) {
    return s_mqttClient != nullptr ? s_mqttClient->serverBornTopic().c_str() : "";
}

#endif

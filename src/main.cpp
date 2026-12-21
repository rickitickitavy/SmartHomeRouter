// LEGACY combined sketch — NOT linked by ESP-IDF images.
// Host runtime: src/idf_host/  |  Slave runtime: src/idf_slave/
// Do not change slave product behavior here; edit src/idf_slave/SlaveRuntime.cpp.
#if defined(BOARD_ROLE_SLAVE)
#error "Arduino-era slave in main.cpp is retired; use src/idf_slave/ for ESP-IDF C6"
#endif

#include <Arduino.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <esp_wifi.h>
#include <esp_system.h>
#include <time.h>

#include "pins.h"
#include "FirmwareOta.h"
#include "Defines.h"
#include "Logger.h"
#include "SettingsManager.h"
#include "DeviceTopicMap.h"
#include "WiFiController.h"
#include "MqttClient.h"
#include "MqttBroker.h"
#include "WebConsole.h"
#include "UserStore.h"
#include "ConsoleStore.h"
#if defined(BOARD_ROLE_HOST)
#include "ActionCommandQueue.h"
#include "AutomationStore.h"
#include "CameraStore.h"
#include "SceneStore.h"
#include "AutomationEngine.h"
#include "EmailSender.h"
#include "HistoryStore.h"
#include "SdCardStorage.h"
#include "InterChipHost.h"
#include "CpuUsageSampler.h"
#include "InterconnectStore.h"
#include "RouterInterconnect.h"
#endif
#include "JsonField.h"
#if defined(BOARD_ROLE_SLAVE)
#include "InterChipSlave.h"
#endif
#include "StatusRgb.h"
#include "ZigbeeSpiProxy.h"
#include "FoundDeviceList.h"
#include "DeviceStore.h"
#include "DeviceConfigCatalog.h"
#include "DeviceManufacturer.h"
#include "ZigbeeDeviceType.h"
#include "ZigbeeCluster.h"
#include "UserDataPayload.h"
#if defined(BOARD_ROLE_SLAVE)
#include "ZigbeeCoordinator.h"
#endif

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#if defined(BOARD_ROLE_HOST)
#include <esp32-hal-psram.h>
#include "lwip/tcp.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/tcpip.h"
#endif
#if defined(BOARD_HOST_P4)
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

#if defined(BOARD_ROLE_SLAVE) && !defined(ZIGBEE_MODE_ZCZR)
#error "Zigbee coordinator mode is not selected (ZIGBEE_MODE_ZCZR)"
#endif
#if !defined(BOARD_ROLE_HOST) && !defined(BOARD_ROLE_SLAVE)
#error "Define BOARD_ROLE_HOST or BOARD_ROLE_SLAVE"
#endif

static SettingsManager *settingsManager = nullptr;
static DeviceTopicMap *topicMap = nullptr;
static WiFiController *wifiController = nullptr;
static MqttClient *mqttClient = nullptr;
static MqttBroker *mqttBroker = nullptr;
#if defined(BOARD_ROLE_SLAVE)
static ZigbeeCoordinator *zigbeeCoordinator = nullptr;
#endif
static WebConsole *webConsole = nullptr;
static UserStore *userStore = nullptr;
static ConsoleStore *consoleStore = nullptr;
#if defined(BOARD_ROLE_HOST)
static AutomationStore *automationStore = nullptr;
static CameraStore *cameraStore = nullptr;
static SceneStore *sceneStore = nullptr;
static AutomationEngine *automationEngine = nullptr;
static EmailSender *emailSender = nullptr;
static InterconnectStore *interconnectStore = nullptr;
static RouterInterconnect *routerInterconnect = nullptr;
static HistoryStore historyStore;
static SdCardStorage sdCardStorage;
static CpuUsageSampler hostCpuUsageSampler;
ActionCommandQueue actionCommandQueue;
#endif
static FoundDeviceList *foundDevices = nullptr;
static DeviceStore *deviceStore = nullptr;
static bool ntpStarted = false;
#if defined(BOARD_ROLE_SLAVE)
static bool slaveZigbeeStarted = false;
static bool slaveZigbeeStarting = false;
static uint32_t slaveZigbeeStartDeadlineMs = 0;
static constexpr uint32_t kSlaveZigbeeStartTimeoutMs = 30000;
#endif
static bool persistHostDeviceList();
static bool onUsersRestored(const char (*removedNames)[USER_NAME_MAX], int removedCount);
static void onHostUserChanged(UserChangeKind kind, const UserRecord *user);
#if defined(BOARD_ROLE_SLAVE)
static void onSlaveUserSync(uint8_t flags, const UserRecord *user);
#endif
static bool hostPreparationLatched = false;
#if defined(BOARD_ROLE_HOST)
static bool hostLowMemoryFailsafeLatched = false;
#endif
static bool hostZigbeeStatusCollectPending = false;
static unsigned long hostZigbeeBornCollectBootMs = 0;
static unsigned long hostZigbeeBornCollectLastMs = 0;
static bool hostZigbeeBornCollectBootDone = false;
static volatile bool hostDeviceListPersistPending = false;
static volatile bool hostMqttCommandResubscribePending = false;
static volatile bool hostMqttReloadPending = false;
static volatile bool hostZigbeeApplyPending = false;
static void requestHostDeviceListPersist() {
    hostDeviceListPersistPending = true;
}
static void requestHostMqttCommandResubscribe() {
    hostMqttCommandResubscribePending = true;
}
#if defined(BOARD_ROLE_HOST)
static void onMqttLogicalMessage(const char *topic, const char *payload);
static void onMqttRawMessage(char *topic, byte *payload, unsigned int length);
static void onMqttBrokerLocalMessage(const char *topic, const char *payload);
static void reconcileMqttObjectsFromSettings();
#endif
static void pumpHostDeferredStoreWork() {
    if (hostDeviceListPersistPending) {
        hostDeviceListPersistPending = false;
        persistHostDeviceList();
    }
    if (hostMqttCommandResubscribePending) {
        hostMqttCommandResubscribePending = false;
        if (mqttClient != nullptr && topicMap != nullptr) {
            mqttClient->subscribeDeviceCommands();
        }
    }
#if defined(BOARD_ROLE_HOST)
    if (hostMqttReloadPending) {
        hostMqttReloadPending = false;
        reconcileMqttObjectsFromSettings();
    }
    if (hostZigbeeApplyPending) {
        hostZigbeeApplyPending = false;
        GlobalSettings *zigbeeSettings = settingsManager != nullptr ? settingsManager->getSettings() : nullptr;
        if (zigbeeSettings != nullptr) {
            INTER_CHIP_HOST.setSettingsSource(
                zigbeeSettings->zigbee.channel,
                zigbeeSettings->zigbee.permitJoinOnBootSec
            );
            INTER_CHIP_HOST.resetSlaveSynchronous();
        }
        if (routerInterconnect != nullptr
            && interconnectStore != nullptr
            && interconnectStore->settings().role == InterconnectRoleMain) {
            routerInterconnect->pushSharedVariablesToAllPeers();
        }
    }
#endif
    if (userStore != nullptr) {
        userStore->persistIfDue();
    }
    if (consoleStore != nullptr) {
        consoleStore->persistIfDue();
    }
#if defined(BOARD_ROLE_HOST)
    if (automationStore != nullptr) {
        automationStore->persistIfDue();
    }
    if (cameraStore != nullptr) {
        cameraStore->persistIfDue();
    }
    if (sceneStore != nullptr) {
        sceneStore->persistIfDue();
    }
    if (interconnectStore != nullptr) {
        interconnectStore->persistIfDue();
    }
#endif
}
static void applyRegisteredDeviceCommand(
    DeviceTopicEntry *entry,
    const char *payload,
    uint8_t topicEndpoint
);
static int applyManualDeviceCommand(const char *ieeeText, const char *payload, int channel);

static void onMqttRawMessage(char *topic, byte *payload, unsigned int length) {
    if (mqttClient != nullptr) {
        mqttClient->onMessage(topic, payload, length);
    }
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
    if (!topicMap->parseIeee(ieeeText.c_str(), ieee)) {
        LOGGER.error("Bad IEEE in config/device");
        return;
    }
    DeviceTopicEntry *existing = topicMap->findByIeee(ieee);
    const bool isEdit = existing != nullptr && existing->used;
    DeviceTopicEntry *entry = topicMap->upsert(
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
    if (mqttClient != nullptr) {
        mqttClient->subscribeDeviceCommands();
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
    if (topicMap == nullptr || mqttClient == nullptr || !mqttClient->isConnected()) {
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
        DeviceTopicEntry *entry = topicMap->findByIeee(pending.ieee);
        if (entry == nullptr || entry->transport != DeviceTransportMqtt) {
            continue;
        }
        if (!mqttClient->publishDeviceCommand(entry, pending.action, pending.endpoint)) {
            LOGGER.warning("WiFi command publish failed");
            continue;
        }
        // Drain MQTT I/O between automation/action bursts so a tight queue flush
        // does not fill the TCP send buffer and fail later publishes.
        mqttClient->pumpNetwork();
    }
}

static void applyRegisteredDeviceCommand(
    DeviceTopicEntry *entry,
    const char *payload,
    uint8_t topicEndpoint
) {
    if (entry == nullptr || entry->transport == DeviceTransportMqtt) {
        return;
    }
    String action = String(payload != nullptr ? payload : "");
    uint8_t commandEndpoint = topicEndpoint;
    if (DeviceTopicMap::usesPayloadParse(entry->channelCount)) {
        uint8_t parsedEndpoint = 0;
        String parsedAction;
        if (!DeviceTopicMap::parseChannelPayload(payload, &parsedEndpoint, &parsedAction)) {
            LOGGER.warning("MQTT command ignored; expected ch-<ep>##ON");
            return;
        }
        commandEndpoint = parsedEndpoint;
        action = parsedAction;
    } else if (DeviceTopicMap::usesTopicSuffix(entry->channelCount) && commandEndpoint == 0) {
        commandEndpoint = 1;
    }
    if (entry->debug) {
        LOGGER.info(String("MQTT recv data=") + (payload != nullptr ? payload : ""));
    }
    {
        DeviceTopicMap::ZclWriteFields writeFields;
        if (DeviceTopicMap::parseFullControlBody(action.c_str(), commandEndpoint, &writeFields)
            && writeFields.hasWrite) {
            ZIGBEE_SPI_PROXY.writeAttribute(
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
        ZIGBEE_SPI_PROXY.sendClusterCommand(
            entry->ieee,
            commandFields.endpoint,
            commandFields.clusterId,
            commandFields.commandId,
            commandFields.payload,
            commandFields.payloadLength
        );
        return;
    }
    ZIGBEE_SPI_PROXY.controlOnOff(entry->ieee, action.c_str(), commandEndpoint);
}

static int applyManualDeviceCommandImmediate(const char *ieeeText, const char *payload, int channel) {
    if (topicMap == nullptr) {
        return 400;
    }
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
    if (entry->transport == DeviceTransportMqtt) {
        const uint8_t commandEndpoint = channel > 0 && channel <= 240 ? (uint8_t)channel : 1;
        if (!enqueueWifiDeviceCommand(entry, body.c_str(), commandEndpoint)) {
            return 503;
        }
        return 200;
    }
    uint8_t topicEndpoint = channel > 0 && channel <= 240 ? (uint8_t)channel : 0;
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
    applyRegisteredDeviceCommand(entry, applyPayload, topicEndpoint);
    return 200;
}

static int applyManualDeviceCommand(const char *ieeeText, const char *payload, int channel) {
#if defined(BOARD_ROLE_HOST)
    if (!actionCommandQueue.enqueueDeviceCommand(ieeeText, payload, channel)) {
        return 503;
    }
    return 200;
#else
    return applyManualDeviceCommandImmediate(ieeeText, payload, channel);
#endif
}

static void hostCollectZigbeeStatuses() {
    if (topicMap == nullptr) {
        return;
    }
    int slotIndex = topicMap->nextUsedIndex(0);
    while (slotIndex >= 0) {
        DeviceTopicEntry *entry = topicMap->slotAt(slotIndex);
        slotIndex = topicMap->nextUsedIndex(slotIndex + 1);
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
    if (topicMap == nullptr || topic == nullptr || topic[0] == '\0') {
        return nullptr;
    }
    DeviceTopicEntry *exact = topicMap->findByStateTopic(topic, topicEndpoint);
    if (exact != nullptr && exact->transport == DeviceTransportMqtt) {
        return exact;
    }
    DeviceTopicEntry *best = nullptr;
    size_t bestLength = 0;
    int slotIndex = topicMap->nextUsedIndex(0);
    while (slotIndex >= 0) {
        DeviceTopicEntry *entry = topicMap->slotAt(slotIndex);
        slotIndex = topicMap->nextUsedIndex(slotIndex + 1);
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
    if (topicMap == nullptr || topic == nullptr) {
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
    if (mqttClient != nullptr) {
        mqttClient->notePacketReceived();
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
    if (topicMap == nullptr || topic == nullptr) {
        return;
    }
    DeviceTopicEntry *entry = topicMap->findByAvailabilityTopic(topic);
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
        if (mqttClient != nullptr) {
            mqttClient->notePacketReceived();
        }
    }
}

static void applyMeasurementMqttState(const char *topic, const char *payload) {
    if (topicMap == nullptr || topic == nullptr) {
        return;
    }
    uint8_t topicEndpoint = 0;
    DeviceTopicEntry *entry = topicMap->findByStateTopic(topic, &topicEndpoint);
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

static void pumpHostZigbeeStatusCollect() {
    if (!hostZigbeeStatusCollectPending) {
        return;
    }
    if (mqttClient != nullptr && mqttClient->isSubscriptionReconcileActive()) {
        return;
    }
    hostZigbeeStatusCollectPending = false;
    hostCollectZigbeeStatuses();
}

static void pumpHostZigbeeBornIntervalCollect() {
    if (settingsManager == nullptr) {
        return;
    }
    // Zigbee status collect on born interval even when MQTT server-born topic is empty.
    if (hostZigbeeBornCollectBootMs == 0) {
        hostZigbeeBornCollectBootMs = millis();
        return;
    }
    const unsigned long now = millis();
    const unsigned long intervalMs =
        (unsigned long)clampBornIntervalMin(settingsManager->getSettings()->mqtt.bornIntervalMin)
        * 60UL * 1000UL;
    if (!hostZigbeeBornCollectBootDone) {
        if ((now - hostZigbeeBornCollectBootMs) < MQTT_BORN_BOOT_DELAY_REMOTE_MS) {
            return;
        }
        hostZigbeeBornCollectBootDone = true;
        hostZigbeeBornCollectLastMs = now;
        requestHostZigbeeStatusCollect();
        return;
    }
    if ((now - hostZigbeeBornCollectLastMs) < intervalMs) {
        return;
    }
    hostZigbeeBornCollectLastMs = now;
    requestHostZigbeeStatusCollect();
}

#if defined(BOARD_ROLE_HOST)
static void onMqttBrokerLocalMessage(const char *topic, const char *payload) {
    if (mqttClient == nullptr || topic == nullptr) {
        return;
    }
    const char *body = payload != nullptr ? payload : "";
    mqttClient->onMessage(const_cast<char *>(topic), (byte *)body, (unsigned int)strlen(body));
}

static void reconcileMqttObjectsFromSettings() {
    if (settingsManager == nullptr || topicMap == nullptr) {
        return;
    }
    GlobalSettings *settings = settingsManager->getSettings();
    if (settings == nullptr) {
        return;
    }
    const MqttServerType serverType = settings->mqtt.serverType;
    const bool needClient =
        serverType == MqttServerTypeRemote || serverType == MqttServerTypeLocal;
    const bool needBroker = serverType == MqttServerTypeLocal;

    if (!needBroker && mqttBroker != nullptr) {
        if (mqttClient != nullptr) {
            mqttClient->setLocalBroker(nullptr);
        }
        delete mqttBroker;
        mqttBroker = nullptr;
    }
    if (!needClient && mqttClient != nullptr) {
        delete mqttClient;
        mqttClient = nullptr;
        STATUS_RGB.setMqttConnected(false);
    }
    if (needBroker && mqttBroker == nullptr) {
        mqttBroker = new MqttBroker(settingsManager);
        mqttBroker->setLocalMessageHandler(onMqttBrokerLocalMessage);
    }
    if (needClient && mqttClient == nullptr) {
        mqttClient = new MqttClient(settingsManager, topicMap);
        mqttClient->setMessageHandler(onMqttLogicalMessage);
        mqttClient->begin(onMqttRawMessage);
    }
    if (mqttClient != nullptr) {
        mqttClient->setLocalBroker(mqttBroker);
    }
    if (mqttBroker != nullptr) {
        mqttBroker->setLocalMessageHandler(onMqttBrokerLocalMessage);
        mqttBroker->reloadFromSettings();
    }
    if (mqttClient != nullptr) {
        mqttClient->reloadFromSettings();
    }
}

static void onMqttLogicalMessage(const char *topic, const char *payload) {
    if (mqttClient == nullptr || topic == nullptr) {
        return;
    }
    if (mqttClient->serverBornTopic().length() > 0
        && strcmp(topic, mqttClient->serverBornTopic().c_str()) == 0) {
        // Defer collect off the MQTT callback / subscribe-attach stack.
        requestHostZigbeeStatusCollect();
        return;
    }

    applyWifiMqttState(topic, payload);
    applyWifiMqttAvailability(topic, payload);
    applyMeasurementMqttState(topic, payload);

    if (strcmp(topic, mqttClient->permitJoinTopic().c_str()) == 0) {
        String body = String(payload);
        body.trim();
        body.toLowerCase();
        if (body == "off" || body == "0" || body == "false" || body == "close") {
            ZIGBEE_SPI_PROXY.closeJoin();
            mqttClient->publishStatus("join_closed");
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
        mqttClient->publishStatus("join_open");
        return;
    }

    if (strcmp(topic, mqttClient->configDeviceTopic().c_str()) == 0) {
        applyDeviceConfigPayload(payload);
        return;
    }

    uint8_t topicEndpoint = 0;
    DeviceTopicEntry *entry = topicMap->findByCommandTopic(topic, &topicEndpoint);
    if (entry == nullptr) {
        return;
    }
    if (entry->transport != DeviceTransportMqtt && !devicePublishesToMqtt(entry)) {
        return;
    }
    if (entry->transport == DeviceTransportMqtt) {
        uint8_t stateEndpoint = 0;
        if (findWifiStateEntry(topic, &stateEndpoint) == nullptr && mqttClient != nullptr) {
            mqttClient->notePacketReceived();
        }
    }
    applyRegisteredDeviceCommand(entry, payload, topicEndpoint);
}
#endif

static void onLightState(const char *message, const uint8_t ieee[8], uint8_t endpoint, uint16_t shortAddr) {
    (void)shortAddr;
    DeviceTopicEntry *entry = topicMap->findByIeee(ieee);
    if (entry == nullptr) {
        return;
    }
    if (deviceTopicEmpty(entry->stateTopic)) {
        LOGGER.info("Device has no state topic configured");
        return;
    }
    if (mqttClient != nullptr) {
        mqttClient->publishDeviceState(entry, message, endpoint);
    }
}

static uint32_t hostSpiInjectRouterId = 0;

static void onHostSpiEvent(const SpiFrame &frame) {
    FIRMWARE_OTA.onSpiFrame(frame);
    ZIGBEE_SPI_PROXY.onSpiEvent(frame);
    if (frame.cmd == SpiEvtDeviceJoin && foundDevices != nullptr && topicMap != nullptr) {
        if (foundDevices->noteJoin(frame, topicMap, hostSpiInjectRouterId)) {
            requestHostDeviceListPersist();
        }
        if (frame.length >= SPI_DEVICE_JOIN_MIN_LEN) {
            uint8_t joinIeee[8];
            memcpy(joinIeee, frame.payload, 8);
            const uint16_t joinShort =
                (uint16_t)frame.payload[SPI_DEVICE_JOIN_NWK_OFFSET]
                | ((uint16_t)frame.payload[SPI_DEVICE_JOIN_NWK_OFFSET + 1] << 8);
            if (topicMap->applyLastKnownShort(joinIeee, joinShort)) {
                requestHostDeviceListPersist();
            }
        }
    }
    if (frame.cmd == SpiEvtAttrReport && frame.length >= SPI_ATTR_REPORT_MESSAGE_OFFSET + 1
        && foundDevices != nullptr && topicMap != nullptr) {
        uint8_t ieee[8];
        memcpy(ieee, frame.payload, 8);
        const uint8_t endpoint = frame.payload[8];
        const uint16_t shortAddr = (uint16_t)frame.payload[9] | ((uint16_t)frame.payload[10] << 8);
        const char *reportMessage = (const char *)frame.payload + SPI_ATTR_REPORT_MESSAGE_OFFSET;
        foundDevices->noteIdentity(
            ieee,
            shortAddr,
            endpoint,
            "",
            "",
            topicMap,
            zigbeeDeviceTypeFromAttrMessage(reportMessage),
            hostSpiInjectRouterId
        );
        if (topicMap->applyLastKnownShort(ieee, shortAddr)) {
            requestHostDeviceListPersist();
        }
    }
    if (frame.cmd == SpiEvtSettingsOk && topicMap != nullptr) {
        ZIGBEE_SPI_PROXY.publishHostStores(topicMap, userStore);
#if defined(BOARD_ROLE_HOST)
        if (settingsManager != nullptr) {
            INTER_CHIP_HOST.pushLedBrightness(
                settingsManager->blueLedBrightness(),
                settingsManager->greenLedBrightness()
            );
        }
#endif
    }
#if defined(BOARD_ROLE_HOST)
    if (hostSpiInjectRouterId == 0 && routerInterconnect != nullptr) {
        routerInterconnect->maybeForwardLocalSpiEvent(frame);
    }
#endif
}

static void interconnectBroadcastSearch(uint8_t seconds, bool start) {
#if defined(BOARD_ROLE_HOST)
    if (interconnectStore == nullptr || routerInterconnect == nullptr) {
        return;
    }
    if (interconnectStore->settings().role != InterconnectRoleMain) {
        return;
    }
    for (int peerIndex = 0; peerIndex < INTERCONNECT_MAX_REPEATERS; peerIndex++) {
        InterconnectPeer *peer = interconnectStore->peerAt(peerIndex);
        if (peer == nullptr || !peer->used) {
            continue;
        }
        uint8_t payload[1] = {seconds};
        routerInterconnect->enqueueExchange(
            start ? InterconnectMsgSearchStart : InterconnectMsgSearchStop,
            peer->mac,
            peer->ip,
            peer->port,
            start ? payload : nullptr,
            start ? (uint16_t)1 : (uint16_t)0
        );
    }
#else
    (void)seconds;
    (void)start;
#endif
}

static bool extenderSearchActive = false;
static uint32_t extenderSearchDeadlineMs = 0;

static bool extenderSearchActiveNow() {
    if (!extenderSearchActive) {
        return false;
    }
    if ((int32_t)(millis() - extenderSearchDeadlineMs) >= 0) {
        extenderSearchActive = false;
        if (foundDevices != nullptr) {
            foundDevices->setAcceptingJoins(false);
        }
        return false;
    }
    return true;
}

static bool startDeviceSearch(bool extendersOnly) {
    if (settingsManager == nullptr) {
        return false;
    }
    uint8_t seconds = settingsManager->getSettings()->zigbee.permitJoinOnBootSec;
    if (seconds == 0) {
        seconds = DEFAULT_PERMIT_JOIN_SEC;
    }
    if (extendersOnly) {
        if (interconnectStore == nullptr || routerInterconnect == nullptr
            || interconnectStore->settings().role != InterconnectRoleMain
            || interconnectStore->peerCount() <= 0) {
            LOGGER.warning("Extender search skipped: no paired Extenders");
            return false;
        }
        if (foundDevices != nullptr) {
            foundDevices->clear();
            foundDevices->setAcceptingJoins(true);
        }
        LOGGER.info("Extender search window " + String(seconds) + "s");
        interconnectBroadcastSearch(seconds, true);
        extenderSearchActive = true;
        extenderSearchDeadlineMs = millis() + (uint32_t)seconds * 1000UL;
        if (ZIGBEE_SPI_PROXY.pairingActive()) {
            (void)ZIGBEE_SPI_PROXY.closeJoin();
        }
        return true;
    }
    extenderSearchActive = false;
    if (!ZIGBEE_SPI_PROXY.commandsAllowed()) {
        LOGGER.warning("Search skipped: slave SPI not ready");
        return false;
    }
    if (foundDevices != nullptr) {
        foundDevices->clear();
        foundDevices->setAcceptingJoins(true);
    }
    LOGGER.info("Search permit join " + String(seconds) + "s");
    interconnectBroadcastSearch(seconds, true);
    if (!ZIGBEE_SPI_PROXY.permitJoin(seconds)) {
        LOGGER.warning("Search permit-join not applied; resetting slave");
        if (foundDevices != nullptr) {
            foundDevices->setAcceptingJoins(false);
            foundDevices->clear();
        }
#if defined(BOARD_ROLE_HOST)
        INTER_CHIP_HOST.resetSlaveSynchronous();
#endif
        return false;
    }
    return true;
}

static void stopDeviceSearch() {
    extenderSearchActive = false;
    if (foundDevices != nullptr) {
        foundDevices->setAcceptingJoins(false);
        foundDevices->clear();
    }
    interconnectBroadcastSearch(0, false);
    ZIGBEE_SPI_PROXY.closeJoin();
}

static bool persistHostDeviceList() {
    if (settingsManager == nullptr) {
        return false;
    }
#if defined(BOARD_ROLE_HOST)
    // Extender must not rewrite devices.json (list stays unloaded in RAM).
    if (interconnectStore != nullptr
        && interconnectStore->settings().role == InterconnectRoleExtender) {
        return true;
    }
#endif
    return settingsManager->saveDevicesJson();
}

static bool hostLastDeviceRssi(const uint8_t ieee[8], int8_t *rssiDbm) {
    return ZIGBEE_SPI_PROXY.lastRssiDbm(ieee, rssiDbm);
}

#if defined(BOARD_ROLE_HOST)
// Count live TCP sessions from lwIP (HTTP, WS, MQTT, SMTP, and other stack users).
// Inbound = local port matches a listen PCB; outbound = everything else active.
static void countLwipTcpConnections(int *inboundOut, int *outboundOut) {
    int inbound = 0;
    int outbound = 0;
    LOCK_TCPIP_CORE();
    for (struct tcp_pcb *pcb = tcp_active_pcbs; pcb != nullptr; pcb = pcb->next) {
        const tcp_state state = pcb->state;
        if (state != ESTABLISHED && state != CLOSE_WAIT && state != SYN_RCVD && state != SYN_SENT) {
            continue;
        }
        bool isInbound = false;
        if (state != SYN_SENT) {
            for (struct tcp_pcb_listen *listenPcb = tcp_listen_pcbs.listen_pcbs;
                 listenPcb != nullptr;
                 listenPcb = listenPcb->next) {
                if (listenPcb->local_port == pcb->local_port) {
                    isInbound = true;
                    break;
                }
            }
        }
        if (isInbound) {
            inbound++;
        } else {
            outbound++;
        }
    }
    UNLOCK_TCPIP_CORE();
    if (inboundOut != nullptr) {
        *inboundOut = inbound;
    }
    if (outboundOut != nullptr) {
        *outboundOut = outbound;
    }
}

static size_t littleFsFileSizeBytes(const char *path) {
    if (path == nullptr || path[0] == '\0' || !LittleFS.exists(path)) {
        return 0;
    }
    File file = LittleFS.open(path, "r");
    if (!file) {
        return 0;
    }
    const size_t size = file.size();
    file.close();
    return size;
}

static size_t littleFsDirSizeBytes(const char *dirPath) {
    if (dirPath == nullptr || dirPath[0] == '\0') {
        return 0;
    }
    File dir = LittleFS.open(dirPath);
    if (!dir || !dir.isDirectory()) {
        return 0;
    }
    size_t total = 0;
    File entry = dir.openNextFile();
    while (entry) {
        if (!entry.isDirectory()) {
            total += entry.size();
        }
        entry = dir.openNextFile();
    }
    return total;
}

static size_t littleFsConfigSizeBytes() {
    return littleFsFileSizeBytes(DEVICES_STORE_PATH)
        + littleFsFileSizeBytes(USERS_STORE_PATH)
        + littleFsFileSizeBytes(CONSOLES_STORE_PATH)
        + littleFsFileSizeBytes(AUTOMATIONS_STORE_PATH)
        + littleFsFileSizeBytes(CAMERAS_STORE_PATH)
        + littleFsFileSizeBytes(SCENES_STORE_PATH);
}

static bool formatMacBytes(const uint8_t *macBytes, char *staMacText, size_t staMacTextLen) {
    if (macBytes == nullptr || staMacText == nullptr || staMacTextLen < 18) {
        return false;
    }
    bool allZero = true;
    for (int byteIndex = 0; byteIndex < 6; byteIndex++) {
        if (macBytes[byteIndex] != 0) {
            allZero = false;
            break;
        }
    }
    if (allZero) {
        return false;
    }
    snprintf(
        staMacText,
        staMacTextLen,
        "%02X:%02X:%02X:%02X:%02X:%02X",
        macBytes[0],
        macBytes[1],
        macBytes[2],
        macBytes[3],
        macBytes[4],
        macBytes[5]
    );
    return true;
}

// Status "STA MAC" must be WIFI_IF_STA, never SoftAP.
// P4: esp_read_mac(ESP_MAC_WIFI_STA) is NOT_SUPPORTED; use esp_wifi_get_mac (Hosted→C6).
static bool fillWifiStaMacText(char *staMacText, size_t staMacTextLen) {
    if (staMacText == nullptr || staMacTextLen < 18) {
        return false;
    }
    staMacText[0] = '\0';

    uint8_t macBytes[6] = {};
    if (esp_wifi_get_mac(WIFI_IF_STA, macBytes) == ESP_OK
        && formatMacBytes(macBytes, staMacText, staMacTextLen)) {
        return true;
    }

    memset(macBytes, 0, sizeof(macBytes));
    if (WiFi.macAddress(macBytes) != nullptr
        && formatMacBytes(macBytes, staMacText, staMacTextLen)) {
        return true;
    }

    memset(macBytes, 0, sizeof(macBytes));
    if (esp_read_mac(macBytes, ESP_MAC_WIFI_STA) == ESP_OK
        && formatMacBytes(macBytes, staMacText, staMacTextLen)) {
        return true;
    }
    return false;
}

static String hostGatewayStatusJson() {
    int zigbeeDevices = 0;
    int zigbeeOnline = 0;
    int mqttDevices = 0;
    int mqttOnline = 0;
    if (topicMap != nullptr) {
        int slotIndex = topicMap->nextUsedIndex(0);
        while (slotIndex >= 0) {
            DeviceTopicEntry *entry = topicMap->slotAt(slotIndex);
            if (entry != nullptr) {
                const bool deviceOnline = ZIGBEE_SPI_PROXY.isOnline(entry->ieee);
                if (clampDeviceTransport(entry->transport) == DeviceTransportMqtt) {
                    mqttDevices++;
                    if (deviceOnline) {
                        mqttOnline++;
                    }
                } else {
                    zigbeeDevices++;
                    if (deviceOnline) {
                        zigbeeOnline++;
                    }
                }
            }
            slotIndex = topicMap->nextUsedIndex(slotIndex + 1);
        }
    }
    const int registeredCount = zigbeeDevices + mqttDevices;
    const int onlineCount = zigbeeOnline + mqttOnline;
    const GlobalSettings *globalSettings = settingsManager != nullptr ? settingsManager->getSettings() : nullptr;
    const MqttServerType mqttServerType =
        globalSettings != nullptr ? globalSettings->mqtt.serverType : MqttServerTypeDisable;
    const char *mqttLocalStatus = "unused";
    const char *mqttStatus = "off";
    const bool mqttClientConnected = mqttClient != nullptr && mqttClient->isConnected();
    int mqttTopicCount = topicMap != nullptr ? topicMap->uniqueMqttTopicCount() : 0;
    int mqttConnectionCount = 0;
    int mqttInboundConnections = 0;
    const int mqttOutboundConnections = mqttClientConnected ? 1 : 0;
    if (mqttServerType == MqttServerTypeLocal) {
        if (mqttBroker != nullptr && mqttBroker->isListening()) {
            mqttLocalStatus = "listening";
            mqttStatus = "listening";
            mqttInboundConnections = mqttBroker->connectionCount();
            mqttConnectionCount = mqttInboundConnections;
            if (mqttClientConnected) {
                mqttConnectionCount++;
            }
        } else {
            mqttLocalStatus = "down";
            mqttStatus = "off";
        }
    } else if (mqttServerType == MqttServerTypeRemote) {
        mqttStatus = mqttClientConnected ? "connected" : "not connected";
        if (mqttClientConnected) {
            mqttConnectionCount = 1;
        }
    } else {
        mqttStatus = "off";
    }
    const int webActiveConnections = webConsole != nullptr ? webConsole->activeWebSocketCount() : 0;
    int totalInboundConnections = 0;
    int totalOutboundConnections = 0;
    countLwipTcpConnections(&totalInboundConnections, &totalOutboundConnections);
    const uint32_t mqttPacketsRx = mqttClient != nullptr ? mqttClient->packetsReceived() : 0;
    const uint32_t mqttPacketsTx = mqttClient != nullptr ? mqttClient->packetsSent() : 0;

    const char *wifiModeText = "AP";
    wifi_mode_t radioMode = WiFi.getMode();
    if (radioMode == WIFI_AP_STA) {
        wifiModeText = "AP+STA";
    } else if (radioMode == WIFI_STA) {
        wifiModeText = "STA";
    } else if (radioMode == WIFI_AP) {
        wifiModeText = "AP";
    }
    const char *wifiBssid = globalSettings != nullptr ? globalSettings->wifi.bssid : "";
    const bool staHasRssi = wifiController != nullptr && wifiController->isStaConnected();

    String json = "{\"devices\":";
    json += String(registeredCount);
    json += ",\"online\":";
    json += String(onlineCount);
    json += ",\"zigbeeDevices\":";
    json += String(zigbeeDevices);
    json += ",\"zigbeeOnline\":";
    json += String(zigbeeOnline);
    json += ",\"mqttDevices\":";
    json += String(mqttDevices);
    json += ",\"mqttOnline\":";
    json += String(mqttOnline);
    json += ",\"packetsRx\":";
    json += String((unsigned long)ZIGBEE_SPI_PROXY.packetsReceived());
    json += ",\"packetsTx\":";
    json += String((unsigned long)ZIGBEE_SPI_PROXY.packetsSent());
    json += ",\"spiZigbeePacketsRx\":";
    json += String((unsigned long)INTER_CHIP_HOST.spiZigbeePacketsReceived());
    const uint32_t spiSpeedHz =
        settingsManager != nullptr ? settingsManager->spiSpeedHz() : (uint32_t)DEFAULT_SPI_SPEED_HZ;
    const uint32_t rfUpdateSpiSpeedHz = settingsManager != nullptr
        ? settingsManager->rfUpdateSpiSpeedHz()
        : (uint32_t)DEFAULT_RF_UPDATE_SPI_SPEED_HZ;
    json += ",\"spiSpeedHz\":";
    json += String((unsigned long)spiSpeedHz);
    json += ",\"rfUpdateSpiSpeedHz\":";
    json += String((unsigned long)rfUpdateSpiSpeedHz);
    json += ",\"mqttPacketsRx\":";
    json += String((unsigned long)mqttPacketsRx);
    json += ",\"mqttPacketsTx\":";
    json += String((unsigned long)mqttPacketsTx);
    {
        uint32_t extenderPacketsTx = 0;
        uint32_t extenderPacketsRx = 0;
        if (interconnectStore != nullptr) {
            if (interconnectStore->settings().role == InterconnectRoleMain) {
                for (int peerIndex = 0; peerIndex < INTERCONNECT_MAX_REPEATERS; peerIndex++) {
                    const InterconnectPeer *peer = interconnectStore->peerAt(peerIndex);
                    if (peer == nullptr || !peer->used) {
                        continue;
                    }
                    extenderPacketsTx += peer->packetsOut;
                    extenderPacketsRx += peer->packetsIn;
                }
            } else if (interconnectStore->settings().role == InterconnectRoleExtender) {
                extenderPacketsTx = interconnectStore->settings().mainPacketsOut;
                extenderPacketsRx = interconnectStore->settings().mainPacketsIn;
            }
        }
        json += ",\"extenderPacketsTx\":";
        json += String((unsigned long)extenderPacketsTx);
        json += ",\"extenderPacketsRx\":";
        json += String((unsigned long)extenderPacketsRx);
        // Legacy key names kept for consoles loaded before the rename.
        json += ",\"repeaterPacketsTx\":";
        json += String((unsigned long)extenderPacketsTx);
        json += ",\"repeaterPacketsRx\":";
        json += String((unsigned long)extenderPacketsRx);
    }
    json += ",\"version\":\"";
    json += FIRMWARE_VERSION;
    json += "\",\"masterVersion\":\"";
    json += FIRMWARE_VERSION;
    json += "\",\"slaveVersion\":\"";
    json += INTER_CHIP_HOST.slaveFirmwareVersion();
    json += "\",\"pairingActive\":";
    json += (ZIGBEE_SPI_PROXY.pairingActive() || extenderSearchActiveNow()) ? "true" : "false";
    json += ",\"onlineSec\":";
    json += String((unsigned long)(millis() / 1000UL));
    json += ",\"routerDateTime\":\"";
    {
        time_t now = time(nullptr);
        struct tm timeInfo;
        if (now > 1700000000 && localtime_r(&now, &timeInfo) != nullptr) {
            char routerDateTime[24];
            snprintf(
                routerDateTime,
                sizeof(routerDateTime),
                "%02d-%02d-%04d %02d:%02d:%02d",
                timeInfo.tm_mday,
                timeInfo.tm_mon + 1,
                timeInfo.tm_year + 1900,
                timeInfo.tm_hour,
                timeInfo.tm_min,
                timeInfo.tm_sec
            );
            json += routerDateTime;
        }
    }
    json += "\",\"mqttServerType\":\"";
    json += mqttServerTypeName(mqttServerType);
    json += "\",\"mqttStatus\":\"";
    json += mqttStatus;
    json += "\",\"mqttLocalStatus\":\"";
    json += mqttLocalStatus;
    json += "\",\"mqttTopicCount\":";
    json += String(mqttTopicCount);
    json += ",\"mqttConnectionCount\":";
    json += String(mqttConnectionCount);
    json += ",\"webActiveConnections\":";
    json += String(webActiveConnections);
    json += ",\"mqttInboundConnections\":";
    json += String(mqttInboundConnections);
    json += ",\"mqttOutboundConnections\":";
    json += String(mqttOutboundConnections);
    json += ",\"totalInboundConnections\":";
    json += String(totalInboundConnections);
    json += ",\"totalOutboundConnections\":";
    json += String(totalOutboundConnections);
    json += ",\"wifiMode\":\"";
    json += wifiModeText;
    json += "\",\"wifiBssid\":\"";
    appendJsonEscaped(json, wifiBssid, 64);
    json += "\",\"wifiStaMac\":\"";
    {
        char staMacText[18] = {};
        fillWifiStaMacText(staMacText, sizeof(staMacText));
        appendJsonEscaped(json, staMacText, sizeof(staMacText));
    }
    json += "\",\"wifiRssiDbm\":";
    if (staHasRssi) {
        json += String((int)WiFi.RSSI());
    } else {
        json += "null";
    }
    const size_t heapTotal = ESP.getHeapSize();
    // Live free heap at poll time. With email configured, the first account
    // check usually already ran after hostPreparationLatched, so this is
    // typically post-check (TLS may have left some lasting heap cost).
    const size_t heapFree = ESP.getFreeHeap();
    json += ",\"heapFreeKb\":";
    json += String((unsigned long)((heapFree + 512) / 1024));
    json += ",\"heapFreePercent\":";
    json += heapTotal > 0 ? String((unsigned long)((heapFree * 100UL) / heapTotal)) : String("0");
    const bool havePsram = psramFound();
    const size_t psramTotal = havePsram ? ESP.getPsramSize() : 0;
    const size_t psramFree = havePsram ? ESP.getFreePsram() : 0;
    json += ",\"psramPresent\":";
    json += havePsram ? "true" : "false";
    json += ",\"psramFreeKb\":";
    json += String((unsigned long)((psramFree + 512) / 1024));
    json += ",\"psramFreePercent\":";
    json += psramTotal > 0 ? String((unsigned long)((psramFree * 100UL) / psramTotal)) : String("0");
    json += ",\"hostCpu0Percent\":";
    if (hostCpuUsageSampler.cpu0Ready()) {
        json += String((unsigned)hostCpuUsageSampler.cpu0Percent());
    } else {
        json += "null";
    }
    json += ",\"hostCpu1Percent\":";
    if (hostCpuUsageSampler.cpu1Ready()) {
        json += String((unsigned)hostCpuUsageSampler.cpu1Percent());
    } else {
        json += "null";
    }
    json += ",\"emailStatus\":\"";
    json += emailSender != nullptr ? emailSender->accountStatusText() : "not configured";
    json += "\",\"emailLastCheckAgeSec\":";
    if (emailSender != nullptr && emailSender->hasAccountCheckResult()) {
        json += String((unsigned long)emailSender->secondsSinceLastCheck());
    } else {
        json += "null";
    }
    json += ",\"emailSent\":";
    json += String((unsigned long)(emailSender != nullptr ? emailSender->emailsSent() : 0));
    json += ",\"emailQueue\":";
    json += String((unsigned long)(emailSender != nullptr ? emailSender->emailsInQueue() : 0));
    json += ",\"actionQueue\":";
    json += String((unsigned long)actionCommandQueue.busyCount());
    {
        const HistoryStoreStats historyStats = historyStore.stats();
        json += ",\"historyEntries\":";
        json += String((unsigned)historyStats.entriesCount);
        json += ",\"historyPages\":";
        json += String((unsigned)historyStats.pagesUsed);
        json += ",\"historyPagesTotal\":";
        json += String((unsigned)historyStats.pagesTotal);
        json += ",\"historyPsramKiB\":";
        json += String((unsigned long)historyStats.slabUsedKiB);
        json += ",\"historyValuesStored\":";
        json += String((unsigned long)historyStats.valuesStored);
        if (historyStore.persistOnSd()) {
            json += ",\"historySdSecondsToSave\":";
            json += String((unsigned long)historyStore.sdSecondsToSave());
            json += ",\"historySdSizeKiB\":";
            json += String((unsigned long)sdCardStorage.historySnapshotKiB());
        } else {
            json += ",\"historySdSecondsToSave\":null";
            json += ",\"historySdSizeKiB\":null";
        }
        if (historyStore.persistOnFlash()) {
            json += ",\"historyFlashSecondsToSave\":";
            json += String((unsigned long)historyStore.flashSecondsToSave());
            json += ",\"historyFlashSizeKiB\":";
            json += String((unsigned long)historyStore.flashSnapshotKiB());
        } else {
            json += ",\"historyFlashSecondsToSave\":null";
            json += ",\"historyFlashSizeKiB\":null";
        }
    }
#if defined(BOARD_HOST_P4)
    json += ",\"sdStatus\":\"";
    json += sdCardStorage.statusText();
    json += "\",\"sdCapacityMb\":";
    if (sdCardStorage.status() == SdCardStatusReady) {
        json += String((unsigned long)sdCardStorage.capacityMb());
    } else {
        json += "null";
    }
    json += ",\"sdFreeMb\":";
    if (sdCardStorage.status() == SdCardStatusReady) {
        json += String((unsigned long)sdCardStorage.freeMb());
    } else {
        json += "null";
    }
    json += ",\"sdUserDataKb\":";
    if (sdCardStorage.status() == SdCardStatusReady) {
        json += String((unsigned long)sdCardStorage.userDataKiB());
    } else {
        json += "null";
    }
#endif
    {
        const size_t fsTotal = LittleFS.totalBytes();
        const size_t fsUsed = LittleFS.usedBytes();
        const size_t fsFree = fsTotal > fsUsed ? (fsTotal - fsUsed) : 0;
        const size_t fsConfig = littleFsConfigSizeBytes();
        const size_t fsScene = littleFsDirSizeBytes(SCENE_BAKES_DIR);
        json += ",\"fsTotalKb\":";
        json += String((unsigned long)((fsTotal + 512) / 1024));
        json += ",\"fsFreeKb\":";
        json += String((unsigned long)((fsFree + 512) / 1024));
        json += ",\"fsConfigKb\":";
        json += String((unsigned long)((fsConfig + 512) / 1024));
        json += ",\"fsSceneKb\":";
        json += String((unsigned long)((fsScene + 512) / 1024));
    }
    json += ",\"interconnect\":";
    if (interconnectStore != nullptr && topicMap != nullptr) {
        interconnectStore->refreshDeviceCounts(topicMap);
    }
    if (routerInterconnect != nullptr) {
        PsramJsonBuffer interconnectJson = routerInterconnect->statusJson();
        if (interconnectJson.ok()) {
            json += interconnectJson.c_str();
        } else {
            json += "null";
        }
    } else if (interconnectStore != nullptr) {
        PsramJsonBuffer interconnectJson = interconnectStore->statusJson(0);
        if (interconnectJson.ok()) {
            json += interconnectJson.c_str();
        } else {
            json += "null";
        }
    } else {
        json += "null";
    }
    json += "}";
    return json;
}
#endif

static bool onDeviceUpserted(const DeviceTopicEntry *entry) {
    if (mqttClient != nullptr) {
        mqttClient->subscribeDeviceCommands();
    }
    persistHostDeviceList();
#if defined(BOARD_ROLE_HOST)
    if (historyStore.available()) {
        historyStore.syncSeriesFromDevices(topicMap);
    }
#endif
    return ZIGBEE_SPI_PROXY.enqueueDeviceUpsert(entry);
}

static bool onDeviceRemoved(const uint8_t ieee[8], uint8_t transport) {
    if (mqttClient != nullptr) {
        mqttClient->subscribeDeviceCommands();
    }
    persistHostDeviceList();
    if (transport == DeviceTransportMqtt) {
        ZIGBEE_SPI_PROXY.forgetDeviceTelemetry(ieee);
        return true;
    }
    return ZIGBEE_SPI_PROXY.enqueueDeviceDelete(ieee);
}

static bool onDevicesRestored(const uint8_t (*removedIeees)[8], int removedCount) {
    if (mqttClient != nullptr) {
        mqttClient->subscribeDeviceCommands();
    }
    persistHostDeviceList();
    ZIGBEE_SPI_PROXY.queueDeletedIeeesAndPushAll(removedIeees, removedCount);
    return true;
}

static bool onUsersRestored(const char (*removedNames)[USER_NAME_MAX], int removedCount) {
    ZIGBEE_SPI_PROXY.queueDeletedUserNamesAndPushAll(removedNames, removedCount);
    return true;
}

static void onHostUserChanged(UserChangeKind kind, const UserRecord *user) {
    if (user == nullptr) {
        return;
    }
    if (kind == UserChangeDelete) {
        ZIGBEE_SPI_PROXY.enqueueUserDelete(user->userName);
        return;
    }
    ZIGBEE_SPI_PROXY.enqueueUserUpsert(user);
}

#if defined(BOARD_ROLE_SLAVE)
static void onSlaveUserSync(uint8_t flags, const UserRecord *user) {
    if ((flags & SPI_USER_SYNC_RESET) != 0) {
        LOGGER.warning("Host cannot replace the full user store");
        return;
    }
    if (userStore == nullptr) {
        return;
    }
    if ((flags & SPI_USER_SYNC_DELETE) != 0 && user != nullptr) {
        if (userStore->userCount() <= 1) {
            LOGGER.warning("Refusing to delete the last slave user");
            return;
        }
        userStore->removeByName(user->userName, true);
        return;
    }
    if ((flags & SPI_USER_SYNC_ENTRY) != 0 && user != nullptr) {
        userStore->upsertFromRecord(user, true);
    }
}
#endif

static void runDeviceRegistryFixtures() {
    LOGGER.info(
        "Settings v5 main " + String((int)sizeof(GlobalSettings))
        + " reserved@ " + String((int)offsetof(GlobalSettings, reserved))
        + " slots " + String(DEVICE_MAP_SLOTS)
    );
    if (sizeof(GlobalSettings) > 4096 || (offsetof(GlobalSettings, reserved) % 128u) != 0
        || DEVICE_MAP_SLOTS != 128) {
        LOGGER.error("Settings layout fixture failed");
    } else {
        LOGGER.info("Settings layout fixture ok");
    }

    if (!settingsManager->mainEqualsCommitted()) {
        LOGGER.error("Main snapshot fixture failed");
    } else {
        LOGGER.info("Main snapshot fixture ok");
    }

    PsramJsonBuffer savedDeviceList;
    if (topicMap != nullptr) {
        savedDeviceList = topicMap->listStoreJson();
    } else {
        savedDeviceList += "[]";
    }

    if (foundDevices == nullptr || topicMap == nullptr) {
        return;
    }

    if (zigbeeDeviceTypeFromHaDeviceId(0x0051) != ZigbeeDeviceTypeOnOff
        || zigbeeDeviceTypeFromHaDeviceId(0x0100) != ZigbeeDeviceTypeOnOff
        || zigbeeDeviceTypeFromHaDeviceId(0x0302)
            != zigbeeDeviceTypeFromCluster(kZigbeeClusterTemperature)
        || zigbeeDeviceTypeFromHaDeviceId(0x0402) != ZigbeeDeviceTypeIasZone
        || zigbeeDeviceTypeFromHaDeviceId(0x0202) != ZigbeeDeviceTypeWindowCovering
        || zigbeeDeviceTypeFromHaDeviceId(0x0008) != ZigbeeDeviceTypeUnknown
        || zigbeeDeviceTypeFromHaDeviceId(0x0101) != zigbeeDeviceTypeFromCluster(0x0008)
        || zigbeeDeviceTypeFromHaDeviceId(0x0301) != zigbeeDeviceTypeFromCluster(0x0201)
        || zigbeeDeviceTypeFromCluster(kZigbeeClusterPollControl) != ZigbeeDeviceTypeUnknown
        || zigbeeDeviceTypeFromCluster(kZigbeeClusterWindowCovering) != ZigbeeDeviceTypeWindowCovering
        || zigbeeDeviceTypeFromAttrMessage("Window covering cl=0x0102,attr=0x0008,val=0x0")
            != ZigbeeDeviceTypeWindowCovering
        || strcmp(zigbeeClusterName(kZigbeeClusterPowerConfig), "Power configuration") != 0
        || strcmp(zigbeeClusterName(kZigbeeClusterIasZone), "IAS Zone") != 0
        || zigbeeBatteryPercentageFromRemaining(0x86) != 67
        || zigbeeWindowCoveringPositionPercent(0x64) != 100
        || zigbeeWindowCoveringPositionPercent(0x80) != 100
        || strcmp(zigbeeWindowCoveringMoveName(kZigbeeWindowCoveringMoveDown), "DOWN") != 0
        || strcmp(zigbeeWindowCoveringMoveName(kZigbeeWindowCoveringMoveStopped), "STOPPED") != 0
        || strcmp(zigbeeWindowCoveringMoveName(kZigbeeWindowCoveringMoveUp), "UP") != 0
        || ![&]() {
            char coveringStatus[32];
            zigbeeWindowCoveringFormatMoveStatus(
                coveringStatus,
                sizeof(coveringStatus),
                kZigbeeWindowCoveringMoveDown
            );
            if (strcmp(coveringStatus, "DOWN") != 0) {
                return false;
            }
            zigbeeWindowCoveringFormatMoveStatus(
                coveringStatus,
                sizeof(coveringStatus),
                kZigbeeWindowCoveringMoveStopped
            );
            if (strcmp(coveringStatus, "STOPPED") != 0) {
                return false;
            }
            zigbeeWindowCoveringFormatPosition(coveringStatus, sizeof(coveringStatus), 42);
            return strcmp(coveringStatus, "42") == 0;
        }()
        || !zigbeeJoinShouldEmit(kZigbeeDeviceTypeNeverEmitted, ZigbeeDeviceTypeUnknown)
        || !zigbeeJoinShouldEmit(ZigbeeDeviceTypeUnknown, ZigbeeDeviceTypeOnOff)
        || zigbeeJoinShouldEmit(ZigbeeDeviceTypeOnOff, ZigbeeDeviceTypeOnOff)) {
        LOGGER.error("Device type classifier fixture failed");
    } else {
        LOGGER.info("Device type classifier fixture ok");
    }

    if (deviceManufacturerFromJoinString("_TZ3000_wn65ixz9") != DeviceManufacturerTuya
        || deviceManufacturerFromJoinString("LUMI") != DeviceManufacturerAqara
        || deviceManufacturerFromJoinString("AcmeWidgets") != DeviceManufacturerUnknown
        || strcmp(deviceManufacturerJsonId(DeviceManufacturerPhilipsHue), "philipsHue") != 0
        || deviceManufacturerFromJoinString("LEDVANCE") != DeviceManufacturerLedvance
        || deviceManufacturerFromJoinString("OSRAM") != DeviceManufacturerLedvance
        || deviceManufacturerFromJoinString("innr") != DeviceManufacturerInnr
        || deviceManufacturerFromJoinString("GLEDOPTO") != DeviceManufacturerGledopto
        || deviceManufacturerFromJoinString("sengled") != DeviceManufacturerSengled
        || deviceManufacturerFromJoinString("Third Reality") != DeviceManufacturerThirdReality
        || deviceManufacturerFromJoinString("Heiman") != DeviceManufacturerHeiman
        || deviceManufacturerFromJoinString("Legrand") != DeviceManufacturerLegrand
        || deviceManufacturerFromJoinString("Schneider Electric") != DeviceManufacturerSchneider
        || deviceManufacturerFromJoinString("Namron") != DeviceManufacturerNamron
        || deviceManufacturerFromJoinString("Develco") != DeviceManufacturerDevelco
        || deviceManufacturerFromJoinString("Zbeacon") != DeviceManufacturerZbeacon
        || deviceConfigListFor(DeviceManufacturerInnr, ZigbeeDeviceTypeOnOff, nullptr) == 0
        || deviceConfigListFor(DeviceManufacturerDevelco, ZigbeeDeviceTypeOnOff, nullptr) == 0
        || deviceConfigListFor(DeviceManufacturerPhilipsHue, 11 /* levelControl */, nullptr) == 0
        || deviceConfigListFor(DeviceManufacturerIkea, 40 /* colorControl */, nullptr) == 0
        || deviceConfigListFor(DeviceManufacturerNamron, 36 /* thermostat */, nullptr) == 0
        || deviceConfigListFor(DeviceManufacturerHeiman, ZigbeeDeviceTypeIasZone, nullptr) == 0
        || deviceConfigListFor(DeviceManufacturerSonoff, ZigbeeDeviceTypeOnOff, nullptr) < 2) {
        LOGGER.error("Device manufacturer mapper fixture failed");
    } else {
        LOGGER.info("Device manufacturer mapper fixture ok");
    }

    {
        const DeviceConfigAttr *tuyaFirst = nullptr;
        const DeviceConfigAttr *unknownFirst = nullptr;
        const size_t tuyaCount =
            deviceConfigListFor(DeviceManufacturerTuya, ZigbeeDeviceTypeOnOff, &tuyaFirst);
        const size_t unknownCount =
            deviceConfigListFor(DeviceManufacturerUnknown, ZigbeeDeviceTypeOnOff, &unknownFirst);
        const DeviceConfigAttr *coverMatched[kDeviceConfigMatchMax];
        const size_t coverCount = deviceConfigCollectFor(
            DeviceManufacturerTuya,
            ZigbeeDeviceTypeWindowCovering,
            "TS130F",
            coverMatched,
            kDeviceConfigMatchMax
        );
        if (tuyaCount == 0 || tuyaFirst == nullptr || unknownCount != 0
            || deviceConfigCatalogHasForbiddenRuntimeIds()
            || deviceHasConfigurableAttrs(DeviceTransportMqtt, DeviceManufacturerTuya, ZigbeeDeviceTypeOnOff)
            || !deviceHasConfigurableAttrs(
                   DeviceTransportZigbee,
                   DeviceManufacturerTuya,
                   ZigbeeDeviceTypeOnOff
               )
            || !deviceHasConfigurableAttrs(
                   DeviceTransportZigbee,
                   DeviceManufacturerTuya,
                   ZigbeeDeviceTypeWindowCovering,
                   "TS130F"
               )
            || coverCount < 4
            || !deviceHasConfigurableAttrs(
                   DeviceTransportZigbee,
                   DeviceManufacturerAqara,
                   ZigbeeDeviceTypeOnOff
               )
            || !deviceHasConfigurableAttrs(
                   DeviceTransportZigbee,
                   DeviceManufacturerLedvance,
                   11
               )) {
            LOGGER.error("Device config catalog fixture failed");
        } else {
            LOGGER.info("Device config catalog fixture ok");
        }
    }

    if (topicMap != nullptr) {
        uint8_t manufIeee[8];
        memset(manufIeee, 0xAB, sizeof(manufIeee));
        DeviceTopicEntry *manufEntry = topicMap->upsert(
            manufIeee,
            "ManufFixture",
            "",
            "",
            "",
            1
        );
        if (manufEntry != nullptr) {
            manufEntry->manufacturer = DeviceManufacturerTuya;
            manufEntry->zigbeeType = ZigbeeDeviceTypeOnOff;
            manufEntry->transport = DeviceTransportZigbee;
            const PsramJsonBuffer manufJson = topicMap->entryJson(manufIeee, nullptr, nullptr, nullptr);
            topicMap->removeByIeee(manufIeee);
            if (strstr(manufJson.c_str(), "\"manufacturer\":\"tuya\"") == nullptr
                || strstr(manufJson.c_str(), "\"configurable\":true") == nullptr) {
                LOGGER.error("Device manufacturer persist fixture failed");
            } else {
                String wrapped = "[";
                wrapped += manufJson.c_str();
                wrapped += "]";
                DeviceTopicMap reloadMap;
                reloadMap.replaceFromJson(wrapped);
                const DeviceTopicEntry *reloaded = reloadMap.findByIeee(manufIeee);
                if (reloaded == nullptr || reloaded->manufacturer != DeviceManufacturerTuya) {
                    LOGGER.error("Device manufacturer reload fixture failed");
                } else {
                    LOGGER.info("Device manufacturer persist fixture ok");
                }
            }
        }
    }

    uint8_t packedJoin[SPI_DEVICE_JOIN_LEN];
    uint8_t packIeee[8];
    memset(packIeee, 0, sizeof(packIeee));
    packIeee[0] = 0xCC;
    if (!spiPackDeviceJoin(packedJoin, sizeof(packedJoin), packIeee, 0x1234, 1, "Acme", "Plug", ZigbeeDeviceTypeOnOff)
        || packedJoin[0] != 0xCC
        || packedJoin[SPI_DEVICE_JOIN_MANUFACTURER_OFFSET] != 'A'
        || packedJoin[SPI_DEVICE_JOIN_MODEL_OFFSET] != 'P'
        || packedJoin[SPI_DEVICE_JOIN_TYPE_OFFSET] != ZigbeeDeviceTypeOnOff
        || spiDeviceJoinType(packedJoin, SPI_DEVICE_JOIN_MIN_LEN) != ZigbeeDeviceTypeUnknown) {
        LOGGER.error("Device join pack fixture failed");
    } else {
        LOGGER.info("Device join pack fixture ok");
    }

    foundDevices->clear();
    foundDevices->setAcceptingJoins(false);
    SpiFrame joinFrame;
    memset(&joinFrame, 0, sizeof(joinFrame));
    joinFrame.cmd = SpiEvtDeviceJoin;
    joinFrame.length = SPI_DEVICE_JOIN_MIN_LEN;
    joinFrame.payload[0] = 0xAA;
    joinFrame.payload[SPI_DEVICE_JOIN_NWK_OFFSET] = 0x34;
    joinFrame.payload[SPI_DEVICE_JOIN_NWK_OFFSET + 1] = 0x12;
    joinFrame.payload[SPI_DEVICE_JOIN_ENDPOINT_OFFSET] = 1;
    strncpy((char *)joinFrame.payload + SPI_DEVICE_JOIN_MANUFACTURER_OFFSET, "Acme", 31);
    strncpy((char *)joinFrame.payload + SPI_DEVICE_JOIN_MODEL_OFFSET, "Plug", 31);
    foundDevices->noteJoin(joinFrame, topicMap);
    PsramJsonBuffer foundJson = foundDevices->listJson(topicMap);
    if (strcmp(foundJson.c_str(), "[]") != 0) {
        LOGGER.error("Found-join before search fixture failed");
    } else {
        LOGGER.info("Found-join before search fixture ok");
    }

    foundDevices->setAcceptingJoins(true);
    foundDevices->clear();
    foundDevices->noteJoin(joinFrame, topicMap);
    foundJson = foundDevices->listJson(topicMap);
    if (strstr(foundJson.c_str(), "AA") == nullptr || strstr(foundJson.c_str(), "\"type\":\"unknown\"") == nullptr) {
        LOGGER.error("Found-join fixture failed");
    } else {
        LOGGER.info("Found-join fixture ok");
    }

    foundDevices->clear();
    foundDevices->setAcceptingJoins(true);
    memcpy(joinFrame.payload, packedJoin, SPI_DEVICE_JOIN_LEN);
    joinFrame.length = SPI_DEVICE_JOIN_LEN;
    foundDevices->noteJoin(joinFrame, topicMap);
    foundJson = foundDevices->listJson(topicMap);
    if (strstr(foundJson.c_str(), "\"type\":\"onOff\"") == nullptr) {
        LOGGER.error("Found type JSON fixture failed");
    } else {
        LOGGER.info("Found type JSON fixture ok");
    }

    uint8_t registeredIeee[8];
    memset(registeredIeee, 0, sizeof(registeredIeee));
    registeredIeee[0] = 0xBB;
    DeviceTopicEntry *probe = topicMap->findByIeee(registeredIeee);
    const bool createdProbe = probe == nullptr;
    if (createdProbe) {
        probe = topicMap->upsert(registeredIeee, "fixture", "", "", "");
    }
    foundDevices->clear();
    joinFrame.payload[0] = 0xBB;
    joinFrame.length = SPI_DEVICE_JOIN_MIN_LEN;
    foundDevices->noteJoin(joinFrame, topicMap);
    foundJson = foundDevices->listJson(topicMap);
    if (strstr(foundJson.c_str(), "BB") != nullptr) {
        LOGGER.error("Registered join leaked into found list");
    } else {
        LOGGER.info("Registered join skipped found list");
    }

    if (probe != nullptr) {
        probe->zigbeeType = ZigbeeDeviceTypeUnknown;
    }
    uint8_t coveringIeee[8];
    memset(coveringIeee, 0, sizeof(coveringIeee));
    coveringIeee[0] = 0xDD;
    DeviceTopicEntry *coveringEntry = topicMap->upsert(coveringIeee, "cover-fixture", "", "", "");
    if (coveringEntry != nullptr) {
        coveringEntry->zigbeeType = ZigbeeDeviceTypeUnknown;
        spiPackDeviceJoin(
            joinFrame.payload,
            sizeof(joinFrame.payload),
            coveringIeee,
            0x2222,
            1,
            "Acme",
            "Shade",
            ZigbeeDeviceTypeWindowCovering
        );
        joinFrame.length = SPI_DEVICE_JOIN_LEN;
        const bool typeChanged = foundDevices->noteJoin(joinFrame, topicMap);
        foundJson = foundDevices->listJson(topicMap);
        if (typeChanged || coveringEntry->zigbeeType != ZigbeeDeviceTypeUnknown
            || strstr(foundJson.c_str(), "DD") != nullptr) {
            LOGGER.error("Registered type freeze fixture failed");
        } else {
            LOGGER.info("Registered type freeze fixture ok");
        }
        topicMap->removeByIeee(coveringIeee);
    }

    uint8_t persistIeee[8];
    memset(persistIeee, 0, sizeof(persistIeee));
    persistIeee[0] = 0xEE;
    DeviceTopicEntry *persistEntry = topicMap->upsert(persistIeee, "type-fixture", "", "", "");
    if (persistEntry != nullptr) {
        persistEntry->zigbeeType = ZigbeeDeviceTypeOnOff;
        PsramJsonBuffer storedJson = topicMap->listJson();
        const uint8_t storedType = persistEntry->zigbeeType;
        persistEntry->zigbeeType = storedType != ZigbeeDeviceTypeUnknown
            ? storedType
            : ZigbeeDeviceTypeIasZone;
        if (persistEntry->zigbeeType != ZigbeeDeviceTypeOnOff || strstr(storedJson.c_str(), "\"type\":\"onOff\"") == nullptr) {
            LOGGER.error("Device type persist fixture failed");
        } else {
            LOGGER.info("Device type persist fixture ok");
        }
        topicMap->replaceFromJson(
            "[{\"ieee\":\"00:00:00:00:00:00:00:EE\",\"name\":\"cover\",\"state\":\"z2m/cover/state\",\"type\":\"windowCovering\"}]"
        );
        DeviceTopicEntry *reloadedEntry = topicMap->findByIeee(persistIeee);
        if (reloadedEntry == nullptr || reloadedEntry->zigbeeType != ZigbeeDeviceTypeWindowCovering) {
            LOGGER.error("Window covering type JSON fixture failed");
        } else {
            LOGGER.info("Window covering type JSON fixture ok");
        }
        topicMap->replaceFromJson("[{\"ieee\":\"00:00:00:00:00:00:00:EE\",\"name\":\"legacy\"}]");
        DeviceTopicEntry *legacyEntry = topicMap->findByIeee(persistIeee);
        if (legacyEntry == nullptr || legacyEntry->zigbeeType != ZigbeeDeviceTypeUnknown) {
            LOGGER.error("Missing type JSON fixture failed");
        } else {
            LOGGER.info("Missing type JSON fixture ok");
        }
        topicMap->removeByIeee(persistIeee);
    }

    uint8_t syncIeee[8] = {0xAB, 0, 0, 0, 0, 0, 0, 0};
    DeviceTopicEntry *syncSource = topicMap->upsert(syncIeee, "sync-type", "", "", "");
    if (syncSource != nullptr) {
        syncSource->zigbeeType = ZigbeeDeviceTypeIasZone;
    }
    if (syncSource != nullptr) {
        syncSource->shortAddr = 0xA369;
    }
    uint8_t syncPacked[DeviceTopicMap::kDeviceSyncEntryLenWithNwk];
    const size_t syncPackedLen = DeviceTopicMap::packSyncPayload(
        syncPacked,
        sizeof(syncPacked),
        SPI_DEVICE_SYNC_ENTRY,
        syncSource
    );
    DeviceTopicEntry syncUnpacked{};
    uint8_t syncFlags = 0;
    uint8_t syncLegacy[SPI_DEVICE_SYNC_ENTRY_LEN];
    const size_t syncLegacyLen = DeviceTopicMap::packSyncPayload(
        syncLegacy,
        sizeof(syncLegacy),
        SPI_DEVICE_SYNC_ENTRY,
        syncSource
    );
    DeviceTopicEntry syncLegacyUnpacked{};
    uint8_t syncLegacyFlags = 0;
    if (syncSource == nullptr
        || syncPackedLen != DeviceTopicMap::kDeviceSyncEntryLenWithNwk
        || !DeviceTopicMap::unpackSyncPayload(syncPacked, (uint16_t)syncPackedLen, &syncFlags, &syncUnpacked)
        || syncUnpacked.zigbeeType != ZigbeeDeviceTypeIasZone
        || syncUnpacked.shortAddr != 0xA369
        || syncLegacyLen != SPI_DEVICE_SYNC_ENTRY_LEN
        || !DeviceTopicMap::unpackSyncPayload(
               syncLegacy,
               (uint16_t)syncLegacyLen,
               &syncLegacyFlags,
               &syncLegacyUnpacked
           )
        || syncLegacyUnpacked.shortAddr != 0) {
        LOGGER.error("Device type SPI sync fixture failed");
    } else {
        LOGGER.info("Device type SPI sync fixture ok");
    }
    DeviceTopicMap::clearEntryStrings(&syncLegacyUnpacked);
    DeviceTopicMap::clearEntryStrings(&syncUnpacked);
    if (syncSource != nullptr) {
        topicMap->removeByIeee(syncSource->ieee);
    }

    if (createdProbe && probe != nullptr) {
        topicMap->removeByIeee(probe->ieee);
    }
    foundDevices->setAcceptingJoins(false);
    foundDevices->clear();
    topicMap->replaceFromJson(savedDeviceList.c_str());

    LOGGER.info("Device map cap " + String(DEVICE_MAP_SLOTS) + " (overflow rejected)");
}

static void maybeStartNtp();

static void onWiFiArduinoEvent(arduino_event_id_t event, arduino_event_info_t info) {
    (void)info;
    if (event == ARDUINO_EVENT_WIFI_AP_START) {
        LOGGER.info("WiFi AP start");
        return;
    }
    if (event == ARDUINO_EVENT_WIFI_AP_STOP) {
        LOGGER.warning("WiFi AP stop");
        return;
    }
    if (event == ARDUINO_EVENT_WIFI_AP_STACONNECTED) {
        LOGGER.info("WiFi AP client joined");
        return;
    }
    if (event == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED) {
        LOGGER.info("WiFi AP client left");
        return;
    }
    if (wifiController == nullptr) {
        return;
    }
    if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED || event == ARDUINO_EVENT_WIFI_STA_LOST_IP) {
        wifiController->notifyStaDisconnected();
        return;
    }
    if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
        wifiController->notifyStaGotIp();
        maybeStartNtp();
    }
}

static void applyNtpTimeZoneFromSettings() {
    const long offsetSec = settingsManager != nullptr
        ? (long)settingsManager->timeZoneUtcOffsetMin() * 60L
        : 0L;
    // Sets local TZ immediately; SNTP syncs when STA has connectivity.
    configTime(offsetSec, 0, "pool.ntp.org", "time.nist.gov");
}

static void maybeStartNtp() {
    if (ntpStarted || wifiController == nullptr || !wifiController->isStaConnected()) {
        return;
    }
    applyNtpTimeZoneFromSettings();
    ntpStarted = true;
    LOGGER.info("NTP started");
}

#if defined(BOARD_ROLE_SLAVE)
static void onSlaveRebindResult(const uint8_t ieee[8], uint8_t outcome);
static void onSlaveRebindDevice(const uint8_t ieee[8]);

static void startZigbeeOnOwnTask(uint8_t channel, uint8_t permitJoinSec) {
    struct StartArgs {
        uint8_t channel;
        uint8_t permitJoinSec;
    };
    StartArgs *args = new StartArgs{channel, permitJoinSec};
    const BaseType_t created = xTaskCreate(
        [](void *context) {
            StartArgs *startArgs = static_cast<StartArgs *>(context);
            INTER_CHIP_SLAVE.setPumpPaused(true);
            vTaskDelay(pdMS_TO_TICKS(40));
            bool started = false;
            if (zigbeeCoordinator != nullptr) {
                started = zigbeeCoordinator->begin(startArgs->channel, startArgs->permitJoinSec);
            }
            if (!started) {
                LOGGER.error("Zigbee start failed — check ZCZR partition / erase flash");
                INTER_CHIP_SLAVE.setZigbeeStarted(false);
                slaveZigbeeStarting = false;
            } else {
                slaveZigbeeStarted = true;
                slaveZigbeeStarting = false;
                slaveZigbeeStartDeadlineMs = 0;
                INTER_CHIP_SLAVE.setZigbeeStarted(true);
            }
            INTER_CHIP_SLAVE.resumeAfterRadioPause();
            delete startArgs;
            vTaskDelete(nullptr);
        },
        "zbStart",
        16384,
        args,
        1,
        nullptr
    );
    if (created != pdPASS) {
        delete args;
        slaveZigbeeStarting = false;
        LOGGER.error("Zigbee start task failed");
        INTER_CHIP_SLAVE.setPumpPaused(false);
    }
}

static void createSlaveCoordinator() {
    if (zigbeeCoordinator != nullptr) {
        return;
    }
    zigbeeCoordinator = new ZigbeeCoordinator();
    zigbeeCoordinator->setRegistryChangedHandler(nullptr);
    zigbeeCoordinator->setJoinClosedHandler(
        []() { INTER_CHIP_SLAVE.enqueueJoinClosed(); }
    );
    zigbeeCoordinator->setRebindResultHandler(onSlaveRebindResult);
    zigbeeCoordinator->setDeviceBoundHandler(
        [](const BoundZigbeeDevice *device) {
            if (device == nullptr) {
                return;
            }
            INTER_CHIP_SLAVE.enqueueDeviceJoin(
                device->ieee,
                device->shortAddr,
                device->endpoint,
                device->manufacturer,
                device->model,
                device->zigbeeType
            );
        }
    );
    zigbeeCoordinator->setLightStateHandler(
        [](const char *message, const uint8_t ieee[8], uint8_t endpoint, uint16_t shortAddr, int8_t rssiDbm) {
            INTER_CHIP_SLAVE.enqueueAttrReport(message, ieee, endpoint, shortAddr, rssiDbm);
        }
    );
    zigbeeCoordinator->attachLibraryCallbacks(
        [](bool on, uint8_t endpoint, esp_zb_zcl_addr_t source) {
            if (zigbeeCoordinator != nullptr) {
                zigbeeCoordinator->handleLightStateWithSource(on, endpoint, source);
            }
        }
    );
    zigbeeCoordinator->setZigbeeLostHandler([](const char *reason) {
        INTER_CHIP_SLAVE.markZigbeeLost(reason);
    });
}

static void onSlaveSettings(uint8_t channel, uint8_t permitJoinSec, uint32_t unixSec) {
    (void)unixSec;
    createSlaveCoordinator();
    if (slaveZigbeeStarted || slaveZigbeeStarting) {
        LOGGER.info("Settings again; coordinator already started");
        return;
    }
    slaveZigbeeStarting = true;
    slaveZigbeeStartDeadlineMs = millis() + kSlaveZigbeeStartTimeoutMs;
    INTER_CHIP_SLAVE.setZigbeeStarted(false);
    startZigbeeOnOwnTask(channel, permitJoinSec);
}

static bool onSlavePermitJoin(uint8_t seconds) {
    if (zigbeeCoordinator == nullptr || !zigbeeCoordinator->isStarted()) {
        return false;
    }
    if (seconds == 0) {
        return zigbeeCoordinator->closeJoin();
    }
    return zigbeeCoordinator->permitJoin(seconds);
}

static void onSlaveRebindDevice(const uint8_t ieee[8]) {
    if (zigbeeCoordinator == nullptr) {
        INTER_CHIP_SLAVE.enqueueRebindResult(ieee, SPI_REBIND_OUTCOME_FAILED);
        return;
    }
    zigbeeCoordinator->startRebind(ieee);
}

static void onSlaveRebindResult(const uint8_t ieee[8], uint8_t outcome) {
    INTER_CHIP_SLAVE.enqueueRebindResult(ieee, outcome);
}

static void onSlaveDeviceSync(uint8_t flags, const DeviceTopicEntry *entry) {
    DeviceTopicMap *storeMap = deviceStore != nullptr ? deviceStore->deviceMap() : nullptr;
    if ((flags & SPI_DEVICE_SYNC_RESET) != 0) {
        // Empty authoritative list (Extender): clear leftovers and stay not-ready so
        // bidirectional radio works with no device list (propose: no known-list on Extender).
        if (zigbeeCoordinator != nullptr) {
            zigbeeCoordinator->clearRegisteredDevices();
        } else if (storeMap != nullptr) {
            storeMap->clearAll();
        }
        LOGGER.info("Device registry cleared (not ready; no device list)");
        return;
    }
    if ((flags & SPI_DEVICE_SYNC_DELETE) != 0 && entry != nullptr) {
        if (zigbeeCoordinator != nullptr) {
            zigbeeCoordinator->removeRegisteredDevice(entry->ieee);
        } else if (storeMap != nullptr) {
            storeMap->removeByIeee(entry->ieee);
        }
    } else if ((flags & SPI_DEVICE_SYNC_ENTRY) != 0 && entry != nullptr) {
        if (zigbeeCoordinator != nullptr) {
            zigbeeCoordinator->upsertRegisteredDevice(entry);
        } else if (storeMap != nullptr) {
            storeMap->upsertFromEntry(entry, false);
        }
    }
    if (zigbeeCoordinator != nullptr) {
        zigbeeCoordinator->markRegistryReady();
    }
}

static void onSlaveOnOff(const uint8_t ieee[8], const char *command, uint8_t endpoint) {
    if (zigbeeCoordinator == nullptr) {
        return;
    }
    zigbeeCoordinator->controlOnOff(ieee, command, endpoint);
}

static void onSlaveWriteAttr(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint16_t attributeId,
    uint8_t dataType,
    uint32_t attributeValue
) {
    if (zigbeeCoordinator == nullptr) {
        return;
    }
    zigbeeCoordinator->writeAttribute(ieee, endpoint, clusterId, attributeId, dataType, attributeValue);
}

static void onSlaveReadAttr(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint16_t attributeId
) {
    if (zigbeeCoordinator == nullptr) {
        return;
    }
    zigbeeCoordinator->readAttribute(ieee, endpoint, clusterId, attributeId);
}

static void onSlaveZclCommand(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint8_t commandId,
    const uint8_t *payload,
    uint8_t payloadLength
) {
    if (zigbeeCoordinator == nullptr) {
        return;
    }
    zigbeeCoordinator->sendClusterCommand(ieee, endpoint, clusterId, commandId, payload, payloadLength);
}
#endif

#if defined(BOARD_HOST_P4)
static void dumpP4HeapMap(const char *tag) {
    multi_heap_info_t internalInfo = {};
    multi_heap_info_t spiramInfo = {};
    multi_heap_info_t dmaInfo = {};
    heap_caps_get_info(&internalInfo, MALLOC_CAP_INTERNAL);
    heap_caps_get_info(&spiramInfo, MALLOC_CAP_SPIRAM);
    heap_caps_get_info(&dmaInfo, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    const size_t internalTotal = internalInfo.total_free_bytes + internalInfo.total_allocated_bytes;
    const size_t spiramTotal = spiramInfo.total_free_bytes + spiramInfo.total_allocated_bytes;
    ESP_LOGI(
        "HeapMap",
        "%s INTERNAL total=%u used=%u free=%u largest=%u blocks_alloc=%u blocks_free=%u",
        tag,
        (unsigned)internalTotal,
        (unsigned)internalInfo.total_allocated_bytes,
        (unsigned)internalInfo.total_free_bytes,
        (unsigned)internalInfo.largest_free_block,
        (unsigned)internalInfo.allocated_blocks,
        (unsigned)internalInfo.free_blocks
    );
    ESP_LOGI(
        "HeapMap",
        "%s SPIRAM total=%u used=%u free=%u | DMA_INTERNAL used=%u free=%u",
        tag,
        (unsigned)spiramTotal,
        (unsigned)spiramInfo.total_allocated_bytes,
        (unsigned)spiramInfo.total_free_bytes,
        (unsigned)dmaInfo.total_allocated_bytes,
        (unsigned)dmaInfo.total_free_bytes
    );
    ESP_LOGI(
        "HeapMap",
        "%s Arduino heapSize=%u freeHeap=%u freePsram=%u",
        tag,
        (unsigned)ESP.getHeapSize(),
        (unsigned)ESP.getFreeHeap(),
        (unsigned)ESP.getFreePsram()
    );

    UBaseType_t taskCount = uxTaskGetNumberOfTasks();
    if (taskCount == 0 || taskCount > 64) {
        return;
    }
    TaskStatus_t *tasks = (TaskStatus_t *)heap_caps_malloc(
        sizeof(TaskStatus_t) * taskCount,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT
    );
    if (tasks == nullptr) {
        ESP_LOGE("HeapMap", "%s task list alloc failed", tag);
        return;
    }
    uint32_t totalRuntime = 0;
    const UBaseType_t got = uxTaskGetSystemState(tasks, taskCount, &totalRuntime);
    size_t stackBytes = 0;
    for (UBaseType_t i = 0; i < got; ++i) {
        // High water mark is remaining free words on stack.
        const uint32_t usedWords = 0;  // not directly available; print watermark instead
        (void)usedWords;
        const uint32_t freeWords = tasks[i].usStackHighWaterMark;
        ESP_LOGI(
            "HeapMap",
            "%s task=%s state=%u prio=%u stackFreeWords=%u",
            tag,
            tasks[i].pcTaskName != nullptr ? tasks[i].pcTaskName : "?",
            (unsigned)tasks[i].eCurrentState,
            (unsigned)tasks[i].uxCurrentPriority,
            (unsigned)freeWords
        );
        // Estimate reserved stack from free watermark is incomplete; still useful.
        stackBytes += (size_t)freeWords * sizeof(StackType_t);
    }
    ESP_LOGI("HeapMap", "%s tasks=%u stackFreeWordsSum~=%u", tag, (unsigned)got, (unsigned)(stackBytes / sizeof(StackType_t)));
    heap_caps_free(tasks);
}
#endif

#if defined(BOARD_ROLE_HOST)
static void setupHost() {
#if defined(BOARD_HOST_P4)
    dumpP4HeapMap("boot-before-setup");
#endif
    INTER_CHIP_HOST.resetSlaveSynchronous();
    STATUS_RGB.setBootHeld(true);
    LOGGER.setRoleLabel("host");
    LOGGER.setStoreRing(true);
    LOGGER.begin();
    if (LOGGER.ringCapacityBytes() >= Logger::kRingCapacityTarget) {
        LOGGER.info("Log ring " + String((unsigned long)LOGGER.ringCapacityBytes()) + " bytes in PSRAM");
    } else if (LOGGER.ringCapacityBytes() > 0) {
        LOGGER.warning(
            "Log ring " + String((unsigned long)LOGGER.ringCapacityBytes())
            + " bytes in internal RAM (PSRAM unavailable)"
        );
    } else {
        LOGGER.warning("Log ring allocation failed");
    }
    {
        SpiFrame fixture;
        fixture.cmd = SpiCmdPing;
        fixture.seq = 7;
        fixture.length = 3;
        fixture.payload[0] = 0x11;
        fixture.payload[1] = 0x22;
        fixture.payload[2] = 0x33;
        uint8_t encoded[SPI_MAX_FRAME];
        const size_t encodedLen = spiEncodeFrame(fixture, encoded, sizeof(encoded));
        SpiFrame decoded;
        if (encodedLen == 0 || !spiDecodeFrame(encoded, encodedLen, decoded) || decoded.cmd != SpiCmdPing
            || decoded.seq != 7 || decoded.length != 3 || decoded.payload[1] != 0x22) {
            LOGGER.error("SPI frame fixture failed");
        } else {
            LOGGER.info("SPI frame fixture ok");
        }
        DeviceTopicMap::ZclWriteFields fields;
        const bool parsedWrite = DeviceTopicMap::parseFullControlBody("cl=0x0102,val=0x1", 1, &fields);
        if (!parsedWrite || !fields.parsedAny || fields.clusterId != 0x0102 || fields.attributeId != 0
            || fields.attributeValue != 1 || fields.dataType != ZCL_ATTR_TYPE_U8 || fields.endpoint != 1) {
            LOGGER.error("Full-control parse fixture failed");
        } else {
            LOGGER.info("Full-control parse fixture ok");
        }
        DeviceTopicEntry suffixEntry{};
        suffixEntry.stateTopic =
            DeviceTopicMap::duplicateBoundedString("z2m/switch/state", SPI_DEVICE_SYNC_TOPIC_LEN);
        suffixEntry.channelCount = 2;
        if (DeviceTopicMap::statePublishTopic(&suffixEntry, 1) != "z2m/switch/state/1") {
            LOGGER.error("Topic suffix fixture failed");
        } else {
            LOGGER.info("Topic suffix fixture ok");
        }
        DeviceTopicMap::clearEntryStrings(&suffixEntry);
        uint8_t packedWrite[SPI_ZCL_WRITE_ATTR_LEN];
        const uint8_t fixtureIeee[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        if (!spiPackZclWriteAttr(
                packedWrite,
                sizeof(packedWrite),
                fixtureIeee,
                4,
                0x0006,
                0,
                ZCL_ATTR_TYPE_U8,
                1
            )
            || packedWrite[8] != 4) {
            LOGGER.error("Write-attr pack fixture failed");
        }
        uint8_t packedRead[SPI_ZCL_READ_ATTR_LEN];
        uint8_t unpackedIeee[8];
        uint8_t unpackedEndpoint = 0;
        uint16_t unpackedCluster = 0;
        uint16_t unpackedAttribute = 0;
        if (!spiPackZclReadAttr(packedRead, sizeof(packedRead), fixtureIeee, 2, 0x0006, 0x0000)
            || packedRead[8] != 2
            || !spiUnpackZclReadAttr(
                packedRead,
                SPI_ZCL_READ_ATTR_LEN,
                unpackedIeee,
                &unpackedEndpoint,
                &unpackedCluster,
                &unpackedAttribute
            )
            || unpackedEndpoint != 2 || unpackedCluster != 0x0006 || unpackedAttribute != 0x0000
            || memcmp(unpackedIeee, fixtureIeee, 8) != 0) {
            LOGGER.error("Read-attr pack fixture failed");
        } else {
            LOGGER.info("Read-attr pack fixture ok");
        }
        uint8_t packedCommand[SPI_ZCL_COMMAND_HEADER_LEN];
        uint8_t unpackedCommandIeee[8];
        uint8_t unpackedCommandEndpoint = 0;
        uint16_t unpackedCommandCluster = 0;
        uint8_t unpackedCommandId = 0;
        uint8_t unpackedCommandPayload[1];
        uint8_t unpackedCommandLength = 0xFF;
        if (!spiPackZclCommand(
                packedCommand,
                sizeof(packedCommand),
                fixtureIeee,
                1,
                0x0102,
                0x02,
                nullptr,
                0
            )
            || packedCommand[8] != 1
            || packedCommand[9] != 0x02
            || packedCommand[10] != 0x01
            || packedCommand[11] != 0x02
            || packedCommand[12] != 0
            || !spiUnpackZclCommand(
                packedCommand,
                SPI_ZCL_COMMAND_HEADER_LEN,
                unpackedCommandIeee,
                &unpackedCommandEndpoint,
                &unpackedCommandCluster,
                &unpackedCommandId,
                unpackedCommandPayload,
                sizeof(unpackedCommandPayload),
                &unpackedCommandLength
            )
            || unpackedCommandEndpoint != 1
            || unpackedCommandCluster != 0x0102
            || unpackedCommandId != 0x02
            || unpackedCommandLength != 0
            || memcmp(unpackedCommandIeee, fixtureIeee, 8) != 0) {
            LOGGER.error("ZCL command pack fixture failed");
        } else {
            LOGGER.info("ZCL command pack fixture ok");
        }
        DeviceTopicMap::ZclCommandFields openFields;
        DeviceTopicMap::ZclCommandFields onFields;
        const bool parsedOpen = DeviceTopicMap::parseZclCommandBody("OPEN", 1, &openFields);
        const bool parsedOn = DeviceTopicMap::parseZclCommandBody("ON", 1, &onFields);
        DeviceTopicMap::ZclWriteFields clOnlyWrite;
        DeviceTopicMap::parseFullControlBody("cl=0x0102,cmd=0x02", 1, &clOnlyWrite);
        if (!parsedOpen || !openFields.parsed || openFields.clusterId != 0x0102
            || openFields.commandId != 0x01 || parsedOn && onFields.parsed || clOnlyWrite.hasWrite) {
            LOGGER.error("ZCL command parse fixture failed");
        } else {
            LOGGER.info("ZCL command parse fixture ok");
        }
        uint8_t otaPacked[SPI_MAX_PAYLOAD];
        uint8_t otaSize[4] = {0x00, 0x10, 0x00, 0x00};
        const uint16_t otaBeginLen = spiPackFirmwareOta(
            otaPacked,
            sizeof(otaPacked),
            SPI_OTA_BEGIN,
            otaSize,
            4
        );
        uint8_t otaChunk[8];
        memset(otaChunk, 0xA5, sizeof(otaChunk));
        const uint16_t otaDataLen = spiPackFirmwareOta(
            otaPacked,
            sizeof(otaPacked),
            SPI_OTA_END,
            otaChunk,
            sizeof(otaChunk)
        );
        uint32_t unpackedSize = 0;
        uint8_t otaBeginPayload[SPI_OTA_BEGIN_LEN];
        otaBeginPayload[0] = SPI_OTA_BEGIN;
        memcpy(otaBeginPayload + 1, otaSize, 4);
        if (SpiCmdFirmwareOta == SpiCmdZclWriteAttr || otaBeginLen != SPI_OTA_BEGIN_LEN
            || otaDataLen != 1 + sizeof(otaChunk)
            || !spiUnpackFirmwareOtaSize(otaBeginPayload, SPI_OTA_BEGIN_LEN, &unpackedSize)
            || unpackedSize != 0x1000) {
            LOGGER.error("Firmware OTA pack fixture failed");
        } else {
            LOGGER.info("Firmware OTA pack fixture ok");
        }
    }
    LOGGER.info("role=host");
    LOGGER.info("z2m-gateway host " FIRMWARE_VERSION);
    LOGGER.info("USB CDC on native ESP32-C6 port (not USB-OTG host)");
    LOGGER.info("Reset " + String((int)esp_reset_reason()));
    hostCpuUsageSampler.begin();
    WiFi.onEvent(onWiFiArduinoEvent);

    pinMode(PIN_BOOT_BUTTON, INPUT_PULLUP);
    delay(20);
    const bool forceAp = digitalRead(PIN_BOOT_BUTTON) == LOW;
    if (forceAp) {
        LOGGER.warning("BOOT held LOW — forcing SoftAP");
    }

    if (!LittleFS.begin(true)) {
        LOGGER.error("LittleFS mount failed");
    }

    settingsManager = new SettingsManager();
    applyNtpTimeZoneFromSettings();
    LOGGER.info(
        "Time zone UTC offset min="
        + String((int)settingsManager->timeZoneUtcOffsetMin())
    );
    if (settingsManager->reconcileHistoryFlashPersist()) {
        settingsManager->saveMain(false);
        LOGGER.info("History flash persist forced off because max size is above 4096 KiB");
    }
    // Load interconnect early so Extender can skip devices, history, and other configs.
    interconnectStore = new InterconnectStore();
    interconnectStore->begin(true);
    const bool loadOperatorFeatureStores =
        interconnectStore->settings().role != InterconnectRoleExtender;
    if (loadOperatorFeatureStores) {
        settingsManager->loadDeviceFile();
    } else {
        settingsManager->deviceMap()->clearAll();
        LOGGER.info("Device list skipped on Extender");
    }
    sdCardStorage.beginBootProbe();
    if (sdCardStorage.usable() && settingsManager->historyPersistFlash()) {
        settingsManager->setHistoryPersistFlash(false);
        settingsManager->saveMain(false);
        LOGGER.info("History flash persist forced off because SD card is present");
    }
    if (loadOperatorFeatureStores) {
        if (!historyStore.begin(
                settingsManager->historyMaxSizeKiB(),
                settingsManager->historyEntrySize()
            )) {
            LOGGER.warning("History store slab unavailable");
        } else {
            historyStore.setRetention(
                settingsManager->historyMaxStoreDays(),
                settingsManager->historySweepIntervalMin()
            );
            historyStore.setSdBackend(&sdCardStorage);
            historyStore.setDeviceMap(settingsManager->deviceMap());
            historyStore.setSdBackupIntervalMin(settingsManager->historySdBackupIntervalMin());
            historyStore.setFlashPersist(
                settingsManager->historyPersistFlash(),
                settingsManager->historyFlashBackupIntervalMin()
            );
            if (historyStore.snapshotFilePresent()) {
                if (historyStore.restoreSnapshot()) {
                    LOGGER.info(
                        historyStore.persistOnSd()
                            ? "History snapshot restored from SD"
                            : "History snapshot restored from LittleFS"
                    );
                } else {
                    LOGGER.warning("History snapshot restore failed; discarding");
                    historyStore.discardSnapshotFile();
                }
            }
            historyStore.syncSeriesFromDevices(settingsManager->deviceMap());
            // Bind registry before seed so multi-channel capacity matches device map.
            ZIGBEE_SPI_PROXY.retainRegisteredTelemetry(settingsManager->deviceMap());
            const uint32_t valuesBeforeSeed = historyStore.stats().valuesStored;
            ZIGBEE_SPI_PROXY.seedLiveCacheFromHistory(&historyStore);
            if (historyStore.stats().valuesStored != valuesBeforeSeed) {
                LOGGER.warning("History seed unexpectedly changed valuesStored");
            } else {
                LOGGER.info("History live-cache seed complete");
            }
            LOGGER.info(
                "History store ready pages="
                + String((unsigned)historyStore.stats().pagesTotal)
                + " entrySize="
                + String((unsigned)settingsManager->historyEntrySize())
                + (historyStore.persistOnSd() ? " persist=SD" : " persist=LittleFS")
            );
        }
    } else {
        LOGGER.info("History store skipped on Extender");
        ZIGBEE_SPI_PROXY.retainRegisteredTelemetry(settingsManager->deviceMap());
    }
    settingsManager->setPreRestartHandler([]() {
        if (!historyStore.available()) {
            return;
        }
        if (!historyStore.persistSnapshot()) {
            LOGGER.warning("History snapshot flush skipped or failed");
        } else {
            LOGGER.info(
                historyStore.persistOnSd()
                    ? "History snapshot saved to SD before restart"
                    : "History snapshot saved to LittleFS before restart"
            );
        }
    });
    userStore = new UserStore();
    userStore->begin(true);
    userStore->setChangedHandler(onHostUserChanged);
    consoleStore = new ConsoleStore();
    consoleStore->begin(loadOperatorFeatureStores);
    automationStore = new AutomationStore();
    automationStore->begin(loadOperatorFeatureStores);
    cameraStore = new CameraStore();
    cameraStore->begin(loadOperatorFeatureStores);
    sceneStore = new SceneStore();
    sceneStore->setSdBackend(&sdCardStorage);
    sceneStore->begin(loadOperatorFeatureStores);
    routerInterconnect = new RouterInterconnect(interconnectStore);
    routerInterconnect->setLocalZigbeeChannelProvider([]() -> uint8_t {
        if (settingsManager == nullptr) {
            return (uint8_t)DEFAULT_ZIGBEE_CHANNEL;
        }
        return settingsManager->getSettings()->zigbee.channel;
    });
    routerInterconnect->setLocalPermitJoinSecProvider([]() -> uint8_t {
        if (settingsManager == nullptr) {
            return (uint8_t)DEFAULT_PERMIT_JOIN_SEC;
        }
        return settingsManager->getSettings()->zigbee.permitJoinOnBootSec;
    });
    routerInterconnect->setLocalTimeZoneUtcOffsetMinProvider([]() -> int16_t {
        if (settingsManager == nullptr) {
            return (int16_t)DEFAULT_TIME_ZONE_UTC_OFFSET_MIN;
        }
        return settingsManager->timeZoneUtcOffsetMin();
    });
    routerInterconnect->setApplyZigbeeChannelHandler([](uint8_t channel) {
        if (settingsManager == nullptr || channel < 11 || channel > 26) {
            return;
        }
        settingsManager->getSettings()->zigbee.channel = channel;
        settingsManager->saveMain(false);
        hostZigbeeApplyPending = true;
    });
    routerInterconnect->setVariableApplyHandler([](const char *name, const char *value) {
        if (name == nullptr || value == nullptr || settingsManager == nullptr) {
            return;
        }
        if (strcmp(name, "zigbeeChannel") == 0) {
            const int channel = atoi(value);
            if (channel >= 11 && channel <= 26) {
                settingsManager->getSettings()->zigbee.channel = (uint8_t)channel;
                settingsManager->saveMain(false);
                hostZigbeeApplyPending = true;
            }
            return;
        }
        if (strcmp(name, "checkAliveSec") == 0 && interconnectStore != nullptr) {
            const int sec = atoi(value);
            if (sec >= INTERCONNECT_CHECK_ALIVE_MIN_SEC && sec <= INTERCONNECT_CHECK_ALIVE_MAX_SEC) {
                interconnectStore->settingsMutable().checkAliveSec = (uint16_t)sec;
                interconnectStore->requestPersist();
            }
            return;
        }
        if (strcmp(name, "logTraffic") == 0 && interconnectStore != nullptr) {
            if (interconnectStore->settings().role != InterconnectRoleExtender
                || !interconnectStore->settings().hasMain) {
                return;
            }
            String text(value);
            text.toLowerCase();
            bool next = false;
            if (text == "1" || text == "true") {
                next = true;
            } else if (text == "0" || text == "false") {
                next = false;
            } else {
                return;
            }
            if (interconnectStore->settings().logTraffic == next) {
                return;
            }
            interconnectStore->settingsMutable().logTraffic = next;
            interconnectStore->requestPersist();
            return;
        }
        if (strcmp(name, "permitJoinOnBootSec") == 0) {
            const int sec = atoi(value);
            if (sec >= 0 && sec <= 254) {
                settingsManager->getSettings()->zigbee.permitJoinOnBootSec = (uint8_t)sec;
                settingsManager->saveMain(false);
                // Keep slave permit-join source in sync without a full radio reset.
                INTER_CHIP_HOST.setSettingsSource(
                    settingsManager->getSettings()->zigbee.channel,
                    (uint8_t)sec
                );
            }
            return;
        }
        if (strcmp(name, "timeZoneUtcOffsetMin") == 0) {
            const int offsetMin = atoi(value);
            settingsManager->setTimeZoneUtcOffsetMin(
                SettingsManager::clampTimeZoneUtcOffsetMin(offsetMin)
            );
            settingsManager->saveMain(false);
            applyNtpTimeZoneFromSettings();
        }
    });
    routerInterconnect->setZigbeeInjectHandler([](const SpiFrame &frame, uint32_t routerId) {
        if (frame.cmd < 0x80) {
            INTER_CHIP_HOST.tryEnqueue(frame.cmd, frame.payload, frame.length);
            return;
        }
        hostSpiInjectRouterId = routerId;
        onHostSpiEvent(frame);
        hostSpiInjectRouterId = 0;
    });
    ZIGBEE_SPI_PROXY.setRemoteRebindHandler(
        [](uint32_t routerId, const uint8_t ieee[8], uint8_t *outcomeOut, unsigned long timeoutMs) -> bool {
            if (routerInterconnect == nullptr) {
                if (outcomeOut != nullptr) {
                    *outcomeOut = SPI_REBIND_OUTCOME_FAILED;
                }
                return false;
            }
            return routerInterconnect->rebindRemote(routerId, ieee, outcomeOut, timeoutMs);
        }
    );
    ZIGBEE_SPI_PROXY.setRemoteSpiCommandHandler(
        [](uint32_t routerId, uint8_t spiCmd, const uint8_t *payload, uint16_t payloadLen) -> bool {
            if (interconnectStore == nullptr || routerInterconnect == nullptr) {
                return false;
            }
            InterconnectPeer *peer = interconnectStore->findByRouterId(routerId);
            if (peer == nullptr || !peer->used) {
                LOGGER.warning("Remote command: unknown routerId");
                return false;
            }
            if (!peer->online) {
                LOGGER.warning("Remote command blocked: Extender offline");
                uint8_t body[INTERCONNECT_AEAD_MAX_PAYLOAD];
                uint16_t bodyLen = 0;
                if (1u + payloadLen <= INTERCONNECT_AEAD_MAX_PAYLOAD) {
                    body[0] = spiCmd;
                    if (payloadLen > 0 && payload != nullptr) {
                        memcpy(body + 1, payload, payloadLen);
                    }
                    bodyLen = (uint16_t)(1u + payloadLen);
                }
                routerInterconnect->logRejectedRemoteExchange(
                    peer->routerId,
                    InterconnectMsgZigbeePacket,
                    bodyLen > 0 ? body : nullptr,
                    bodyLen,
                    "peer_offline"
                );
                return false;
            }
            if (1u + payloadLen > INTERCONNECT_AEAD_MAX_PAYLOAD) {
                routerInterconnect->logRejectedRemoteExchange(
                    peer->routerId,
                    InterconnectMsgZigbeePacket,
                    nullptr,
                    (uint16_t)(1u + payloadLen),
                    "oversize_payload"
                );
                return false;
            }
            uint8_t body[INTERCONNECT_AEAD_MAX_PAYLOAD];
            body[0] = spiCmd;
            if (payloadLen > 0 && payload != nullptr) {
                memcpy(body + 1, payload, payloadLen);
            }
            return routerInterconnect->enqueueExchange(
                InterconnectMsgZigbeePacket,
                peer->mac,
                peer->ip,
                peer->port,
                body,
                (uint16_t)(1u + payloadLen)
            );
        }
    );
    automationEngine = new AutomationEngine();
    emailSender = new EmailSender(settingsManager);
    topicMap = settingsManager->deviceMap();
    automationStore->setDeviceMap(topicMap);
    foundDevices = new FoundDeviceList();
    wifiController = new WiFiController(settingsManager, forceAp);
#if defined(BOARD_HOST_P4)
    dumpP4HeapMap("after-wifi");
#endif
    webConsole = new WebConsole(settingsManager, userStore, consoleStore, automationStore, cameraStore, sceneStore);
    webConsole->setDeviceServices(
        foundDevices,
        startDeviceSearch,
        stopDeviceSearch,
        onDeviceUpserted,
        onDeviceRemoved
    );
    webConsole->setHardwareApplyHandler([](uint32_t speedHz, uint8_t bluePercent, uint8_t greenPercent) {
        INTER_CHIP_HOST.setClockHz(speedHz);
        STATUS_RGB.setColorBrightness(bluePercent, greenPercent);
        INTER_CHIP_HOST.pushLedBrightness(bluePercent, greenPercent);
    });
    webConsole->setMqttReloadHandler([]() {
        hostMqttReloadPending = true;
    });
    webConsole->setZigbeeApplyHandler([]() {
        hostZigbeeApplyPending = true;
    });
    webConsole->setEmailSavedHandler([]() {
        if (emailSender != nullptr) {
            emailSender->requestAccountCheck();
        }
    });
    webConsole->setDeviceOnlineHandler([](const uint8_t ieee[8]) {
        if (topicMap != nullptr && interconnectStore != nullptr) {
            DeviceTopicEntry *entry = topicMap->findByIeee(ieee);
            if (entry != nullptr && entry->used && entry->routerId != 0) {
                InterconnectPeer *peer = interconnectStore->findByRouterId(entry->routerId);
                if (peer == nullptr || !peer->online) {
                    return false;
                }
            }
        }
        return ZIGBEE_SPI_PROXY.isOnline(ieee);
    });
    webConsole->setDeviceRssiHandler(hostLastDeviceRssi);
    webConsole->setDeviceTelemetryHandler([](const uint8_t ieee[8], PsramJsonBuffer &json) {
        ZIGBEE_SPI_PROXY.appendListTelemetry(ieee, json);
    });
    webConsole->setDeviceCommandHandler(applyManualDeviceCommand);
    webConsole->setDevicesRestoredHandler(onDevicesRestored);
    webConsole->setUsersRestoredHandler(onUsersRestored);
    webConsole->setGatewayStatusHandler(hostGatewayStatusJson);
    webConsole->setDevicesFileHandler([]() {
        if (settingsManager == nullptr) {
            PsramJsonBuffer empty;
            empty += "[]";
            return empty;
        }
        return settingsManager->devicesJsonFile();
    });
    if (loadOperatorFeatureStores) {
        webConsole->setHistoryStore(&historyStore);
        ZIGBEE_SPI_PROXY.setHistoryStore(&historyStore);
    }
    webConsole->setSdCardStorage(&sdCardStorage);
    webConsole->setRouterInterconnect(routerInterconnect);
    routerInterconnect->setLiveChangedHandler([]() {
        if (webConsole != nullptr) {
            webConsole->notifyInterconnectLiveChanged();
        }
    });
    actionCommandQueue.begin();
    actionCommandQueue.setHandlers(
        applyManualDeviceCommandImmediate,
        [](const AutomationAction *action, uint8_t depth) {
            if (automationEngine != nullptr) {
                automationEngine->applyQueuedAction(action, depth);
            }
        }
    );
    automationEngine->begin(
        automationStore,
        &ZIGBEE_SPI_PROXY,
        topicMap,
        applyManualDeviceCommandImmediate,
        emailSender,
        cameraStore
    );
    webConsole->setActionRunner([](const char *actionObjectJson) -> int {
        if (automationStore == nullptr || automationEngine == nullptr || actionObjectJson == nullptr) {
            return 503;
        }
        AutomationAction *actions = nullptr;
        if (!automationStore->parseSingleActionJson(actionObjectJson, &actions) || actions == nullptr) {
            AutomationStore::freeActionList(actions);
            return 400;
        }
        automationEngine->runAction(actions);
        AutomationStore::freeActionList(actions);
        return 200;
    });
    webConsole->begin();
    if (routerInterconnect != nullptr) {
        routerInterconnect->begin();
    }
#if defined(BOARD_HOST_P4)
    dumpP4HeapMap("after-webConsole");
#endif
    ZIGBEE_SPI_PROXY.setDeviceLiveChangedHandler([](const uint8_t ieee[8]) {
        if (webConsole != nullptr) {
            webConsole->notifyDeviceLiveChanged(ieee);
        }
    });
    ZIGBEE_SPI_PROXY.setStatusValueChangedHandler(
        [](const uint8_t ieee[8],
           uint8_t endpoint,
           uint16_t clusterOr0,
           const char *newState,
           bool valueChanged) {
            if (automationEngine != nullptr) {
                automationEngine->onStatusChanged(
                    ieee,
                    endpoint,
                    clusterOr0,
                    newState,
                    valueChanged
                );
            }
        }
    );
    wifiController->setInterfaceReadyHandler([]() {
        if (webConsole != nullptr) {
            webConsole->rebind();
        }
    });

    reconcileMqttObjectsFromSettings();
    ZIGBEE_SPI_PROXY.begin();
    ZIGBEE_SPI_PROXY.setLightStateHandler(onLightState);
    ZIGBEE_SPI_PROXY.setRegistryPullDoneHandler([]() {
        requestHostMqttCommandResubscribe();
    });
    ZIGBEE_SPI_PROXY.setBootPermitJoinSecProvider([]() -> uint8_t {
        return settingsManager != nullptr
            ? settingsManager->getSettings()->zigbee.permitJoinOnBootSec
            : 0;
    });
    ZIGBEE_SPI_PROXY.armBootPermitJoin();

    GlobalSettings *settings = settingsManager->getSettings();
    INTER_CHIP_HOST.setSettingsSource(settings->zigbee.channel, settings->zigbee.permitJoinOnBootSec);
    INTER_CHIP_HOST.setClockHz(settingsManager->spiSpeedHz());
    FIRMWARE_OTA.setSpiClockRestoreHandler([]() {
        return settingsManager != nullptr ? settingsManager->spiSpeedHz() : DEFAULT_SPI_SPEED_HZ;
    });
    FIRMWARE_OTA.setSpiClockOverrideHandler([]() {
        return settingsManager != nullptr
            ? settingsManager->rfUpdateSpiSpeedHz()
            : DEFAULT_RF_UPDATE_SPI_SPEED_HZ;
    });
    STATUS_RGB.setColorBrightness(
        settingsManager->blueLedBrightness(),
        settingsManager->greenLedBrightness()
    );
    INTER_CHIP_HOST.setEventHandler(onHostSpiEvent);
    INTER_CHIP_HOST.begin();
    runDeviceRegistryFixtures();
    LOGGER.info("Host SPI ready; Zigbee radio stays on the slave");
#if defined(BOARD_HOST_P4)
    dumpP4HeapMap("setupHost-done");
#endif
}
#endif

#if defined(BOARD_ROLE_SLAVE)
static void setupSlave() {
    STATUS_RGB.setReadyGreen(true);
    STATUS_RGB.setBootHeld(true);
    LOGGER.setRoleLabel("slave");
    LOGGER.setStoreRing(false);
    INTER_CHIP_SLAVE.setSettingsHandler(onSlaveSettings);
    INTER_CHIP_SLAVE.setPermitJoinHandler(onSlavePermitJoin);
    INTER_CHIP_SLAVE.setRebindDeviceHandler(onSlaveRebindDevice);
    INTER_CHIP_SLAVE.setZigbeeHealthChecker([]() {
        return zigbeeCoordinator != nullptr && zigbeeCoordinator->checkResponsive();
    });
    INTER_CHIP_SLAVE.setOnOffHandler(onSlaveOnOff);
    INTER_CHIP_SLAVE.setWriteAttrHandler(onSlaveWriteAttr);
    INTER_CHIP_SLAVE.setReadAttrHandler(onSlaveReadAttr);
    INTER_CHIP_SLAVE.setZclCommandHandler(onSlaveZclCommand);
    INTER_CHIP_SLAVE.setDeviceSyncHandler(onSlaveDeviceSync);
    INTER_CHIP_SLAVE.setUserSyncHandler(onSlaveUserSync);
    deviceStore = new DeviceStore();
    deviceStore->begin(false);
    userStore = new UserStore();
    userStore->begin(false);
    INTER_CHIP_SLAVE.setUserMapSource(userStore);
    createSlaveCoordinator();
    if (zigbeeCoordinator != nullptr) {
        zigbeeCoordinator->setRegisteredMap(deviceStore->deviceMap());
        if (deviceStore->deviceMap()->usedCount() > 0) {
            zigbeeCoordinator->markRegistryReady();
        }
    }
    INTER_CHIP_SLAVE.setDeviceMapSource(deviceStore->deviceMap());
    INTER_CHIP_SLAVE.setDevicesFileSource(nullptr);
    INTER_CHIP_SLAVE.begin();
    LOGGER.setLineHook(interChipSlaveLogHook);
    LOGGER.info("role=slave");
    LOGGER.info("z2m-gateway slave " FIRMWARE_VERSION_SLAVE);
    LOGGER.info("Reset " + String((int)esp_reset_reason()));
    LOGGER.info("Zigbee runtime copy only; devices and users stay on the host");
}
#endif

void setup() {
    STATUS_RGB.begin();
    Serial.begin(SERIAL_CONSOLE_BAUD);
    Serial.setTxTimeoutMs(20);
#if defined(BOARD_HOST_P4)
    // Type-C USB-UART (CH343) is UART0; CDC Serial alone is silent on that port.
    Serial0.begin(SERIAL_CONSOLE_BAUD);
#endif
    delay(400);
#if defined(BOARD_ROLE_HOST)
    setupHost();
#else
    setupSlave();
#endif
}

#if defined(BOARD_ROLE_HOST)
static void runHostLowMemoryFailsafe() {
    if (hostLowMemoryFailsafeLatched) {
        return;
    }
    hostLowMemoryFailsafeLatched = true;
    const uint16_t thresholdKb =
        settingsManager != nullptr ? settingsManager->lowMemoryThresholdKb() : DEFAULT_LOW_MEMORY_THRESHOLD_KB;
    const size_t freeHeap = ESP.getFreeHeap();
    // Stops: HTTP/WS (tearDown), further web rebind, and remaining loop work after return.
    LOGGER.error(
        String("Low-memory fail-safe: freeHeap=")
        + String((unsigned long)freeHeap)
        + " thresholdKb="
        + String((unsigned)thresholdKb)
    );
    if (webConsole != nullptr) {
        webConsole->tearDown();
        delete webConsole;
        webConsole = nullptr;
    }
    if (historyStore.available() && !historyStore.persistSnapshot()) {
        LOGGER.error("Low-memory fail-safe: history snapshot persist failed");
    }
    delay(100);
    ESP.restart();
}

static void maybeTripHostLowMemoryFailsafe() {
    if (hostLowMemoryFailsafeLatched || settingsManager == nullptr) {
        return;
    }
    if (FIRMWARE_OTA.busy()) {
        return;
    }
    const uint32_t thresholdBytes =
        (uint32_t)settingsManager->lowMemoryThresholdKb() * 1024u;
    if (ESP.getFreeHeap() > thresholdBytes) {
        return;
    }
    runHostLowMemoryFailsafe();
}
#endif

void loop() {
#if defined(BOARD_ROLE_HOST)
    settingsManager->handlePendingRestart(400);
    FIRMWARE_OTA.pump();
    if (FIRMWARE_OTA.consumeHostRestart()) {
        settingsManager->requestRestart();
    }
    STATUS_RGB.setUpdateHeld(FIRMWARE_OTA.busy());
    if (FIRMWARE_OTA.isUpdatingSlave()) {
        wifiController->update();
        STATUS_RGB.service();
        delay(0);
        return;
    }
    maybeTripHostLowMemoryFailsafe();
    if (hostLowMemoryFailsafeLatched) {
        delay(0);
        return;
    }
    wifiController->update();
    maybeStartNtp();
    const bool hostIsExtender =
        interconnectStore != nullptr
        && interconnectStore->settings().role == InterconnectRoleExtender;
    if (!hostIsExtender) {
        if (mqttBroker != nullptr) {
            mqttBroker->dispatch(wifiController->hasUsableInterface());
        }
        if (mqttClient != nullptr) {
            mqttClient->dispatch(wifiController->isStaConnected());
        }
    }
    pumpHostZigbeeBornIntervalCollect();
    pumpHostZigbeeStatusCollect();
    pumpWifiDeviceCommands();
    ZIGBEE_SPI_PROXY.pumpRegistrySync();
    if (automationEngine != nullptr && !hostIsExtender) {
        automationEngine->tick();
    }
    actionCommandQueue.tick();
    if (!hostIsExtender) {
        historyStore.loop();
    }
    hostCpuUsageSampler.sample();
    if (emailSender != nullptr && !hostIsExtender) {
        emailSender->tick();
    }
    if (webConsole != nullptr) {
        webConsole->loop();
    }
    if (routerInterconnect != nullptr && wifiController != nullptr
        && wifiController->hasUsableInterface()) {
        routerInterconnect->loop();
    }
    pumpHostDeferredStoreWork();
    // Boot LED ends when the host network is up so LED5 can show MQTT.
    // Critical (LED6) still waits for slave SPI Normal via hostPreparationLatched.
    if (wifiController->hasUsableInterface()) {
        STATUS_RGB.setBootHeld(false);
    }
    if (!hostPreparationLatched && wifiController->hasUsableInterface() && INTER_CHIP_HOST.isNormal()) {
        hostPreparationLatched = true;
        if (emailSender != nullptr
            && (interconnectStore == nullptr
                || interconnectStore->settings().role != InterconnectRoleExtender)) {
            emailSender->requestAccountCheck();
        }
    }
    if (hostPreparationLatched) {
        STATUS_RGB.setCritical(!INTER_CHIP_HOST.isLinkHealthy());
    }
    STATUS_RGB.service();
    delay(5);
#else
    FIRMWARE_OTA.pump();
    if (FIRMWARE_OTA.isApplyingImage()) {
        if (FIRMWARE_OTA.consumeFirmwareRestart()) {
            delay(300);
            ESP.restart();
        }
        delay(0);
        return;
    }

    STATUS_RGB.service();
    INTER_CHIP_SLAVE.applyDeferredSettings();
    INTER_CHIP_SLAVE.applyDeferredRadioCommands();
    // Consume after deferred apply so permit-join / radio apply failure reboots immediately.
    if (INTER_CHIP_SLAVE.consumeZigbeeLostReboot()) {
        LOGGER.error("Zigbee lost; rebooting slave");
        delay(200);
        ESP.restart();
    }
    if (zigbeeCoordinator != nullptr && zigbeeCoordinator->isStarted()) {
        STATUS_RGB.setBootHeld(false);
        slaveZigbeeStartDeadlineMs = 0;
    } else if (slaveZigbeeStartDeadlineMs != 0
        && (int32_t)(millis() - slaveZigbeeStartDeadlineMs) >= 0) {
        LOGGER.error("Zigbee did not start within 30s; rebooting slave");
        delay(200);
        ESP.restart();
    }
    INTER_CHIP_SLAVE.pumpDeviceDump();
    INTER_CHIP_SLAVE.pumpUserDump();
    if (deviceStore != nullptr) {
        deviceStore->persistIfDue();
    }
    if (userStore != nullptr) {
        userStore->persistIfDue();
    }
    INTER_CHIP_SLAVE.pumpDevicesFileDump();
    if (FIRMWARE_OTA.consumeFirmwareRestart()) {
        delay(300);
        ESP.restart();
    }
    if (zigbeeCoordinator != nullptr) {
        zigbeeCoordinator->dispatch();
    }
    delay(5);
#endif
}

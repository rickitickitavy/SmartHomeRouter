#include "ZigbeeCoordinator.h"
#include "BoundDeviceJson.h"
#include "Logger.h"
#include "Defines.h"
#include "StatusRgb.h"
#include "ZigbeeCluster.h"

#include <esp_zigbee_core.h>
#include <nwk/esp_zigbee_nwk.h>
#include <zdo/esp_zigbee_zdo_command.h>
#include <stdio.h>
#include <string.h>

extern "C" {
#include "zboss_api.h"
#include "zcl/zb_zcl_commands.h"
}
#include "zcl/esp_zigbee_zcl_ias_zone.h"
#include "zcl/esp_zigbee_zcl_power_config.h"

static constexpr uint8_t kSwitchEndpoint = 5;
static constexpr int8_t kZigbeeTxPowerDbm = 20;

static String formatIeeeText(const uint8_t ieee[8]) {
    char buffer[24];
    snprintf(
        buffer,
        sizeof(buffer),
        "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X",
        ieee[7],
        ieee[6],
        ieee[5],
        ieee[4],
        ieee[3],
        ieee[2],
        ieee[1],
        ieee[0]
    );
    return String(buffer);
}

static bool copyZclCharStringAttr(
    char **destination,
    const esp_zb_zcl_attribute_t *attribute,
    size_t maxLen
) {
    if (destination == nullptr || attribute == nullptr || attribute->data.value == nullptr) {
        return false;
    }
    // Basic ManufacturerName / ModelIdentifier are ZCL character strings:
    // first byte = length, then that many payload bytes (not a C string).
    if (attribute->data.type != ESP_ZB_ZCL_ATTR_TYPE_CHAR_STRING || attribute->data.size < 1) {
        return false;
    }
    const uint8_t *bytes = (const uint8_t *)attribute->data.value;
    const uint8_t stringLen = bytes[0];
    if (stringLen == 0 || (size_t)(stringLen + 1) > attribute->data.size) {
        return false;
    }
    char buffer[33];
    size_t copyLen = stringLen < maxLen ? (size_t)stringLen : maxLen;
    if (copyLen >= sizeof(buffer)) {
        return false;
    }
    memcpy(buffer, bytes + 1, copyLen);
    buffer[copyLen] = '\0';
    // Trim trailing NULs / spaces / tabs so model compare matches catalog prefixes.
    while (copyLen > 0
        && (buffer[copyLen - 1] == '\0'
            || buffer[copyLen - 1] == ' '
            || buffer[copyLen - 1] == '\t'
            || buffer[copyLen - 1] == '\r'
            || buffer[copyLen - 1] == '\n')) {
        copyLen--;
        buffer[copyLen] = '\0';
    }
    size_t start = 0;
    while (buffer[start] == ' ' || buffer[start] == '\t') {
        start++;
    }
    if (start > 0) {
        memmove(buffer, buffer + start, copyLen - start + 1);
        copyLen -= start;
    }
    if (copyLen == 0) {
        return false;
    }
    // Reject clearly non-text payloads (control bytes); keep printable ASCII + UTF-8.
    for (size_t index = 0; index < copyLen; index++) {
        const unsigned char character = (unsigned char)buffer[index];
        if (character < 0x20 && character != '\t') {
            return false;
        }
    }
    free(*destination);
    *destination = DeviceTopicMap::duplicateBoundedString(buffer, maxLen);
    return *destination != nullptr && (*destination)[0] != '\0';
}

static void formatAttrEventName(
    char *buffer,
    size_t bufferSize,
    uint16_t clusterId,
    uint16_t attributeId,
    uint32_t value
) {
    const char *clusterName = zigbeeClusterName(clusterId);
    if (clusterName != nullptr && clusterName[0] != '\0') {
        snprintf(
            buffer,
            bufferSize,
            "%s cl=0x%04X,attr=0x%04X,val=0x%lX",
            clusterName,
            (unsigned int)clusterId,
            (unsigned int)attributeId,
            (unsigned long)value
        );
        return;
    }
    snprintf(
        buffer,
        bufferSize,
        "cl=0x%04X,attr=0x%04X,val=0x%lX",
        (unsigned int)clusterId,
        (unsigned int)attributeId,
        (unsigned long)value
    );
}

static bool isZeroIeee(const uint8_t ieee[8]) {
    static const uint8_t kZeroIeee[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    return ieee != nullptr && memcmp(ieee, kZeroIeee, 8) == 0;
}

static ZigbeeCoordinator *coordinatorForDefaultResponse = nullptr;

static void onZclSendStatus(zb_uint8_t param) {
    if (param == 0) {
        return;
    }
    const zb_zcl_command_send_status_t *sendStatus = ZB_BUF_GET_PARAM(param, zb_zcl_command_send_status_t);
    if (sendStatus->status == RET_OK) {
        STATUS_RGB.pulseAckSent();
    } else if (coordinatorForDefaultResponse != nullptr) {
        uint8_t dstIeee[8];
        memset(dstIeee, 0, sizeof(dstIeee));
        uint16_t dstShortAddr = 0;
        const zb_zcl_addr_t *dstAddr = &sendStatus->dst_addr;
        if (dstAddr->addr_type == ZB_ZCL_ADDR_TYPE_IEEE) {
            memcpy(dstIeee, dstAddr->u.ieee_addr, 8);
        } else if (dstAddr->addr_type == ZB_ZCL_ADDR_TYPE_SHORT) {
            dstShortAddr = dstAddr->u.short_addr;
        }
        coordinatorForDefaultResponse->noteApsSendFailed(
            sendStatus->dst_endpoint,
            (int)sendStatus->status,
            isZeroIeee(dstIeee) ? nullptr : dstIeee,
            dstShortAddr
        );
    }
    zb_buf_free(param);
}

static void onCoordinatorDefaultResponse(
    zb_cmd_type_t respToCmd,
    esp_zb_zcl_status_t status,
    uint8_t endpoint,
    uint16_t cluster
) {
    (void)respToCmd;
    (void)status;
    if (coordinatorForDefaultResponse != nullptr) {
        coordinatorForDefaultResponse->noteDefaultResponse(endpoint, cluster);
    }
}

static void logDeviceEvent(
    const char *eventName,
    const uint8_t ieee[8],
    uint16_t shortAddr,
    uint8_t endpoint,
    const char *deviceName,
    const DeviceTopicMap *registeredMap
) {
    // No device list (Repeater radio): do not spam RX here; Main logs DEBUG devices.
    if (coordinatorForDefaultResponse != nullptr
        && !coordinatorForDefaultResponse->isRegistryReady()) {
        return;
    }
    if (ieee == nullptr || registeredMap == nullptr) {
        return;
    }
    const DeviceTopicEntry *entry = registeredMap->findByIeee(ieee);
    if (entry == nullptr || entry->debug == 0) {
        return;
    }
    String line = String("Device event ") + eventName;
    if (deviceName != nullptr && deviceName[0] != '\0') {
        line += " name=";
        line += deviceName;
    }
    line += " ieee=" + formatIeeeText(ieee);
    line += " nwk=0x" + String(shortAddr, HEX);
    line += " ep=" + String(endpoint);
    LOGGER.info(line);
}

static void logZigbeeSend(
    const char *eventName,
    const uint8_t ieee[8],
    uint16_t shortAddr,
    uint8_t endpoint,
    const char *deviceName,
    const DeviceTopicMap *registeredMap,
    bool ok,
    int status
) {
    // Repeater (no device list / registry not ready): always log sends with result.
    const bool repeaterRadio = coordinatorForDefaultResponse != nullptr
        && !coordinatorForDefaultResponse->isRegistryReady();
    if (!repeaterRadio) {
        if (ieee == nullptr || registeredMap == nullptr) {
            return;
        }
        const DeviceTopicEntry *entry = registeredMap->findByIeee(ieee);
        if (entry == nullptr || entry->debug == 0) {
            return;
        }
    }
    String line = String("Zigbee send ") + (eventName != nullptr ? eventName : "command");
    line += ok ? " ok" : " fail";
    if (!ok) {
        line += " status=";
        line += String(status);
    }
    if (deviceName != nullptr && deviceName[0] != '\0') {
        line += " name=";
        line += deviceName;
    }
    line += " ieee=" + formatIeeeText(ieee);
    if (shortAddr != 0 && shortAddr != 0xFFFF) {
        line += " nwk=0x" + String(shortAddr, HEX);
    }
    line += " ep=" + String(endpoint);
    if (ok) {
        LOGGER.info(line);
    } else {
        LOGGER.warning(line);
    }
}

static void addIasZoneClient(esp_zb_cluster_list_t *clusterList) {
    if (clusterList == nullptr) {
        return;
    }
    esp_zb_cluster_list_add_ias_zone_cluster(
        clusterList,
        esp_zb_ias_zone_cluster_create(nullptr),
        ESP_ZB_ZCL_CLUSTER_CLIENT_ROLE
    );
}

ZigbeeCoordinator::CoordinatorSwitch::CoordinatorSwitch(uint8_t endpoint, ZigbeeCoordinator *coordinator)
    : ZigbeeSwitch(endpoint), owner(coordinator) {
    addIasZoneClient(_cluster_list);
}

void ZigbeeCoordinator::CoordinatorSwitch::zbAttributeRead(
    uint16_t clusterId,
    const esp_zb_zcl_attribute_t *attribute,
    uint8_t srcEndpoint,
    esp_zb_zcl_addr_t srcAddress
) {
    if (owner != nullptr) {
        owner->handleAttributeReport(clusterId, attribute, srcEndpoint, srcAddress);
    }
}

void ZigbeeCoordinator::CoordinatorSwitch::zbReadBasicCluster(
    const esp_zb_zcl_attribute_t *attribute
) {
    // Do not call ZigbeeEP::zbReadBasicCluster — it xSemaphoreGive(s) a lock only
    // meant for blocking readManufacturer/readModel, and crashes on async reads.
    if (owner != nullptr) {
        owner->handleBasicIdentityRead(attribute);
    }
}

void ZigbeeCoordinator::CoordinatorSwitch::zbIASZoneStatusChangeNotification(
    const esp_zb_zcl_ias_zone_status_change_notification_message_t *message
) {
    if (owner != nullptr) {
        owner->handleIasZoneStatus(message);
    }
}

void ZigbeeCoordinator::CoordinatorSwitch::zbIASZoneEnrollRequest(
    const esp_zb_zcl_ias_zone_enroll_request_message_t *message
) {
    if (owner != nullptr) {
        owner->handleIasZoneEnroll(this, message);
    }
}

ZigbeeCoordinator::IasCieEndpoint::IasCieEndpoint(uint8_t endpoint, ZigbeeCoordinator *coordinator)
    : ZigbeeEP(endpoint), owner(coordinator) {
    _device_id = ESP_ZB_HA_IAS_CONTROL_INDICATING_EQUIPMENT_ID;
    _cluster_list = esp_zb_zcl_cluster_list_create();
    esp_zb_cluster_list_add_basic_cluster(_cluster_list, esp_zb_basic_cluster_create(nullptr), ESP_ZB_ZCL_CLUSTER_SERVER_ROLE);
    esp_zb_cluster_list_add_identify_cluster(
        _cluster_list,
        esp_zb_identify_cluster_create(nullptr),
        ESP_ZB_ZCL_CLUSTER_SERVER_ROLE
    );
    addIasZoneClient(_cluster_list);
    _ep_config = {
        .endpoint = _endpoint,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_IAS_CONTROL_INDICATING_EQUIPMENT_ID,
        .app_device_version = 0
    };
}

void ZigbeeCoordinator::IasCieEndpoint::zbAttributeRead(
    uint16_t clusterId,
    const esp_zb_zcl_attribute_t *attribute,
    uint8_t srcEndpoint,
    esp_zb_zcl_addr_t srcAddress
) {
    if (owner != nullptr) {
        owner->handleAttributeReport(clusterId, attribute, srcEndpoint, srcAddress);
    }
}

void ZigbeeCoordinator::IasCieEndpoint::zbReadBasicCluster(
    const esp_zb_zcl_attribute_t *attribute
) {
    if (owner != nullptr) {
        owner->handleBasicIdentityRead(attribute);
    }
}

void ZigbeeCoordinator::IasCieEndpoint::zbIASZoneStatusChangeNotification(
    const esp_zb_zcl_ias_zone_status_change_notification_message_t *message
) {
    if (owner != nullptr) {
        owner->handleIasZoneStatus(message);
    }
}

void ZigbeeCoordinator::IasCieEndpoint::zbIASZoneEnrollRequest(
    const esp_zb_zcl_ias_zone_enroll_request_message_t *message
) {
    if (owner != nullptr) {
        owner->handleIasZoneEnroll(this, message);
    }
}

void ZigbeeCoordinator::releaseBoundDevice(BoundZigbeeDevice *device) {
    if (device == nullptr) {
        return;
    }
    free(device->manufacturer);
    free(device->model);
    free(device);
}

void ZigbeeCoordinator::clearBoundDevices() {
    while (boundDeviceHead != nullptr) {
        BoundZigbeeDevice *next = boundDeviceHead->next;
        releaseBoundDevice(boundDeviceHead);
        boundDeviceHead = next;
    }
    boundDeviceCount = 0;
}

BoundZigbeeDevice *ZigbeeCoordinator::allocateBoundDevice() {
    if (boundDeviceCount >= kMaxBoundDevices) {
        return nullptr;
    }
    BoundZigbeeDevice *device = (BoundZigbeeDevice *)calloc(1, sizeof(BoundZigbeeDevice));
    if (device == nullptr) {
        return nullptr;
    }
    device->lastEmittedType = kZigbeeDeviceTypeNeverEmitted;
    device->next = boundDeviceHead;
    boundDeviceHead = device;
    boundDeviceCount++;
    return device;
}

void ZigbeeCoordinator::releaseStatusRead(StatusReadItem *item) {
    if (item == nullptr) {
        return;
    }
    StatusReadItem **link = &statusReadHead;
    while (*link != nullptr && *link != item) {
        link = &(*link)->next;
    }
    if (*link == item) {
        *link = item->next;
        statusReadCount--;
    }
    free(item);
}

ZigbeeCoordinator::StatusReadItem *ZigbeeCoordinator::allocateStatusRead() {
    if (statusReadCount >= kMaxStatusReads) {
        return nullptr;
    }
    StatusReadItem *item = (StatusReadItem *)calloc(1, sizeof(StatusReadItem));
    if (item == nullptr) {
        return nullptr;
    }
    item->next = statusReadHead;
    statusReadHead = item;
    statusReadCount++;
    return item;
}

ZigbeeCoordinator::StatusIssuedItem *ZigbeeCoordinator::allocateStatusIssued() {
    if (statusIssuedCount >= kMaxStatusIssued) {
        return nullptr;
    }
    StatusIssuedItem *item = (StatusIssuedItem *)calloc(1, sizeof(StatusIssuedItem));
    if (item == nullptr) {
        return nullptr;
    }
    item->next = statusIssuedHead;
    statusIssuedHead = item;
    statusIssuedCount++;
    return item;
}

ZigbeeCoordinator::StatusAnswerHold *ZigbeeCoordinator::allocateStatusAnswer() {
    if (statusAnswerCount >= kMaxStatusAnswers) {
        return nullptr;
    }
    StatusAnswerHold *hold = (StatusAnswerHold *)calloc(1, sizeof(StatusAnswerHold));
    if (hold == nullptr) {
        return nullptr;
    }
    hold->next = statusAnswerHead;
    statusAnswerHead = hold;
    statusAnswerCount++;
    return hold;
}

ZigbeeCoordinator::DestCommandSlot *ZigbeeCoordinator::allocateDestFlight() {
    for (DestCommandSlot *existing = destFlightHead; existing != nullptr; existing = existing->next) {
        if (existing->occupied) {
            continue;
        }
        DestCommandSlot *const keepNext = existing->next;
        memset(existing, 0, sizeof(*existing));
        existing->next = keepNext;
        existing->endpoint = 255;
        return existing;
    }
    if (destFlightCount >= kMaxDestFlights) {
        return nullptr;
    }
    DestCommandSlot *slot = (DestCommandSlot *)calloc(1, sizeof(DestCommandSlot));
    if (slot == nullptr) {
        return nullptr;
    }
    slot->endpoint = 255;
    slot->next = destFlightHead;
    destFlightHead = slot;
    destFlightCount++;
    return slot;
}

ZigbeeCoordinator::DescriptorProbe *ZigbeeCoordinator::allocateDescriptorProbe(uint16_t shortAddr) {
    if (descriptorProbeCount >= kMaxDescriptorProbes) {
        return nullptr;
    }
    DescriptorProbe *probe = (DescriptorProbe *)calloc(1, sizeof(DescriptorProbe));
    if (probe == nullptr) {
        return nullptr;
    }
    probe->occupied = true;
    probe->owner = this;
    probe->shortAddr = shortAddr;
    probe->next = descriptorProbeHead;
    descriptorProbeHead = probe;
    descriptorProbeCount++;
    return probe;
}

void ZigbeeCoordinator::releaseDescriptorProbe(DescriptorProbe *probe) {
    if (probe == nullptr) {
        return;
    }
    DescriptorProbe **link = &descriptorProbeHead;
    while (*link != nullptr && *link != probe) {
        link = &(*link)->next;
    }
    if (*link == probe) {
        *link = probe->next;
        descriptorProbeCount--;
    }
    free(probe);
}

ZigbeeCoordinator::ZigbeeCoordinator() : zigbeeSwitch(kSwitchEndpoint, this), iasCie(1, this) {}

bool ZigbeeCoordinator::tryZigbeeLock(uint32_t timeoutMs) {
    if (inZigbeeCallback()) {
        return true;
    }
    if (zigbeeLockNestDepth > 0) {
        zigbeeLockNestDepth++;
        return true;
    }
    if (!esp_zb_lock_acquire(pdMS_TO_TICKS(timeoutMs))) {
        return false;
    }
    zigbeeLockNestDepth = 1;
    return true;
}

void ZigbeeCoordinator::releaseZigbeeLock() {
    if (inZigbeeCallback()) {
        return;
    }
    if (zigbeeLockNestDepth == 0) {
        return;
    }
    zigbeeLockNestDepth--;
    if (zigbeeLockNestDepth == 0) {
        esp_zb_lock_release();
    }
}

void ZigbeeCoordinator::enterZigbeeCallback() {
    zigbeeCallbackDepth++;
}

void ZigbeeCoordinator::leaveZigbeeCallback() {
    if (zigbeeCallbackDepth > 0) {
        zigbeeCallbackDepth--;
    }
}

bool ZigbeeCoordinator::inZigbeeCallback() const {
    return zigbeeCallbackDepth > 0;
}

uint16_t ZigbeeCoordinator::lookupShortByIeeeUnlocked(const uint8_t ieee[8]) {
    if (ieee == nullptr) {
        return 0xFFFF;
    }
    uint8_t lookupIeee[8];
    memcpy(lookupIeee, ieee, 8);
    return esp_zb_address_short_by_ieee(lookupIeee);
}

uint16_t ZigbeeCoordinator::lookupShortByIeee(const uint8_t ieee[8]) {
    if (inZigbeeCallback()) {
        return lookupShortByIeeeUnlocked(ieee);
    }
    if (!tryZigbeeLock(kZigbeeLockMsShort)) {
        return 0xFFFF;
    }
    const uint16_t resolved = lookupShortByIeeeUnlocked(ieee);
    releaseZigbeeLock();
    return resolved;
}

void ZigbeeCoordinator::setZigbeeLostHandler(ZigbeeLostFn handler) {
    zigbeeLostHandler = handler;
}

void ZigbeeCoordinator::tripZigbeeLost(const char *reason) {
    if (!started) {
        return;
    }
    LOGGER.error(
        String("Zigbee radio lost: ") + (reason != nullptr ? reason : "unknown")
    );
    consecutiveRadioInfraFailures = 0;
    if (zigbeeLostHandler != nullptr) {
        zigbeeLostHandler(reason != nullptr ? reason : "unknown");
    }
}

void ZigbeeCoordinator::noteRadioInfraSendSuccess() {
    consecutiveRadioInfraFailures = 0;
}

void ZigbeeCoordinator::noteRadioInfraSendFailure() {
    if (!started || zigbeeStartedAtMs == 0) {
        return;
    }
    if ((millis() - zigbeeStartedAtMs) < kZigbeeHealthGraceMs) {
        return;
    }
    if (consecutiveRadioInfraFailures < 255) {
        consecutiveRadioInfraFailures++;
    }
    if (consecutiveRadioInfraFailures >= kRadioInfraFailureStreak) {
        tripZigbeeLost("send lock/buffer streak");
    }
}

void ZigbeeCoordinator::setLightStateHandler(LightStateFn handler) {
    lightStateHandler = handler;
}

void ZigbeeCoordinator::setDeviceBoundHandler(DeviceBoundFn handler) {
    deviceBoundHandler = handler;
}

void ZigbeeCoordinator::setRegistryChangedHandler(RegistryChangedFn handler) {
    registryChangedHandler = handler;
}

void ZigbeeCoordinator::setJoinClosedHandler(JoinClosedFn handler) {
    joinClosedHandler = handler;
}

void ZigbeeCoordinator::setRebindResultHandler(RebindResultFn handler) {
    rebindResultHandler = handler;
}

void ZigbeeCoordinator::clearSwitchBoundCacheForIeee(const uint8_t ieee[8]) {
    if (ieee == nullptr) {
        return;
    }
    std::list<zb_device_params_t *> cached = zigbeeSwitch.getBoundDevices();
    for (zb_device_params_t *cachedDevice : cached) {
        if (cachedDevice == nullptr) {
            continue;
        }
        if (memcmp(cachedDevice->ieee_addr, ieee, 8) != 0) {
            continue;
        }
        zigbeeSwitch.removeBoundDevice(cachedDevice);
        free(cachedDevice);
    }
}

void ZigbeeCoordinator::finishRebind(uint8_t outcome) {
    if (!rebindActive) {
        return;
    }
    uint8_t ieee[8];
    memcpy(ieee, rebindIeee, 8);
    rebindActive = false;
    rebindShortAddr = 0;
    rebindEndpoint = 0;
    rebindBindsIssued = 0;
    rebindBindsSucceeded = 0;
    rebindBindsFailed = 0;
    rebindDeadlineMs = 0;
    if (rebindResultHandler != nullptr) {
        rebindResultHandler(ieee, outcome);
    }
}

void ZigbeeCoordinator::openRebindPairingFallback(const uint8_t ieee[8]) {
    if (ieee != nullptr) {
        clearSwitchBoundCacheForIeee(ieee);
    }
    uint8_t seconds = DEFAULT_PERMIT_JOIN_SEC;
    if (seconds == 0) {
        seconds = 180;
    }
    if (!permitJoin(seconds)) {
        tripZigbeeLost("rebind pairing fallback permit-join failed");
    }
    finishRebind(SPI_REBIND_OUTCOME_PAIRING_FALLBACK);
}

bool ZigbeeCoordinator::resolveRebindAddress(
    const uint8_t ieee[8],
    uint16_t *shortAddrOut,
    uint8_t *endpointOut,
    uint8_t *zigbeeTypeOut
) {
    if (ieee == nullptr || shortAddrOut == nullptr || endpointOut == nullptr || zigbeeTypeOut == nullptr) {
        return false;
    }
    *shortAddrOut = 0;
    *endpointOut = 0;
    *zigbeeTypeOut = ZigbeeDeviceTypeUnknown;

    BoundZigbeeDevice *slot = findByIeee(ieee);
    if (slot != nullptr && slot->occupied) {
        if (DeviceTopicMap::isUsableShortAddr(slot->shortAddr)) {
            *shortAddrOut = slot->shortAddr;
        }
        if (DeviceTopicMap::isUsableEndpoint(slot->endpoint)) {
            *endpointOut = slot->endpoint;
        } else if (slot->knownEndpointCount > 0) {
            *endpointOut = slot->knownEndpoints[0];
        }
        *zigbeeTypeOut = slot->zigbeeType;
    }

    if (!DeviceTopicMap::isUsableShortAddr(*shortAddrOut)) {
        const uint16_t resolved = lookupShortByIeee(ieee);
        if (DeviceTopicMap::isUsableShortAddr(resolved)) {
            *shortAddrOut = resolved;
        }
    }

    if (registeredMap != nullptr) {
        const DeviceTopicEntry *entry = registeredMap->findByIeee(ieee);
        if (entry != nullptr && entry->used) {
            if (*zigbeeTypeOut == ZigbeeDeviceTypeUnknown) {
                *zigbeeTypeOut = entry->zigbeeType;
            }
            if (!DeviceTopicMap::isUsableShortAddr(*shortAddrOut)
                && DeviceTopicMap::isUsableShortAddr(entry->shortAddr)) {
                *shortAddrOut = entry->shortAddr;
            }
            if (!DeviceTopicMap::isUsableEndpoint(*endpointOut)) {
                if (entry->channelCount >= 1 && entry->channelCount <= DEVICE_CHANNEL_COUNT_MAX) {
                    *endpointOut = 1;
                }
            }
        }
    }

    return DeviceTopicMap::isUsableShortAddr(*shortAddrOut)
        && DeviceTopicMap::isUsableEndpoint(*endpointOut);
}

void ZigbeeCoordinator::adoptRebindBoundIdentity(
    const uint8_t ieee[8],
    uint16_t shortAddr,
    uint8_t endpoint
) {
    if (ieee == nullptr || !DeviceTopicMap::isUsableShortAddr(shortAddr)
        || !DeviceTopicMap::isUsableEndpoint(endpoint)) {
        return;
    }
    clearSwitchBoundCacheForIeee(ieee);
    zb_device_params_t *device = (zb_device_params_t *)malloc(sizeof(zb_device_params_t));
    if (device == nullptr) {
        return;
    }
    memset(device, 0, sizeof(zb_device_params_t));
    memcpy(device->ieee_addr, ieee, 8);
    device->short_addr = shortAddr;
    device->endpoint = endpoint;
    zigbeeSwitch.addBoundDevice(device);
    storeBoundDevice(device);
}

void ZigbeeCoordinator::onRebindZdoBind(esp_zb_zdp_status_t zdoStatus, void *userCtx) {
    ZigbeeCoordinator *coordinator = static_cast<ZigbeeCoordinator *>(userCtx);
    if (coordinator == nullptr || !coordinator->rebindActive) {
        return;
    }
    CallbackScope callbackScope(*coordinator);
    if (zdoStatus == ESP_ZB_ZDP_STATUS_SUCCESS) {
        coordinator->rebindBindsSucceeded++;
    } else {
        coordinator->rebindBindsFailed++;
    }
    const uint8_t finished =
        (uint8_t)(coordinator->rebindBindsSucceeded + coordinator->rebindBindsFailed);
    if (finished < coordinator->rebindBindsIssued) {
        return;
    }
    if (coordinator->rebindBindsSucceeded > 0) {
        coordinator->adoptRebindBoundIdentity(
            coordinator->rebindIeee,
            coordinator->rebindShortAddr,
            coordinator->rebindEndpoint
        );
        coordinator->finishRebind(SPI_REBIND_OUTCOME_IMMEDIATE_OK);
        return;
    }
    coordinator->openRebindPairingFallback(coordinator->rebindIeee);
}

void ZigbeeCoordinator::issueRebindZdoBinds(
    const uint8_t ieee[8],
    uint16_t shortAddr,
    uint8_t endpoint,
    uint8_t zigbeeType
) {
    uint16_t clusters[4];
    uint8_t clusterCount = 0;
    const uint16_t typeCluster = zigbeeDeviceTypeInfo(zigbeeType)->clusterId;
    if (typeCluster != kZigbeeDeviceTypeNoCluster && typeCluster != 0x0000 && typeCluster != 0xFC00) {
        clusters[clusterCount++] = typeCluster;
    } else {
        clusters[clusterCount++] = ESP_ZB_ZCL_CLUSTER_ID_ON_OFF;
    }
    if (zigbeeType == ZigbeeDeviceTypeOnOff || zigbeeType == ZigbeeDeviceTypeUnknown) {
        bool haveOnOff = false;
        for (uint8_t index = 0; index < clusterCount; index++) {
            if (clusters[index] == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF) {
                haveOnOff = true;
                break;
            }
        }
        if (!haveOnOff && clusterCount < 4) {
            clusters[clusterCount++] = ESP_ZB_ZCL_CLUSTER_ID_ON_OFF;
        }
    }
    if (clusterCount < 4) {
        clusters[clusterCount++] = ESP_ZB_ZCL_CLUSTER_ID_POWER_CONFIG;
    }

    const uint8_t coordinatorEndpoint =
        (zigbeeType == ZigbeeDeviceTypeIasZone) ? iasCie.getEndpoint() : zigbeeSwitch.getEndpoint();
    if (!tryZigbeeLock(kZigbeeLockMsSend)) {
        LOGGER.warning("Zigbee lock failed for rebind ZDO binds");
        rebindBindsIssued = 0;
        return;
    }
    esp_zb_ieee_addr_t coordinatorIeee;
    memset(coordinatorIeee, 0, sizeof(coordinatorIeee));
    esp_zb_get_long_address(coordinatorIeee);

    rebindBindsIssued = 0;
    rebindBindsSucceeded = 0;
    rebindBindsFailed = 0;
    for (uint8_t index = 0; index < clusterCount; index++) {
        esp_zb_zdo_bind_req_param_t bindReq;
        memset(&bindReq, 0, sizeof(bindReq));
        memcpy(bindReq.src_address, ieee, 8);
        bindReq.src_endp = endpoint;
        bindReq.cluster_id = clusters[index];
        bindReq.dst_addr_mode = ESP_ZB_ZDO_BIND_DST_ADDR_MODE_64_BIT_EXTENDED;
        memcpy(bindReq.dst_address_u.addr_long, coordinatorIeee, sizeof(esp_zb_ieee_addr_t));
        bindReq.dst_endp = coordinatorEndpoint;
        bindReq.req_dst_addr = shortAddr;
        esp_zb_zdo_device_bind_req(&bindReq, onRebindZdoBind, this);
        rebindBindsIssued++;
    }
    releaseZigbeeLock();
}

void ZigbeeCoordinator::servicePendingRebind() {
    if (!rebindActive) {
        return;
    }
    if ((long)(millis() - rebindDeadlineMs) < 0) {
        return;
    }
    if (rebindBindsSucceeded > 0) {
        adoptRebindBoundIdentity(rebindIeee, rebindShortAddr, rebindEndpoint);
        finishRebind(SPI_REBIND_OUTCOME_IMMEDIATE_OK);
        return;
    }
    openRebindPairingFallback(rebindIeee);
}

void ZigbeeCoordinator::startRebind(const uint8_t ieee[8]) {
    if (ieee == nullptr || isZeroIeee(ieee)) {
        return;
    }
    if (rebindActive) {
        finishRebind(SPI_REBIND_OUTCOME_FAILED);
    }
    memcpy(rebindIeee, ieee, 8);
    rebindActive = true;
    rebindShortAddr = 0;
    rebindEndpoint = 0;
    rebindBindsIssued = 0;
    rebindBindsSucceeded = 0;
    rebindBindsFailed = 0;
    rebindDeadlineMs = millis() + 2500UL;

    if (!started) {
        LOGGER.warning("Rebind failed: Zigbee is not started");
        finishRebind(SPI_REBIND_OUTCOME_FAILED);
        return;
    }

    uint16_t shortAddr = 0;
    uint8_t endpoint = 0;
    uint8_t zigbeeType = ZigbeeDeviceTypeUnknown;
    if (!resolveRebindAddress(ieee, &shortAddr, &endpoint, &zigbeeType)) {
        LOGGER.info(
            "Rebind immediate unavailable ieee=" + formatIeeeText(ieee)
            + "; opening pairing fallback"
        );
        openRebindPairingFallback(ieee);
        return;
    }

    rebindShortAddr = shortAddr;
    rebindEndpoint = endpoint;
    LOGGER.info(
        "Rebind immediate ieee=" + formatIeeeText(ieee)
        + " nwk=0x" + String(shortAddr, HEX)
        + " ep=" + String(endpoint)
    );
    // Seed local bound identity so control/status paths see the device while ZDO runs.
    adoptRebindBoundIdentity(ieee, shortAddr, endpoint);
    issueRebindZdoBinds(ieee, shortAddr, endpoint, zigbeeType);
    if (rebindBindsIssued == 0) {
        openRebindPairingFallback(ieee);
    }
}

void ZigbeeCoordinator::attachLibraryCallbacks(void (*withSource)(bool, uint8_t, esp_zb_zcl_addr_t)) {
    zigbeeSwitch.onLightStateChangeWithSource(withSource);
}

bool ZigbeeCoordinator::begin(uint8_t channel, uint8_t permitJoinSec) {
    zigbeeSwitch.setManufacturerAndModel("z2m-gateway", "ESP32-C6");
    zigbeeSwitch.allowMultipleBinding(true);
    iasCie.setManufacturerAndModel("z2m-gateway", "ESP32-C6");
    Zigbee.addEndpoint(&zigbeeSwitch);
    Zigbee.addEndpoint(&iasCie);
    Zigbee.onGlobalDefaultResponse(onCoordinatorDefaultResponse);

    if (channel >= 11 && channel <= 26) {
        Zigbee.setPrimaryChannelMask(1UL << channel);
    }

    // permitJoinSec from SET_SETTINGS is the Search duration default only.
    // Do not open the network or clear switch binds at coordinator start — that
    // forced a rebind/join storm (0xffff/ep255 + ZB_ESP_MAC No buffer) every boot.
    // Search still opens via permitJoin() → startPairingWindow().
    (void)permitJoinSec;

    LOGGER.info("Starting Zigbee coordinator on channel " + String(channel));
    if (!Zigbee.begin(ZIGBEE_COORDINATOR)) {
        LOGGER.error("Zigbee.begin failed");
        STATUS_RGB.setCritical(true);
        return false;
    }

    if (tryZigbeeLock(kZigbeeLockMsSend)) {
        esp_zb_set_tx_power(kZigbeeTxPowerDbm);
        int8_t txPowerDbm = 0;
        esp_zb_get_tx_power(&txPowerDbm);
        if (txPowerDbm != kZigbeeTxPowerDbm) {
            LOGGER.warning(
                "Zigbee TX power read-back " + String((int)txPowerDbm)
                + " dBm (requested " + String((int)kZigbeeTxPowerDbm) + " dBm)"
            );
        } else {
            LOGGER.info("Zigbee TX power " + String((int)txPowerDbm) + " dBm");
        }
        esp_zb_ieee_addr_t localIeee;
        memset(localIeee, 0, sizeof(localIeee));
        esp_zb_get_long_address(localIeee);
        LOGGER.info("Zigbee coordinator started ieee=" + formatIeeeText(localIeee));
        releaseZigbeeLock();
    } else {
        LOGGER.warning("Zigbee lock failed after begin; TX power/IEEE skipped");
    }

    started = true;
    zigbeeStartedAtMs = millis();
    consecutiveRadioInfraFailures = 0;
    responsiveMissStreak = 0;
    coordinatorForDefaultResponse = this;
    lastRefreshMs = millis();
    maybeStartStatusRefresh();
    return true;
}

bool ZigbeeCoordinator::isStarted() const {
    return started;
}

bool ZigbeeCoordinator::checkResponsive() {
    if (!started) {
        return false;
    }
    // Transient lock/buffer misses are common while status reads are in flight.
    // Only report unhealthy after a short streak so Ping does not markZigbeeLost
    // (and reboot) during host registry push storms.
    auto noteMiss = [this]() -> bool {
        if (responsiveMissStreak < 255) {
            responsiveMissStreak++;
        }
        return responsiveMissStreak < kResponsiveMissStreakLimit;
    };
    if (!tryZigbeeLock(kZigbeeLockMsShort)) {
        return noteMiss();
    }
    const zb_bufid_t buffer = zb_buf_get_out();
    if (buffer == 0) {
        releaseZigbeeLock();
        return noteMiss();
    }
    zb_buf_free(buffer);
    releaseZigbeeLock();
    responsiveMissStreak = 0;
    return true;
}

bool ZigbeeCoordinator::permitJoin(uint8_t seconds) {
    if (!started) {
        LOGGER.warning("Zigbee is not started");
        return false;
    }
    if (!tryZigbeeLock(kZigbeeLockMsSend)) {
        LOGGER.warning("Zigbee lock failed for permit join");
        return false;
    }
    LOGGER.info("Permit join " + String(seconds) + "s");
    Zigbee.openNetwork(seconds);
    releaseZigbeeLock();
    startPairingWindow(seconds);
    return true;
}

bool ZigbeeCoordinator::closeJoin() {
    if (!started) {
        return false;
    }
    if (!tryZigbeeLock(kZigbeeLockMsSend)) {
        LOGGER.warning("Zigbee lock failed for close join");
        return false;
    }
    LOGGER.info("Closing join window");
    Zigbee.closeNetwork();
    releaseZigbeeLock();
    stopPairingWindow();
    return true;
}

void ZigbeeCoordinator::startPairingWindow(uint8_t seconds) {
    if (seconds == 0) {
        stopPairingWindow();
        return;
    }
    pairingUntilMs = millis() + (unsigned long)seconds * 1000UL;
    pairingLedToggleMs = 0;
    pairingLedOn = false;
    STATUS_RGB.setPairingHeld(true);
    // Arduino ZigbeeCore skips findEndpoint when IEEE is already in the switch bind list,
    // so rejoins never refresh the short address. Drop that cache for Search so ANNCE binds
    // again; our BoundZigbeeDevice table keeps control paths working.
    {
        std::list<zb_device_params_t *> cached = zigbeeSwitch.getBoundDevices();
        for (zb_device_params_t *cachedDevice : cached) {
            if (cachedDevice == nullptr) {
                continue;
            }
            zigbeeSwitch.removeBoundDevice(cachedDevice);
            free(cachedDevice);
        }
        zigbeeSwitch.clearBoundDevices();
    }
    for (BoundZigbeeDevice *device = boundDeviceHead; device != nullptr; device = device->next) {
        device->pairingOffered = false;
        if (!device->occupied) {
            continue;
        }
        if (registryReady && isRegistered(device->ieee)) {
            continue;
        }
        // Incomplete identity: allow retries; short sync below may refresh nwk first.
        const char *manufacturer = deviceTopicCStr(device->manufacturer);
        const char *model = deviceTopicCStr(device->model);
        if (manufacturer[0] != '\0' && model[0] != '\0') {
            continue;
        }
        device->basicIdentityRetries = 0;
        device->basicIdentityQueued = false;
    }
    syncPairingNeighborShorts();
    for (BoundZigbeeDevice *device = boundDeviceHead; device != nullptr; device = device->next) {
        if (!device->occupied || (registryReady && isRegistered(device->ieee))) {
            continue;
        }
        const char *manufacturer = deviceTopicCStr(device->manufacturer);
        const char *model = deviceTopicCStr(device->model);
        if (manufacturer[0] != '\0' && model[0] != '\0') {
            emitDeviceJoinIdentity(device);
            continue;
        }
        if (device->shortAddr != 0 && device->shortAddr != 0xFFFF) {
            queueBasicIdentityReads(device);
        }
    }
}

void ZigbeeCoordinator::stopPairingWindow() {
    const bool wasOpen = pairingUntilMs != 0;
    pairingUntilMs = 0;
    pairingLedOn = false;
    STATUS_RGB.setPairingHeld(false);
    if (wasOpen) {
        for (BoundZigbeeDevice *device = boundDeviceHead; device != nullptr; device = device->next) {
            if (!device->occupied || isRegistered(device->ieee)) {
                continue;
            }
            device->typeProbeDeadlineMs = 0;
            device->basicIdentityQueued = false;
            releaseStatusReadsForIeee(device->ieee);
        }
    }
    if (wasOpen && joinClosedHandler != nullptr) {
        joinClosedHandler();
    }
}

void ZigbeeCoordinator::updatePairingLed() {
    if (pairingUntilMs == 0) {
        return;
    }
    if ((long)(millis() - pairingUntilMs) >= 0) {
        stopPairingWindow();
        return;
    }
    if (!STATUS_RGB.allowsPairingBlink()) {
        return;
    }
    if ((millis() - pairingLedToggleMs) < 250) {
        return;
    }
    pairingLedToggleMs = millis();
    pairingLedOn = !pairingLedOn;
    STATUS_RGB.writePairingPhase(pairingLedOn);
}

void ZigbeeCoordinator::storeBoundDevice(zb_device_params_t *device) {
    if (device == nullptr) {
        return;
    }

    uint16_t shortAddr = device->short_addr;
    if (shortAddr == 0xFFFF || shortAddr == 0) {
        const uint16_t resolved = lookupShortByIeee(device->ieee_addr);
        if (resolved != 0 && resolved != 0xFFFF) {
            shortAddr = resolved;
        }
    }
    const uint8_t endpoint = device->endpoint;
    const bool incomingUsable = shortAddr != 0 && shortAddr != 0xFFFF
        && DeviceTopicMap::isUsableEndpoint(endpoint) && !isZeroIeee(device->ieee_addr);

    if (!incomingUsable) {
        // Do not allocate table slots for 0xFFFF/ep255 noise (boot rebind spam).
        return;
    }

    BoundZigbeeDevice *slot = findByIeee(device->ieee_addr);
    const bool isNewDevice = slot == nullptr;
    if (slot == nullptr) {
        slot = allocateBoundDevice();
    }
    if (slot == nullptr) {
        LOGGER.warning("Bound device table full");
        return;
    }

    if (isNewDevice) {
        BoundZigbeeDevice *savedNext = slot->next;
        free(slot->manufacturer);
        free(slot->model);
        memset(slot, 0, sizeof(BoundZigbeeDevice));
        slot->next = savedNext;
        memcpy(slot->ieee, device->ieee_addr, 8);
        slot->lastEmittedType = kZigbeeDeviceTypeNeverEmitted;
    }
    const bool wasIncomplete = !isNewDevice
        && (slot->shortAddr == 0 || slot->shortAddr == 0xFFFF
            || !DeviceTopicMap::isUsableEndpoint(slot->endpoint));
    slot->shortAddr = shortAddr;
    slot->endpoint = endpoint;
    slot->occupied = true;
    addKnownEndpoint(slot, endpoint);
    if (isNewDevice || wasIncomplete) {
        logDeviceEvent("join", slot->ieee, slot->shortAddr, slot->endpoint, registeredName(slot->ieee), registeredMap);
    }
    if (!applySavedDeviceClass(slot)
        && (slot->lastEmittedType == kZigbeeDeviceTypeNeverEmitted
            || slot->zigbeeType == ZigbeeDeviceTypeUnknown)) {
        startDescriptorProbe(slot);
    }
}

void ZigbeeCoordinator::emitDeviceJoin(BoundZigbeeDevice *slot) {
    if (slot == nullptr || deviceBoundHandler == nullptr) {
        return;
    }
    if (!zigbeeJoinShouldEmit(slot->lastEmittedType, slot->zigbeeType)) {
        return;
    }
    deviceBoundHandler(slot);
    slot->lastEmittedType = slot->zigbeeType;
    slot->pairingOffered = true;
    if (slot->zigbeeType != ZigbeeDeviceTypeUnknown) {
        slot->typeProbeDeadlineMs = 0;
    }
    char pairingEvent[40];
    snprintf(
        pairingEvent,
        sizeof(pairingEvent),
        "pairing type=%s",
        zigbeeDeviceTypeJsonId(slot->zigbeeType)
    );
    logDeviceEvent(pairingEvent, slot->ieee, slot->shortAddr, slot->endpoint, registeredName(slot->ieee), registeredMap);
    // Enqueue only — never pump/send ZCL from the join/ZDO callback path.
    queueBasicIdentityReads(slot);
}

void ZigbeeCoordinator::emitDeviceJoinIdentity(BoundZigbeeDevice *slot) {
    if (slot == nullptr || deviceBoundHandler == nullptr) {
        return;
    }
    if (zigbeeJoinShouldEmit(slot->lastEmittedType, slot->zigbeeType)) {
        emitDeviceJoin(slot);
        return;
    }
    deviceBoundHandler(slot);
    logDeviceEvent(
        "pairing identity",
        slot->ieee,
        slot->shortAddr,
        slot->endpoint,
        registeredName(slot->ieee),
        registeredMap
    );
}

bool ZigbeeCoordinator::interviewAllowedForIeee(const uint8_t ieee[8]) const {
    // Search open, registry not ready yet, or already registered.
    return pairingUntilMs != 0 || !registryReady || isRegistered(ieee);
}

void ZigbeeCoordinator::queueBasicIdentityReads(BoundZigbeeDevice *slot) {
    if (slot == nullptr || !slot->occupied || slot->basicIdentityQueued) {
        return;
    }
    if (!interviewAllowedForIeee(slot->ieee)) {
        slot->basicIdentityQueued = false;
        slot->typeProbeDeadlineMs = 0;
        return;
    }
    const char *existingManufacturer = deviceTopicCStr(slot->manufacturer);
    const char *existingModel = deviceTopicCStr(slot->model);
    if (existingManufacturer[0] != '\0' && existingModel[0] != '\0') {
        return;
    }
    uint8_t endpoint = slot->endpoint;
    if (!DeviceTopicMap::isUsableEndpoint(endpoint)) {
        if (slot->knownEndpointCount == 0) {
            return;
        }
        endpoint = slot->knownEndpoints[0];
    }
    if (!DeviceTopicMap::isUsableEndpoint(endpoint)) {
        return;
    }
    slot->basicIdentityQueued = true;
    // Wait long enough for dest-command contention; reply timeout alone is shorter.
    const unsigned long basicGiveUpMs = millis() + kBasicIdentityGiveUpMs;
    if (existingManufacturer[0] == '\0') {
        enqueueStatusRead(
            slot->ieee,
            endpoint,
            kZigbeeClusterBasic,
            kZigbeeAttrBasicManufacturerName
        );
    }
    if (existingModel[0] == '\0') {
        enqueueStatusRead(
            slot->ieee,
            endpoint,
            kZigbeeClusterBasic,
            kZigbeeAttrBasicModelIdentifier
        );
    }
    for (StatusReadItem *item = statusReadHead; item != nullptr; item = item->next) {
        if (!item->used || item->clusterId != kZigbeeClusterBasic) {
            continue;
        }
        if (memcmp(item->ieee, slot->ieee, 8) != 0) {
            continue;
        }
        item->giveUpMs = basicGiveUpMs;
    }
}

bool ZigbeeCoordinator::applyBasicIdentityAttribute(
    BoundZigbeeDevice *slot,
    uint16_t attributeId,
    const esp_zb_zcl_attribute_t *attribute
) {
    if (slot == nullptr || attribute == nullptr) {
        return false;
    }
    char **destination = nullptr;
    if (attributeId == kZigbeeAttrBasicManufacturerName) {
        destination = &slot->manufacturer;
    } else if (attributeId == kZigbeeAttrBasicModelIdentifier) {
        destination = &slot->model;
    } else {
        return false;
    }
    if (!copyZclCharStringAttr(destination, attribute, 31)) {
        return false;
    }
    emitDeviceJoinIdentity(slot);
    return true;
}

void ZigbeeCoordinator::handleBasicIdentityRead(const esp_zb_zcl_attribute_t *attribute) {
    if (attribute == nullptr) {
        return;
    }
    if (attribute->id != kZigbeeAttrBasicManufacturerName
        && attribute->id != kZigbeeAttrBasicModelIdentifier) {
        return;
    }
    StatusReadItem *inflight = nullptr;
    for (StatusReadItem *item = statusReadHead; item != nullptr; item = item->next) {
        if (!item->used || !item->inFlight || item->clusterId != kZigbeeClusterBasic) {
            continue;
        }
        if (item->attributeId == attribute->id) {
            inflight = item;
            break;
        }
        if (inflight == nullptr) {
            inflight = item;
        }
    }
    BoundZigbeeDevice *slot = nullptr;
    if (inflight != nullptr) {
        slot = findByIeee(inflight->ieee);
    } else {
        // Late reply after the status-read timeout: still apply if we asked for this attr.
        for (BoundZigbeeDevice *candidate = boundDeviceHead; candidate != nullptr; candidate = candidate->next) {
            if (!candidate->occupied || candidate->pendingBasicAttributeId != attribute->id) {
                continue;
            }
            slot = candidate;
            break;
        }
    }
    if (slot == nullptr) {
        return;
    }
    slot->pendingBasicAttributeId = 0;
    applyBasicIdentityAttribute(slot, attribute->id, attribute);
    if (inflight != nullptr) {
        completeStatusRead(inflight->ieee, kZigbeeClusterBasic, inflight->endpoint, attribute->id);
    }
}

uint8_t ZigbeeCoordinator::registeredZigbeeType(const uint8_t ieee[8]) const {
    if (registeredMap == nullptr || ieee == nullptr) {
        return ZigbeeDeviceTypeUnknown;
    }
    const DeviceTopicEntry *entry = registeredMap->findByIeee(ieee);
    if (entry == nullptr || !entry->used) {
        return ZigbeeDeviceTypeUnknown;
    }
    return entry->zigbeeType;
}

bool ZigbeeCoordinator::applySavedDeviceClass(BoundZigbeeDevice *slot) {
    if (slot == nullptr || registeredMap == nullptr) {
        return false;
    }
    const DeviceTopicEntry *entry = registeredMap->findByIeee(slot->ieee);
    if (entry == nullptr || !entry->used) {
        return false;
    }
    // Registered devices keep stored type forever (including unknown).
    const uint8_t savedType = entry->zigbeeType;
    slot->typeProbeDeadlineMs = 0;
    if (slot->zigbeeType == savedType && slot->lastEmittedType == savedType) {
        return true;
    }
    slot->zigbeeType = savedType;
    if (savedType != ZigbeeDeviceTypeUnknown) {
        emitDeviceJoin(slot);
    }
    return true;
}

void ZigbeeCoordinator::mergeBoundDeviceType(BoundZigbeeDevice *slot, uint8_t incomingType) {
    if (slot == nullptr) {
        return;
    }
    if (applySavedDeviceClass(slot)) {
        return;
    }
    // Application Device ID only: first mapped type wins; never replace via clusters/rank.
    if (incomingType == ZigbeeDeviceTypeUnknown || slot->zigbeeType != ZigbeeDeviceTypeUnknown) {
        return;
    }
    slot->zigbeeType = incomingType;
    emitDeviceJoin(slot);
}

ZigbeeCoordinator::DescriptorProbe *ZigbeeCoordinator::allocDescriptorProbe(uint16_t shortAddr) {
    return allocateDescriptorProbe(shortAddr);
}

void ZigbeeCoordinator::requestSimpleDescriptor(uint16_t shortAddr, uint8_t endpoint) {
    if (!DeviceTopicMap::isUsableEndpoint(endpoint)) {
        return;
    }
    DescriptorProbe *probe = allocDescriptorProbe(shortAddr);
    if (probe == nullptr) {
        return;
    }
    esp_zb_zdo_simple_desc_req_param_t request{};
    request.addr_of_interest = shortAddr;
    request.endpoint = endpoint;
    if (!tryZigbeeLock(20)) {
        LOGGER.warning("Zigbee lock failed for simple_desc; skipping");
        releaseDescriptorProbe(probe);
        return;
    }
    esp_zb_zdo_simple_desc_req(&request, onSimpleDescriptor, probe);
    releaseZigbeeLock();
}

void ZigbeeCoordinator::requestActiveEndpoints(uint16_t shortAddr) {
    DescriptorProbe *probe = allocDescriptorProbe(shortAddr);
    if (probe == nullptr) {
        return;
    }
    esp_zb_zdo_active_ep_req_param_t request{};
    request.addr_of_interest = shortAddr;
    if (!tryZigbeeLock(20)) {
        LOGGER.warning("Zigbee lock failed for active_ep; skipping");
        releaseDescriptorProbe(probe);
        return;
    }
    esp_zb_zdo_active_ep_req(&request, onActiveEndpoints, probe);
    releaseZigbeeLock();
}

void ZigbeeCoordinator::startDescriptorProbe(BoundZigbeeDevice *slot) {
    if (slot == nullptr || slot->shortAddr == 0 || slot->shortAddr == 0xFFFF) {
        return;
    }
    if (!interviewAllowedForIeee(slot->ieee)) {
        slot->basicIdentityQueued = false;
        slot->typeProbeDeadlineMs = 0;
        return;
    }
    if (slot->typeProbeDeadlineMs != 0) {
        return;
    }
    slot->typeProbeDeadlineMs = millis() + kTypeProbeTimeoutMs;
    requestActiveEndpoints(slot->shortAddr);
}

void ZigbeeCoordinator::serviceTypeProbes() {
    const unsigned long nowMs = millis();
    for (BoundZigbeeDevice *slot = boundDeviceHead; slot != nullptr; slot = slot->next) {
        if (!slot->occupied || slot->typeProbeDeadlineMs == 0) {
            continue;
        }
        if ((long)(nowMs - slot->typeProbeDeadlineMs) < 0) {
            continue;
        }
        slot->typeProbeDeadlineMs = 0;
        emitDeviceJoin(slot);
    }
}

void ZigbeeCoordinator::onActiveEndpoints(
    esp_zb_zdp_status_t zdoStatus,
    uint8_t epCount,
    uint8_t *epIdList,
    void *userCtx
) {
    DescriptorProbe *probe = static_cast<DescriptorProbe *>(userCtx);
    if (probe == nullptr || probe->owner == nullptr) {
        return;
    }
    ZigbeeCoordinator *coordinator = probe->owner;
    CallbackScope callbackScope(*coordinator);
    const uint16_t shortAddr = probe->shortAddr;
    coordinator->releaseDescriptorProbe(probe);
    BoundZigbeeDevice *slot = coordinator->findByShortAddr(shortAddr);
    if (zdoStatus != ESP_ZB_ZDP_STATUS_SUCCESS || epIdList == nullptr || epCount == 0) {
        if (slot != nullptr) {
            coordinator->requestSimpleDescriptor(shortAddr, slot->endpoint);
        }
        return;
    }
    for (uint8_t i = 0; i < epCount; i++) {
        coordinator->addKnownEndpoint(slot, epIdList[i]);
        coordinator->requestSimpleDescriptor(shortAddr, epIdList[i]);
    }
}

void ZigbeeCoordinator::onSimpleDescriptor(
    esp_zb_zdp_status_t zdoStatus,
    esp_zb_af_simple_desc_1_1_t *simpleDesc,
    void *userCtx
) {
    DescriptorProbe *probe = static_cast<DescriptorProbe *>(userCtx);
    if (probe == nullptr || probe->owner == nullptr) {
        return;
    }
    ZigbeeCoordinator *coordinator = probe->owner;
    CallbackScope callbackScope(*coordinator);
    const uint16_t shortAddr = probe->shortAddr;
    coordinator->releaseDescriptorProbe(probe);
    if (zdoStatus != ESP_ZB_ZDP_STATUS_SUCCESS || simpleDesc == nullptr) {
        return;
    }
    BoundZigbeeDevice *slot = coordinator->findByShortAddr(shortAddr);
    if (slot == nullptr) {
        return;
    }
    // Type from Application Device ID only (ZDO Simple Descriptor) — not clusters.
    coordinator->mergeBoundDeviceType(
        slot,
        zigbeeDeviceTypeFromHaDeviceId(simpleDesc->app_device_id)
    );
    coordinator->addKnownEndpoint(slot, simpleDesc->endpoint);
    const uint8_t clusterTotal =
        (uint8_t)(simpleDesc->app_input_cluster_count + simpleDesc->app_output_cluster_count);
    if (simpleDesc->app_cluster_list != nullptr) {
        for (uint8_t clusterIndex = 0; clusterIndex < clusterTotal; clusterIndex++) {
            if (simpleDesc->app_cluster_list[clusterIndex] == kZigbeeClusterPowerConfig) {
                slot->hasPowerConfig = true;
                break;
            }
        }
    }
}

void ZigbeeCoordinator::refreshBoundDevices() {
    std::list<zb_device_params_t *> boundLights = zigbeeSwitch.getBoundDevices();
    for (zb_device_params_t *device : boundLights) {
        storeBoundDevice(device);
    }
}

void ZigbeeCoordinator::refreshRegisteredShorts() {
    if (registeredMap == nullptr) {
        return;
    }
    if (!tryZigbeeLock(kZigbeeLockMsShort)) {
        LOGGER.warning("Zigbee lock failed for registered short refresh");
        return;
    }
    int slotIndex = registeredMap->nextUsedIndex(0);
    while (slotIndex >= 0) {
        DeviceTopicEntry *entry = registeredMap->slotAt(slotIndex);
        if (entry != nullptr && entry->used) {
            const uint16_t resolvedShort = lookupShortByIeeeUnlocked(entry->ieee);
            if (resolvedShort != 0 && resolvedShort != 0xFFFF) {
                rememberShortIeee(resolvedShort, entry->ieee, 0);
            }
        }
        slotIndex = registeredMap->nextUsedIndex(slotIndex + 1);
    }
    esp_zb_nwk_info_iterator_t iterator = ESP_ZB_NWK_INFO_ITERATOR_INIT;
    esp_zb_nwk_neighbor_info_t neighbor{};
    while (esp_zb_nwk_get_next_neighbor(&iterator, &neighbor) == ESP_OK) {
        if (isZeroIeee(neighbor.ieee_addr) || neighbor.short_addr == 0 || neighbor.short_addr == 0xFFFF) {
            continue;
        }
        if (registeredMap->findByIeee(neighbor.ieee_addr) != nullptr) {
            rememberShortIeee(neighbor.short_addr, neighbor.ieee_addr, 0);
        }
    }
    releaseZigbeeLock();
}

void ZigbeeCoordinator::releaseStatusReadsForIeee(const uint8_t ieee[8]) {
    if (ieee == nullptr) {
        return;
    }
    StatusReadItem *item = statusReadHead;
    while (item != nullptr) {
        StatusReadItem *next = item->next;
        if (item->used && memcmp(item->ieee, ieee, 8) == 0) {
            releaseStatusRead(item);
        }
        item = next;
    }
}

void ZigbeeCoordinator::updateLibraryBoundShort(const uint8_t ieee[8], uint16_t shortAddr) {
    if (ieee == nullptr || shortAddr == 0 || shortAddr == 0xFFFF) {
        return;
    }
    std::list<zb_device_params_t *> boundLights = zigbeeSwitch.getBoundDevices();
    for (zb_device_params_t *device : boundLights) {
        if (device != nullptr && memcmp(device->ieee_addr, ieee, 8) == 0) {
            device->short_addr = shortAddr;
        }
    }
}

void ZigbeeCoordinator::refreshIdentityAfterShortChange(BoundZigbeeDevice *slot) {
    if (slot == nullptr || !slot->occupied) {
        return;
    }
    releaseStatusReadsForIeee(slot->ieee);
    slot->pendingBasicAttributeId = 0;
    slot->basicIdentityRetries = 0;
    slot->basicIdentityQueued = false;
    const char *manufacturer = deviceTopicCStr(slot->manufacturer);
    const char *model = deviceTopicCStr(slot->model);
    if (manufacturer[0] == '\0' || model[0] == '\0') {
        queueBasicIdentityReads(slot);
    } else if (pairingUntilMs != 0 && !(registryReady && isRegistered(slot->ieee))) {
        // Re-emit known identity so Search found-list shows manuf/model again after clear.
        emitDeviceJoinIdentity(slot);
    }
}

void ZigbeeCoordinator::syncPairingNeighborShorts() {
    if (pairingUntilMs == 0 || !started) {
        return;
    }
    if (!tryZigbeeLock(kZigbeeLockMsShort)) {
        return;
    }
    esp_zb_nwk_info_iterator_t iterator = ESP_ZB_NWK_INFO_ITERATOR_INIT;
    esp_zb_nwk_neighbor_info_t neighbor{};
    while (esp_zb_nwk_get_next_neighbor(&iterator, &neighbor) == ESP_OK) {
        if (isZeroIeee(neighbor.ieee_addr)
            || neighbor.short_addr == 0
            || neighbor.short_addr == 0xFFFF) {
            continue;
        }
        BoundZigbeeDevice *slot = findByIeee(neighbor.ieee_addr);
        if (slot == nullptr) {
            if (registryReady && isRegistered(neighbor.ieee_addr)) {
                rememberShortIeee(neighbor.short_addr, neighbor.ieee_addr, 0);
                continue;
            }
            zb_device_params_t device{};
            memcpy(device.ieee_addr, neighbor.ieee_addr, 8);
            device.short_addr = neighbor.short_addr;
            device.endpoint = 1;
            storeBoundDevice(&device);
            continue;
        }
        if (!slot->occupied) {
            continue;
        }
        if (slot->shortAddr == neighbor.short_addr) {
            continue;
        }
        LOGGER.info(
            "Neighbor short sync ieee=" + formatIeeeText(neighbor.ieee_addr)
            + " nwk=0x" + String(neighbor.short_addr, HEX)
        );
        slot->shortAddr = neighbor.short_addr;
        updateLibraryBoundShort(neighbor.ieee_addr, neighbor.short_addr);
        refreshIdentityAfterShortChange(slot);
    }
    releaseZigbeeLock();
}

void ZigbeeCoordinator::dispatch() {
    updatePairingLed();
    serviceCommandFlights();
    serviceTypeProbes();
    syncPairingNeighborShorts();
    servicePendingRebind();
    if (!started) {
        return;
    }
    for (BoundZigbeeDevice *bound = boundDeviceHead; bound != nullptr; bound = bound->next) {
        if (!bound->occupied || !bound->basicIdentityQueued) {
            continue;
        }
        const char *manufacturer = deviceTopicCStr(bound->manufacturer);
        const char *model = deviceTopicCStr(bound->model);
        if (manufacturer[0] != '\0' && model[0] != '\0') {
            bound->basicIdentityQueued = false;
            continue;
        }
        bool hasBasicQueued = false;
        for (StatusReadItem *queued = statusReadHead; queued != nullptr; queued = queued->next) {
            if (!queued->used || queued->clusterId != kZigbeeClusterBasic) {
                continue;
            }
            if (memcmp(queued->ieee, bound->ieee, 8) == 0) {
                hasBasicQueued = true;
                break;
            }
        }
        if (hasBasicQueued) {
            continue;
        }
        // Flag stayed true after timeout/drop with an empty list — was permanently stuck at
        // retries>=1. Allow several re-queues; Search also resets retries (startPairingWindow).
        if (bound->basicIdentityRetries >= kMaxBasicIdentityRetries) {
            bound->basicIdentityQueued = false;
            continue;
        }
        bound->basicIdentityRetries++;
        bound->basicIdentityQueued = false;
        queueBasicIdentityReads(bound);
    }
    if ((millis() - lastRefreshMs) < 10000) {
        return;
    }
    lastRefreshMs = millis();
    if (zigbeeSwitch.bound()) {
        refreshBoundDevices();
    }
    refreshRegisteredShorts();
}

BoundZigbeeDevice *ZigbeeCoordinator::findByIeee(const uint8_t ieee[8]) {
    for (BoundZigbeeDevice *device = boundDeviceHead; device != nullptr; device = device->next) {
        if (device->occupied && memcmp(device->ieee, ieee, 8) == 0) {
            return device;
        }
    }
    return nullptr;
}

BoundZigbeeDevice *ZigbeeCoordinator::findByShortAddr(uint16_t shortAddr) {
    for (BoundZigbeeDevice *device = boundDeviceHead; device != nullptr; device = device->next) {
        if (device->occupied && device->shortAddr == shortAddr) {
            return device;
        }
    }
    return nullptr;
}

void ZigbeeCoordinator::rememberShortIeee(uint16_t shortAddr, const uint8_t ieee[8], uint8_t endpoint) {
    if (ieee == nullptr || isZeroIeee(ieee) || shortAddr == 0 || shortAddr == 0xFFFF) {
        return;
    }
    for (BoundZigbeeDevice *other = boundDeviceHead; other != nullptr; other = other->next) {
        if (!other->occupied || other->shortAddr != shortAddr) {
            continue;
        }
        if (!DeviceTopicMap::ieeeEqual(other->ieee, ieee)) {
            other->shortAddr = 0;
        }
    }
    BoundZigbeeDevice *slot = findByIeee(ieee);
    if (slot == nullptr) {
        slot = findByShortAddr(shortAddr);
    }
    if (slot == nullptr) {
        slot = allocateBoundDevice();
    }
    if (slot == nullptr) {
        return;
    }
    memcpy(slot->ieee, ieee, 8);
    slot->shortAddr = shortAddr;
    if (DeviceTopicMap::isUsableEndpoint(endpoint)) {
        slot->endpoint = endpoint;
        addKnownEndpoint(slot, endpoint);
    }
    slot->occupied = true;
}

bool ZigbeeCoordinator::fillIeeeFromNeighbor(uint16_t shortAddr, uint8_t ieee[8]) const {
    if (ieee == nullptr || shortAddr == 0 || shortAddr == 0xFFFF) {
        return false;
    }
    esp_zb_nwk_info_iterator_t iterator = ESP_ZB_NWK_INFO_ITERATOR_INIT;
    esp_zb_nwk_neighbor_info_t neighbor{};
    while (esp_zb_nwk_get_next_neighbor(&iterator, &neighbor) == ESP_OK) {
        if (neighbor.short_addr != shortAddr || isZeroIeee(neighbor.ieee_addr)) {
            continue;
        }
        memcpy(ieee, neighbor.ieee_addr, 8);
        return true;
    }
    return false;
}

bool ZigbeeCoordinator::fillIeeeFromUniqueUnresolved(uint8_t ieee[8]) {
    if (ieee == nullptr || registeredMap == nullptr) {
        return false;
    }
    const DeviceTopicEntry *orphan = nullptr;
    int orphanCount = 0;
    int slotIndex = registeredMap->nextUsedIndex(0);
    while (slotIndex >= 0) {
        DeviceTopicEntry *entry = registeredMap->slotAt(slotIndex);
        if (entry != nullptr && entry->used && !isZeroIeee(entry->ieee)) {
            const uint16_t mappedShort = esp_zb_address_short_by_ieee(entry->ieee);
            BoundZigbeeDevice *known = findByIeee(entry->ieee);
            const bool hasBoundShort = known != nullptr && known->shortAddr != 0 && known->shortAddr != 0xFFFF;
            if ((mappedShort == 0 || mappedShort == 0xFFFF) && !hasBoundShort) {
                orphan = entry;
                orphanCount++;
            }
        }
        slotIndex = registeredMap->nextUsedIndex(slotIndex + 1);
    }
    if (orphanCount != 1 || orphan == nullptr) {
        return false;
    }
    memcpy(ieee, orphan->ieee, 8);
    return true;
}

void ZigbeeCoordinator::resolveIeeeFromSource(esp_zb_zcl_addr_t source, uint8_t ieee[8], uint16_t *shortAddr) {
    memset(ieee, 0, 8);
    *shortAddr = 0;
    if (source.addr_type == ESP_ZB_ZCL_ADDR_TYPE_IEEE) {
        memcpy(ieee, source.u.ieee_addr, 8);
        BoundZigbeeDevice *known = findByIeee(ieee);
        if (known != nullptr) {
            *shortAddr = known->shortAddr;
        }
        if (*shortAddr == 0 || *shortAddr == 0xFFFF) {
            const uint16_t resolvedShort = esp_zb_address_short_by_ieee(ieee);
            if (resolvedShort != 0 && resolvedShort != 0xFFFF) {
                *shortAddr = resolvedShort;
            }
        }
        if (!isZeroIeee(ieee)) {
            rememberShortIeee(*shortAddr, ieee, 0);
            return;
        }
    }
    *shortAddr = source.u.short_addr;
    BoundZigbeeDevice *known = findByShortAddr(*shortAddr);
    if (known != nullptr && !isZeroIeee(known->ieee)) {
        memcpy(ieee, known->ieee, 8);
        return;
    }
    if (*shortAddr != 0 && *shortAddr != 0xFFFF) {
        uint8_t resolvedIeee[8];
        memset(resolvedIeee, 0, sizeof(resolvedIeee));
        if (esp_zb_ieee_address_by_short(*shortAddr, resolvedIeee) == ESP_OK && !isZeroIeee(resolvedIeee)) {
            memcpy(ieee, resolvedIeee, 8);
            rememberShortIeee(*shortAddr, ieee, 0);
            return;
        }
        if (registeredMap != nullptr) {
            int slotIndex = registeredMap->nextUsedIndex(0);
            while (slotIndex >= 0) {
                DeviceTopicEntry *entry = registeredMap->slotAt(slotIndex);
                if (entry != nullptr && entry->used) {
                    const uint16_t mappedShort = esp_zb_address_short_by_ieee(entry->ieee);
                    if (mappedShort == *shortAddr) {
                        memcpy(ieee, entry->ieee, 8);
                        rememberShortIeee(*shortAddr, ieee, 0);
                        return;
                    }
                }
                slotIndex = registeredMap->nextUsedIndex(slotIndex + 1);
            }
        }
        for (BoundZigbeeDevice *device = boundDeviceHead; device != nullptr; device = device->next) {
            if (!device->occupied || isZeroIeee(device->ieee)) {
                continue;
            }
            if (device->shortAddr == 0 || device->shortAddr == 0xFFFF) {
                const uint16_t mappedShort = esp_zb_address_short_by_ieee(device->ieee);
                if (mappedShort == *shortAddr) {
                    memcpy(ieee, device->ieee, 8);
                    rememberShortIeee(*shortAddr, ieee, 0);
                    return;
                }
            }
        }
        if (fillIeeeFromNeighbor(*shortAddr, ieee)) {
            rememberShortIeee(*shortAddr, ieee, 0);
            return;
        }
        if (fillIeeeFromUniqueUnresolved(ieee)) {
            rememberShortIeee(*shortAddr, ieee, 0);
        }
    }
}

void ZigbeeCoordinator::offerPairingIfNeeded(const uint8_t ieee[8]) {
    BoundZigbeeDevice *slot = findByIeee(ieee);
    if (slot == nullptr) {
        return;
    }
    const bool usableIdentity = slot->shortAddr != 0 && slot->shortAddr != 0xFFFF
        && DeviceTopicMap::isUsableEndpoint(slot->endpoint) && !isZeroIeee(slot->ieee);
    if (!usableIdentity) {
        return;
    }
    if (!applySavedDeviceClass(slot)
        && (slot->lastEmittedType == kZigbeeDeviceTypeNeverEmitted
            || slot->zigbeeType == ZigbeeDeviceTypeUnknown)) {
        startDescriptorProbe(slot);
    }
}

void ZigbeeCoordinator::adoptReportIdentity(const uint8_t ieee[8], uint16_t shortAddr, uint8_t endpoint) {
    if (ieee == nullptr || isZeroIeee(ieee) || shortAddr == 0 || shortAddr == 0xFFFF) {
        return;
    }
    rememberShortIeee(shortAddr, ieee, endpoint);
    BoundZigbeeDevice *reportSlot = findByIeee(ieee);
    addKnownEndpoint(reportSlot, endpoint);
    offerPairingIfNeeded(ieee);
}

void ZigbeeCoordinator::setRegisteredMap(DeviceTopicMap *deviceMap) {
    registeredMap = deviceMap;
}

void ZigbeeCoordinator::clearRegisteredDevices() {
    if (registeredMap != nullptr) {
        registeredMap->clearAll();
    }
    registryReady = false;
}

void ZigbeeCoordinator::upsertRegisteredDevice(const DeviceTopicEntry *entry) {
    if (registeredMap == nullptr || entry == nullptr || !entry->used) {
        return;
    }
    if (registeredMap->upsertFromEntry(entry, false) == nullptr) {
        LOGGER.warning("Registered device table full");
        return;
    }
    if (DeviceTopicMap::isUsableShortAddr(entry->shortAddr)) {
        rememberShortIeee(entry->shortAddr, entry->ieee, 0);
    }
    applySavedDeviceClass(findByIeee(entry->ieee));
    queueDeviceStatusReads(entry);
}

void ZigbeeCoordinator::removeRegisteredDevice(const uint8_t ieee[8]) {
    if (registeredMap == nullptr || ieee == nullptr) {
        return;
    }
    registeredMap->removeByIeee(ieee);
}

void ZigbeeCoordinator::markRegistryReady() {
    // Host pushAll sends ENTRY per device with no LAST. Calling this on every ENTRY
    // used to re-log "Serving N" and re-pump status reads N times; USB console TX
    // then held main long enough that IDLE missed the 30s task WDT.
    const bool firstReady = !registryReady;
    registryReady = true;
    if (!firstReady) {
        return;
    }
    const int count = registeredMap != nullptr ? registeredMap->usedCount() : 0;
    LOGGER.info("Serving " + String(count) + " registered device(s)");
    maybeStartStatusRefresh();
}

bool ZigbeeCoordinator::isRegistered(const uint8_t ieee[8]) const {
    return registeredName(ieee) != nullptr;
}

const char *ZigbeeCoordinator::registeredName(const uint8_t ieee[8]) const {
    if (ieee == nullptr || registeredMap == nullptr) {
        return nullptr;
    }
    const DeviceTopicEntry *entry = registeredMap->findByIeee(ieee);
    if (entry == nullptr) {
        return nullptr;
    }
    return deviceTopicCStr(entry->friendlyName);
}

void ZigbeeCoordinator::handleIasZoneStatus(
    const esp_zb_zcl_ias_zone_status_change_notification_message_t *message
) {
    if (message == nullptr) {
        return;
    }
    CallbackScope callbackScope(*this);
    uint8_t ieee[8];
    uint16_t shortAddr = 0;
    resolveIeeeFromSource(message->info.src_address, ieee, &shortAddr);
    adoptReportIdentity(ieee, shortAddr, message->info.src_endpoint);
    const bool alarm = (message->zone_status & ESP_ZB_ZCL_IAS_ZONE_ZONE_STATUS_ALARM1) != 0;
    char eventName[96];
    formatAttrEventName(
        eventName,
        sizeof(eventName),
        ESP_ZB_ZCL_CLUSTER_ID_IAS_ZONE,
        ESP_ZB_ZCL_ATTR_IAS_ZONE_ZONESTATUS_ID,
        (uint32_t)message->zone_status
    );
    logDeviceEvent(eventName, ieee, shortAddr, message->info.src_endpoint, registeredName(ieee), registeredMap);
    pulseInboundDevice(ieee);
    if (lightStateHandler != nullptr) {
        lightStateHandler(alarm ? "LEAK" : "DRY", ieee, message->info.src_endpoint, shortAddr, message->info.header.rssi);
    }
}

void ZigbeeCoordinator::handleIasZoneEnroll(
    ZigbeeEP *endpoint,
    const esp_zb_zcl_ias_zone_enroll_request_message_t *message
) {
    if (endpoint == nullptr || message == nullptr) {
        return;
    }
    CallbackScope callbackScope(*this);
    uint8_t ieee[8];
    uint16_t shortAddr = 0;
    resolveIeeeFromSource(message->info.src_address, ieee, &shortAddr);
    if (shortAddr == 0 || shortAddr == 0xFFFF) {
        shortAddr = message->info.src_address.u.short_addr;
    }
    adoptReportIdentity(ieee, shortAddr, message->info.src_endpoint);
    const uint8_t zoneId = nextIasZoneId;
    if (nextIasZoneId < 254) {
        nextIasZoneId++;
    }
    uint8_t enrollPayload[2];
    enrollPayload[0] = (uint8_t)ESP_ZB_ZCL_IAS_ZONE_ENROLL_RESPONSE_CODE_SUCCESS;
    enrollPayload[1] = zoneId;
    bool sentEnroll = false;
    if (!isZeroIeee(ieee)) {
        sentEnroll = sendZclWithoutApsAck(
            ZB_APS_ADDR_MODE_64_ENDP_PRESENT,
            ieee,
            0,
            message->info.src_endpoint,
            endpoint->getEndpoint(),
            ESP_ZB_ZCL_CLUSTER_ID_IAS_ZONE,
            true,
            ESP_ZB_ZCL_CMD_IAS_ZONE_ZONE_ENROLL_RESPONSE_ID,
            enrollPayload,
            2
        );
    } else {
        sentEnroll = sendZclWithoutApsAck(
            ZB_APS_ADDR_MODE_16_ENDP_PRESENT,
            nullptr,
            shortAddr,
            message->info.src_endpoint,
            endpoint->getEndpoint(),
            ESP_ZB_ZCL_CLUSTER_ID_IAS_ZONE,
            true,
            ESP_ZB_ZCL_CMD_IAS_ZONE_ZONE_ENROLL_RESPONSE_ID,
            enrollPayload,
            2
        );
    }
    if (sentEnroll) {
        STATUS_RGB.pulsePacketToDevice();
    }
    char eventName[48];
    snprintf(
        eventName,
        sizeof(eventName),
        "enroll zoneType=0x%04X zone=%u",
        (unsigned int)message->zone_type,
        (unsigned int)zoneId
    );
    logDeviceEvent(eventName, ieee, shortAddr, message->info.src_endpoint, registeredName(ieee), registeredMap);
    pulseInboundDevice(ieee);
    if (!isZeroIeee(ieee) && DeviceTopicMap::isUsableEndpoint(message->info.src_endpoint)) {
        zb_device_params_t enrollDevice{};
        memcpy(enrollDevice.ieee_addr, ieee, 8);
        enrollDevice.short_addr = shortAddr;
        enrollDevice.endpoint = message->info.src_endpoint;
        storeBoundDevice(&enrollDevice);
    }
}

void ZigbeeCoordinator::handleAttributeReport(
    uint16_t clusterId,
    const esp_zb_zcl_attribute_t *attribute,
    uint8_t srcEndpoint,
    esp_zb_zcl_addr_t srcAddress
) {
    if (attribute == nullptr) {
        return;
    }
    CallbackScope callbackScope(*this);
    uint8_t ieee[8];
    uint16_t shortAddr = 0;
    resolveIeeeFromSource(srcAddress, ieee, &shortAddr);
    const bool haveAttributeValue = attribute->data.value != nullptr && attribute->data.size > 0;
    uint32_t value = 0;
    if (haveAttributeValue) {
        const size_t copySize = attribute->data.size > 4 ? 4 : attribute->data.size;
        memcpy(&value, attribute->data.value, copySize);
    }
    srcEndpoint = statusReportEndpoint(ieee, clusterId, srcEndpoint);
    const bool onOffAttribute = clusterId == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF
        && attribute->id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID
        && haveAttributeValue;
    const bool suppressOnOff = onOffAttribute
        && suppressStatusReplacement(ieee, srcEndpoint, clusterId, value);
    adoptReportIdentity(ieee, shortAddr, srcEndpoint);
    completeStatusRead(ieee, clusterId, srcEndpoint);
    BoundZigbeeDevice *slot = findByIeee(ieee);
    // Basic is identity/metadata only (ApplicationVersion, ZCLVersion, manuf/model, …).
    // Never forward it as channel status — mature gateways keep appVersion off On/Off state.
    if (clusterId == kZigbeeClusterBasic) {
        char eventName[96];
        formatAttrEventName(eventName, sizeof(eventName), clusterId, attribute->id, value);
        logDeviceEvent(eventName, ieee, shortAddr, srcEndpoint, registeredName(ieee), registeredMap);
        pulseInboundDevice(ieee);
        if (attribute->id == kZigbeeAttrBasicManufacturerName
            || attribute->id == kZigbeeAttrBasicModelIdentifier) {
            applyBasicIdentityAttribute(slot, attribute->id, attribute);
        }
        return;
    }
    char eventName[96];
    formatAttrEventName(eventName, sizeof(eventName), clusterId, attribute->id, value);
    logDeviceEvent(eventName, ieee, shortAddr, srcEndpoint, registeredName(ieee), registeredMap);
    pulseInboundDevice(ieee);
    if (lightStateHandler == nullptr) {
        return;
    }
    if (onOffAttribute) {
        if (!suppressOnOff) {
            lightStateHandler(value != 0 ? "ON" : "OFF", ieee, srcEndpoint, shortAddr, rssiForShortAddr(shortAddr));
        }
        return;
    }
    if (clusterId == ESP_ZB_ZCL_CLUSTER_ID_POWER_CONFIG
        && attribute->id == ESP_ZB_ZCL_ATTR_POWER_CONFIG_BATTERY_PERCENTAGE_REMAINING_ID
        && zigbeeBatteryPercentageRemainingValid(value)) {
        char batteryMessage[16];
        snprintf(
            batteryMessage,
            sizeof(batteryMessage),
            "BATTERY %u",
            zigbeeBatteryPercentageFromRemaining(value)
        );
        lightStateHandler(batteryMessage, ieee, srcEndpoint, shortAddr, rssiForShortAddr(shortAddr));
        return;
    }
    if (clusterId == kZigbeeClusterIasZone && attribute->id == kZigbeeAttrIasZoneStatus) {
        const bool alarm = (value & ESP_ZB_ZCL_IAS_ZONE_ZONE_STATUS_ALARM1) != 0;
        lightStateHandler(alarm ? "LEAK" : "DRY", ieee, srcEndpoint, shortAddr, rssiForShortAddr(shortAddr));
        return;
    }
    if (clusterId == kZigbeeClusterWindowCovering
        && (attribute->id == kZigbeeAttrCurrentPositionLiftPercentage
            || attribute->id == kZigbeeAttrWindowCoveringMoveStatus)) {
        BoundZigbeeDevice *coveringSlot = findByIeee(ieee);
        BoundZigbeeDevice::CoveringStatus *coveringStatus = coveringStatusFor(coveringSlot, srcEndpoint);
        const bool isPosition = attribute->id == kZigbeeAttrCurrentPositionLiftPercentage;
        if (coveringStatus != nullptr) {
            if (isPosition) {
                coveringStatus->hasPosition = true;
                coveringStatus->positionPercent = (uint8_t)zigbeeWindowCoveringPositionPercent(value);
            } else {
                coveringStatus->hasMove = true;
                coveringStatus->moveStatus = (uint8_t)value;
            }
        }
        char coveringMessage[SPI_DEVICE_MESSAGE_MAX];
        coveringMessage[0] = '\0';
        if (isPosition) {
            zigbeeWindowCoveringFormatPosition(
                coveringMessage,
                sizeof(coveringMessage),
                zigbeeWindowCoveringPositionPercent(value)
            );
        } else {
            zigbeeWindowCoveringFormatMoveStatus(coveringMessage, sizeof(coveringMessage), value);
        }
        if (coveringMessage[0] != '\0' && lightStateHandler != nullptr) {
            lightStateHandler(coveringMessage, ieee, srcEndpoint, shortAddr, rssiForShortAddr(shortAddr));
        }
        return;
    }
    // Always shape measurement/attr reports with cl/attr/val (raw ZCL) so the host can
    // match reportableData rows and convert. Host still writes converted endpoint status.
    if (lightStateHandler != nullptr && haveAttributeValue) {
        char attrMessage[80];
        snprintf(
            attrMessage,
            sizeof(attrMessage),
            "cl=0x%04X,attr=0x%04X,val=0x%lX",
            (unsigned int)clusterId,
            (unsigned int)attribute->id,
            (unsigned long)value
        );
        lightStateHandler(attrMessage, ieee, srcEndpoint, shortAddr, rssiForShortAddr(shortAddr));
    }
}

void ZigbeeCoordinator::handleLightStateWithSource(bool on, uint8_t endpoint, esp_zb_zcl_addr_t source) {
    CallbackScope callbackScope(*this);
    uint8_t ieee[8];
    uint16_t shortAddr = 0;
    resolveIeeeFromSource(source, ieee, &shortAddr);
    endpoint = statusReportEndpoint(ieee, ESP_ZB_ZCL_CLUSTER_ID_ON_OFF, endpoint);
    const uint32_t onOffValue = on ? 1u : 0u;
    const bool suppressOnOff = suppressStatusReplacement(
        ieee,
        endpoint,
        ESP_ZB_ZCL_CLUSTER_ID_ON_OFF,
        onOffValue
    );
    adoptReportIdentity(ieee, shortAddr, endpoint);
    completeStatusRead(ieee, ESP_ZB_ZCL_CLUSTER_ID_ON_OFF, endpoint);
    char eventName[96];
    formatAttrEventName(
        eventName,
        sizeof(eventName),
        ESP_ZB_ZCL_CLUSTER_ID_ON_OFF,
        ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID,
        on ? 1u : 0u
    );
    logDeviceEvent(eventName, ieee, shortAddr, endpoint, registeredName(ieee), registeredMap);
    pulseInboundDevice(ieee);
    if (lightStateHandler != nullptr && !suppressOnOff) {
        lightStateHandler(on ? "ON" : "OFF", ieee, endpoint, shortAddr, rssiForShortAddr(shortAddr));
    }
}

void ZigbeeCoordinator::pulseInboundDevice(const uint8_t ieee[8]) {
    if (ieee != nullptr && isRegistered(ieee)) {
        STATUS_RGB.pulseKnownDevicePacket();
        return;
    }
    STATUS_RGB.pulsePacketReceived();
}

int8_t ZigbeeCoordinator::rssiForShortAddr(uint16_t shortAddr) const {
    if (shortAddr == 0 || shortAddr == 0xFFFF) {
        return 0;
    }
    esp_zb_nwk_info_iterator_t iterator = ESP_ZB_NWK_INFO_ITERATOR_INIT;
    esp_zb_nwk_neighbor_info_t neighbor{};
    while (esp_zb_nwk_get_next_neighbor(&iterator, &neighbor) == ESP_OK) {
        if (neighbor.short_addr == shortAddr) {
            return neighbor.rssi;
        }
    }
    return 0;
}

bool ZigbeeCoordinator::controlOnOff(const uint8_t ieee[8], const char *command, uint8_t endpoint) {
    if (!started) {
        LOGGER.warning("Zigbee is not started");
        return false;
    }
    BoundZigbeeDevice *device = findByIeee(ieee);
    if (device == nullptr) {
        LOGGER.warning("No bound Zigbee device for command");
        return false;
    }
    if (registryReady && !isRegistered(ieee)) {
        LOGGER.warning("Command ignored; device is not registered");
        return false;
    }

    uint8_t targetEndpoint = endpoint;
    if (!DeviceTopicMap::isUsableEndpoint(targetEndpoint)) {
        targetEndpoint = device->endpoint;
    }
    if (!DeviceTopicMap::isUsableEndpoint(targetEndpoint)) {
        LOGGER.warning("No usable Zigbee endpoint for command");
        return false;
    }

    const char *body = command != nullptr ? command : "";
    String action = String(body);
    action.trim();
    String actionLower = action;
    actionLower.toLowerCase();
    if (actionLower != "on" && actionLower != "1" && actionLower != "true" && actionLower != "off"
        && actionLower != "0" && actionLower != "false" && actionLower != "toggle") {
        return true;
    }
    DestCommandSlot *slot = destSlotFor(device->ieee, targetEndpoint, true);
    if (slot == nullptr) {
        return false;
    }
    if (slot->inFlight || !radioFlightBudgetAvailable()) {
        stashNextOnOff(slot, action.c_str());
        return true;
    }
    return transmitOnOff(slot, action.c_str());
}

bool ZigbeeCoordinator::writeAttribute(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint16_t attributeId,
    uint8_t dataType,
    uint32_t attributeValue
) {
    if (!started) {
        LOGGER.warning("Zigbee is not started");
        return false;
    }
    BoundZigbeeDevice *device = findByIeee(ieee);
    if (device == nullptr) {
        LOGGER.warning("No bound Zigbee device for command");
        return false;
    }
    if (registryReady && !isRegistered(ieee)) {
        LOGGER.warning("Command ignored; device is not registered");
        return false;
    }

    uint8_t targetEndpoint = endpoint;
    if (!DeviceTopicMap::isUsableEndpoint(targetEndpoint)) {
        targetEndpoint = device->endpoint;
    }
    if (!DeviceTopicMap::isUsableEndpoint(targetEndpoint)) {
        LOGGER.warning("No usable Zigbee endpoint for command");
        return false;
    }

    DestCommandSlot *slot = destSlotFor(device->ieee, targetEndpoint, true);
    if (slot == nullptr) {
        return false;
    }
    if (slot->inFlight || !radioFlightBudgetAvailable()) {
        stashNextWriteAttr(slot, clusterId, attributeId, dataType, attributeValue);
        return true;
    }
    return transmitWriteAttr(slot, clusterId, attributeId, dataType, attributeValue);
}

bool ZigbeeCoordinator::readAttribute(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint16_t attributeId
) {
    if (!started) {
        LOGGER.warning("Zigbee is not started");
        return false;
    }
    if (clusterId == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF
        && attributeId == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID
        && statusReadAlreadyIssued(ieee)) {
        LOGGER.info("Skip later On/Off status read; boot pass already queued");
        return true;
    }
    if (!enqueueStatusRead(ieee, endpoint, clusterId, attributeId)) {
        return false;
    }
    pumpStatusReads();
    return true;
}

bool ZigbeeCoordinator::trySendStatusRead(StatusReadItem *item) {
    if (item == nullptr || !item->used || item->inFlight) {
        return false;
    }
    DestCommandSlot *existing = destSlotFor(item->ieee, item->endpoint, false);
    if (existing != nullptr && (existing->inFlight || existing->hasNext)) {
        return false;
    }
    const uint8_t *ieee = item->ieee;
    const uint8_t endpoint = item->endpoint;
    const uint16_t clusterId = item->clusterId;
    const uint16_t attributeId = item->attributeId;
    BoundZigbeeDevice *device = findByIeee(ieee);
    if (device == nullptr && ieee != nullptr) {
        const uint16_t resolvedShort = lookupShortByIeee(ieee);
        if (resolvedShort != 0 && resolvedShort != 0xFFFF) {
            rememberShortIeee(resolvedShort, ieee, endpoint);
            device = findByIeee(ieee);
        }
    }
    if (device == nullptr || device->shortAddr == 0 || device->shortAddr == 0xFFFF) {
        return false;
    }

    uint8_t targetEndpoint = endpoint;
    if (!DeviceTopicMap::isUsableEndpoint(targetEndpoint)) {
        targetEndpoint = device->endpoint;
    }
    if (!DeviceTopicMap::isUsableEndpoint(targetEndpoint)) {
        return false;
    }

    DestCommandSlot *slot = destSlotFor(device->ieee, targetEndpoint, true);
    if (slot == nullptr) {
        return false;
    }
    if (slot->inFlight || slot->hasNext) {
        return false;
    }
    if (!transmitReadAttr(slot, clusterId, attributeId)) {
        if (!slot->inFlight && !slot->hasNext) {
            slot->occupied = false;
        }
        return false;
    }
    return true;
}

bool ZigbeeCoordinator::sendClusterCommand(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint8_t commandId,
    const uint8_t *payload,
    uint8_t payloadLength
) {
    if (!started) {
        LOGGER.warning("Zigbee is not started");
        return false;
    }
    BoundZigbeeDevice *device = findByIeee(ieee);
    if (device == nullptr) {
        LOGGER.warning("No bound Zigbee device for command");
        return true;
    }
    if (registryReady && !isRegistered(ieee)) {
        LOGGER.warning("Command ignored; device is not registered");
        return true;
    }

    uint8_t targetEndpoint = endpoint;
    if (!DeviceTopicMap::isUsableEndpoint(targetEndpoint)) {
        targetEndpoint = device->endpoint;
    }
    if (!DeviceTopicMap::isUsableEndpoint(targetEndpoint)) {
        LOGGER.warning("No usable Zigbee endpoint for command");
        return true;
    }

    DestCommandSlot *slot = destSlotFor(device->ieee, targetEndpoint, true);
    if (slot == nullptr) {
        return true;
    }
    if (slot->inFlight || !radioFlightBudgetAvailable()) {
        stashNextClusterCmd(slot, clusterId, commandId, payload, payloadLength);
        return true;
    }
    return transmitClusterCmd(slot, clusterId, commandId, payload, payloadLength);
}

void ZigbeeCoordinator::addKnownEndpoint(BoundZigbeeDevice *slot, uint8_t endpoint) {
    if (slot == nullptr || !DeviceTopicMap::isUsableEndpoint(endpoint)) {
        return;
    }
    for (uint8_t i = 0; i < slot->knownEndpointCount; i++) {
        if (slot->knownEndpoints[i] == endpoint) {
            return;
        }
    }
    if (slot->knownEndpointCount >= DEVICE_CHANNEL_COUNT_MAX) {
        return;
    }
    slot->knownEndpoints[slot->knownEndpointCount] = endpoint;
    slot->knownEndpointCount++;
}

bool ZigbeeCoordinator::statusReadAlreadyIssued(const uint8_t ieee[8]) const {
    if (ieee == nullptr) {
        return false;
    }
    for (StatusIssuedItem *item = statusIssuedHead; item != nullptr; item = item->next) {
        if (item->used && memcmp(item->ieee, ieee, 8) == 0) {
            return true;
        }
    }
    return false;
}

void ZigbeeCoordinator::markStatusReadIssued(const uint8_t ieee[8]) {
    if (ieee == nullptr || statusReadAlreadyIssued(ieee)) {
        return;
    }
    StatusIssuedItem *item = allocateStatusIssued();
    if (item == nullptr) {
        LOGGER.warning("Status read issued table full");
        return;
    }
    item->used = true;
    memcpy(item->ieee, ieee, 8);
}

bool ZigbeeCoordinator::enqueueStatusRead(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint16_t attributeId
) {
    if (ieee == nullptr || !DeviceTopicMap::isUsableEndpoint(endpoint)) {
        return false;
    }
    for (StatusReadItem *item = statusReadHead; item != nullptr; item = item->next) {
        if (!item->used) {
            continue;
        }
        if (memcmp(item->ieee, ieee, 8) == 0 && item->endpoint == endpoint
            && item->clusterId == clusterId && item->attributeId == attributeId) {
            return true;
        }
    }
    StatusReadItem *item = allocateStatusRead();
    if (item == nullptr) {
        LOGGER.warning("Status read queue full");
        return false;
    }
    item->used = true;
    memcpy(item->ieee, ieee, 8);
    item->endpoint = endpoint;
    item->clusterId = clusterId;
    item->attributeId = attributeId;
    item->giveUpMs = millis() + kStatusReadGiveUpMs;
    return true;
}

bool ZigbeeCoordinator::ieeeHasInFlightStatusRead(const uint8_t ieee[8]) const {
    if (ieee == nullptr) {
        return false;
    }
    for (StatusReadItem *item = statusReadHead; item != nullptr; item = item->next) {
        if (item->used && item->inFlight && memcmp(item->ieee, ieee, 8) == 0) {
            return true;
        }
    }
    return false;
}

void ZigbeeCoordinator::pumpStatusReads() {
    if (!started) {
        return;
    }
    const unsigned long nowMs = millis();
    StatusReadItem *item = statusReadHead;
    while (item != nullptr) {
        StatusReadItem *next = item->next;
        if (!item->used) {
            item = next;
            continue;
        }
        if (item->inFlight && (long)(nowMs - item->deadlineMs) >= 0) {
            const DeviceTopicEntry *entry =
                registeredMap != nullptr ? registeredMap->findByIeee(item->ieee) : nullptr;
            if (entry != nullptr && entry->debug != 0) {
                String line = "Status read timeout ep=" + String((unsigned)item->endpoint);
                if (entry->friendlyName != nullptr && entry->friendlyName[0] != '\0') {
                    line += " name=";
                    line += entry->friendlyName;
                }
                line += " ieee=" + formatIeeeText(item->ieee);
                BoundZigbeeDevice *bound = findByIeee(item->ieee);
                if (bound != nullptr && bound->shortAddr != 0 && bound->shortAddr != 0xFFFF) {
                    line += " nwk=0x" + String(bound->shortAddr, HEX);
                }
                LOGGER.warning(line);
            }
            // Keep BoundZigbeeDevice::pendingBasicAttributeId so a late Basic reply can still apply.
            // Leave basicIdentityQueued set so dispatch can detect an empty queue and retry.
            releaseStatusRead(item);
            item = next;
            continue;
        }
        if (!item->inFlight && (long)(nowMs - item->giveUpMs) >= 0) {
            // Do not log each give-up (bursts of "Status read dropped ep=…" spam the console).
            // Mirror status-read timeout: emit only when the device has debug enabled.
            const DeviceTopicEntry *dropEntry =
                registeredMap != nullptr ? registeredMap->findByIeee(item->ieee) : nullptr;
            if (dropEntry != nullptr && dropEntry->debug != 0) {
                LOGGER.warning("Status read dropped ep=" + String(item->endpoint));
            }
            if (item->clusterId == kZigbeeClusterBasic) {
                BoundZigbeeDevice *bound = findByIeee(item->ieee);
                if (bound != nullptr && bound->pendingBasicAttributeId == item->attributeId) {
                    bound->pendingBasicAttributeId = 0;
                }
            }
            // Leave basicIdentityQueued set so dispatch can detect an empty queue and retry.
            releaseStatusRead(item);
        }
        item = next;
    }
    uint8_t inFlightCount = 0;
    for (item = statusReadHead; item != nullptr; item = item->next) {
        if (item->used && item->inFlight) {
            inFlightCount++;
        }
    }
    for (item = statusReadHead; item != nullptr; item = item->next) {
        if (!item->used || item->inFlight) {
            continue;
        }
        if (inFlightCount >= kMaxConcurrentStatusReads) {
            break;
        }
        if (ieeeHasInFlightStatusRead(item->ieee)) {
            continue;
        }
        if (!trySendStatusRead(item)) {
            continue;
        }
        item->inFlight = true;
        inFlightCount++;
        const unsigned long replyTimeoutMs = item->clusterId == kZigbeeClusterBasic
            ? kBasicIdentityReadTimeoutMs
            : kCommandInFlightTimeoutMs;
        item->deadlineMs = nowMs + replyTimeoutMs;
        if (item->clusterId == kZigbeeClusterBasic) {
            BoundZigbeeDevice *bound = findByIeee(item->ieee);
            if (bound != nullptr) {
                bound->pendingBasicAttributeId = item->attributeId;
            }
        }
    }
}

bool ZigbeeCoordinator::suppressStatusReplacement(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint32_t value
) {
    if (ieee == nullptr || !DeviceTopicMap::isUsableEndpoint(endpoint)) {
        return false;
    }
    const unsigned long nowMs = millis();
    for (StatusAnswerHold *hold = statusAnswerHead; hold != nullptr; hold = hold->next) {
        if (!hold->used || hold->endpoint != endpoint || hold->clusterId != clusterId) {
            continue;
        }
        if (memcmp(hold->ieee, ieee, 8) != 0) {
            continue;
        }
        if ((long)(nowMs - hold->untilMs) >= 0) {
            hold->used = false;
            break;
        }
        if (hold->value == value) {
            if (registeredMap != nullptr) {
                const DeviceTopicEntry *entry = registeredMap->findByIeee(ieee);
                if (entry == nullptr || entry->debug != 0) {
                    LOGGER.info("Kept channel status ep=" + String(endpoint) + "; ignored a later reply");
                }
            } else {
                LOGGER.info("Kept channel status ep=" + String(endpoint) + "; ignored a later reply");
            }
            return true;
        }
        hold->value = value;
        hold->answeredMs = nowMs;
        hold->untilMs = nowMs + kStatusReadGiveUpMs;
        return false;
    }
    StatusAnswerHold *hold = allocateStatusAnswer();
    if (hold == nullptr) {
        return false;
    }
    hold->used = true;
    memcpy(hold->ieee, ieee, 8);
    hold->endpoint = endpoint;
    hold->clusterId = clusterId;
    hold->value = value;
    hold->answeredMs = nowMs;
    hold->untilMs = nowMs + kStatusReadGiveUpMs;
    return false;
}

void ZigbeeCoordinator::completeStatusRead(
    const uint8_t ieee[8],
    uint16_t clusterId,
    uint8_t endpoint,
    uint16_t attributeId
) {
    if (ieee == nullptr) {
        return;
    }
    for (StatusReadItem *item = statusReadHead; item != nullptr; item = item->next) {
        if (!item->used || !item->inFlight) {
            continue;
        }
        if (memcmp(item->ieee, ieee, 8) != 0 || item->clusterId != clusterId || item->endpoint != endpoint) {
            continue;
        }
        if (attributeId != 0xFFFF && item->attributeId != attributeId) {
            continue;
        }
        releaseStatusRead(item);
        // Do not pump here — response callbacks can run on the Zigbee task; dispatch
        // serviceCommandFlights() pumps the next status read safely.
        return;
    }
}

uint8_t ZigbeeCoordinator::statusReportEndpoint(
    const uint8_t ieee[8],
    uint16_t clusterId,
    uint8_t srcEndpoint
) const {
    if (DeviceTopicMap::isUsableEndpoint(srcEndpoint) && srcEndpoint != kSwitchEndpoint) {
        return srcEndpoint;
    }
    if (ieee == nullptr) {
        return srcEndpoint;
    }
    for (const StatusReadItem *item = statusReadHead; item != nullptr; item = item->next) {
        if (!item->used || !item->inFlight) {
            continue;
        }
        if (memcmp(item->ieee, ieee, 8) == 0 && item->clusterId == clusterId) {
            return item->endpoint;
        }
    }
    return srcEndpoint;
}

void ZigbeeCoordinator::queueOutstandingStatusReads() {
    enqueueRegisteredStatusReads();
}

void ZigbeeCoordinator::queueDeviceStatusReads(const DeviceTopicEntry *entry) {
    if (entry == nullptr || !entry->used || entry->transport == DeviceTransportMqtt) {
        return;
    }
    if (!started || statusReadAlreadyIssued(entry->ieee)) {
        return;
    }
    // Queue only this device — do not walk the whole registry on every upsert.
    BoundZigbeeDevice *bound = findByIeee(entry->ieee);
    if (bound == nullptr) {
        const uint16_t resolvedShort = lookupShortByIeee(entry->ieee);
        if (resolvedShort != 0 && resolvedShort != 0xFFFF) {
            rememberShortIeee(resolvedShort, entry->ieee, 1);
            bound = findByIeee(entry->ieee);
        }
    }
    uint8_t endpoints[DEVICE_CHANNEL_COUNT_MAX];
    uint8_t endpointCount = 0;
    if (entry->channelCount == DEVICE_CHANNEL_PARSE && bound != nullptr) {
        if (bound->knownEndpointCount > 0) {
            endpointCount = bound->knownEndpointCount;
            memcpy(endpoints, bound->knownEndpoints, endpointCount);
        } else if (DeviceTopicMap::isUsableEndpoint(bound->endpoint)) {
            endpoints[0] = bound->endpoint;
            endpointCount = 1;
        } else {
            endpoints[0] = 1;
            endpointCount = 1;
        }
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
        enqueueTypeStatusRead(entry, endpoints[i]);
    }
    const uint8_t batteryEndpoint = endpointCount > 0 ? endpoints[0] : 1;
    enqueueStatusRead(
        entry->ieee,
        batteryEndpoint,
        kZigbeeClusterPowerConfig,
        kZigbeeAttrBatteryPercentageRemaining
    );
    markStatusReadIssued(entry->ieee);
    if (entry->debug != 0) {
        String endpointList;
        for (uint8_t i = 0; i < endpointCount; i++) {
            if (i > 0) {
                endpointList += ",";
            }
            endpointList += String(endpoints[i]);
        }
        LOGGER.info(
            "Status read queued ieee=" + formatIeeeText(entry->ieee) + " eps=" + endpointList
        );
    }
    pumpStatusReads();
}

void ZigbeeCoordinator::maybeStartStatusRefresh() {
    if (!started || !registryReady) {
        return;
    }
    queueOutstandingStatusReads();
    pumpStatusReads();
}

void ZigbeeCoordinator::enqueueTypeStatusRead(const DeviceTopicEntry *entry, uint8_t endpoint) {
    if (entry == nullptr) {
        return;
    }
    if (entry->zigbeeType == ZigbeeDeviceTypeOnOff) {
        enqueueStatusRead(entry->ieee, endpoint, kZigbeeClusterOnOff, ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID);
        return;
    }
    if (entry->zigbeeType == ZigbeeDeviceTypeIasZone) {
        enqueueStatusRead(entry->ieee, endpoint, kZigbeeClusterIasZone, kZigbeeAttrIasZoneStatus);
        return;
    }
    if (entry->zigbeeType == ZigbeeDeviceTypeWindowCovering) {
        enqueueStatusRead(
            entry->ieee,
            endpoint,
            kZigbeeClusterWindowCovering,
            kZigbeeAttrCurrentPositionLiftPercentage
        );
        enqueueStatusRead(
            entry->ieee,
            endpoint,
            kZigbeeClusterWindowCovering,
            kZigbeeAttrWindowCoveringMoveStatus
        );
    }
}

BoundZigbeeDevice::CoveringStatus *ZigbeeCoordinator::coveringStatusFor(
    BoundZigbeeDevice *slot,
    uint8_t endpoint
) {
    if (slot == nullptr || !DeviceTopicMap::isUsableEndpoint(endpoint)) {
        return nullptr;
    }
    for (int i = 0; i < DEVICE_CHANNEL_COUNT_MAX; i++) {
        if (slot->coveringStatus[i].used && slot->coveringStatus[i].endpoint == endpoint) {
            return &slot->coveringStatus[i];
        }
    }
    for (int i = 0; i < DEVICE_CHANNEL_COUNT_MAX; i++) {
        if (!slot->coveringStatus[i].used) {
            slot->coveringStatus[i].used = true;
            slot->coveringStatus[i].endpoint = endpoint;
            return &slot->coveringStatus[i];
        }
    }
    return nullptr;
}

void ZigbeeCoordinator::enqueueRegisteredStatusReads() {
    if (registeredMap == nullptr) {
        return;
    }
    int slotIndex = registeredMap->nextUsedIndex(0);
    while (slotIndex >= 0) {
        DeviceTopicEntry *entry = registeredMap->slotAt(slotIndex);
        slotIndex = registeredMap->nextUsedIndex(slotIndex + 1);
        if (entry == nullptr || !entry->used || entry->transport == DeviceTransportMqtt) {
            continue;
        }
        if (statusReadAlreadyIssued(entry->ieee)) {
            continue;
        }
        BoundZigbeeDevice *bound = findByIeee(entry->ieee);
        if (bound == nullptr) {
            const uint16_t resolvedShort = lookupShortByIeee(entry->ieee);
            if (resolvedShort != 0 && resolvedShort != 0xFFFF) {
                rememberShortIeee(resolvedShort, entry->ieee, 1);
                bound = findByIeee(entry->ieee);
            }
        }
        uint8_t endpoints[DEVICE_CHANNEL_COUNT_MAX];
        uint8_t endpointCount = 0;
        if (entry->channelCount == DEVICE_CHANNEL_PARSE && bound != nullptr) {
            if (bound->knownEndpointCount > 0) {
                endpointCount = bound->knownEndpointCount;
                memcpy(endpoints, bound->knownEndpoints, endpointCount);
            } else if (DeviceTopicMap::isUsableEndpoint(bound->endpoint)) {
                endpoints[0] = bound->endpoint;
                endpointCount = 1;
            } else {
                endpoints[0] = 1;
                endpointCount = 1;
            }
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
            enqueueTypeStatusRead(entry, endpoints[i]);
        }
        const uint8_t batteryEndpoint = endpointCount > 0 ? endpoints[0] : 1;
        enqueueStatusRead(
            entry->ieee,
            batteryEndpoint,
            kZigbeeClusterPowerConfig,
            kZigbeeAttrBatteryPercentageRemaining
        );
        markStatusReadIssued(entry->ieee);
        String endpointList;
        for (uint8_t i = 0; i < endpointCount; i++) {
            if (i > 0) {
                endpointList += ",";
            }
            endpointList += String(endpoints[i]);
        }
        if (entry->debug != 0) {
            LOGGER.info(
                "Status read queued ieee=" + formatIeeeText(entry->ieee) + " eps=" + endpointList
            );
        }
    }
}

ZigbeeCoordinator::DestCommandSlot *ZigbeeCoordinator::destSlotFor(
    const uint8_t ieee[8],
    uint8_t endpoint,
    bool allocate
) {
    for (DestCommandSlot *slot = destFlightHead; slot != nullptr; slot = slot->next) {
        if (slot->occupied && memcmp(slot->ieee, ieee, 8) == 0 && slot->endpoint == endpoint) {
            return slot;
        }
    }
    if (!allocate) {
        return nullptr;
    }
    DestCommandSlot *slot = allocateDestFlight();
    if (slot == nullptr) {
        static unsigned long lastDestFullWarnMs = 0;
        const unsigned long nowMs = millis();
        if (lastDestFullWarnMs == 0 || (long)(nowMs - lastDestFullWarnMs) >= 5000L) {
            lastDestFullWarnMs = nowMs;
            LOGGER.warning("Dest command table full");
        }
        return nullptr;
    }
    slot->occupied = true;
    memcpy(slot->ieee, ieee, 8);
    slot->endpoint = endpoint;
    return slot;
}

int ZigbeeCoordinator::countInFlightDestCommands() const {
    int inFlightCount = 0;
    for (const DestCommandSlot *slot = destFlightHead; slot != nullptr; slot = slot->next) {
        if (slot->occupied && slot->inFlight) {
            inFlightCount++;
        }
    }
    return inFlightCount;
}

bool ZigbeeCoordinator::radioFlightBudgetAvailable() const {
    return countInFlightDestCommands() < kMaxConcurrentRadioFlights;
}

void ZigbeeCoordinator::rememberInFlightOnOff(DestCommandSlot *slot, const char *command) {
    if (slot == nullptr) {
        return;
    }
    slot->inFlightKind = RadioCommandKind::OnOff;
    memset(slot->inFlightOnOff, 0, sizeof(slot->inFlightOnOff));
    slot->inFlightAttribute = 0;
    slot->inFlightType = 0;
    slot->inFlightValue = 0;
    if (command != nullptr) {
        strncpy(slot->inFlightOnOff, command, sizeof(slot->inFlightOnOff) - 1);
    }
}

void ZigbeeCoordinator::rememberInFlightWriteAttr(
    DestCommandSlot *slot,
    uint16_t attributeId,
    uint8_t dataType,
    uint32_t attributeValue
) {
    if (slot == nullptr) {
        return;
    }
    slot->inFlightKind = RadioCommandKind::WriteAttr;
    memset(slot->inFlightOnOff, 0, sizeof(slot->inFlightOnOff));
    slot->inFlightAttribute = attributeId;
    slot->inFlightType = dataType;
    slot->inFlightValue = attributeValue;
}

void ZigbeeCoordinator::rememberInFlightReadAttr(DestCommandSlot *slot, uint16_t attributeId) {
    if (slot == nullptr) {
        return;
    }
    slot->inFlightKind = RadioCommandKind::ReadAttr;
    memset(slot->inFlightOnOff, 0, sizeof(slot->inFlightOnOff));
    slot->inFlightAttribute = attributeId;
    slot->inFlightType = 0;
    slot->inFlightValue = 0;
}

void ZigbeeCoordinator::rememberInFlightClusterCmd(
    DestCommandSlot *slot,
    uint8_t commandId,
    const uint8_t *payload,
    uint8_t payloadLength
) {
    if (slot == nullptr) {
        return;
    }
    slot->inFlightKind = RadioCommandKind::ClusterCmd;
    memset(slot->inFlightOnOff, 0, sizeof(slot->inFlightOnOff));
    slot->inFlightAttribute = 0;
    slot->inFlightType = commandId;
    const uint8_t bounded =
        payloadLength >= sizeof(slot->inFlightOnOff) ? (uint8_t)(sizeof(slot->inFlightOnOff) - 1)
                                                     : payloadLength;
    slot->inFlightValue = bounded;
    if (payload != nullptr && bounded > 0) {
        memcpy(slot->inFlightOnOff, payload, bounded);
    }
}

void ZigbeeCoordinator::clearInFlightState(DestCommandSlot *slot) {
    if (slot == nullptr) {
        return;
    }
    slot->inFlight = false;
    slot->inFlightKind = RadioCommandKind::None;
    slot->deliveryAttempts = 0;
    slot->inFlightAttribute = 0;
    slot->inFlightType = 0;
    slot->inFlightValue = 0;
    memset(slot->inFlightOnOff, 0, sizeof(slot->inFlightOnOff));
}

void ZigbeeCoordinator::retryOrAdvanceAfterDeliveryFailure(DestCommandSlot *slot) {
    if (slot == nullptr) {
        return;
    }
    const RadioCommandKind failedKind = slot->inFlightKind;
    char failedOnOff[SPI_DEVICE_MESSAGE_MAX];
    memcpy(failedOnOff, slot->inFlightOnOff, sizeof(failedOnOff));
    const uint16_t failedCluster = slot->inFlightCluster;
    const uint16_t failedAttribute = slot->inFlightAttribute;
    const uint8_t failedType = slot->inFlightType;
    const uint32_t failedValue = slot->inFlightValue;
    const uint8_t attempts = slot->deliveryAttempts;
    slot->inFlight = false;
    slot->inFlightKind = RadioCommandKind::None;
    memset(slot->inFlightOnOff, 0, sizeof(slot->inFlightOnOff));
    if (attempts < kMaxDeliveryAttempts && !slot->hasNext && failedKind != RadioCommandKind::None) {
        if (failedKind == RadioCommandKind::OnOff) {
            stashNextOnOff(slot, failedOnOff);
        } else if (failedKind == RadioCommandKind::WriteAttr) {
            stashNextWriteAttr(slot, failedCluster, failedAttribute, failedType, failedValue);
        } else if (failedKind == RadioCommandKind::ReadAttr) {
            stashNextReadAttr(slot, failedCluster, failedAttribute);
        } else if (failedKind == RadioCommandKind::ClusterCmd) {
            stashNextClusterCmd(
                slot,
                failedCluster,
                failedType,
                (const uint8_t *)failedOnOff,
                (uint8_t)failedValue
            );
        }
        sendNextIfReady(slot);
        return;
    }
    slot->deliveryAttempts = 0;
    sendNextIfReady(slot);
}

void ZigbeeCoordinator::markInFlight(DestCommandSlot *slot, uint16_t clusterId, RadioCommandKind kind) {
    slot->inFlight = true;
    slot->inFlightCluster = clusterId;
    slot->inFlightKind = kind;
    slot->inFlightDeadlineMs = millis() + kCommandInFlightTimeoutMs;
    if (slot->deliveryAttempts < 255) {
        slot->deliveryAttempts++;
    }
}

void ZigbeeCoordinator::stashNextOnOff(DestCommandSlot *slot, const char *command) {
    slot->hasNext = true;
    slot->nextKind = RadioCommandKind::OnOff;
    memset(slot->nextOnOff, 0, sizeof(slot->nextOnOff));
    if (command != nullptr) {
        strncpy(slot->nextOnOff, command, sizeof(slot->nextOnOff) - 1);
    }
}

void ZigbeeCoordinator::stashNextWriteAttr(
    DestCommandSlot *slot,
    uint16_t clusterId,
    uint16_t attributeId,
    uint8_t dataType,
    uint32_t attributeValue
) {
    slot->hasNext = true;
    slot->nextKind = RadioCommandKind::WriteAttr;
    slot->nextCluster = clusterId;
    slot->nextAttribute = attributeId;
    slot->nextType = dataType;
    slot->nextValue = attributeValue;
}

void ZigbeeCoordinator::stashNextReadAttr(
    DestCommandSlot *slot,
    uint16_t clusterId,
    uint16_t attributeId
) {
    slot->hasNext = true;
    slot->nextKind = RadioCommandKind::ReadAttr;
    slot->nextCluster = clusterId;
    slot->nextAttribute = attributeId;
    slot->nextType = 0;
    slot->nextValue = 0;
}

void ZigbeeCoordinator::stashNextClusterCmd(
    DestCommandSlot *slot,
    uint16_t clusterId,
    uint8_t commandId,
    const uint8_t *payload,
    uint8_t payloadLength
) {
    slot->hasNext = true;
    slot->nextKind = RadioCommandKind::ClusterCmd;
    slot->nextCluster = clusterId;
    slot->nextType = commandId;
    slot->nextValue = payloadLength;
    memset(slot->nextOnOff, 0, sizeof(slot->nextOnOff));
    const uint8_t bounded =
        payloadLength >= sizeof(slot->nextOnOff) ? (uint8_t)(sizeof(slot->nextOnOff) - 1) : payloadLength;
    if (payload != nullptr && bounded > 0) {
        memcpy(slot->nextOnOff, payload, bounded);
        slot->nextValue = bounded;
    }
}

bool ZigbeeCoordinator::transmitClusterCmd(
    DestCommandSlot *slot,
    uint16_t clusterId,
    uint8_t commandId,
    const uint8_t *payload,
    uint8_t payloadLength
) {
    BoundZigbeeDevice *device = findByIeee(slot->ieee);
    if (device == nullptr) {
        slot->occupied = false;
        slot->inFlight = false;
        slot->hasNext = false;
        return true;
    }
    char commandLabel[80];
    snprintf(commandLabel, sizeof(commandLabel), "zcl cl=0x%04x cmd=0x%02x", clusterId, commandId);
    const bool sent = sendZclToDevice(
        device,
        slot->endpoint,
        clusterId,
        true,
        commandId,
        payload,
        payloadLength
    );
    logZigbeeSend(
        commandLabel,
        device->ieee,
        device->shortAddr,
        slot->endpoint,
        registeredName(device->ieee),
        registeredMap,
        sent,
        sent ? 0 : -1
    );
    if (!sent) {
        if (!slot->hasNext) {
            stashNextClusterCmd(slot, clusterId, commandId, payload, payloadLength);
        }
        return false;
    }
    rememberInFlightClusterCmd(slot, commandId, payload, payloadLength);
    STATUS_RGB.pulsePacketToDevice();
    markInFlight(slot, clusterId, RadioCommandKind::ClusterCmd);
    return true;
}

bool ZigbeeCoordinator::transmitReadAttr(
    DestCommandSlot *slot,
    uint16_t clusterId,
    uint16_t attributeId
) {
    BoundZigbeeDevice *device = findByIeee(slot->ieee);
    if (device == nullptr) {
        slot->occupied = false;
        slot->inFlight = false;
        slot->hasNext = false;
        return false;
    }
    uint8_t readPayload[2];
    readPayload[0] = (uint8_t)(attributeId & 0xFF);
    readPayload[1] = (uint8_t)((attributeId >> 8) & 0xFF);
    char commandLabel[80];
    snprintf(
        commandLabel,
        sizeof(commandLabel),
        "read cl=0x%04x attr=0x%04x",
        clusterId,
        attributeId
    );
    const bool sent = sendZclToDevice(
        device,
        slot->endpoint,
        clusterId,
        false,
        ZB_ZCL_CMD_READ_ATTRIB,
        readPayload,
        2
    );
    logZigbeeSend(
        commandLabel,
        device->ieee,
        device->shortAddr,
        slot->endpoint,
        registeredName(device->ieee),
        registeredMap,
        sent,
        sent ? 0 : -1
    );
    if (!sent) {
        if (!slot->hasNext) {
            stashNextReadAttr(slot, clusterId, attributeId);
        }
        return false;
    }
    rememberInFlightReadAttr(slot, attributeId);
    STATUS_RGB.pulsePacketToDevice();
    markInFlight(slot, clusterId, RadioCommandKind::ReadAttr);
    return true;
}

bool ZigbeeCoordinator::transmitOnOff(DestCommandSlot *slot, const char *command) {
    BoundZigbeeDevice *device = findByIeee(slot->ieee);
    if (device == nullptr) {
        slot->occupied = false;
        clearInFlightState(slot);
        slot->hasNext = false;
        return false;
    }

    const char *body = command != nullptr ? command : "";
    String action = String(body);
    action.trim();
    String actionLower = action;
    actionLower.toLowerCase();

    char commandLabel[80];
    snprintf(commandLabel, sizeof(commandLabel), "command %s", action.c_str());
    uint8_t onOffCommandId = 0xFF;
    if (actionLower == "on" || actionLower == "1" || actionLower == "true") {
        onOffCommandId = ESP_ZB_ZCL_CMD_ON_OFF_ON_ID;
    } else if (actionLower == "off" || actionLower == "0" || actionLower == "false") {
        onOffCommandId = ESP_ZB_ZCL_CMD_ON_OFF_OFF_ID;
    } else if (actionLower == "toggle") {
        onOffCommandId = ESP_ZB_ZCL_CMD_ON_OFF_TOGGLE_ID;
    } else {
        return true;
    }
    const bool sent = sendZclToDevice(
        device,
        slot->endpoint,
        ESP_ZB_ZCL_CLUSTER_ID_ON_OFF,
        true,
        onOffCommandId,
        nullptr,
        0
    );
    logZigbeeSend(
        commandLabel,
        device->ieee,
        device->shortAddr,
        slot->endpoint,
        registeredName(device->ieee),
        registeredMap,
        sent,
        sent ? 0 : -1
    );
    if (!sent) {
        if (!slot->hasNext) {
            stashNextOnOff(slot, action.c_str());
        }
        return false;
    }
    rememberInFlightOnOff(slot, action.c_str());
    STATUS_RGB.pulsePacketToDevice();
    markInFlight(slot, ESP_ZB_ZCL_CLUSTER_ID_ON_OFF, RadioCommandKind::OnOff);
    return true;
}

bool ZigbeeCoordinator::sendZclToDevice(
    BoundZigbeeDevice *device,
    uint8_t dstEndpoint,
    uint16_t clusterId,
    bool clusterSpecific,
    uint8_t commandId,
    const uint8_t *payload,
    uint16_t payloadLength
) {
    if (device == nullptr) {
        return false;
    }
    const bool haveShort = device->shortAddr != 0 && device->shortAddr != 0xFFFF;
    return sendZclPacket(
        haveShort ? ZB_APS_ADDR_MODE_16_ENDP_PRESENT : ZB_APS_ADDR_MODE_64_ENDP_PRESENT,
        device->ieee,
        haveShort ? device->shortAddr : 0,
        dstEndpoint,
        kSwitchEndpoint,
        clusterId,
        clusterSpecific,
        commandId,
        payload,
        payloadLength,
        false,
        false
    );
}

bool ZigbeeCoordinator::sendZclWithoutApsAck(
    uint8_t addressMode,
    const uint8_t ieee[8],
    uint16_t shortAddr,
    uint8_t dstEndpoint,
    uint8_t srcEndpoint,
    uint16_t clusterId,
    bool clusterSpecific,
    uint8_t commandId,
    const uint8_t *payload,
    uint16_t payloadLength
) {
    return sendZclPacket(
        addressMode,
        ieee,
        shortAddr,
        dstEndpoint,
        srcEndpoint,
        clusterId,
        clusterSpecific,
        commandId,
        payload,
        payloadLength,
        true,
        true
    );
}

bool ZigbeeCoordinator::sendZclPacket(
    uint8_t addressMode,
    const uint8_t ieee[8],
    uint16_t shortAddr,
    uint8_t dstEndpoint,
    uint8_t srcEndpoint,
    uint16_t clusterId,
    bool clusterSpecific,
    uint8_t commandId,
    const uint8_t *payload,
    uint16_t payloadLength,
    bool disableApsAck,
    bool disableDefaultResponse
) {
    if (!tryZigbeeLock(kZigbeeLockMsSend)) {
        LOGGER.warning("Zigbee lock failed for ZCL send");
        noteRadioInfraSendFailure();
        return false;
    }
    const zb_bufid_t buffer = zb_buf_get_out();
    if (buffer == 0) {
        releaseZigbeeLock();
        LOGGER.warning("No Zigbee buffer for ZCL send");
        noteRadioInfraSendFailure();
        return false;
    }
    const zb_uint8_t frameType =
        clusterSpecific ? ZB_ZCL_FRAME_TYPE_CLUSTER_SPECIFIC : ZB_ZCL_FRAME_TYPE_COMMON;
    const zb_uint8_t defaultResponseFlag =
        disableDefaultResponse ? ZB_ZCL_DISABLE_DEFAULT_RESPONSE : ZB_ZCL_ENABLE_DEFAULT_RESPONSE;
    const zb_uint8_t frameControl = ZB_ZCL_CONSTRUCT_FRAME_CONTROL(
        frameType,
        ZB_ZCL_NOT_MANUFACTURER_SPECIFIC,
        ZB_ZCL_FRAME_DIRECTION_TO_SRV,
        defaultResponseFlag
    );
    zb_uint8_t *payloadPtr = (zb_uint8_t *)zb_zcl_start_command_header(
        buffer,
        frameControl,
        0,
        commandId,
        nullptr
    );
    if (payload != nullptr && payloadLength > 0) {
        memcpy(payloadPtr, payload, payloadLength);
        payloadPtr += payloadLength;
    }
    zb_addr_u destAddr{};
    if (addressMode == ZB_APS_ADDR_MODE_16_ENDP_PRESENT) {
        destAddr.addr_short = shortAddr;
    } else if (ieee != nullptr) {
        memcpy(destAddr.addr_long, ieee, 8);
    }
    const zb_ret_t sendResult = zb_zcl_finish_and_send_packet_new(
        buffer,
        payloadPtr,
        &destAddr,
        addressMode,
        dstEndpoint,
        srcEndpoint,
        ZB_AF_HA_PROFILE_ID,
        clusterId,
        onZclSendStatus,
        ZB_FALSE,
        disableApsAck ? ZB_TRUE : ZB_FALSE,
        0
    );
    releaseZigbeeLock();
    if (sendResult != RET_OK) {
        LOGGER.warning("ZCL send failed status=" + String((int)sendResult));
        return false;
    }
    noteRadioInfraSendSuccess();
    return true;
}

bool ZigbeeCoordinator::transmitWriteAttr(
    DestCommandSlot *slot,
    uint16_t clusterId,
    uint16_t attributeId,
    uint8_t dataType,
    uint32_t attributeValue
) {
    BoundZigbeeDevice *device = findByIeee(slot->ieee);
    if (device == nullptr) {
        slot->occupied = false;
        slot->inFlight = false;
        slot->hasNext = false;
        return false;
    }

    uint16_t valueSize = 1;
    if (dataType == ESP_ZB_ZCL_ATTR_TYPE_U16) {
        valueSize = 2;
    } else if (dataType == ESP_ZB_ZCL_ATTR_TYPE_U32) {
        valueSize = 4;
    } else if (dataType != ESP_ZB_ZCL_ATTR_TYPE_U8) {
        if (attributeValue > 0xFFFFu) {
            valueSize = 4;
        } else if (attributeValue > 0xFFu) {
            valueSize = 2;
        }
    }

    uint8_t writePayload[2 + 1 + 4];
    writePayload[0] = (uint8_t)(attributeId & 0xFF);
    writePayload[1] = (uint8_t)((attributeId >> 8) & 0xFF);
    writePayload[2] = dataType;
    writePayload[3] = (uint8_t)(attributeValue & 0xFF);
    writePayload[4] = (uint8_t)((attributeValue >> 8) & 0xFF);
    writePayload[5] = (uint8_t)((attributeValue >> 16) & 0xFF);
    writePayload[6] = (uint8_t)((attributeValue >> 24) & 0xFF);
    const uint16_t writeLength = (uint16_t)(3 + valueSize);

    char eventName[96];
    formatAttrEventName(eventName, sizeof(eventName), clusterId, attributeId, attributeValue);
    const bool sent = sendZclToDevice(
        device,
        slot->endpoint,
        clusterId,
        false,
        ZB_ZCL_CMD_WRITE_ATTRIB,
        writePayload,
        writeLength
    );
    logZigbeeSend(
        eventName,
        device->ieee,
        device->shortAddr,
        slot->endpoint,
        registeredName(device->ieee),
        registeredMap,
        sent,
        sent ? 0 : -1
    );
    if (!sent) {
        if (!slot->hasNext) {
            stashNextWriteAttr(slot, clusterId, attributeId, dataType, attributeValue);
        }
        return false;
    }
    rememberInFlightWriteAttr(slot, attributeId, dataType, attributeValue);
    STATUS_RGB.pulsePacketToDevice();
    markInFlight(slot, clusterId, RadioCommandKind::WriteAttr);
    return true;
}

void ZigbeeCoordinator::sendNextIfReady(DestCommandSlot *slot) {
    if (slot == nullptr || slot->inFlight || !slot->hasNext) {
        return;
    }
    if (!radioFlightBudgetAvailable()) {
        return;
    }
    const RadioCommandKind kind = slot->nextKind;
    char onOffCopy[SPI_DEVICE_MESSAGE_MAX];
    memcpy(onOffCopy, slot->nextOnOff, sizeof(onOffCopy));
    const uint16_t clusterId = slot->nextCluster;
    const uint16_t attributeId = slot->nextAttribute;
    const uint8_t dataType = slot->nextType;
    const uint32_t attributeValue = slot->nextValue;
    slot->hasNext = false;
    slot->nextKind = RadioCommandKind::None;
    if (kind == RadioCommandKind::OnOff) {
        transmitOnOff(slot, onOffCopy);
        return;
    }
    if (kind == RadioCommandKind::WriteAttr) {
        transmitWriteAttr(slot, clusterId, attributeId, dataType, attributeValue);
        return;
    }
    if (kind == RadioCommandKind::ReadAttr) {
        transmitReadAttr(slot, clusterId, attributeId);
        return;
    }
    if (kind == RadioCommandKind::ClusterCmd) {
        transmitClusterCmd(
            slot,
            clusterId,
            dataType,
            (const uint8_t *)onOffCopy,
            (uint8_t)attributeValue
        );
    }
}

void ZigbeeCoordinator::serviceCommandFlights() {
    const unsigned long nowMs = millis();
    for (DestCommandSlot *slot = destFlightHead; slot != nullptr; slot = slot->next) {
        if (!slot->occupied) {
            continue;
        }
        if (slot->inFlight && (long)(nowMs - slot->inFlightDeadlineMs) >= 0) {
            clearInFlightState(slot);
        }
        sendNextIfReady(slot);
        if (!slot->inFlight && !slot->hasNext) {
            slot->occupied = false;
        }
    }
    pumpStatusReads();
}

void ZigbeeCoordinator::noteDefaultResponse(uint8_t endpoint, uint16_t cluster) {
    DestCommandSlot *bestSlot = nullptr;
    for (DestCommandSlot *slot = destFlightHead; slot != nullptr; slot = slot->next) {
        if (!slot->occupied || !slot->inFlight) {
            continue;
        }
        if (slot->endpoint != endpoint || slot->inFlightCluster != cluster) {
            continue;
        }
        if (bestSlot == nullptr
            || (long)(slot->inFlightDeadlineMs - bestSlot->inFlightDeadlineMs) < 0) {
            bestSlot = slot;
        }
    }
    if (bestSlot != nullptr) {
        clearInFlightState(bestSlot);
        sendNextIfReady(bestSlot);
    }
}

void ZigbeeCoordinator::noteApsSendFailed(
    uint8_t dstEndpoint,
    int sendStatus,
    const uint8_t *dstIeeeOrNull,
    uint16_t dstShortAddr
) {
    DestCommandSlot *bestSlot = nullptr;
    for (DestCommandSlot *slot = destFlightHead; slot != nullptr; slot = slot->next) {
        if (!slot->occupied || !slot->inFlight) {
            continue;
        }
        if (slot->endpoint != dstEndpoint) {
            continue;
        }
        if (bestSlot == nullptr
            || (long)(slot->inFlightDeadlineMs - bestSlot->inFlightDeadlineMs) < 0) {
            bestSlot = slot;
        }
    }

    uint8_t ieee[8];
    memset(ieee, 0, sizeof(ieee));
    uint16_t shortAddr = dstShortAddr;
    if (bestSlot != nullptr && !isZeroIeee(bestSlot->ieee)) {
        memcpy(ieee, bestSlot->ieee, 8);
    } else if (dstIeeeOrNull != nullptr && !isZeroIeee(dstIeeeOrNull)) {
        memcpy(ieee, dstIeeeOrNull, 8);
    } else if (shortAddr != 0 && shortAddr != 0xFFFF) {
        BoundZigbeeDevice *boundByShort = findByShortAddr(shortAddr);
        if (boundByShort != nullptr && !isZeroIeee(boundByShort->ieee)) {
            memcpy(ieee, boundByShort->ieee, 8);
        }
    }
    if (!isZeroIeee(ieee)) {
        BoundZigbeeDevice *bound = findByIeee(ieee);
        if (bound != nullptr && (shortAddr == 0 || shortAddr == 0xFFFF)) {
            shortAddr = bound->shortAddr;
        }
    }

    const DeviceTopicEntry *entry =
        (!isZeroIeee(ieee) && registeredMap != nullptr) ? registeredMap->findByIeee(ieee) : nullptr;
    const bool repeaterRadio = !registryReady;
    const bool debugDevice = entry != nullptr && entry->debug != 0;
    if (repeaterRadio || debugDevice) {
        String line = "Zigbee send APS fail status=" + String(sendStatus);
        line += " ep=" + String((unsigned)dstEndpoint);
        if (entry != nullptr && entry->friendlyName != nullptr && entry->friendlyName[0] != '\0') {
            line += " name=";
            line += entry->friendlyName;
        }
        line += " ieee=" + formatIeeeText(ieee);
        if (shortAddr != 0 && shortAddr != 0xFFFF) {
            line += " nwk=0x" + String(shortAddr, HEX);
        }
        LOGGER.warning(line);
    }

    if (bestSlot != nullptr) {
        retryOrAdvanceAfterDeliveryFailure(bestSlot);
    }
}

String ZigbeeCoordinator::devicesJson(DeviceTopicMap *topicMap) {
    String json = "[";
    bool first = true;
    size_t usedCount = 0;
    for (BoundZigbeeDevice *device = boundDeviceHead; device != nullptr; device = device->next) {
        if (device->occupied) {
            usedCount++;
        }
    }
    json.reserve(usedCount * 192 + 2);
    for (BoundZigbeeDevice *device = boundDeviceHead; device != nullptr; device = device->next) {
        if (!device->occupied) {
            continue;
        }
        appendBoundRadioDeviceJson(
            json,
            first,
            topicMap,
            device->ieee,
            device->shortAddr,
            device->endpoint,
            deviceTopicCStr(device->manufacturer),
            deviceTopicCStr(device->model)
        );
    }
    json += "]";
    return json;
}

#pragma once

#ifndef ZIGBEE_MODE_ZCZR
#error "Zigbee coordinator mode is not selected (ZIGBEE_MODE_ZCZR)"
#endif

#include <Arduino.h>
#include <Zigbee.h>
#include "DeviceTopicMap.h"
#include "SpiProtocol.h"
#include "ZigbeeDeviceType.h"

struct BoundZigbeeDevice {
    uint8_t ieee[8];
    uint16_t shortAddr;
    uint8_t endpoint;
    char *manufacturer;
    char *model;
    uint8_t zigbeeType;
    uint8_t lastEmittedType;
    unsigned long typeProbeDeadlineMs;
    bool occupied;
    bool pairingOffered;
    bool basicIdentityQueued;
    uint8_t basicIdentityRetries;
    uint16_t pendingBasicAttributeId;
    bool hasPowerConfig;
    uint8_t knownEndpointCount;
    uint8_t knownEndpoints[DEVICE_CHANNEL_COUNT_MAX];
    struct CoveringStatus {
        bool used;
        uint8_t endpoint;
        bool hasPosition;
        bool hasMove;
        uint8_t positionPercent;
        uint8_t moveStatus;
    };
    CoveringStatus coveringStatus[DEVICE_CHANNEL_COUNT_MAX];
    BoundZigbeeDevice *next;
};

class ZigbeeCoordinator {
public:
    using LightStateFn = void (*)(
        const char *message,
        const uint8_t ieee[8],
        uint8_t endpoint,
        uint16_t shortAddr,
        int8_t rssiDbm
    );
    using DeviceBoundFn = void (*)(const BoundZigbeeDevice *device);
    using RegistryChangedFn = void (*)();
    using JoinClosedFn = void (*)();
    using RebindResultFn = void (*)(const uint8_t ieee[8], uint8_t outcome);
    using ZigbeeLostFn = void (*)(const char *reason);

    ZigbeeCoordinator();

    void attachLibraryCallbacks(void (*withSource)(bool, uint8_t, esp_zb_zcl_addr_t));
    bool begin(uint8_t channel, uint8_t permitJoinSec);
    bool isStarted() const;
    bool checkResponsive();
    void setZigbeeLostHandler(ZigbeeLostFn handler);
    bool permitJoin(uint8_t seconds);
    bool closeJoin();
    void refreshBoundDevices();
    void startRebind(const uint8_t ieee[8]);
    void setRebindResultHandler(RebindResultFn handler);
    void dispatch();
    String devicesJson(DeviceTopicMap *topicMap);
    bool controlOnOff(const uint8_t ieee[8], const char *command, uint8_t endpoint);
    bool writeAttribute(
        const uint8_t ieee[8],
        uint8_t endpoint,
        uint16_t clusterId,
        uint16_t attributeId,
        uint8_t dataType,
        uint32_t attributeValue
    );
    bool readAttribute(
        const uint8_t ieee[8],
        uint8_t endpoint,
        uint16_t clusterId,
        uint16_t attributeId
    );
    bool sendClusterCommand(
        const uint8_t ieee[8],
        uint8_t endpoint,
        uint16_t clusterId,
        uint8_t commandId,
        const uint8_t *payload,
        uint8_t payloadLength
    );
    BoundZigbeeDevice *findByIeee(const uint8_t ieee[8]);
    BoundZigbeeDevice *findByShortAddr(uint16_t shortAddr);
    void setLightStateHandler(LightStateFn handler);
    void setDeviceBoundHandler(DeviceBoundFn handler);
    void setRegistryChangedHandler(RegistryChangedFn handler);
    void setJoinClosedHandler(JoinClosedFn handler);
    void handleLightStateWithSource(bool on, uint8_t endpoint, esp_zb_zcl_addr_t source);
    void handleIasZoneStatus(const esp_zb_zcl_ias_zone_status_change_notification_message_t *message);
    void handleIasZoneEnroll(ZigbeeEP *endpoint, const esp_zb_zcl_ias_zone_enroll_request_message_t *message);
    void handleAttributeReport(
        uint16_t clusterId,
        const esp_zb_zcl_attribute_t *attribute,
        uint8_t srcEndpoint,
        esp_zb_zcl_addr_t srcAddress
    );
    void handleBasicIdentityRead(const esp_zb_zcl_attribute_t *attribute);
    void noteDefaultResponse(uint8_t endpoint, uint16_t cluster);
    void noteApsSendFailed(
        uint8_t dstEndpoint,
        int sendStatus,
        const uint8_t *dstIeeeOrNull,
        uint16_t dstShortAddr
    );
    void setRegisteredMap(DeviceTopicMap *deviceMap);
    void clearRegisteredDevices();
    void upsertRegisteredDevice(const DeviceTopicEntry *entry);
    void removeRegisteredDevice(const uint8_t ieee[8]);
    void markRegistryReady();
    bool isRegistryReady() const { return registryReady; }
    bool isRegistered(const uint8_t ieee[8]) const;
    const char *registeredName(const uint8_t ieee[8]) const;

    static constexpr int kMaxBoundDevices = DEVICE_MAP_SLOTS;
    static constexpr int kMaxDescriptorProbes = 32;
    static constexpr int kMaxDestFlights = 128;
    static constexpr int kMaxStatusReads = DEVICE_MAP_SLOTS * 5;
    static constexpr int kMaxStatusIssued = DEVICE_MAP_SLOTS;
    static constexpr int kMaxStatusAnswers = 32;
    static constexpr unsigned long kCommandInFlightTimeoutMs = 1500UL;
    static constexpr int kMaxConcurrentRadioFlights = 3;
    // One ZCL status read in flight at a time — concurrent registry catch-up
    // exhausted ZB_ESP_MAC buffers (No buffer) under open-network boot load.
    static constexpr uint8_t kMaxConcurrentStatusReads = 1;
    static constexpr uint8_t kMaxDeliveryAttempts = 3;
    static constexpr unsigned long kStatusReadGiveUpMs = 8000UL;
    static constexpr unsigned long kBasicIdentityReadTimeoutMs = 10000UL;
    static constexpr unsigned long kBasicIdentityGiveUpMs = 45000UL;
    static constexpr uint8_t kMaxBasicIdentityRetries = 5;
    static constexpr unsigned long kTypeProbeTimeoutMs = 2000UL;
    static constexpr uint32_t kZigbeeLockMsShort = 50UL;
    static constexpr uint32_t kZigbeeLockMsSend = 100UL;
    static constexpr unsigned long kZigbeeHealthGraceMs = 60000UL;
    static constexpr uint8_t kRadioInfraFailureStreak = 5;
    static constexpr uint8_t kResponsiveMissStreakLimit = 3;

private:
    bool tryZigbeeLock(uint32_t timeoutMs);
    void releaseZigbeeLock();
    uint16_t lookupShortByIeeeUnlocked(const uint8_t ieee[8]);
    uint16_t lookupShortByIeee(const uint8_t ieee[8]);
    void noteRadioInfraSendSuccess();
    void noteRadioInfraSendFailure();
    void tripZigbeeLost(const char *reason);
    void enterZigbeeCallback();
    void leaveZigbeeCallback();
    bool inZigbeeCallback() const;

    struct CallbackScope {
        ZigbeeCoordinator &owner;
        explicit CallbackScope(ZigbeeCoordinator &coordinator) : owner(coordinator) {
            owner.enterZigbeeCallback();
        }
        ~CallbackScope() {
            owner.leaveZigbeeCallback();
        }
    };
    class CoordinatorSwitch : public ZigbeeSwitch {
    public:
        CoordinatorSwitch(uint8_t endpoint, ZigbeeCoordinator *owner);

    private:
        ZigbeeCoordinator *owner;
        void zbAttributeRead(
            uint16_t clusterId,
            const esp_zb_zcl_attribute_t *attribute,
            uint8_t srcEndpoint,
            esp_zb_zcl_addr_t srcAddress
        ) override;
        void zbReadBasicCluster(const esp_zb_zcl_attribute_t *attribute) override;
        void zbIASZoneStatusChangeNotification(
            const esp_zb_zcl_ias_zone_status_change_notification_message_t *message
        ) override;
        void zbIASZoneEnrollRequest(const esp_zb_zcl_ias_zone_enroll_request_message_t *message) override;
    };

    class IasCieEndpoint : public ZigbeeEP {
    public:
        IasCieEndpoint(uint8_t endpoint, ZigbeeCoordinator *owner);

    private:
        ZigbeeCoordinator *owner;
        void zbAttributeRead(
            uint16_t clusterId,
            const esp_zb_zcl_attribute_t *attribute,
            uint8_t srcEndpoint,
            esp_zb_zcl_addr_t srcAddress
        ) override;
        void zbReadBasicCluster(const esp_zb_zcl_attribute_t *attribute) override;
        void zbIASZoneStatusChangeNotification(
            const esp_zb_zcl_ias_zone_status_change_notification_message_t *message
        ) override;
        void zbIASZoneEnrollRequest(const esp_zb_zcl_ias_zone_enroll_request_message_t *message) override;
    };

    enum class RadioCommandKind : uint8_t {
        None = 0,
        OnOff = 1,
        WriteAttr = 2,
        ReadAttr = 3,
        ClusterCmd = 4
    };

    struct StatusReadItem {
        bool used = false;
        bool inFlight = false;
        uint8_t ieee[8]{};
        uint8_t endpoint = 0;
        uint16_t clusterId = 0;
        uint16_t attributeId = 0;
        unsigned long giveUpMs = 0;
        unsigned long deadlineMs = 0;
        StatusReadItem *next = nullptr;
    };

    struct StatusIssuedItem {
        bool used = false;
        uint8_t ieee[8]{};
        StatusIssuedItem *next = nullptr;
    };

    struct StatusAnswerHold {
        bool used = false;
        uint8_t ieee[8]{};
        uint8_t endpoint = 0;
        uint16_t clusterId = 0;
        uint32_t value = 0;
        unsigned long answeredMs = 0;
        unsigned long untilMs = 0;
        StatusAnswerHold *next = nullptr;
    };

    struct DestCommandSlot {
        bool occupied = false;
        bool inFlight = false;
        bool hasNext = false;
        uint8_t ieee[8]{};
        uint8_t endpoint = 255;
        uint16_t inFlightCluster = 0;
        unsigned long inFlightDeadlineMs = 0;
        RadioCommandKind inFlightKind = RadioCommandKind::None;
        char inFlightOnOff[SPI_DEVICE_MESSAGE_MAX]{};
        uint16_t inFlightAttribute = 0;
        uint8_t inFlightType = 0;
        uint32_t inFlightValue = 0;
        uint8_t deliveryAttempts = 0;
        RadioCommandKind nextKind = RadioCommandKind::None;
        char nextOnOff[SPI_DEVICE_MESSAGE_MAX]{};
        uint16_t nextCluster = 0;
        uint16_t nextAttribute = 0;
        uint8_t nextType = 0;
        uint32_t nextValue = 0;
        DestCommandSlot *next = nullptr;
    };

    struct DescriptorProbe {
        bool occupied = false;
        ZigbeeCoordinator *owner = nullptr;
        uint16_t shortAddr = 0;
        DescriptorProbe *next = nullptr;
    };

    CoordinatorSwitch zigbeeSwitch;
    IasCieEndpoint iasCie;
    BoundZigbeeDevice *boundDeviceHead = nullptr;
    DeviceTopicMap *registeredMap = nullptr;
    uint8_t nextIasZoneId = 1;
    LightStateFn lightStateHandler = nullptr;
    DeviceBoundFn deviceBoundHandler = nullptr;
    RegistryChangedFn registryChangedHandler = nullptr;
    JoinClosedFn joinClosedHandler = nullptr;
    RebindResultFn rebindResultHandler = nullptr;
    ZigbeeLostFn zigbeeLostHandler = nullptr;
    bool registryReady = false;
    bool rebindActive = false;
    uint8_t rebindIeee[8]{};
    uint16_t rebindShortAddr = 0;
    uint8_t rebindEndpoint = 0;
    uint8_t rebindBindsIssued = 0;
    uint8_t rebindBindsSucceeded = 0;
    uint8_t rebindBindsFailed = 0;
    unsigned long rebindDeadlineMs = 0;
    unsigned long lastRefreshMs = 0;
    unsigned long pairingUntilMs = 0;
    unsigned long pairingLedToggleMs = 0;
    bool pairingLedOn = false;
    bool started = false;
    unsigned long zigbeeStartedAtMs = 0;
    uint8_t consecutiveRadioInfraFailures = 0;
    uint8_t responsiveMissStreak = 0;
    int zigbeeLockNestDepth = 0;
    int zigbeeCallbackDepth = 0;
    StatusReadItem *statusReadHead = nullptr;
    StatusIssuedItem *statusIssuedHead = nullptr;
    StatusAnswerHold *statusAnswerHead = nullptr;
    DestCommandSlot *destFlightHead = nullptr;
    DescriptorProbe *descriptorProbeHead = nullptr;
    int statusReadCount = 0;
    int statusIssuedCount = 0;
    int statusAnswerCount = 0;
    int destFlightCount = 0;
    int descriptorProbeCount = 0;
    int boundDeviceCount = 0;

    void startPairingWindow(uint8_t seconds);
    void stopPairingWindow();
    void updatePairingLed();
    void clearSwitchBoundCacheForIeee(const uint8_t ieee[8]);
    void finishRebind(uint8_t outcome);
    void openRebindPairingFallback(const uint8_t ieee[8]);
    bool resolveRebindAddress(
        const uint8_t ieee[8],
        uint16_t *shortAddrOut,
        uint8_t *endpointOut,
        uint8_t *zigbeeTypeOut
    );
    void issueRebindZdoBinds(
        const uint8_t ieee[8],
        uint16_t shortAddr,
        uint8_t endpoint,
        uint8_t zigbeeType
    );
    void adoptRebindBoundIdentity(
        const uint8_t ieee[8],
        uint16_t shortAddr,
        uint8_t endpoint
    );
    void servicePendingRebind();
    static void onRebindZdoBind(esp_zb_zdp_status_t zdoStatus, void *userCtx);
    void storeBoundDevice(zb_device_params_t *device);
    void emitDeviceJoin(BoundZigbeeDevice *slot);
    void emitDeviceJoinIdentity(BoundZigbeeDevice *slot);
    void mergeBoundDeviceType(BoundZigbeeDevice *slot, uint8_t incomingType);
    uint8_t registeredZigbeeType(const uint8_t ieee[8]) const;
    bool applySavedDeviceClass(BoundZigbeeDevice *slot);
    void queueBasicIdentityReads(BoundZigbeeDevice *slot);
    bool interviewAllowedForIeee(const uint8_t ieee[8]) const;
    bool applyBasicIdentityAttribute(
        BoundZigbeeDevice *slot,
        uint16_t attributeId,
        const esp_zb_zcl_attribute_t *attribute
    );
    void startDescriptorProbe(BoundZigbeeDevice *slot);
    void requestActiveEndpoints(uint16_t shortAddr);
    void requestSimpleDescriptor(uint16_t shortAddr, uint8_t endpoint);
    void serviceTypeProbes();
    DescriptorProbe *allocDescriptorProbe(uint16_t shortAddr);
    static void onActiveEndpoints(esp_zb_zdp_status_t zdoStatus, uint8_t epCount, uint8_t *epIdList, void *userCtx);
    static void onSimpleDescriptor(
        esp_zb_zdp_status_t zdoStatus,
        esp_zb_af_simple_desc_1_1_t *simpleDesc,
        void *userCtx
    );
    void refreshRegisteredShorts();
    void resolveIeeeFromSource(esp_zb_zcl_addr_t source, uint8_t ieee[8], uint16_t *shortAddr);
    void rememberShortIeee(uint16_t shortAddr, const uint8_t ieee[8], uint8_t endpoint);
    bool fillIeeeFromNeighbor(uint16_t shortAddr, uint8_t ieee[8]) const;
    bool fillIeeeFromUniqueUnresolved(uint8_t ieee[8]);
    void adoptReportIdentity(const uint8_t ieee[8], uint16_t shortAddr, uint8_t endpoint);
    void offerPairingIfNeeded(const uint8_t ieee[8]);
    void syncPairingNeighborShorts();
    void updateLibraryBoundShort(const uint8_t ieee[8], uint16_t shortAddr);
    void releaseStatusReadsForIeee(const uint8_t ieee[8]);
    void refreshIdentityAfterShortChange(BoundZigbeeDevice *slot);
    void pulseInboundDevice(const uint8_t ieee[8]);
    int8_t rssiForShortAddr(uint16_t shortAddr) const;
    DestCommandSlot *destSlotFor(const uint8_t ieee[8], uint8_t endpoint, bool allocate);
    bool transmitOnOff(DestCommandSlot *slot, const char *command);
    bool sendZclWithoutApsAck(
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
    );
    bool sendZclPacket(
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
    );
    int countInFlightDestCommands() const;
    bool radioFlightBudgetAvailable() const;
    void rememberInFlightOnOff(DestCommandSlot *slot, const char *command);
    void rememberInFlightWriteAttr(
        DestCommandSlot *slot,
        uint16_t attributeId,
        uint8_t dataType,
        uint32_t attributeValue
    );
    void rememberInFlightReadAttr(DestCommandSlot *slot, uint16_t attributeId);
    void rememberInFlightClusterCmd(
        DestCommandSlot *slot,
        uint8_t commandId,
        const uint8_t *payload,
        uint8_t payloadLength
    );
    void clearInFlightState(DestCommandSlot *slot);
    void retryOrAdvanceAfterDeliveryFailure(DestCommandSlot *slot);
    bool transmitWriteAttr(
        DestCommandSlot *slot,
        uint16_t clusterId,
        uint16_t attributeId,
        uint8_t dataType,
        uint32_t attributeValue
    );
    void stashNextOnOff(DestCommandSlot *slot, const char *command);
    void stashNextWriteAttr(
        DestCommandSlot *slot,
        uint16_t clusterId,
        uint16_t attributeId,
        uint8_t dataType,
        uint32_t attributeValue
    );
    void stashNextReadAttr(DestCommandSlot *slot, uint16_t clusterId, uint16_t attributeId);
    bool transmitReadAttr(DestCommandSlot *slot, uint16_t clusterId, uint16_t attributeId);
    void stashNextClusterCmd(
        DestCommandSlot *slot,
        uint16_t clusterId,
        uint8_t commandId,
        const uint8_t *payload,
        uint8_t payloadLength
    );
    bool transmitClusterCmd(
        DestCommandSlot *slot,
        uint16_t clusterId,
        uint8_t commandId,
        const uint8_t *payload,
        uint8_t payloadLength
    );
    void addKnownEndpoint(BoundZigbeeDevice *slot, uint8_t endpoint);
    void maybeStartStatusRefresh();
    void queueOutstandingStatusReads();
    void queueDeviceStatusReads(const DeviceTopicEntry *entry);
    bool statusReadAlreadyIssued(const uint8_t ieee[8]) const;
    void markStatusReadIssued(const uint8_t ieee[8]);
    bool enqueueStatusRead(
        const uint8_t ieee[8],
        uint8_t endpoint,
        uint16_t clusterId,
        uint16_t attributeId
    );
    void pumpStatusReads();
    bool trySendStatusRead(StatusReadItem *item);
    void clearBoundDevices();
    void releaseBoundDevice(BoundZigbeeDevice *device);
    BoundZigbeeDevice *allocateBoundDevice();
    StatusReadItem *allocateStatusRead();
    void releaseStatusRead(StatusReadItem *item);
    StatusIssuedItem *allocateStatusIssued();
    StatusAnswerHold *allocateStatusAnswer();
    DestCommandSlot *allocateDestFlight();
    DescriptorProbe *allocateDescriptorProbe(uint16_t shortAddr);
    void releaseDescriptorProbe(DescriptorProbe *probe);
    bool ieeeHasInFlightStatusRead(const uint8_t ieee[8]) const;
    void completeStatusRead(
        const uint8_t ieee[8],
        uint16_t clusterId,
        uint8_t endpoint,
        uint16_t attributeId = 0xFFFF
    );
    bool suppressStatusReplacement(
        const uint8_t ieee[8],
        uint8_t endpoint,
        uint16_t clusterId,
        uint32_t value
    );
    uint8_t statusReportEndpoint(const uint8_t ieee[8], uint16_t clusterId, uint8_t srcEndpoint) const;
    void enqueueRegisteredStatusReads();
    void enqueueTypeStatusRead(const DeviceTopicEntry *entry, uint8_t endpoint);
    BoundZigbeeDevice::CoveringStatus *coveringStatusFor(BoundZigbeeDevice *slot, uint8_t endpoint);
    void sendNextIfReady(DestCommandSlot *slot);
    void serviceCommandFlights();
    void markInFlight(DestCommandSlot *slot, uint16_t clusterId, RadioCommandKind kind);
    bool sendZclToDevice(
        BoundZigbeeDevice *device,
        uint8_t dstEndpoint,
        uint16_t clusterId,
        bool clusterSpecific,
        uint8_t commandId,
        const uint8_t *payload,
        uint16_t payloadLength
    );
};

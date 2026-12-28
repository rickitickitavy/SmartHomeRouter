#pragma once

#include <Arduino.h>
#include "Defines.h"
#include "SpiProtocol.h"
#include "DeviceTopicMap.h"

class InterChipHost {
public:
    using EventFn = void (*)(const SpiFrame &frame);

    void begin();
    void resetSlaveSynchronous();
    void pump(); // host SPI task only
    bool tryEnqueue(uint8_t cmd, const uint8_t *payload, uint16_t length);
    bool tryEnqueueWithSeq(uint8_t cmd, uint8_t seq, const uint8_t *payload, uint16_t length);
    uint8_t lastEnqueuedSeq() const;
    bool isNormal() const;
    bool isLinkHealthy() const;
    /** Existing tracked readiness: slave reported Zigbee started in Pong/Status. */
    bool isZigbeeStarted() const;
    HostBringupState bringupState() const;
    void setSettingsSource(uint8_t channel, uint8_t permitJoinSec);
    void setClockHz(uint32_t speedHz);
    uint32_t clockHz() const;
    void pushLedBrightness(uint8_t bluePercent, uint8_t greenPercent);
    void setEventHandler(EventFn handler);
    void requestTimeSync();
    void noteKeepaliveQuiet();
    void holdForFirmwareOta();
    bool isOutboundIdle() const;
    const char *slaveFirmwareVersion() const;
    uint32_t spiZigbeePacketsReceived() const;
    void clearSlaveFirmwareVersion();
    bool isSlaveResetPaused() const;
    uint32_t slaveResetPauseRemainingMs() const;
    void startSlaveResetPause();
    void cancelSlaveResetPause();

private:
    static constexpr int kOutQueue = 32;
    static constexpr unsigned long kSlaveResetPauseMs = 120000UL;
    static constexpr unsigned long kReadyTimeoutMs = 10000UL;
    static constexpr unsigned long kReplyTimeoutMs = 3000UL;
    static constexpr unsigned long kOtaBeginReplyTimeoutMs = 180000UL;
    // Arduino joined SPI OTA chunk ACK window (Updater.cpp sync _writeBuffer).
    static constexpr unsigned long kOtaChunkReplyTimeoutMs = 250UL;
    static constexpr unsigned long kOtaEndReplyTimeoutMs = 5000UL;
    static constexpr unsigned long kPollMs = 50UL;
    static constexpr unsigned long kPingPeriodMs = 10000UL;
    static constexpr unsigned long kStatusPeriodMs = 10000UL;
    static constexpr unsigned long kZigbeeStartStatusPeriodMs = 1000UL;
    static constexpr unsigned long kZigbeeStartTimeoutMs = 30000UL;
    static constexpr unsigned long kTimeSyncMs = 30000UL;
    static constexpr unsigned long kMinTransferGapUs = 2000UL;
    static constexpr unsigned long kRstPulseMs = 15UL;
    static constexpr unsigned long kLinkDeadMs = 35000UL;
    static constexpr uint8_t kLinkLostTimeouts = 3;
    static constexpr uint8_t kBringupFailBeforeFallbackClock = 3;

    struct QueuedFrame {
        bool used = false;
        SpiFrame frame{};
        bool expectReply = false;
        unsigned long deadlineMs = 0;
    };

    QueuedFrame outbound[kOutQueue]{};
    EventFn eventHandler = nullptr;
    HostBringupState state = HostBringupReset;
    uint8_t nextSeq = 1;
    uint8_t lastQueuedSeq = 1;
    uint8_t zigbeeChannel = 15;
    uint8_t permitJoinSec = 0;
    volatile uint32_t spiClockHz = DEFAULT_SPI_SPEED_HZ;
    unsigned long resetStartedMs = 0;
    unsigned long waitStartedMs = 0;
    unsigned long lastPollMs = 0;
    unsigned long lastPingMs = 0;
    unsigned long lastStatusMs = 0;
    unsigned long lastPongMs = 0;
    char slaveVersionText[SPI_STATUS_VERSION_MAX + 1]{};
    unsigned long lastTimeSyncMs = 0;
    unsigned long lastSettingsOkMs = 0;
    unsigned long lastKeepaliveOkMs = 0;
    unsigned long zigbeeStartDeadlineMs = 0;
    volatile bool slaveZigbeeStarted = false;
    bool resetAsserting = false;
    bool settingsQueued = false;
    uint8_t settingsRetries = 0;
    uint8_t pendingSeq = 0;
    uint8_t pendingCmd = 0;
    unsigned long pendingDeadlineMs = 0;
    bool hasPending = false;
    volatile uint8_t pingTimeouts = 0;
    uint8_t bringupFailStreak = 0;
    bool bootResetCompleted = false;
    unsigned long slaveResetPauseUntilMs = 0;
    uint32_t spiZigbeePacketsRxCount = 0;

    void pulseResetStart();
    void pulseResetFinishIfDue();
    void releaseSlaveResetLine();
    bool enqueueInternal(uint8_t cmd, const uint8_t *payload, uint16_t length, bool expectReply, uint8_t seq);
    bool tryCoalesceDeviceControl(uint8_t cmd, const uint8_t *payload, uint16_t length, bool expectReply);
    void transferOnce(const SpiFrame *hostFrame);
    void handleInbound(const SpiFrame &frame);
    void emitLocalTimeout();
    void enterReset();
    void noteBringupFailureAndReset();
    void noteLinkLostAndReset();
    void noteKeepaliveSuccess();
    void maybePushSettings();
    static bool isKeepaliveCommand(uint8_t cmd);
    static bool isSpiEventCommand(uint8_t cmd);
};

extern InterChipHost INTER_CHIP_HOST;

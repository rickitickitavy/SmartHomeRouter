#pragma once

#include <Arduino.h>
#include <LittleFS.h>
#include "JoinedFirmwareZip.h"
#include "SpiProtocol.h"

class FirmwareOta {
public:
    enum class Phase : uint8_t {
        Idle = 0,
        Receiving = 1,
        Preparing = 2,
        HostedC6 = 3,
        Slave = 4,
        VerifyingSlave = 5,
        Host = 6,
        Failed = 7,
        Done = 8,
        Rebooting = 9
    };

    static constexpr const char *kPackagePath = "/ota/package.zip";
    static constexpr uint8_t kMaxSlaveFrameFails = 5;
    /** Full SPI transfer + verify cycles (send → wait version → reboot+resend). */
    static constexpr uint8_t kSlaveVerifyMaxCycles = 3;
    /** Wait for expected slave version after each SPI transfer. */
    static constexpr unsigned long kSlaveVerifyWaitMs = 20000UL;
    /** Wait for host↔slave bringup Normal before first/next SPI OTA cycle. */
    static constexpr unsigned long kSlaveUploadAwaitLinkMs = 30000UL;

    bool busy() const;
    bool isUpdatingSlave() const;
    bool isVerifyingSlave() const;
    bool suppressNonOtaSpi() const;
    bool isApplyingImage() const;
    bool slaveBeginAcked() const;
    bool isLastSlaveFrameEnd() const;
    Phase phase() const;
    String statusJson() const;

    bool beginStaging(size_t contentLength);
    bool writeStaging(const uint8_t *data, size_t length);
    /** Absolute HTTP body bytes received so far (multipart Content-Length). */
    void noteHttpBodyReceived(uint32_t absoluteReceived);
    bool finishStaging();
    void abortStaging();

    void pump();
    void onSpiFrame(const SpiFrame &frame);

    bool consumeFirmwareRestart();
    bool consumeHostRestart();

    bool handleSlaveFrame(const SpiFrame &frame);
    bool queueSlaveBegin(const SpiFrame &frame);
    // Run pending BEGIN (Update.begin + ACK). Safe on the SPI task when begin does not
    // bulk-erase (IDF Update shim uses OTA_WITH_SEQUENTIAL_WRITES on first write).
    void pumpSlaveBegin();
    void onSlaveSpiTransferDone();

    using SpiClockHzFn = uint32_t (*)();
    void setSpiClockRestoreHandler(SpiClockHzFn handler);
    void setSpiClockOverrideHandler(SpiClockHzFn handler);

private:
    Phase currentPhase = Phase::Idle;
    String errorText;
    File stagingFile;
    File packageFile;
    JoinedFirmwareZip::MemberInfo slaveMember{};
    JoinedFirmwareZip::MemberInfo hostMember{};
    JoinedFirmwareZip::MemberInfo hostedC6Member{};
    JoinedFirmwareZip::MemberReader memberReader{};
    uint8_t *slaveImageRam = nullptr;
    uint32_t slaveImageRamSize = 0;
    bool hasSlaveImage = false;
    bool hasHostImage = false;
    bool hasHostedC6Image = false;
    uint32_t packageSize = 0;
    uint32_t slaveImageSize = 0;
    uint32_t hostImageSize = 0;
    uint32_t hostedC6ImageSize = 0;
    uint32_t imageSize = 0;
    uint32_t imageOffset = 0;
    uint32_t streamPos = 0;
    bool waitingForSlaveResult = false;
    bool beginQueued = false;
    bool beginAcked = false;
    bool hostUpdateStarted = false;
    bool slaveRestartPending = false;
    bool hostRestartPending = false;
    bool slaveOtaActive = false;
    bool packagePreparePending = false;
    bool slaveUploadAwaitingLink = false;
    unsigned long slaveUploadAwaitLinkDeadlineMs = 0;
    char slaveUploadReadyLog[96]{};
    bool slaveApplyPending = false;
    bool slaveApplyArmed = false;
    uint8_t slaveApplyWaitTransfers = 0;
    uint32_t slaveBytesRemaining = 0;
    uint32_t receivedBytes = 0;
    uint32_t httpBodyReceived = 0;
    unsigned long rebootReadyMs = 0;
    bool slaveBeginPending = false;
    uint8_t slaveBeginSeq = 0;
    uint16_t slaveBeginExtraLength = 0;
    uint8_t slaveBeginExtra[SPI_MAX_PAYLOAD]{};
    uint8_t lastSlavePayload[SPI_MAX_PAYLOAD]{};
    uint16_t lastSlavePayloadLength = 0;
    uint8_t lastSlaveSeq = 0;
    uint32_t lastSlaveDataBytes = 0;
    uint8_t slaveFrameFails = 0;
    volatile bool slavePackClaimed = false;
    SpiClockHzFn spiClockRestoreFn = nullptr;
    SpiClockHzFn spiClockOverrideFn = nullptr;
    bool spiClockOverrideActive = false;
    char expectedSlaveVersion[SPI_STATUS_VERSION_MAX + 1]{};
    char expectedHostVersion[SPI_STATUS_VERSION_MAX + 1]{};
    char expectedHostedC6Version[SPI_STATUS_VERSION_MAX + 1]{};
    char preOtaSlaveVersion[SPI_STATUS_VERSION_MAX + 1]{};
    bool slaveUpdateRequired = false;
    bool hostUpdateRequired = false;
    bool hostedC6UpdateRequired = false;
    uint8_t slaveSpiCycleCount = 0;
    unsigned long slaveVerifyDeadlineMs = 0;
    bool slaveVerifyResetPending = false;
    bool slaveVerifyAwaitingReadyForResend = false;
    bool slaveVerifyResendSettling = false;
    unsigned long slaveVerifyResendSettleMs = 0;
    static constexpr unsigned long kSlaveVerifyResendSettleMs = 3000UL;

    void fail(const char *message);
    void clearStagingFiles();
    void closePackageStream();
    void freeSlaveImageRam();
    bool loadSlaveImageToRam();
    bool packSlaveChunkFromStream(uint8_t *payloadOut, uint16_t *packedLengthOut, uint32_t *dataBytesOut);
    bool enqueueNextSlaveChunk();
    bool sendLastSlaveFrame(bool isResend);
    void onSlaveFrameLost(bool fromNack);
    bool prepareJoinedPackage();
    void startSlaveUploadCycle();
    bool tryStartSlaveUploadWhenLinkReady(const char *readyLog);
    void beginSlaveVersionVerify();
    void pumpSlaveVersionVerify();
    void pumpSlaveUploadAwaitLink();
    bool slaveVersionSampleAvailable() const;
    bool slaveVersionIsPreOta() const;
    bool slaveVersionMatchesExpected() const;
    bool slaveVersionAlreadyCurrent() const;
    bool hostVersionAlreadyCurrent() const;
    bool startHostApply();
    void finishSlaveOnlySuccess();
    void finishNoOpSuccess(const char *reason);
    void pumpHostApply();
    void pumpSlaveApply();
    void armSlaveApplyAfterAckDrain();
    void pumpPackagePrepare();
    bool startHostedC6Apply();
    void pumpHostedC6Apply();
    void continueAfterHostedC6();
    void beginSlaveSpiClockOverride();
    void endSlaveSpiClockOverride();
    const char *phaseId() const;
    uint8_t percentOf(uint32_t done, uint32_t total) const;
#if defined(BOARD_HOST_P4)
    static bool readRunningHostedC6Version(char *destination, size_t destinationSize);
#endif
};

extern FirmwareOta FIRMWARE_OTA;

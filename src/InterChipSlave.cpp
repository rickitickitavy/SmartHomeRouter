#include "InterChipSlave.h"
#include "FirmwareOta.h"
#include "Defines.h"
#include "pins.h"
#include "Logger.h"
#include "StatusRgb.h"

#include <driver/spi_slave.h>
#include <esp_attr.h>
#include <esp_intr_alloc.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

InterChipSlave INTER_CHIP_SLAVE;

static void slaveSpiTask(void *arg) {
    (void)arg;
    for (;;) {
        INTER_CHIP_SLAVE.pump();
    }
}

static DMA_ATTR uint8_t dmaTx[2][SPI_MAX_FRAME] __attribute__((aligned(4)));
static DMA_ATTR uint8_t dmaRx[2][SPI_MAX_FRAME] __attribute__((aligned(4)));
static spi_slave_transaction_t slaveTransDesc[2];
static int fillSlot = 0;
static int hardwareQueued = 0;

void interChipSlaveLogHook(const char *line) {
    INTER_CHIP_SLAVE.enqueueLogLine(line);
}

bool InterChipSlave::initializeBus() {
    pinMode(PIN_SPI_IRQ, OUTPUT);
    digitalWrite(PIN_SPI_IRQ, LOW);

    spi_bus_config_t busConfig = {};
    busConfig.mosi_io_num = PIN_SPI_MOSI;
    busConfig.miso_io_num = PIN_SPI_MISO;
    busConfig.sclk_io_num = PIN_SPI_SCK;
    busConfig.quadwp_io_num = -1;
    busConfig.quadhd_io_num = -1;
    busConfig.max_transfer_sz = SPI_MAX_FRAME;
    busConfig.intr_flags = ESP_INTR_FLAG_LEVEL3;

    spi_slave_interface_config_t slaveConfig = {};
    slaveConfig.spics_io_num = PIN_SPI_CS;
    slaveConfig.flags = 0;
    slaveConfig.queue_size = 3;
    slaveConfig.mode = 0;

    // Frames are larger than the 64-byte CPU SPI buffer, so DMA is required.
    // Re-init after Zigbee.begin() so the radio cannot keep a dead DMA channel.
    const esp_err_t err = spi_slave_initialize(SPI2_HOST, &busConfig, &slaveConfig, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        LOGGER.error("SPI slave init failed");
        spiReady = false;
        STATUS_RGB.setCritical(true);
        return false;
    }
    spiReady = true;
    fillSlot = 0;
    hardwareQueued = 0;
    memset(dmaTx, 0, sizeof(dmaTx));
    memset(dmaRx, 0, sizeof(dmaRx));
    return true;
}

void InterChipSlave::setPumpPaused(bool paused) {
    pumpPaused = paused;
}

void InterChipSlave::setZigbeeStarted(bool started) {
    zigbeeStarted = started;
}

void InterChipSlave::setZigbeeHealthChecker(ZigbeeHealthFn checker) {
    zigbeeHealthChecker = checker;
}

void InterChipSlave::markZigbeeLost(const char *reason) {
    if (!zigbeeStarted && zigbeeLostRebootPending) {
        return;
    }
    LOGGER.error(
        String("Zigbee health failed: ") + (reason != nullptr ? reason : "unknown")
    );
    zigbeeStarted = false;
    zigbeeLostRebootPending = true;
}

bool InterChipSlave::consumeZigbeeLostReboot() {
    if (!zigbeeLostRebootPending) {
        return false;
    }
    zigbeeLostRebootPending = false;
    return true;
}

void InterChipSlave::requestDeviceDump() {
    if (deviceDumpPending) {
        return;
    }
    deviceDumpPending = true;
    deviceDumpHeaderSent = false;
    deviceDumpIndex = 0;
}

void InterChipSlave::resumeAfterRadioPause() {
    if (spiReady) {
        spi_slave_transaction_t *done = nullptr;
        while (spi_slave_get_trans_result(SPI2_HOST, &done, 0) == ESP_OK) {
        }
    }
    hardwareQueued = 0;
    fillSlot = 0;
    pumpPaused = false;
    LOGGER.info("SPI slave pump resumed after radio start");
}

void InterChipSlave::begin() {
    if (!initializeBus()) {
        return;
    }
    xTaskCreate(slaveSpiTask, "slaveSpi", 4096, nullptr, 10, nullptr);
}

void InterChipSlave::setSettingsHandler(SettingsFn handler) {
    settingsHandler = handler;
}

void InterChipSlave::setPermitJoinHandler(PermitJoinFn handler) {
    permitJoinHandler = handler;
}

void InterChipSlave::setRebindDeviceHandler(RebindDeviceFn handler) {
    rebindDeviceHandler = handler;
}

void InterChipSlave::enqueueRebindResult(const uint8_t ieee[8], uint8_t outcome) {
    if (ieee == nullptr) {
        return;
    }
    uint8_t payload[SPI_REBIND_RESULT_LEN];
    if (!spiPackRebindResult(payload, sizeof(payload), ieee, outcome)) {
        return;
    }
    enqueueEvent(SpiEvtRebindResult, payload, SPI_REBIND_RESULT_LEN);
}

void InterChipSlave::setOnOffHandler(OnOffFn handler) {
    onOffHandler = handler;
}

void InterChipSlave::setWriteAttrHandler(WriteAttrFn handler) {
    writeAttrHandler = handler;
}

void InterChipSlave::setReadAttrHandler(ReadAttrFn handler) {
    readAttrHandler = handler;
}

void InterChipSlave::setZclCommandHandler(ZclCommandFn handler) {
    zclCommandHandler = handler;
}

void InterChipSlave::setDeviceSyncHandler(DeviceSyncFn handler) {
    deviceSyncHandler = handler;
}

void InterChipSlave::setUserSyncHandler(UserSyncFn handler) {
    userSyncHandler = handler;
}

void InterChipSlave::setDeviceMapSource(DeviceTopicMap *deviceMap) {
    deviceMapSource = deviceMap;
}

void InterChipSlave::setUserMapSource(UserStore *userStore) {
    userMapSource = userStore;
}

void InterChipSlave::setDevicesFileSource(DevicesFileFn handler) {
    devicesFileSource = handler;
}

void InterChipSlave::requestDevicesFileDump() {
    fileDumpPending = true;
    fileDumpStarted = false;
    fileDumpOffset = 0;
    fileDumpText = "";
}

void InterChipSlave::pumpDevicesFileDump() {
    if (!fileDumpPending) {
        return;
    }
    if (deviceDumpPending || userDumpPending) {
        return;
    }
    if (!fileDumpStarted) {
        fileDumpText = devicesFileSource != nullptr ? devicesFileSource() : String("[]");
        fileDumpOffset = 0;
        fileDumpStarted = true;
    }
    uint8_t payload[SPI_MAX_PAYLOAD];
    const int totalLength = fileDumpText.length();
    const int remaining = totalLength - fileDumpOffset;
    const int chunkLength = remaining > (int)SPI_FILE_CHUNK_MAX ? (int)SPI_FILE_CHUNK_MAX : remaining;
    uint8_t flags = 0;
    if (fileDumpOffset == 0) {
        flags |= SPI_FILE_FIRST;
    }
    if (fileDumpOffset + chunkLength >= totalLength) {
        flags |= SPI_FILE_LAST;
    }
    payload[0] = flags;
    if (chunkLength > 0) {
        memcpy(payload + 1, fileDumpText.c_str() + fileDumpOffset, (size_t)chunkLength);
    }
    const uint16_t frameLength = (uint16_t)(1 + chunkLength);
    bool queued = tryEnqueue(SpiEvtDevicesFile, 0, payload, frameLength);
    if (!queued) {
        while (dropOldestLogRecord()) {
            queued = tryEnqueue(SpiEvtDevicesFile, 0, payload, frameLength);
            if (queued) {
                break;
            }
        }
    }
    if (!queued) {
        return;
    }
    fileDumpOffset += chunkLength;
    if ((flags & SPI_FILE_LAST) != 0) {
        fileDumpPending = false;
        fileDumpText = "";
    }
}

void InterChipSlave::pumpDeviceDump() {
    if (!deviceDumpPending || deviceMapSource == nullptr) {
        return;
    }
    uint8_t payload[DeviceTopicMap::kDeviceSyncEntryLenWithNwk];
    if (!deviceDumpHeaderSent) {
        payload[0] = SPI_DEVICE_SYNC_RESET;
        payload[1] = (uint8_t)deviceMapSource->usedCount();
        if (!enqueueDeviceMap(payload, 2)) {
            return;
        }
        deviceDumpHeaderSent = true;
        deviceDumpIndex = 0;
        LOGGER.info("Dumping " + String((int)payload[1]) + " device(s) to host");
    }

    while (true) {
        const int slotIndex = deviceMapSource->nextUsedIndex(deviceDumpIndex);
        if (slotIndex < 0) {
            break;
        }
        DeviceTopicEntry *entry = deviceMapSource->slotAt(slotIndex);
        const size_t length = DeviceTopicMap::packSyncPayload(
            payload,
            sizeof(payload),
            SPI_DEVICE_SYNC_ENTRY,
            entry
        );
        if (length == 0 || !enqueueDeviceMap(payload, (uint16_t)length)) {
            return;
        }
        deviceDumpIndex = slotIndex + 1;
    }

    const size_t lastLength = DeviceTopicMap::packSyncPayload(
        payload,
        sizeof(payload),
        SPI_DEVICE_SYNC_LAST,
        nullptr
    );
    if (lastLength == 0 || !enqueueDeviceMap(payload, (uint16_t)lastLength)) {
        return;
    }
    deviceDumpPending = false;
}

void InterChipSlave::requestUserDump() {
    if (userDumpPending) {
        return;
    }
    userDumpPending = true;
    userDumpHeaderSent = false;
    userDumpIndex = 0;
}

void InterChipSlave::pumpUserDump() {
    if (!userDumpPending || userMapSource == nullptr) {
        return;
    }
    if (deviceDumpPending || fileDumpPending) {
        return;
    }
    uint8_t payload[SPI_USER_SYNC_ENTRY_LEN];
    if (!userDumpHeaderSent) {
        payload[0] = SPI_USER_SYNC_RESET;
        payload[1] = (uint8_t)userMapSource->userCount();
        if (!enqueueUserMap(payload, 2)) {
            return;
        }
        userDumpHeaderSent = true;
        userDumpIndex = 0;
        LOGGER.info("Dumping " + String((int)payload[1]) + " user(s) to host");
    }

    while (true) {
        const int slotIndex = userMapSource->nextUsedIndex(userDumpIndex);
        if (slotIndex < 0) {
            break;
        }
        const UserRecord *user = userMapSource->userAt(slotIndex);
        const size_t length = UserStore::packSyncPayload(
            payload,
            sizeof(payload),
            SPI_USER_SYNC_ENTRY,
            user
        );
        if (length == 0 || !enqueueUserMap(payload, (uint16_t)length)) {
            return;
        }
        userDumpIndex = slotIndex + 1;
    }

    const size_t lastLength = UserStore::packSyncPayload(
        payload,
        sizeof(payload),
        SPI_USER_SYNC_LAST,
        nullptr
    );
    if (lastLength == 0 || !enqueueUserMap(payload, (uint16_t)lastLength)) {
        return;
    }
    userDumpPending = false;
}

void InterChipSlave::applyHostTime(uint32_t unixSec) {
    if (unixSec < 1700000000) {
        return;
    }
    timeval tv{};
    tv.tv_sec = (time_t)unixSec;
    tv.tv_usec = 0;
    settimeofday(&tv, nullptr);
}

bool InterChipSlave::enqueueEvent(uint8_t cmd, const uint8_t *payload, uint16_t length) {
    return enqueueReply(cmd, 0, payload, length);
}

void InterChipSlave::removeOutboundAt(int index) {
    if (index < 0 || index >= outboundCount) {
        return;
    }
    if (index < outboundCount - 1) {
        memmove(
            &outbound[index],
            &outbound[index + 1],
            sizeof(QueuedFrame) * (size_t)(outboundCount - index - 1)
        );
    }
    outboundCount--;
    updateIrq();
}

void InterChipSlave::clearOutbound() {
    outboundCount = 0;
    deviceDumpPending = false;
    userDumpPending = false;
    fileDumpPending = false;
    fileDumpText = "";
    updateIrq();
}

bool InterChipSlave::isFirmwareTransferQuiet() const {
    return FIRMWARE_OTA.isApplyingImage();
}

void InterChipSlave::clearDeferredRadioCommands() {
    DeferredDeviceCommand *slot = deferredDeviceCommandHead;
    while (slot != nullptr) {
        DeferredDeviceCommand *next = slot->next;
        free(slot);
        slot = next;
    }
    deferredDeviceCommandHead = nullptr;
    deferredDeviceCommandCount = 0;
    permitJoinPending = false;
    deferredPermitSeconds = 0;
    rebindPending = false;
    memset(deferredRebindIeee, 0, sizeof(deferredRebindIeee));
}

bool InterChipSlave::tryEnqueue(uint8_t cmd, uint8_t seq, const uint8_t *payload, uint16_t length) {
    if (isFirmwareTransferQuiet() && cmd != SpiEvtCmdResult) {
        return false;
    }
    if (length > SPI_MAX_PAYLOAD || outboundCount >= kQueue) {
        return false;
    }
    QueuedFrame *slot = &outbound[outboundCount];
    memset(&slot->frame, 0, sizeof(slot->frame));
    slot->frame.cmd = cmd;
    if (seq != 0) {
        slot->frame.seq = seq;
    } else {
        slot->frame.seq = nextSeq++;
        if (nextSeq == 0) {
            nextSeq = 1;
        }
    }
    slot->frame.length = length;
    if (length > 0 && payload != nullptr) {
        memcpy(slot->frame.payload, payload, length);
    }
    outboundCount++;
    updateIrq();
    return true;
}

bool InterChipSlave::dropOldestLogRecord() {
    for (int i = 0; i < outboundCount; i++) {
        if (outbound[i].frame.cmd == SpiEvtLogRecord) {
            removeOutboundAt(i);
            return true;
        }
    }
    return false;
}

bool InterChipSlave::dropOldestAttrReport() {
    for (int i = 0; i < outboundCount; i++) {
        if (outbound[i].frame.cmd == SpiEvtAttrReport) {
            removeOutboundAt(i);
            return true;
        }
    }
    return false;
}

bool InterChipSlave::enqueueDeviceMap(const uint8_t *payload, uint16_t length) {
    if (tryEnqueue(SpiEvtDeviceMap, 0, payload, length)) {
        return true;
    }
    while (dropOldestLogRecord()) {
        if (tryEnqueue(SpiEvtDeviceMap, 0, payload, length)) {
            return true;
        }
    }
    return false;
}

bool InterChipSlave::enqueueUserMap(const uint8_t *payload, uint16_t length) {
    if (tryEnqueue(SpiEvtUserMap, 0, payload, length)) {
        return true;
    }
    while (dropOldestLogRecord()) {
        if (tryEnqueue(SpiEvtUserMap, 0, payload, length)) {
            return true;
        }
    }
    return false;
}

bool InterChipSlave::completeCommandResult(uint8_t seq, bool ok) {
    uint8_t value = ok ? 1 : 0;
    firmwareOtaLastSeq = seq;
    firmwareOtaLastOk = ok;
    firmwareOtaResultValid = true;
    return enqueueReply(SpiEvtCmdResult, seq, &value, 1);
}

bool InterChipSlave::hasOutboundPending() const {
    return outboundCount > 0 || hardwareQueued > 0;
}

bool InterChipSlave::enqueueReply(uint8_t cmd, uint8_t seq, const uint8_t *payload, uint16_t length) {
    if (tryEnqueue(cmd, seq, payload, length)) {
        return true;
    }
    dropOldestLogRecord();
    return tryEnqueue(cmd, seq, payload, length);
}

void InterChipSlave::enqueueLogLine(const char *line) {
    if (line == nullptr) {
        return;
    }
    const size_t length = strnlen(line, SPI_MAX_PAYLOAD);
    if (length == 0) {
        return;
    }
    if (!enqueueEvent(SpiEvtLogRecord, (const uint8_t *)line, (uint16_t)length)) {
        dropOldestLogRecord();
        enqueueEvent(SpiEvtLogRecord, (const uint8_t *)line, (uint16_t)length);
    }
}

void InterChipSlave::enqueueAttrReport(
    const char *message,
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t shortAddr,
    int8_t rssiDbm
) {
    uint8_t payload[SPI_ATTR_REPORT_MESSAGE_OFFSET + SPI_DEVICE_MESSAGE_MAX];
    memset(payload, 0, sizeof(payload));
    memcpy(payload, ieee, 8);
    payload[8] = endpoint;
    payload[9] = (uint8_t)(shortAddr & 0xFF);
    payload[10] = (uint8_t)((shortAddr >> 8) & 0xFF);
    payload[SPI_ATTR_REPORT_RSSI_OFFSET] = (uint8_t)rssiDbm;
    const char *body = message != nullptr ? message : "";
    strncpy((char *)payload + SPI_ATTR_REPORT_MESSAGE_OFFSET, body, SPI_DEVICE_MESSAGE_MAX - 1);
    const uint16_t length = (uint16_t)(SPI_ATTR_REPORT_MESSAGE_OFFSET + strlen((char *)payload + SPI_ATTR_REPORT_MESSAGE_OFFSET) + 1);
    enqueueEvent(SpiEvtAttrReport, payload, length);
}

void InterChipSlave::enqueueJoinClosed() {
    enqueueEvent(SpiEvtJoinClosed, nullptr, 0);
}

void InterChipSlave::enqueueDeviceJoin(
    const uint8_t ieee[8],
    uint16_t shortAddr,
    uint8_t endpoint,
    const char *manufacturer,
    const char *model,
    uint8_t zigbeeType
) {
    uint8_t payload[SPI_DEVICE_JOIN_LEN];
    if (!spiPackDeviceJoin(
            payload,
            sizeof(payload),
            ieee,
            shortAddr,
            endpoint,
            manufacturer,
            model,
            zigbeeType
        )) {
        return;
    }
    if (tryEnqueue(SpiEvtDeviceJoin, 0, payload, SPI_DEVICE_JOIN_LEN)) {
        return;
    }
    while (dropOldestLogRecord() || dropOldestAttrReport()) {
        if (tryEnqueue(SpiEvtDeviceJoin, 0, payload, SPI_DEVICE_JOIN_LEN)) {
            return;
        }
    }
}

void InterChipSlave::updateIrq() {
    pinMode(PIN_SPI_IRQ, OUTPUT);
    digitalWrite(PIN_SPI_IRQ, outboundCount > 0 ? HIGH : LOW);
}

bool InterChipSlave::takeOutbound(SpiFrame &frame) {
    if (outboundCount <= 0) {
        return false;
    }
    frame = outbound[0].frame;
    removeOutboundAt(0);
    return true;
}

InterChipSlave::DeferredDeviceCommand *InterChipSlave::findDeferredDeviceCommand(
    const uint8_t ieee[8],
    uint8_t endpoint
) {
    for (DeferredDeviceCommand *slot = deferredDeviceCommandHead; slot != nullptr; slot = slot->next) {
        if (slot->occupied && memcmp(slot->ieee, ieee, 8) == 0 && slot->endpoint == endpoint) {
            return slot;
        }
    }
    return nullptr;
}

InterChipSlave::DeferredDeviceCommand *InterChipSlave::allocDeferredDeviceCommand(
    const uint8_t ieee[8],
    uint8_t endpoint
) {
    DeferredDeviceCommand *existing = findDeferredDeviceCommand(ieee, endpoint);
    if (existing != nullptr) {
        return existing;
    }
    if (deferredDeviceCommandCount >= kMaxDeferredDeviceCommands) {
        LOGGER.warning("Deferred device command table full");
        return nullptr;
    }
    DeferredDeviceCommand *slot = (DeferredDeviceCommand *)calloc(1, sizeof(DeferredDeviceCommand));
    if (slot == nullptr) {
        return nullptr;
    }
    slot->occupied = true;
    slot->endpoint = endpoint;
    memcpy(slot->ieee, ieee, 8);
    slot->next = deferredDeviceCommandHead;
    deferredDeviceCommandHead = slot;
    deferredDeviceCommandCount++;
    return slot;
}

void InterChipSlave::stashDeferredOnOff(
    const uint8_t ieee[8],
    uint8_t endpoint,
    const char *command,
    size_t commandLength
) {
    if (isFirmwareTransferQuiet()) {
        return;
    }
    DeferredDeviceCommand *slot = allocDeferredDeviceCommand(ieee, endpoint);
    if (slot == nullptr) {
        return;
    }
    slot->kind = DeferredDeviceKind::OnOff;
    memset(slot->onOffCommand, 0, sizeof(slot->onOffCommand));
    const size_t bounded =
        commandLength >= sizeof(slot->onOffCommand) ? sizeof(slot->onOffCommand) - 1 : commandLength;
    if (command != nullptr && bounded > 0) {
        memcpy(slot->onOffCommand, command, bounded);
    }
}

void InterChipSlave::stashDeferredWriteAttr(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint16_t attributeId,
    uint8_t dataType,
    uint32_t attributeValue
) {
    if (isFirmwareTransferQuiet()) {
        return;
    }
    DeferredDeviceCommand *slot = allocDeferredDeviceCommand(ieee, endpoint);
    if (slot == nullptr) {
        return;
    }
    slot->kind = DeferredDeviceKind::WriteAttr;
    slot->clusterId = clusterId;
    slot->attributeId = attributeId;
    slot->dataType = dataType;
    slot->attributeValue = attributeValue;
}

void InterChipSlave::stashDeferredReadAttr(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint16_t attributeId
) {
    if (isFirmwareTransferQuiet()) {
        return;
    }
    DeferredDeviceCommand *slot = allocDeferredDeviceCommand(ieee, endpoint);
    if (slot == nullptr) {
        return;
    }
    slot->kind = DeferredDeviceKind::ReadAttr;
    slot->clusterId = clusterId;
    slot->attributeId = attributeId;
    slot->dataType = 0;
    slot->attributeValue = 0;
}

void InterChipSlave::stashDeferredZclCommand(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterId,
    uint8_t commandId,
    const uint8_t *payload,
    uint8_t payloadLength
) {
    if (isFirmwareTransferQuiet()) {
        return;
    }
    DeferredDeviceCommand *slot = allocDeferredDeviceCommand(ieee, endpoint);
    if (slot == nullptr) {
        return;
    }
    slot->kind = DeferredDeviceKind::ClusterCmd;
    slot->clusterId = clusterId;
    slot->dataType = commandId;
    memset(slot->onOffCommand, 0, sizeof(slot->onOffCommand));
    const uint8_t bounded =
        payloadLength >= sizeof(slot->onOffCommand) ? (uint8_t)(sizeof(slot->onOffCommand) - 1)
                                                     : payloadLength;
    slot->attributeValue = bounded;
    if (payload != nullptr && bounded > 0) {
        memcpy(slot->onOffCommand, payload, bounded);
    }
}

void InterChipSlave::handleHostFrame(const SpiFrame &frame) {
    if (frame.cmd == SpiCmdFirmwareOta) {
        if (firmwareOtaResultValid && frame.seq == firmwareOtaLastSeq && firmwareOtaLastOk) {
            completeCommandResult(frame.seq, true);
            return;
        }
        if (frame.length >= 1 && (frame.payload[0] & SPI_OTA_BEGIN) != 0) {
            clearOutbound();
            clearDeferredRadioCommands();
            firmwareOtaResultValid = false;
            if (!FIRMWARE_OTA.queueSlaveBegin(frame)) {
                completeCommandResult(frame.seq, false);
            } else {
                // ACK in this SPI turn (fillHardwareQueue follows). Do not wait for
                // main-loop pump(); Update.begin is partition-select only on IDF shim.
                FIRMWARE_OTA.pumpSlaveBegin();
            }
            return;
        }
        const bool ok = FIRMWARE_OTA.handleSlaveFrame(frame);
        completeCommandResult(frame.seq, ok);
        return;
    }
    if (isFirmwareTransferQuiet()) {
        return;
    }
    if (frame.cmd == SpiCmdPing) {
        uint8_t flags = 0;
        if (readySent) {
            flags |= SPI_STATUS_FLAG_READY;
        }
        bool zigbeeOk = zigbeeStarted;
        if (zigbeeStarted && zigbeeHealthChecker != nullptr) {
            zigbeeOk = zigbeeHealthChecker();
            if (!zigbeeOk) {
                markZigbeeLost("ping buffer/lock health");
            }
        }
        if (zigbeeOk) {
            flags |= SPI_STATUS_FLAG_ZIGBEE_STARTED;
        }
        enqueueReply(SpiEvtPong, frame.seq, &flags, 1);
        return;
    }
    if (frame.cmd == SpiCmdReadEvent || frame.cmd == SpiCmdGetStatus) {
        if (frame.cmd == SpiCmdGetStatus) {
            uint8_t statusPayload[1 + SPI_STATUS_VERSION_MAX + 1];
            memset(statusPayload, 0, sizeof(statusPayload));
            statusPayload[0] = 0;
            if (readySent) {
                statusPayload[0] |= SPI_STATUS_FLAG_READY;
            }
            if (zigbeeStarted) {
                statusPayload[0] |= SPI_STATUS_FLAG_ZIGBEE_STARTED;
            }
            strncpy((char *)statusPayload + 1, FIRMWARE_VERSION, SPI_STATUS_VERSION_MAX);
            const uint16_t versionLength = (uint16_t)strlen((char *)statusPayload + 1);
            enqueueReply(SpiEvtStatus, frame.seq, statusPayload, (uint16_t)(1 + versionLength));
        }
        return;
    }
    if (frame.cmd == SpiCmdSetSettings && frame.length >= 6) {
        pendingChannel = frame.payload[0];
        pendingPermitJoinSec = frame.payload[1];
        pendingUnixSec = (uint32_t)frame.payload[2] | ((uint32_t)frame.payload[3] << 8)
            | ((uint32_t)frame.payload[4] << 16) | ((uint32_t)frame.payload[5] << 24);
        applyHostTime(pendingUnixSec);
        settingsPending = true;
        enqueueReply(SpiEvtSettingsOk, frame.seq, nullptr, 0);
        return;
    }
    if (frame.cmd == SpiCmdSetLedBrightness && frame.length >= 2) {
        STATUS_RGB.setColorBrightness(frame.payload[0], frame.payload[1]);
        return;
    }
    if (frame.cmd == SpiCmdTimeSync && frame.length >= 4) {
        const uint32_t unixSec = (uint32_t)frame.payload[0] | ((uint32_t)frame.payload[1] << 8)
            | ((uint32_t)frame.payload[2] << 16) | ((uint32_t)frame.payload[3] << 24);
        applyHostTime(unixSec);
        enqueueReply(SpiEvtPong, frame.seq, nullptr, 0);
        return;
    }
    if (frame.cmd == SpiCmdPermitJoin && frame.length >= 1) {
        // Success/failure SpiEvtCmdResult is sent only after deferred apply (open/close).
        deferredPermitSeconds = frame.payload[0];
        permitJoinPending = true;
        return;
    }
    if (frame.cmd == SpiCmdRebindDevice) {
        uint8_t ieee[8];
        memset(ieee, 0, sizeof(ieee));
        if (!spiUnpackRebindDevice(frame.payload, frame.length, ieee)) {
            enqueueRebindResult(ieee, SPI_REBIND_OUTCOME_FAILED);
            return;
        }
        memcpy(deferredRebindIeee, ieee, 8);
        rebindPending = true;
        return;
    }
    if (frame.cmd == SpiCmdZclOnOff && frame.length >= 10) {
        uint8_t ieee[8];
        memcpy(ieee, frame.payload, 8);
        stashDeferredOnOff(ieee, frame.payload[8], (const char *)frame.payload + 9, frame.length - 9);
        uint8_t ok = 1;
        enqueueEvent(SpiEvtCmdResult, &ok, 1);
        return;
    }
    if (frame.cmd == SpiCmdZclWriteAttr) {
        uint8_t ieee[8];
        uint8_t endpoint = 255;
        uint16_t clusterId = 0;
        uint16_t attributeId = 0;
        uint8_t dataType = 0;
        uint32_t attributeValue = 0;
        if (!spiUnpackZclWriteAttr(
                frame.payload,
                frame.length,
                ieee,
                &endpoint,
                &clusterId,
                &attributeId,
                &dataType,
                &attributeValue
            )) {
            return;
        }
        stashDeferredWriteAttr(ieee, endpoint, clusterId, attributeId, dataType, attributeValue);
        uint8_t ok = 1;
        enqueueEvent(SpiEvtCmdResult, &ok, 1);
        return;
    }
    if (frame.cmd == SpiCmdZclReadAttr) {
        uint8_t ieee[8];
        uint8_t endpoint = 255;
        uint16_t clusterId = 0;
        uint16_t attributeId = 0;
        if (!spiUnpackZclReadAttr(frame.payload, frame.length, ieee, &endpoint, &clusterId, &attributeId)) {
            return;
        }
        stashDeferredReadAttr(ieee, endpoint, clusterId, attributeId);
        uint8_t ok = 1;
        enqueueEvent(SpiEvtCmdResult, &ok, 1);
        return;
    }
    if (frame.cmd == SpiCmdZclCommand) {
        uint8_t ieee[8];
        uint8_t endpoint = 255;
        uint16_t clusterId = 0;
        uint8_t commandId = 0;
        uint8_t commandPayload[SPI_MAX_PAYLOAD];
        uint8_t payloadLength = 0;
        if (!spiUnpackZclCommand(
                frame.payload,
                frame.length,
                ieee,
                &endpoint,
                &clusterId,
                &commandId,
                commandPayload,
                sizeof(commandPayload),
                &payloadLength
            )) {
            return;
        }
        stashDeferredZclCommand(ieee, endpoint, clusterId, commandId, commandPayload, payloadLength);
        uint8_t ok = 1;
        enqueueEvent(SpiEvtCmdResult, &ok, 1);
        return;
    }
    if (frame.cmd == SpiCmdSetDevice && frame.length >= 1 && deviceSyncHandler != nullptr) {
        uint8_t flags = 0;
        DeviceTopicEntry entry{};
        if (!DeviceTopicMap::unpackSyncPayload(frame.payload, frame.length, &flags, &entry)) {
            return;
        }
        deviceSyncHandler(flags, &entry);
        DeviceTopicMap::clearEntryStrings(&entry);
        return;
    }
    if (frame.cmd == SpiCmdGetDevices || frame.cmd == SpiCmdGetDevicesFile) {
        return;
    }
    if (frame.cmd == SpiCmdSetUser && frame.length >= 1 && userSyncHandler != nullptr) {
        uint8_t flags = 0;
        UserRecord user;
        if (!UserStore::unpackSyncPayload(frame.payload, frame.length, &flags, &user)) {
            return;
        }
        userSyncHandler(flags, &user);
        return;
    }
    if (frame.cmd == SpiCmdGetUsers) {
        return;
    }
}

void InterChipSlave::fillHardwareQueue() {
    const int slotLimit = FIRMWARE_OTA.isApplyingImage() ? 1 : kHwSlots;
    while (hardwareQueued < slotLimit) {
        const int slot = fillSlot;
        memset(dmaTx[slot], 0, SPI_MAX_FRAME);
        memset(dmaRx[slot], 0, SPI_MAX_FRAME);
        SpiFrame outgoing;
        if (takeOutbound(outgoing)) {
            spiEncodeFrame(outgoing, dmaTx[slot], SPI_MAX_FRAME);
        }
        memset(&slaveTransDesc[slot], 0, sizeof(slaveTransDesc[slot]));
        slaveTransDesc[slot].length = SPI_MAX_FRAME * 8;
        slaveTransDesc[slot].tx_buffer = dmaTx[slot];
        slaveTransDesc[slot].rx_buffer = dmaRx[slot];
        if (spi_slave_queue_trans(SPI2_HOST, &slaveTransDesc[slot], 0) != ESP_OK) {
            return;
        }
        fillSlot = (fillSlot + 1) % kHwSlots;
        hardwareQueued++;
    }
}

void InterChipSlave::serviceSpi() {
    if (!spiReady) {
        vTaskDelay(pdMS_TO_TICKS(5));
        return;
    }
    fillHardwareQueue();

    spi_slave_transaction_t *done = nullptr;
    if (spi_slave_get_trans_result(SPI2_HOST, &done, pdMS_TO_TICKS(20)) != ESP_OK) {
        return;
    }
    if (hardwareQueued > 0) {
        hardwareQueued--;
    }
    if (done != nullptr && done->rx_buffer != nullptr) {
        SpiFrame inbound;
        if (spiDecodeFrame((const uint8_t *)done->rx_buffer, SPI_MAX_FRAME, inbound)) {
            handleHostFrame(inbound);
        }
    }
    fillHardwareQueue();
    FIRMWARE_OTA.onSlaveSpiTransferDone();
}

void InterChipSlave::applyDeferredSettings() {
    if (!settingsPending) {
        return;
    }
    settingsPending = false;
    if (settingsHandler != nullptr) {
        settingsHandler(pendingChannel, pendingPermitJoinSec, pendingUnixSec);
    }
}

void InterChipSlave::applyDeferredRadioCommands() {
    if (isFirmwareTransferQuiet()) {
        return;
    }
    if (permitJoinPending) {
        permitJoinPending = false;
        bool applied = false;
        if (permitJoinHandler != nullptr) {
            applied = permitJoinHandler(deferredPermitSeconds);
        }
        uint8_t result = applied ? 1 : 0;
        enqueueEvent(SpiEvtCmdResult, &result, 1);
        if (!applied) {
            // Slave knows RF/apply is down (e.g. Search would not arm blue).
            markZigbeeLost("permit-join apply failed");
        }
    }
    if (rebindPending) {
        rebindPending = false;
        if (rebindDeviceHandler != nullptr) {
            rebindDeviceHandler(deferredRebindIeee);
        } else {
            enqueueRebindResult(deferredRebindIeee, SPI_REBIND_OUTCOME_FAILED);
        }
    }
    DeferredDeviceCommand *slot = deferredDeviceCommandHead;
    while (slot != nullptr) {
        DeferredDeviceCommand *next = slot->next;
        if (!slot->occupied) {
            slot = next;
            continue;
        }
        if (slot->kind == DeferredDeviceKind::OnOff && onOffHandler != nullptr) {
            onOffHandler(slot->ieee, slot->onOffCommand, slot->endpoint);
        } else if (slot->kind == DeferredDeviceKind::WriteAttr && writeAttrHandler != nullptr) {
            writeAttrHandler(
                slot->ieee,
                slot->endpoint,
                slot->clusterId,
                slot->attributeId,
                slot->dataType,
                slot->attributeValue
            );
        } else if (slot->kind == DeferredDeviceKind::ReadAttr && readAttrHandler != nullptr) {
            readAttrHandler(slot->ieee, slot->endpoint, slot->clusterId, slot->attributeId);
        } else if (slot->kind == DeferredDeviceKind::ClusterCmd && zclCommandHandler != nullptr) {
            zclCommandHandler(
                slot->ieee,
                slot->endpoint,
                slot->clusterId,
                slot->dataType,
                (const uint8_t *)slot->onOffCommand,
                (uint8_t)slot->attributeValue
            );
        }
        DeferredDeviceCommand **link = &deferredDeviceCommandHead;
        while (*link != nullptr && *link != slot) {
            link = &(*link)->next;
        }
        if (*link == slot) {
            *link = slot->next;
            deferredDeviceCommandCount--;
        }
        free(slot);
        slot = next;
    }
}

void InterChipSlave::pump() {
    if (pumpPaused) {
        vTaskDelay(pdMS_TO_TICKS(10));
        return;
    }
    if (!readySent && spiReady) {
        readySent = true;
        configRequestSent = false;
        configRequestDeadlineMs = millis() + kConfigRequestDelayMs;
        enqueueEvent(SpiEvtSlaveReady, nullptr, 0);
        LOGGER.info("SLAVE_READY queued");
    }
    if (readySent && !configRequestSent && configRequestDeadlineMs != 0
        && (long)(millis() - configRequestDeadlineMs) >= 0) {
        configRequestSent = true;
        configRequestDeadlineMs = 0;
        enqueueEvent(SpiEvtConfigRequest, nullptr, 0);
        LOGGER.info("CONFIG_REQUEST queued");
    }
    serviceSpi();
}

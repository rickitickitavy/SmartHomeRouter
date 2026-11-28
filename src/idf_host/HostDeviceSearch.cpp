#include "HostDeviceSearch.h"

#if defined(BOARD_ROLE_HOST)

#include "Defines.h"
#include "FoundDeviceList.h"
#include "HostDeviceCommand.h"
#include "HostProductApi.h"
#include "InterChipHost.h"
#include "Logger.h"
#include "SettingsManager.h"
#include "SpiProtocol.h"
#include "ZigbeeDeviceType.h"
#include "ZigbeeSpiProxy.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

static FoundDeviceList *s_foundDevices = nullptr;
static volatile bool s_permitJoinWaitActive = false;
static volatile bool s_permitJoinWaitDone = false;
static volatile bool s_permitJoinWaitOk = false;
static volatile bool s_pairingOpen = false;

void hostDeviceSearchBegin(void) {
    if (s_foundDevices == nullptr) {
        s_foundDevices = new FoundDeviceList();
    }
    s_permitJoinWaitActive = false;
    s_permitJoinWaitDone = false;
    s_permitJoinWaitOk = false;
    s_pairingOpen = false;
}

void hostDeviceSearchOnSpiEvent(const SpiFrame &frame) {
    // Full live cache / registry telemetry (all device kinds) — restored ZigbeeSpiProxy.
    ZIGBEE_SPI_PROXY.onSpiEvent(frame);

    if (frame.cmd == SpiEvtCmdResult && frame.length >= 1) {
        if (s_permitJoinWaitActive) {
            s_permitJoinWaitOk = frame.payload[0] != 0;
            s_permitJoinWaitDone = true;
        }
        return;
    }
    if (frame.cmd == SpiEvtJoinClosed) {
        s_pairingOpen = false;
        return;
    }

    SettingsManager *settings = hostProductSettingsManager();
    DeviceTopicMap *topicMap = settings != nullptr ? settings->deviceMap() : nullptr;
    if (s_foundDevices == nullptr || topicMap == nullptr) {
        return;
    }

    if (frame.cmd == SpiEvtDeviceJoin) {
        s_foundDevices->noteJoin(frame, topicMap, 0);
        return;
    }
    if (frame.cmd == SpiEvtAttrReport && frame.length >= SPI_ATTR_REPORT_MESSAGE_OFFSET + 1) {
        uint8_t ieee[8];
        memcpy(ieee, frame.payload, 8);
        const uint8_t endpoint = frame.payload[8];
        const uint16_t shortAddr =
            (uint16_t)frame.payload[9] | ((uint16_t)frame.payload[10] << 8);
        const char *reportMessage =
            (const char *)frame.payload + SPI_ATTR_REPORT_MESSAGE_OFFSET;
        s_foundDevices->noteIdentity(
            ieee,
            shortAddr,
            endpoint,
            "",
            "",
            topicMap,
            zigbeeDeviceTypeFromAttrMessage(reportMessage),
            0
        );
    }
}

static bool waitPermitJoinApplied(void) {
    constexpr uint32_t kPermitJoinApplyTimeoutMs = 5000;
    constexpr uint32_t kIgnoreEarlySuccessMs = 50;
    s_permitJoinWaitActive = true;
    s_permitJoinWaitDone = false;
    s_permitJoinWaitOk = false;
    const uint32_t startedMs = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    while (((uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS) - startedMs) < kPermitJoinApplyTimeoutMs) {
        // SPI pump runs on the InterChipHost task; only wait for the event flag here.
        if (s_permitJoinWaitDone) {
            const uint32_t elapsed =
                (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS) - startedMs;
            if (s_permitJoinWaitOk && elapsed < kIgnoreEarlySuccessMs) {
                s_permitJoinWaitDone = false;
                s_permitJoinWaitOk = false;
            } else {
                break;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    s_permitJoinWaitActive = false;
    return s_permitJoinWaitDone && s_permitJoinWaitOk;
}

static bool enqueuePermitJoin(uint8_t seconds) {
    if (!INTER_CHIP_HOST.isNormal()) {
        return false;
    }
    if (!INTER_CHIP_HOST.tryEnqueue(SpiCmdPermitJoin, &seconds, 1)) {
        return false;
    }
    if (!waitPermitJoinApplied()) {
        s_pairingOpen = false;
        return false;
    }
    s_pairingOpen = seconds != 0;
    return true;
}

bool hostDeviceSearchStart(void) {
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return false;
    }
    if (!INTER_CHIP_HOST.isNormal()) {
        LOGGER.warning("Search skipped: slave SPI not ready");
        return false;
    }
    uint8_t seconds = settings->getSettings()->zigbee.permitJoinOnBootSec;
    if (seconds == 0) {
        seconds = DEFAULT_PERMIT_JOIN_SEC;
    }
    if (s_foundDevices != nullptr) {
        s_foundDevices->clear();
        s_foundDevices->setAcceptingJoins(true);
    }
    LOGGER.info(String("Search permit join ") + String(seconds) + "s");
    if (!enqueuePermitJoin(seconds)) {
        LOGGER.warning("Search permit-join not applied; resetting slave");
        if (s_foundDevices != nullptr) {
            s_foundDevices->setAcceptingJoins(false);
            s_foundDevices->clear();
        }
        INTER_CHIP_HOST.resetSlaveSynchronous();
        return false;
    }
    return true;
}

void hostDeviceSearchStop(void) {
    if (s_foundDevices != nullptr) {
        s_foundDevices->setAcceptingJoins(false);
        s_foundDevices->clear();
    }
    enqueuePermitJoin(0);
}

bool hostDeviceSearchPairingActive(void) {
    return s_pairingOpen;
}

PsramJsonBuffer hostDeviceSearchFoundJson(void) {
    SettingsManager *settings = hostProductSettingsManager();
    DeviceTopicMap *topicMap = settings != nullptr ? settings->deviceMap() : nullptr;
    if (s_foundDevices == nullptr || topicMap == nullptr) {
        PsramJsonBuffer empty;
        empty += "[]";
        return empty;
    }
    return s_foundDevices->listJson(topicMap);
}

#endif

#include "HostDeviceSearch.h"

#if defined(BOARD_ROLE_HOST)

#include "Defines.h"
#include "FoundDeviceList.h"
#include "HostInterconnectMain.h"
#include "HostProductApi.h"
#include "InterconnectStore.h"
#include "InterChipHost.h"
#include "JsonField.h"
#include "RouterInterconnect.h"
#include "Logger.h"
#include "SettingsManager.h"
#include "SpiProtocol.h"
#include "ZigbeeDeviceType.h"
#include "ZigbeeSpiProxy.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <string.h>

namespace {

constexpr uint32_t kSearchResetPauseMs = 500UL;
constexpr uint8_t kSearchModeNone = 0;
constexpr uint8_t kSearchModeAll = 1;
constexpr uint8_t kSearchModeExtenders = 2;

enum LocalSeqPhase : uint8_t {
    LocalSeqIdle = 0,
    LocalSeqSendClose = 1,
    LocalSeqWaitPause = 2,
    LocalSeqSendOpen = 3,
};

FoundDeviceList *s_foundDevices = nullptr;
SemaphoreHandle_t s_stateMutex = nullptr;
TaskHandle_t s_sequenceTask = nullptr;

bool s_sessionActive = false;
uint8_t s_sessionMode = kSearchModeNone;
uint32_t s_sessionDeadlineMs = 0;
char s_searchError[96] = {};

LocalSeqPhase s_seqPhase = LocalSeqIdle;
bool s_seqWantOpen = false;
uint8_t s_seqSeconds = 0;
uint32_t s_seqPauseUntilMs = 0;

void ensureStateMutex() {
    if (s_stateMutex == nullptr) {
        s_stateMutex = xSemaphoreCreateMutex();
    }
}

void lockState() {
    ensureStateMutex();
    if (s_stateMutex != nullptr) {
        xSemaphoreTake(s_stateMutex, portMAX_DELAY);
    }
}

void unlockState() {
    if (s_stateMutex != nullptr) {
        xSemaphoreGive(s_stateMutex);
    }
}

void setErrorLocked(const char *message) {
    if (message == nullptr) {
        s_searchError[0] = '\0';
        return;
    }
    strncpy(s_searchError, message, sizeof(s_searchError) - 1);
    s_searchError[sizeof(s_searchError) - 1] = '\0';
}

void clearSequenceLocked() {
    s_seqPhase = LocalSeqIdle;
    s_seqWantOpen = false;
    s_seqSeconds = 0;
    s_seqPauseUntilMs = 0;
}

void requestOpenLocked(uint8_t seconds) {
    s_seqWantOpen = true;
    s_seqSeconds = seconds;
    s_seqPhase = LocalSeqSendClose;
    s_seqPauseUntilMs = 0;
}

void requestCloseLocked() {
    if (s_seqPhase == LocalSeqWaitPause || s_seqPhase == LocalSeqSendOpen) {
        // Close was already accepted for this sequence and open was not sent yet.
        clearSequenceLocked();
        return;
    }
    s_seqWantOpen = false;
    s_seqSeconds = 0;
    s_seqPhase = LocalSeqSendClose;
    s_seqPauseUntilMs = 0;
}

void expireSessionLocked(uint32_t nowMs) {
    if (!s_sessionActive) {
        return;
    }
    if ((int32_t)(nowMs - s_sessionDeadlineMs) < 0) {
        return;
    }
    s_sessionActive = false;
    s_sessionMode = kSearchModeNone;
    s_sessionDeadlineMs = 0;
    clearSequenceLocked();
    if (s_foundDevices != nullptr) {
        s_foundDevices->setAcceptingJoins(false);
    }
}

void notifySequenceTask() {
    if (s_sequenceTask != nullptr) {
        xTaskNotifyGive(s_sequenceTask);
    }
}

void searchSequenceTask(void * /*argument*/) {
    for (;;) {
        hostDeviceSearchTick();
        uint32_t waitMs = 200;
        lockState();
        const uint32_t nowMs = millis();
        if (s_sessionActive) {
            const int32_t remaining = (int32_t)(s_sessionDeadlineMs - nowMs);
            if (remaining <= 0) {
                waitMs = 1;
            } else if ((uint32_t)remaining < waitMs) {
                waitMs = (uint32_t)remaining;
            }
        }
        if (s_seqPhase == LocalSeqWaitPause) {
            const int32_t remaining = (int32_t)(s_seqPauseUntilMs - nowMs);
            if (remaining <= 0) {
                waitMs = 1;
            } else if ((uint32_t)remaining < waitMs) {
                waitMs = (uint32_t)remaining;
            }
        } else if (s_seqPhase != LocalSeqIdle) {
            waitMs = 20;
        }
        unlockState();
        if (waitMs < 1) {
            waitMs = 1;
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(waitMs));
    }
}

}  // namespace

void hostDeviceSearchBegin(void) {
    ensureStateMutex();
    if (s_foundDevices == nullptr) {
        s_foundDevices = new FoundDeviceList();
    }
    if (s_sequenceTask == nullptr) {
        xTaskCreate(
            searchSequenceTask,
            "searchSeq",
            4096,
            nullptr,
            2,
            &s_sequenceTask
        );
    }
}

void hostDeviceSearchTick(void) {
    if (s_stateMutex == nullptr) {
        return;
    }
    lockState();
    const uint32_t nowMs = millis();
    expireSessionLocked(nowMs);
    if (s_seqPhase == LocalSeqIdle) {
        unlockState();
        return;
    }
    if (s_seqPhase == LocalSeqWaitPause) {
        if ((int32_t)(nowMs - s_seqPauseUntilMs) < 0) {
            unlockState();
            return;
        }
        s_seqPhase = LocalSeqSendOpen;
    }
    if (!INTER_CHIP_HOST.isNormal() || !INTER_CHIP_HOST.isZigbeeStarted()) {
        unlockState();
        return;
    }
    if (s_seqPhase == LocalSeqSendClose) {
        if (ZIGBEE_SPI_PROXY.closeJoin()) {
            if (s_seqWantOpen) {
                s_seqPhase = LocalSeqWaitPause;
                s_seqPauseUntilMs = millis() + kSearchResetPauseMs;
            } else {
                clearSequenceLocked();
            }
        }
    } else if (s_seqPhase == LocalSeqSendOpen) {
        if (ZIGBEE_SPI_PROXY.permitJoin(s_seqSeconds)) {
            clearSequenceLocked();
        }
    }
    unlockState();
}

void hostDeviceSearchOnSpiEvent(const SpiFrame &frame, uint32_t routerId) {
    // ZigbeeSpiProxy::onSpiEvent is already invoked by app_main (live cache / WS).
    // Join-closed updates local proxy state only; found acceptance follows the
    // active master search session, not individual source join-closed events.
    if (frame.cmd == SpiEvtJoinClosed) {
        return;
    }

    SettingsManager *settings = hostProductSettingsManager();
    DeviceTopicMap *topicMap = settings != nullptr ? settings->deviceMap() : nullptr;
    if (topicMap == nullptr) {
        return;
    }

    if (frame.cmd == SpiEvtDeviceJoin) {
        lockState();
        if (s_foundDevices != nullptr) {
            s_foundDevices->noteJoin(frame, topicMap, routerId);
        }
        unlockState();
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
        lockState();
        if (s_foundDevices != nullptr) {
            s_foundDevices->noteIdentity(
                ieee,
                shortAddr,
                endpoint,
                "",
                "",
                topicMap,
                zigbeeDeviceTypeFromAttrMessage(reportMessage),
                routerId
            );
        }
        unlockState();
    }
}

void hostDeviceSearchRequestLocalOpen(uint8_t seconds) {
    lockState();
    requestOpenLocked(seconds);
    unlockState();
    notifySequenceTask();
}

void hostDeviceSearchRequestLocalClose(void) {
    lockState();
    requestCloseLocked();
    unlockState();
    notifySequenceTask();
}

bool hostDeviceSearchStart(bool extendersOnly) {
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return false;
    }
    uint8_t seconds = settings->getSettings()->zigbee.permitJoinOnBootSec;
    if (seconds == 0) {
        seconds = DEFAULT_PERMIT_JOIN_SEC;
    }
    RouterInterconnect *router = hostInterconnectMainRouter();
    InterconnectStore *store = router != nullptr ? router->store() : nullptr;
    const bool isMain = store != nullptr && store->settings().role == InterconnectRoleMain;
    const int peerCount = store != nullptr ? store->peerCount() : 0;

    if (extendersOnly && (!isMain || peerCount <= 0)) {
        lockState();
        setErrorLocked("No paired Extenders");
        unlockState();
        LOGGER.warning("Extender search skipped: no paired Extenders");
        return false;
    }
    const bool hasExtenderTargets = isMain && peerCount > 0;
    if (!extendersOnly && !hasExtenderTargets && !INTER_CHIP_HOST.isNormal()) {
        lockState();
        setErrorLocked("Slave is not ready for pairing");
        unlockState();
        LOGGER.warning("Search skipped: slave SPI not ready");
        return false;
    }

    lockState();
    setErrorLocked(nullptr);
    s_sessionActive = true;
    s_sessionMode = extendersOnly ? kSearchModeExtenders : kSearchModeAll;
    s_sessionDeadlineMs = millis() + kSearchResetPauseMs + (uint32_t)seconds * 1000UL;
    if (s_foundDevices != nullptr) {
        s_foundDevices->clear();
        s_foundDevices->setAcceptingJoins(true);
    }
    if (extendersOnly) {
        requestCloseLocked();
    } else {
        requestOpenLocked(seconds);
    }
    unlockState();
    notifySequenceTask();

    if (isMain) {
        router->broadcastSearch(seconds, true);
    }
    if (extendersOnly) {
        LOGGER.info(String("Extender search window ") + String(seconds) + "s");
    } else {
        LOGGER.info(String("Search permit join ") + String(seconds) + "s");
    }
    return true;
}

void hostDeviceSearchStop(void) {
    lockState();
    setErrorLocked(nullptr);
    s_sessionActive = false;
    s_sessionMode = kSearchModeNone;
    s_sessionDeadlineMs = 0;
    if (s_foundDevices != nullptr) {
        s_foundDevices->setAcceptingJoins(false);
        s_foundDevices->clear();
    }
    requestCloseLocked();
    unlockState();
    notifySequenceTask();

    RouterInterconnect *router = hostInterconnectMainRouter();
    if (router != nullptr && router->store() != nullptr
        && router->store()->settings().role == InterconnectRoleMain) {
        router->broadcastSearch(0, false);
    }
}

bool hostDeviceSearchPairingActive(void) {
    lockState();
    expireSessionLocked(millis());
    const bool active = s_sessionActive || ZIGBEE_SPI_PROXY.pairingActive();
    unlockState();
    return active;
}

PsramJsonBuffer hostDeviceSearchStatusJson(void) {
    lockState();
    expireSessionLocked(millis());
    const bool sessionActive = s_sessionActive;
    const uint8_t sessionMode = s_sessionMode;
    char errorCopy[sizeof(s_searchError)];
    memcpy(errorCopy, s_searchError, sizeof(errorCopy));
    errorCopy[sizeof(errorCopy) - 1] = '\0';
    const bool localOpen = ZIGBEE_SPI_PROXY.pairingActive();
    unlockState();

    bool active = sessionActive || localOpen;
    const char *mode = "";
    if (sessionActive) {
        mode = sessionMode == kSearchModeExtenders ? "extenders" : "all";
    } else if (localOpen) {
        mode = "all";
    }

    PsramJsonBuffer json;
    json += "{\"active\":";
    json += active ? "true" : "false";
    json += ",\"mode\":\"";
    json += mode;
    json += "\",\"error\":\"";
    appendJsonEscaped(json, errorCopy, sizeof(errorCopy));
    json += "\"}";
    return json;
}

uint32_t hostDeviceSearchRouterIdForIeee(const uint8_t ieee[8]) {
    lockState();
    const uint32_t routerId = s_foundDevices != nullptr
        ? s_foundDevices->routerIdForIeee(ieee)
        : 0;
    unlockState();
    return routerId;
}

void hostDeviceSearchForgetIeee(const uint8_t ieee[8]) {
    lockState();
    if (s_foundDevices != nullptr) {
        s_foundDevices->removeIeee(ieee);
    }
    unlockState();
}

PsramJsonBuffer hostDeviceSearchFoundJson(void) {
    SettingsManager *settings = hostProductSettingsManager();
    DeviceTopicMap *topicMap = settings != nullptr ? settings->deviceMap() : nullptr;
    if (topicMap == nullptr) {
        PsramJsonBuffer empty;
        empty += "[]";
        return empty;
    }
    lockState();
    if (s_foundDevices == nullptr) {
        unlockState();
        PsramJsonBuffer empty;
        empty += "[]";
        return empty;
    }
    PsramJsonBuffer json = s_foundDevices->listJson(topicMap);
    unlockState();
    return json;
}

#endif

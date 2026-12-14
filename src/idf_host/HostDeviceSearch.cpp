#include "HostDeviceSearch.h"

#if defined(BOARD_ROLE_HOST)

#include "Defines.h"
#include "FoundDeviceList.h"
#include "HostInterconnectMain.h"
#include "HostProductApi.h"
#include "InterconnectStore.h"
#include "InterChipHost.h"
#include "RouterInterconnect.h"
#include "Logger.h"
#include "SettingsManager.h"
#include "SpiProtocol.h"
#include "ZigbeeDeviceType.h"
#include "ZigbeeSpiProxy.h"

#include <string.h>

static FoundDeviceList *s_foundDevices = nullptr;
static bool s_extenderSearchActive = false;
static uint32_t s_extenderSearchDeadlineMs = 0;

static bool extenderSearchActiveNow(void) {
    if (!s_extenderSearchActive) {
        return false;
    }
    if ((int32_t)(millis() - s_extenderSearchDeadlineMs) >= 0) {
        s_extenderSearchActive = false;
        if (s_foundDevices != nullptr) {
            s_foundDevices->setAcceptingJoins(false);
        }
        return false;
    }
    return true;
}

void hostDeviceSearchBegin(void) {
    if (s_foundDevices == nullptr) {
        s_foundDevices = new FoundDeviceList();
    }
}

void hostDeviceSearchOnSpiEvent(const SpiFrame &frame, uint32_t routerId) {
    // ZigbeeSpiProxy::onSpiEvent is already invoked by app_main (live cache / WS).
    // Do not call it again here — duplicate processing breaks wait/pairing state.

    if (frame.cmd == SpiEvtJoinClosed) {
        if (s_foundDevices != nullptr) {
            s_foundDevices->setAcceptingJoins(false);
        }
        return;
    }

    SettingsManager *settings = hostProductSettingsManager();
    DeviceTopicMap *topicMap = settings != nullptr ? settings->deviceMap() : nullptr;
    if (s_foundDevices == nullptr || topicMap == nullptr) {
        return;
    }

    if (frame.cmd == SpiEvtDeviceJoin) {
        s_foundDevices->noteJoin(frame, topicMap, routerId);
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
            routerId
        );
    }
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
    if (extendersOnly) {
        if (!isMain || store->peerCount() <= 0) {
            LOGGER.warning("Extender search skipped: no paired Extenders");
            return false;
        }
        if (s_foundDevices != nullptr) {
            s_foundDevices->clear();
            s_foundDevices->setAcceptingJoins(true);
        }
        LOGGER.info(String("Extender search window ") + String(seconds) + "s");
        router->broadcastSearch(seconds, true);
        s_extenderSearchActive = true;
        s_extenderSearchDeadlineMs = millis() + (uint32_t)seconds * 1000UL;
        if (ZIGBEE_SPI_PROXY.pairingActive()) {
            (void)ZIGBEE_SPI_PROXY.closeJoin();
        }
        return true;
    }
    s_extenderSearchActive = false;
    // Interconnect `search_start` fan-out is best effort; it must not depend on the
    // local radio being ready (old Extender peers are driven by the same exchange).
    if (isMain) {
        router->broadcastSearch(seconds, true);
    }
    if (!INTER_CHIP_HOST.isNormal()) {
        LOGGER.warning("Search skipped: slave SPI not ready");
        return false;
    }
    if (s_foundDevices != nullptr) {
        s_foundDevices->clear();
        s_foundDevices->setAcceptingJoins(true);
    }
    LOGGER.info(String("Search permit join ") + String(seconds) + "s");
    // Use ZigbeeSpiProxy::permitJoin so /api/status pairingActive stays in sync
    // with the UI (same path as Arduino host WebConsole search).
    if (!ZIGBEE_SPI_PROXY.permitJoin(seconds)) {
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
    s_extenderSearchActive = false;
    RouterInterconnect *router = hostInterconnectMainRouter();
    if (router != nullptr && router->store() != nullptr
        && router->store()->settings().role == InterconnectRoleMain) {
        router->broadcastSearch(0, false);
    }
    if (s_foundDevices != nullptr) {
        s_foundDevices->setAcceptingJoins(false);
        s_foundDevices->clear();
    }
    (void)ZIGBEE_SPI_PROXY.closeJoin();
}

bool hostDeviceSearchPairingActive(void) {
    return ZIGBEE_SPI_PROXY.pairingActive() || extenderSearchActiveNow();
}

uint32_t hostDeviceSearchRouterIdForIeee(const uint8_t ieee[8]) {
    if (s_foundDevices == nullptr) {
        return 0;
    }
    return s_foundDevices->routerIdForIeee(ieee);
}

void hostDeviceSearchForgetIeee(const uint8_t ieee[8]) {
    if (s_foundDevices != nullptr) {
        s_foundDevices->removeIeee(ieee);
    }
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

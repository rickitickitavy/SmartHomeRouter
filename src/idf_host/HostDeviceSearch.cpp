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

void hostDeviceSearchBegin(void) {
    if (s_foundDevices == nullptr) {
        s_foundDevices = new FoundDeviceList();
    }
}

void hostDeviceSearchOnSpiEvent(const SpiFrame &frame) {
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

bool hostDeviceSearchStart(void) {
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return false;
    }
    // Interconnect `search_start` fan-out is best effort; it must not depend on the
    // local radio being ready (old Extender peers are driven by the same exchange).
    RouterInterconnect *router = hostInterconnectMainRouter();
    if (router != nullptr && router->store() != nullptr
        && router->store()->settings().role == InterconnectRoleMain) {
        uint8_t peerSeconds = settings->getSettings()->zigbee.permitJoinOnBootSec;
        if (peerSeconds == 0) {
            peerSeconds = DEFAULT_PERMIT_JOIN_SEC;
        }
        router->broadcastSearch(peerSeconds, true);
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
    return ZIGBEE_SPI_PROXY.pairingActive();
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

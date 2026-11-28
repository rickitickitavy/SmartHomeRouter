#include "HostInterconnectMain.h"

#if defined(BOARD_ROLE_HOST)

#include "RouterInterconnect.h"

#include <string.h>

namespace {

RouterInterconnect *s_router = nullptr;

}  // namespace

void hostInterconnectMainSetRouter(RouterInterconnect *router) {
    s_router = router;
}

RouterInterconnect *hostInterconnectMainRouter(void) {
    return s_router;
}

void hostInterconnectMainBegin(void) {
    if (s_router == nullptr) {
        return;
    }
    s_router->begin();
}

void hostInterconnectMainAppendStatusFields(PsramJsonBuffer *json) {
    // Prefer hostInterconnectMainStatusJson(); kept for older call sites that
    // already opened a store status object and need trailing scan fields.
    if (json == nullptr || !json->ok() || s_router == nullptr) {
        return;
    }
    *json += ",\"scanActive\":";
    *json += s_router->scanActive() ? "true" : "false";
    *json += ",\"scanProgressPercent\":";
    *json += String(s_router->scanProgressPercent());
    *json += ",\"scanHasCandidate\":";
    *json += s_router->scanHasCandidate() ? "true" : "false";
    if (s_router->scanHasCandidate()) {
        char macText[18];
        const uint8_t *mac = s_router->scanCandidateMac();
        snprintf(
            macText,
            sizeof(macText),
            "%02x:%02x:%02x:%02x:%02x:%02x",
            mac[0],
            mac[1],
            mac[2],
            mac[3],
            mac[4],
            mac[5]
        );
        *json += ",\"scanCandidate\":{\"ip\":\"";
        *json += s_router->scanCandidateIp();
        *json += "\",\"name\":\"";
        *json += s_router->scanCandidateName();
        *json += "\",\"mac\":\"";
        *json += macText;
        *json += "\",\"port\":";
        *json += String(s_router->scanPort());
        *json += "}";
    } else {
        *json += ",\"scanCandidate\":null";
    }
    *json += ",\"queueUsed\":";
    *json += String(s_router->queueUsed());
    *json += ",\"queueDepth\":";
    *json += String(s_router->queueDepth());
    *json += ",\"rePairStatus\":\"";
    *json += s_router->rePairStatus()[0] != '\0' ? s_router->rePairStatus() : "idle";
    *json += "\"";
}

bool hostInterconnectStartPairTo(const char *ip, uint16_t port) {
    return s_router != nullptr && s_router->startPairTo(ip, port);
}

bool hostInterconnectStartSubnetScan(uint16_t port) {
    return s_router != nullptr && s_router->startSubnetScan(port);
}

bool hostInterconnectStartPairReplace(const char *ipOrNull, uint16_t port, uint32_t replaceRouterId) {
    if (s_router == nullptr) {
        return false;
    }
    return s_router->startPairReplace(ipOrNull != nullptr ? ipOrNull : "", port, replaceRouterId);
}

bool hostInterconnectStartRePair(const uint8_t expectedMac[6]) {
    if (s_router == nullptr || expectedMac == nullptr) {
        return false;
    }
    return s_router->startRePair(expectedMac);
}

void hostInterconnectCancelSubnetScan(void) {
    if (s_router != nullptr) {
        s_router->cancelSubnetScan();
    }
}

bool hostInterconnectAcceptScanCandidate(void) {
    return s_router != nullptr && s_router->acceptScanCandidate();
}

void hostInterconnectRejectScanCandidate(void) {
    if (s_router != nullptr) {
        s_router->rejectScanCandidate();
    }
}

bool hostInterconnectScanActive(void) {
    return s_router != nullptr && s_router->scanActive();
}

bool hostInterconnectScanHasCandidate(void) {
    return s_router != nullptr && s_router->scanHasCandidate();
}

#endif

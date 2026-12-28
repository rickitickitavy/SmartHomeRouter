#include "HostInterconnectMain.h"

#if defined(BOARD_ROLE_HOST)

#include "Defines.h"
#include "HostProductApi.h"
#include "InterChipHost.h"
#include "Logger.h"
#include "RouterInterconnect.h"
#include "SettingsManager.h"
#include "StatusRgb.h"
#include "ZigbeeSpiProxy.h"

#include "freertos/FreeRTOS.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace {

RouterInterconnect *s_router = nullptr;

// Arduino main.cpp loop parity: a zigbeeChannel applied from Main needs the slave
// reconfigured (settings push + radio reset) before it uses the new channel.
volatile bool s_zigbeeApplyPending = false;

// Same TZ application as the Hardware Save path on this host.
void applyNtpTimeZoneFromSettings() {
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return;
    }
    const long offsetSec = (long)settings->timeZoneUtcOffsetMin() * 60L;
    char tz[32];
    const long hours = offsetSec / 3600L;
    const long mins = (offsetSec % 3600L) / 60L;
    if (mins == 0) {
        snprintf(tz, sizeof(tz), "UTC%+ld", -hours);
    } else {
        snprintf(tz, sizeof(tz), "UTC%+ld:%02ld", -hours, labs(mins));
    }
    setenv("TZ", tz, 1);
    tzset();
}

// When the Extender sees Main go offline and then come back, Main may have
// restarted and missed the shared-settings push; replay the hello so Main pushes
// the Main-owned settings again (same `just_booted` / `variable` exchanges).
uint32_t s_mainReconnectPendingSinceMs = 0;
bool s_mainReconnectHelloQueued = false;

// Main-owned shared settings pushed by a paired Main through `variable` exchanges.
void applyInterconnectVariable(const char *name, const char *value) {
    SettingsManager *settings = hostProductSettingsManager();
    if (name == nullptr || value == nullptr || settings == nullptr) {
        return;
    }
    if (strcmp(name, "zigbeeChannel") == 0) {
        const int channel = atoi(value);
        if (channel >= 11 && channel <= 26) {
            GlobalSettings *global = settings->getSettings();
            const uint8_t next = (uint8_t)channel;
            if (global->zigbee.channel == next) {
                return;
            }
            global->zigbee.channel = next;
            settings->saveMain(false);
            s_zigbeeApplyPending = true;
        }
        return;
    }
    if (strcmp(name, "checkAliveSec") == 0 && s_router != nullptr && s_router->store() != nullptr) {
        const int sec = atoi(value);
        if (sec >= INTERCONNECT_CHECK_ALIVE_MIN_SEC && sec <= INTERCONNECT_CHECK_ALIVE_MAX_SEC) {
            const uint16_t next = (uint16_t)sec;
            if (s_router->store()->settings().checkAliveSec == next) {
                return;
            }
            s_router->store()->settingsMutable().checkAliveSec = next;
            s_router->store()->requestPersist();
        }
        return;
    }
    if (strcmp(name, "logTraffic") == 0 && s_router != nullptr && s_router->store() != nullptr) {
        InterconnectStore *store = s_router->store();
        if (store->settings().role != InterconnectRoleExtender
            || !store->settings().hasMain) {
            return;
        }
        String text(value);
        text.toLowerCase();
        bool next = false;
        if (text == "1" || text == "true") {
            next = true;
        } else if (text == "0" || text == "false") {
            next = false;
        } else {
            return;
        }
        if (store->settings().logTraffic == next) {
            return;
        }
        store->settingsMutable().logTraffic = next;
        store->requestPersist();
        return;
    }
    if (strcmp(name, "permitJoinOnBootSec") == 0) {
        const int sec = atoi(value);
        if (sec >= 0 && sec <= 254) {
            GlobalSettings *global = settings->getSettings();
            const uint8_t next = (uint8_t)sec;
            if (global->zigbee.permitJoinOnBootSec != next) {
                global->zigbee.permitJoinOnBootSec = next;
                settings->saveMain(false);
            }
            // Keep the slave permit-join source in sync without a radio reset.
            INTER_CHIP_HOST.setSettingsSource(global->zigbee.channel, next);
        }
        return;
    }
    if (strcmp(name, "timeZoneUtcOffsetMin") == 0) {
        const int16_t next = SettingsManager::clampTimeZoneUtcOffsetMin(atoi(value));
        if (settings->timeZoneUtcOffsetMin() == next) {
            return;
        }
        settings->setTimeZoneUtcOffsetMin(next);
        settings->saveMain(false);
        applyNtpTimeZoneFromSettings();
    }
}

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
    s_router->setVariableApplyHandler(applyInterconnectVariable);
    s_router->setLocalZigbeeChannelProvider([]() -> uint8_t {
        const GlobalSettings *settings = hostProductGlobalSettings();
        return settings != nullptr ? settings->zigbee.channel : (uint8_t)DEFAULT_ZIGBEE_CHANNEL;
    });
    s_router->setLocalPermitJoinSecProvider([]() -> uint8_t {
        const GlobalSettings *settings = hostProductGlobalSettings();
        return settings != nullptr
            ? settings->zigbee.permitJoinOnBootSec
            : (uint8_t)DEFAULT_PERMIT_JOIN_SEC;
    });
    s_router->setLocalTimeZoneUtcOffsetMinProvider([]() -> int16_t {
        const SettingsManager *settings = hostProductSettingsManager();
        return settings != nullptr
            ? settings->timeZoneUtcOffsetMin()
            : (int16_t)DEFAULT_TIME_ZONE_UTC_OFFSET_MIN;
    });
    s_router->setApplyZigbeeChannelHandler([](uint8_t channel) {
        if (channel < 11 || channel > 26) {
            return;
        }
        SettingsManager *settings = hostProductSettingsManager();
        if (settings != nullptr && settings->getSettings()->zigbee.channel == channel) {
            return;
        }
        // Same apply path as a zigbeeChannel `variable`: slave settings + radio reset.
        s_zigbeeApplyPending = true;
    });
    // Remote (router-scoped) Zigbee commands and rebinds must reach the owning
    // Extender through interconnect zigbee_packet / rebind exchanges.
    ZIGBEE_SPI_PROXY.setRemoteSpiCommandHandler(
        [](uint32_t routerId, uint8_t spiCmd, const uint8_t *payload, uint16_t payloadLen) -> bool {
            if (s_router == nullptr || s_router->store() == nullptr) {
                return false;
            }
            InterconnectStore *store = s_router->store();
            InterconnectPeer *peer = store->findByRouterId(routerId);
            if (peer == nullptr || !peer->used) {
                LOGGER.warning("Remote command: unknown routerId");
                return false;
            }
            if (!peer->online) {
                LOGGER.warning("Remote command blocked: Extender offline");
                uint8_t body[INTERCONNECT_AEAD_MAX_PAYLOAD];
                uint16_t bodyLen = 0;
                if (1u + payloadLen <= INTERCONNECT_AEAD_MAX_PAYLOAD) {
                    body[0] = spiCmd;
                    if (payloadLen > 0 && payload != nullptr) {
                        memcpy(body + 1, payload, payloadLen);
                    }
                    bodyLen = (uint16_t)(1u + payloadLen);
                }
                s_router->logRejectedRemoteExchange(
                    peer->routerId,
                    InterconnectMsgZigbeePacket,
                    bodyLen > 0 ? body : nullptr,
                    bodyLen,
                    "peer_offline"
                );
                return false;
            }
            if (1u + payloadLen > INTERCONNECT_AEAD_MAX_PAYLOAD) {
                s_router->logRejectedRemoteExchange(
                    peer->routerId,
                    InterconnectMsgZigbeePacket,
                    nullptr,
                    (uint16_t)(1u + payloadLen),
                    "oversize_payload"
                );
                return false;
            }
            uint8_t body[INTERCONNECT_AEAD_MAX_PAYLOAD];
            body[0] = spiCmd;
            if (payloadLen > 0 && payload != nullptr) {
                memcpy(body + 1, payload, payloadLen);
            }
            return s_router->enqueueExchange(
                InterconnectMsgZigbeePacket,
                peer->mac,
                peer->ip,
                peer->port,
                body,
                (uint16_t)(1u + payloadLen)
            );
        }
    );
    ZIGBEE_SPI_PROXY.setRemoteRebindHandler(
        [](uint32_t routerId, const uint8_t ieee[8], uint8_t *outcomeOut, unsigned long timeoutMs) -> bool {
            if (s_router == nullptr) {
                if (outcomeOut != nullptr) {
                    *outcomeOut = SPI_REBIND_OUTCOME_FAILED;
                }
                return false;
            }
            return s_router->rebindRemote(routerId, ieee, outcomeOut, (uint32_t)timeoutMs);
        }
    );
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

uint32_t hostInterconnectNowMs(void) {
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void hostInterconnectMainPumpPending(void) {
    if (s_router == nullptr || s_router->store() == nullptr) {
        return;
    }
    if (s_router->store()->settings().role == InterconnectRoleExtender
        && s_router->store()->settings().hasMain) {
        if (s_router->store()->settings().mainOnline) {
            s_mainReconnectPendingSinceMs = 0;
            s_mainReconnectHelloQueued = false;
        } else if (!s_mainReconnectHelloQueued) {
            if (s_mainReconnectPendingSinceMs == 0) {
                s_mainReconnectPendingSinceMs = hostInterconnectNowMs();
            } else {
                const uint32_t nowMs = hostInterconnectNowMs();
                if ((uint32_t)(nowMs - s_mainReconnectPendingSinceMs) >= INTERCONNECT_MAIN_RECONNECT_PUSH_MS) {
                    // Main is alive again: replay Main-owned settings so a restarted Main
                    // re-applies them even if its own boot push was missed.
                    s_mainReconnectPendingSinceMs = 0;
                    if (s_router->maybeSendJustBooted(true)) {
                        s_mainReconnectHelloQueued = true;
                    }
                }
            }
        }
    }
    if (!s_zigbeeApplyPending) {
        return;
    }
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return;
    }
    s_zigbeeApplyPending = false;
    INTER_CHIP_HOST.setSettingsSource(
        settings->getSettings()->zigbee.channel,
        settings->getSettings()->zigbee.permitJoinOnBootSec
    );
    INTER_CHIP_HOST.resetSlaveSynchronous();
    if (s_router->store()->settings().role == InterconnectRoleMain) {
        s_router->pushSharedVariablesToAllPeers();
    }
}

bool hostInterconnectScanActive(void) {
    return s_router != nullptr && s_router->scanActive();
}

bool hostInterconnectScanHasCandidate(void) {
    return s_router != nullptr && s_router->scanHasCandidate();
}

#endif

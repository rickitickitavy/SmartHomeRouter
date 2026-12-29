#include "WebConsole.h"
#include "Logger.h"
#include "Defines.h"
#include "DeviceConfigCatalog.h"
#include "DeviceManufacturer.h"
#include "JsonField.h"
#include "UserDataPayload.h"
#include "ReportableData.h"
#include "ZigbeeDeviceType.h"
#include "ZigbeeSpiProxy.h"
#include "FirmwareOta.h"
#include "HostBootId.h"
#include "InterChipHost.h"
#include "StatusRgb.h"
#include "UserStore.h"
#include "generated/EmbeddedWebAssets.h"

#include <ESPAsyncWebServer.h>
#if defined(BOARD_ROLE_HOST)
#include "FullBackup.h"
#include "StoreZip.h"
#endif
#include <AsyncWebSocket.h>
#include <Update.h>
#include <LittleFS.h>
#include <IPAddress.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <math.h>
#include <memory>
#include <stdlib.h>
#include <string.h>

namespace {

struct HttpRequestBody {
    PsramJsonBuffer text;
    bool overflow = false;
    bool allocFailed = false;
    size_t maxBytes = 0;

    HttpRequestBody() {
        text.requireExternalMemory();
    }
};

struct OwnedJsonBytes {
    char *bytes = nullptr;
    size_t length = 0;
    ~OwnedJsonBytes() {
        free(bytes);
    }
};

// LED3 hold until the HTTP response is finished (not TCP disconnect).
constexpr size_t kWebLedHoldSlots = 32;
struct WebLedHoldSlot {
    std::weak_ptr<AsyncWebServerRequest> request;
    bool armed = false;
};
WebLedHoldSlot webLedHolds[kWebLedHoldSlots];
portMUX_TYPE webLedHoldMux = portMUX_INITIALIZER_UNLOCKED;

void armWebRequestLed(AsyncWebServerRequest *request) {
    if (request == nullptr) {
        return;
    }
    STATUS_RGB.beginWebRequest();
    std::weak_ptr<AsyncWebServerRequest> weak = request->shared_from_this();
    portENTER_CRITICAL(&webLedHoldMux);
    for (size_t i = 0; i < kWebLedHoldSlots; i++) {
        if (!webLedHolds[i].armed) {
            webLedHolds[i].request = weak;
            webLedHolds[i].armed = true;
            portEXIT_CRITICAL(&webLedHoldMux);
            return;
        }
    }
    portEXIT_CRITICAL(&webLedHoldMux);
    // No free slot — drop the hold so LED3 cannot stick on.
    STATUS_RGB.endWebRequest();
}

void serviceWebRequestLeds() {
    for (size_t i = 0; i < kWebLedHoldSlots; i++) {
        bool armed = false;
        std::weak_ptr<AsyncWebServerRequest> weak;
        portENTER_CRITICAL(&webLedHoldMux);
        armed = webLedHolds[i].armed;
        if (armed) {
            weak = webLedHolds[i].request;
        }
        portEXIT_CRITICAL(&webLedHoldMux);
        if (!armed) {
            continue;
        }

        std::shared_ptr<AsyncWebServerRequest> req = weak.lock();
        bool responseFinished = false;
        if (req == nullptr) {
            // Request destroyed (e.g. WebSocket clientRelease after handshake).
            responseFinished = true;
        } else {
            AsyncWebServerResponse *response = req->getResponse();
            responseFinished = response != nullptr && response->_finished();
        }
        if (!responseFinished) {
            continue;
        }

        portENTER_CRITICAL(&webLedHoldMux);
        if (webLedHolds[i].armed) {
            webLedHolds[i].armed = false;
            webLedHolds[i].request.reset();
            portEXIT_CRITICAL(&webLedHoldMux);
            STATUS_RGB.endWebRequest();
        } else {
            portEXIT_CRITICAL(&webLedHoldMux);
        }
    }
}

bool websocketPayloadIsPing(const uint8_t *data, size_t len) {
    if (data == nullptr || len < 13) {
        return false;
    }
    while (len > 0 && data[len - 1] == '\0') {
        len--;
    }
    static const char kPingJson[] = "{\"op\":\"ping\"}";
    const size_t pingLen = sizeof(kPingJson) - 1;
    return len == pingLen && memcmp(data, kPingJson, pingLen) == 0;
}

}  // namespace

WebConsole::WebConsole(
    SettingsManager *settingsManager,
    UserStore *userStore,
    ConsoleStore *consoleStore,
    AutomationStore *automationStore,
    CameraStore *cameraStore,
    SceneStore *sceneStore
)
    : settingsManager(settingsManager),
      userStore(userStore),
      consoleStore(consoleStore),
      automationStore(automationStore),
      cameraStore(cameraStore),
      sceneStore(sceneStore),
      server(80),
      devicesSocket("/ws/devices"),
      consolesSocket("/ws/consoles")
#if defined(BOARD_ROLE_HOST)
      ,
      interconnectSocket("/ws/interconnect")
#endif
{}

void WebConsole::begin() {
#if defined(BOARD_ROLE_HOST)
    (void)hostBootIdEnsure();
#endif
    server.on("/", HTTP_GET, [this](AsyncWebServerRequest *request) { handleRoot(request); });
    server.on("/index.html", HTTP_GET, [this](AsyncWebServerRequest *request) { handleRoot(request); });
    server.on("/user.html", HTTP_GET, [this](AsyncWebServerRequest *request) { handleUserPage(request); });
    server.on("/js/scene.js", HTTP_GET, [this](AsyncWebServerRequest *request) {
        AsyncWebServerResponse *response = request->beginResponse(
            200,
            kEmbeddedSceneJsGzMime,
            kEmbeddedSceneJsGz,
            kEmbeddedSceneJsGzLen
        );
        if (kEmbeddedWebAssetsGzip) {
            response->addHeader("Content-Encoding", "gzip");
        }
        response->addHeader("Cache-Control", "no-store");
        request->send(response);
    });
    server.on("/js/three.min.js", HTTP_GET, [this](AsyncWebServerRequest *request) {
        AsyncWebServerResponse *response = request->beginResponse(
            200,
            kEmbeddedThreeJsGzMime,
            kEmbeddedThreeJsGz,
            kEmbeddedThreeJsGzLen
        );
        if (kEmbeddedWebAssetsGzip) {
            response->addHeader("Content-Encoding", "gzip");
        }
        response->addHeader("Cache-Control", "public, max-age=86400");
        request->send(response);
    });
    server.on("/css/all.css", HTTP_GET, [this](AsyncWebServerRequest *request) {
        AsyncWebServerResponse *response = request->beginResponse(
            200,
            kEmbeddedAllCssGzMime,
            kEmbeddedAllCssGz,
            kEmbeddedAllCssGzLen
        );
        if (kEmbeddedWebAssetsGzip) {
            response->addHeader("Content-Encoding", "gzip");
        }
        response->addHeader("Cache-Control", "no-store");
        request->send(response);
    });

    server.on(
        "/api/auth/login",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleAuthLoginPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/auth/logout",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleAuthLogoutPost(request); }
    );
    bindDevicesSocket();
    bindConsolesSocket();
#if defined(BOARD_ROLE_HOST)
    bindInterconnectSocket();
#endif
    server.on("/api/auth/me", HTTP_GET, [this](AsyncWebServerRequest *request) { handleAuthMeGet(request); });
    server.on("/api/auth/touch", HTTP_POST, [this](AsyncWebServerRequest *request) { handleAuthTouchPost(request); });
    // Child paths before collection; exact() so /api/users does not steal /api/users/update.
    server.on(
        "/api/users/update",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleUsersUpdatePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/users"),
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleUsersGet(request); }
    );
    server.on(
        AsyncURIMatcher::exact("/api/users"),
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleUsersPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/users"),
        HTTP_DELETE,
        [this](AsyncWebServerRequest *request) { handleUsersDelete(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    server.on("/api/wifi", HTTP_GET, [this](AsyncWebServerRequest *request) { handleWifiGet(request); });
    server.on(
        "/api/wifi",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleWifiPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    server.on("/api/mqtt", HTTP_GET, [this](AsyncWebServerRequest *request) { handleMqttGet(request); });
    server.on(
        "/api/mqtt",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleMqttPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    server.on("/api/email", HTTP_GET, [this](AsyncWebServerRequest *request) { handleEmailGet(request); });
    server.on(
        "/api/email",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleEmailPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    server.on("/api/zigbee", HTTP_GET, [this](AsyncWebServerRequest *request) { handleZigbeeGet(request); });
    server.on(
        "/api/zigbee",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleZigbeePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    server.on(
        "/api/slave-reset-pause",
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleSlaveResetPauseGet(request); }
    );
    server.on(
        "/api/slave-reset-pause",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleSlaveResetPausePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
#if defined(BOARD_ROLE_HOST)
    server.on(
        "/api/history",
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleHistoryGet(request); }
    );
    server.on(
        "/api/interconnect",
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleInterconnectGet(request); }
    );
    server.on(
        "/api/interconnect",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleInterconnectPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/interconnect/export",
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleInterconnectExportGet(request); }
    );
    server.on(
        "/api/interconnect/import",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleInterconnectImportPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
#endif
    server.on(
        "/api/hardware",
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleHardwareGet(request); }
    );
    server.on(
        "/api/hardware",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleHardwarePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/hw",
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleHardwareGet(request); }
    );
    server.on(
        "/api/settings/export",
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleSettingsExportGet(request); }
    );
    server.on(
        "/api/settings/restore",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleSettingsRestorePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxRestore);
        }
    );
#if defined(BOARD_ROLE_HOST)
    server.on(
        "/api/full-backup",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleFullBackupPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/full-restore",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleFullRestorePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxFullBackup);
        }
    );
#endif
    server.on("/api/theme", HTTP_GET, [this](AsyncWebServerRequest *request) { handleThemeGet(request); });
    server.on(
        "/api/theme",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleThemePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    // Child paths before collection; exact() so /api/consoles does not steal /item|/mine|/update.
    server.on("/api/consoles/mine", HTTP_GET, [this](AsyncWebServerRequest *request) { handleConsolesMineGet(request); });
    server.on(
        "/api/consoles/run-action",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleConsolesRunActionPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on("/api/consoles/item", HTTP_GET, [this](AsyncWebServerRequest *request) { handleConsoleGet(request); });
    server.on("/api/consoles/store", HTTP_GET, [this](AsyncWebServerRequest *request) { handleConsolesStoreGet(request); });
    server.on("/api/consoles/search", HTTP_GET, [this](AsyncWebServerRequest *request) { handleConsolesSearchGet(request); });
    server.on(
        "/api/consoles/restore",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleConsolesRestorePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxRestore);
        }
    );
    server.on(
        "/api/consoles/update",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleConsolePut(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/consoles"),
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleConsolesGet(request); }
    );
    server.on(
        AsyncURIMatcher::exact("/api/consoles"),
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleConsolesPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/consoles"),
        HTTP_DELETE,
        [this](AsyncWebServerRequest *request) { handleConsoleDelete(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    server.on("/api/automations/item", HTTP_GET, [this](AsyncWebServerRequest *request) { handleAutomationGet(request); });
    server.on("/api/automations/store", HTTP_GET, [this](AsyncWebServerRequest *request) { handleAutomationsStoreGet(request); });
    server.on(
        "/api/automations/restore",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleAutomationsRestorePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxRestore);
        }
    );
    server.on(
        "/api/automations/update",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleAutomationPut(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxRestore);
        }
    );
    server.on(
        "/api/automations/active",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleAutomationActivePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/automations"),
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleAutomationsGet(request); }
    );
    server.on(
        AsyncURIMatcher::exact("/api/automations"),
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleAutomationsPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/automations"),
        HTTP_DELETE,
        [this](AsyncWebServerRequest *request) { handleAutomationDelete(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    server.on("/api/cameras/item", HTTP_GET, [this](AsyncWebServerRequest *request) { handleCameraGet(request); });
    server.on("/api/cameras/media", HTTP_GET, [this](AsyncWebServerRequest *request) { handleCameraMediaGet(request); });
    server.on(
        AsyncURIMatcher::exact("/api/cameras/test/status"),
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleCamerasTestStatusGet(request); }
    );
    server.on(
        AsyncURIMatcher::exact("/api/cameras/test"),
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleCamerasTestPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/cameras/test-snapshots"),
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleCamerasTestSnapshotsPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/cameras/discover/start",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleCamerasDiscoverStartPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/cameras/discover/stop",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleCamerasDiscoverStopPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/cameras/discover/clear",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleCamerasDiscoverClearPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/cameras/discover",
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleCamerasDiscoverGet(request); }
    );
    server.on("/api/cameras/store", HTTP_GET, [this](AsyncWebServerRequest *request) { handleCamerasStoreGet(request); });
    server.on(
        "/api/cameras/restore",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleCamerasRestorePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxRestore);
        }
    );
    server.on(
        "/api/cameras/update",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleCameraPut(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/cameras"),
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleCamerasGet(request); }
    );
    server.on(
        AsyncURIMatcher::exact("/api/cameras"),
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleCamerasPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/cameras"),
        HTTP_DELETE,
        [this](AsyncWebServerRequest *request) { handleCameraDelete(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    server.on("/api/scenes/item", HTTP_GET, [this](AsyncWebServerRequest *request) { handleSceneGet(request); });
    server.on("/api/scenes/view", HTTP_GET, [this](AsyncWebServerRequest *request) { handleSceneViewGet(request); });
    server.on("/api/scenes/bake", HTTP_GET, [this](AsyncWebServerRequest *request) { handleSceneBakeGet(request); });
    server.on(
        "/api/scenes/bake",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleSceneBakePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxRestore);
        }
    );
    server.on("/api/scenes/store", HTTP_GET, [this](AsyncWebServerRequest *request) { handleScenesStoreGet(request); });
    server.on(
        "/api/scenes/restore",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleScenesRestorePost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxRestore);
        }
    );
    server.on(
        "/api/scenes/update",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleScenePut(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxRestore);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/scenes"),
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleScenesGet(request); }
    );
    server.on(
        AsyncURIMatcher::exact("/api/scenes"),
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleScenesPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxRestore);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/scenes"),
        HTTP_DELETE,
        [this](AsyncWebServerRequest *request) { handleSceneDelete(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    server.on("/api/devices/store", HTTP_GET, [this](AsyncWebServerRequest *request) { handleDevicesStoreGet(request); });
    server.on(
        "/api/devices/configure",
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleDevicesConfigureGet(request); }
    );
    server.on(
        "/api/devices/configure",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleDevicesConfigurePost(request); },
        nullptr,
        [this](
            AsyncWebServerRequest *request,
            uint8_t *data,
            size_t len,
            size_t index,
            size_t total
        ) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/devices/rebind",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleDevicesRebindPost(request); },
        nullptr,
        [this](
            AsyncWebServerRequest *request,
            uint8_t *data,
            size_t len,
            size_t index,
            size_t total
        ) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/devices/command",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleDevicesCommandPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on("/api/devices/found", HTTP_GET, [this](AsyncWebServerRequest *request) { handleDevicesFoundGet(request); });
    server.on(
        "/api/devices/search/stop",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleDevicesSearchStopPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        "/api/devices/search",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleDevicesSearchPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/devices"),
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleDevicesGet(request); }
    );
    server.on("/api/device-types", HTTP_GET, [this](AsyncWebServerRequest *request) {
        handleDeviceTypesGet(request);
    });
    server.on(
        AsyncURIMatcher::exact("/api/devices"),
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleDevicesPost(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );
    server.on(
        AsyncURIMatcher::exact("/api/devices"),
        HTTP_DELETE,
        [this](AsyncWebServerRequest *request) { handleDevicesDelete(request); },
        nullptr,
        [this](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
            appendRequestBody(request, data, len, index, total, kHttpBodyMaxSmall);
        }
    );

    // exact() so /api/log does not steal /api/log/download (BackwardCompatible matches prefix+/).
    server.on(
        AsyncURIMatcher::exact("/api/log/download"),
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleLogDownloadGet(request); }
    );
    server.on(
        AsyncURIMatcher::exact("/api/log"),
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleLogGet(request); }
    );
    server.on("/api/version", HTTP_GET, [this](AsyncWebServerRequest *request) { handleVersionGet(request); });
    server.on(
        "/api/update/status",
        HTTP_GET,
        [this](AsyncWebServerRequest *request) { handleFirmwareUpdateStatusGet(request); }
    );
    server.on("/api/status", HTTP_GET, [this](AsyncWebServerRequest *request) { handleGatewayStatusGet(request); });
    server.on("/api/reboot", HTTP_POST, [this](AsyncWebServerRequest *request) { handleRebootPost(request); });

    server.on(
        "/update",
        HTTP_POST,
        [this](AsyncWebServerRequest *request) { handleOtaDone(request); },
        [this](
            AsyncWebServerRequest *request,
            const String &filename,
            size_t index,
            uint8_t *data,
            size_t len,
            bool final
        ) { handleOtaUpload(request, filename, index, data, len, final, U_FLASH); }
    );

    // Host LED3 (blue): ON when a request is accepted; OFF when its response is finished
    // (response->_finished), not when the TCP connection disconnects.
    server.addMiddleware([](AsyncWebServerRequest *request, ArMiddlewareNext next) {
        armWebRequestLed(request);
        next();
#if defined(BOARD_ROLE_HOST)
        if (request != nullptr) {
            AsyncWebServerResponse *response = request->getResponse();
            if (response != nullptr) {
                response->addHeader(kHostBootIdHeader, hostBootId());
            }
        }
#endif
    });

    server.begin();
    LOGGER.info("Web console on port 80");
}

void WebConsole::rebind() {
    if (tornDown) {
        return;
    }
    LOGGER.info("Rebinding web console after Wi-Fi change");
    clearCameraHeavyOp();
    server.end();
    delay(50);
    server.begin();
    LOGGER.info("Web console rebound on port 80");
}

bool WebConsole::isTornDown() const {
    return tornDown;
}

void WebConsole::tearDown() {
    if (tornDown) {
        return;
    }
    // Low-memory fail-safe: stop accepting work, free AsyncWebServer heap, do not begin again.
    tornDown = true;
    clearCameraHeavyOp();
    devicesSocket.closeAll();
    consolesSocket.closeAll();
#if defined(BOARD_ROLE_HOST)
    interconnectSocket.closeAll();
#endif
    devicesSocket.cleanupClients();
    consolesSocket.cleanupClients();
#if defined(BOARD_ROLE_HOST)
    interconnectSocket.cleanupClients();
#endif
    server.end();
    LOGGER.info("Web console torn down for low-memory fail-safe");
}

namespace {

bool cameraHeavyUrlIsHttps(const String &urlText) {
    return urlText.length() >= 8 && urlText.substring(0, 8).equalsIgnoreCase("https://");
}

// Resolve/Test body may carry https:// on url or snapshot URL fields (TLS needs more stack).
bool cameraHeavyBodyNeedsHttps(const char *body) {
    if (body == nullptr || body[0] == '\0') {
        return false;
    }
    String urlText;
    String snapshotUrl;
    String snapshotUrl1;
    String snapshotUrl2;
    extractJsonString(body, "url", urlText);
    extractJsonString(body, "snapshotUrl", snapshotUrl);
    extractJsonString(body, "snapshotUrl1", snapshotUrl1);
    extractJsonString(body, "snapshotUrl2", snapshotUrl2);
    return cameraHeavyUrlIsHttps(urlText)
        || cameraHeavyUrlIsHttps(snapshotUrl)
        || cameraHeavyUrlIsHttps(snapshotUrl1)
        || cameraHeavyUrlIsHttps(snapshotUrl2);
}

}  // namespace

void WebConsole::clearCameraHeavyOp() {
    cameraHeavyOp = CameraHeavyNone;
    cameraHeavyRunning = false;
    cameraHeavyDone = false;
    if (cameraHeavyBody != nullptr) {
        free(cameraHeavyBody);
        cameraHeavyBody = nullptr;
    }
    if (cameraHeavyResult != nullptr) {
        free(cameraHeavyResult);
        cameraHeavyResult = nullptr;
    }
    // Do not delete the worker here if it is still running; it self-deletes.
    cameraHeavyTask = nullptr;
}

bool WebConsole::queueCameraHeavyOp(CameraHeavyOp op, const char *body, String *errorOut) {
    if (op == CameraHeavyNone) {
        if (errorOut != nullptr) {
            *errorOut = "bad op";
        }
        return false;
    }
    if (cameraHeavyRunning) {
        LOGGER.warning("Camera operation busy (worker running)");
        if (errorOut != nullptr) {
            *errorOut = "Camera operation busy";
        }
        return false;
    }
    // Drop an unread prior result so a new Resolve can start.
    if (cameraHeavyDone || cameraHeavyResult != nullptr) {
        if (cameraHeavyResult != nullptr) {
            free(cameraHeavyResult);
            cameraHeavyResult = nullptr;
        }
        cameraHeavyDone = false;
        cameraHeavyOp = CameraHeavyNone;
    }
    const size_t bodyBytes = (body != nullptr ? strlen(body) : 0) + 1;
    char *copy = static_cast<char *>(
        heap_caps_malloc(bodyBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (copy == nullptr) {
        copy = static_cast<char *>(ps_malloc(bodyBytes));
    }
    if (copy == nullptr) {
        if (errorOut != nullptr) {
            *errorOut = "Out of memory";
        }
        return false;
    }
    if (body != nullptr) {
        memcpy(copy, body, bodyBytes - 1);
    }
    copy[bodyBytes - 1] = '\0';
    cameraHeavyBody = copy;
    cameraHeavyResult = nullptr;
    cameraHeavyOp = op;
    cameraHeavyDone = false;
    cameraHeavyRunning = true;
    // Free RAM task stack: 16 KiB for plain HTTP, 32 KiB when any URL is HTTPS (TLS).
    // HTTPClient is heap-allocated in OnvifClient; SOAP bodies prefer PSRAM.
    const bool needsHttps = cameraHeavyBodyNeedsHttps(copy);
    const uint32_t stackWords = needsHttps
        ? (32u * 1024u / sizeof(StackType_t))
        : (16u * 1024u / sizeof(StackType_t));
    const BaseType_t created = xTaskCreatePinnedToCore(
        cameraHeavyWorkerTask,
        "camOnvif",
        stackWords,
        this,
        1,
        &cameraHeavyTask,
        1
    );
    if (created != pdPASS) {
        cameraHeavyRunning = false;
        cameraHeavyTask = nullptr;
        free(cameraHeavyBody);
        cameraHeavyBody = nullptr;
        cameraHeavyOp = CameraHeavyNone;
        if (errorOut != nullptr) {
            *errorOut = "Camera worker start failed";
        }
        return false;
    }
    LOGGER.info(
        String("Camera ")
        + (op == CameraHeavyResolve ? "resolve" : "test")
        + (needsHttps ? " HTTPS" : " HTTP")
        + " stackKiB="
        + String((unsigned)(stackWords * sizeof(StackType_t) / 1024u))
        + ": queued on camOnvif worker (poll /api/cameras/test/status)"
    );
    return true;
}

void WebConsole::cameraHeavyWorkerTask(void *param) {
    WebConsole *self = static_cast<WebConsole *>(param);
    if (self == nullptr) {
        vTaskDelete(nullptr);
        return;
    }
    char *body = self->cameraHeavyBody;
    self->cameraHeavyBody = nullptr;
    const CameraHeavyOp op = self->cameraHeavyOp;
    PsramJsonBuffer json;
    if (self->cameraStore == nullptr) {
        json += "{\"ok\":false,\"error\":\"Cameras unavailable\"}";
    } else if (op == CameraHeavyResolve) {
        json = self->cameraStore->testOnvifJson(body);
    } else if (op == CameraHeavyTestSnapshots) {
        json = self->cameraStore->testSnapshotsJson(body);
    } else {
        json += "{\"ok\":false,\"error\":\"bad op\"}";
    }
    if (body != nullptr) {
        free(body);
    }
    char *result = nullptr;
    if (json.ok()) {
        result = json.detach(nullptr);
    }
    self->cameraHeavyResult = result;
    self->cameraHeavyRunning = false;
    self->cameraHeavyDone = true;
    self->cameraHeavyTask = nullptr;
    LOGGER.info(
        String("Camera ")
        + (op == CameraHeavyResolve ? "resolve" : "test")
        + ": worker done (waiting for status poll)"
    );
    vTaskDelete(nullptr);
}

void WebConsole::loop() {
    if (tornDown) {
        return;
    }
    serviceWebRequestLeds();
    devicesSocket.cleanupClients();
    consolesSocket.cleanupClients();
    flushDeviceLiveBroadcastsIfDue();
#if defined(BOARD_ROLE_HOST)
    interconnectSocket.cleanupClients();
    if (interconnectLiveDirty) {
        const uint32_t nowMs = millis();
        if ((uint32_t)(nowMs - interconnectLiveLastBroadcastMs) >= 250UL) {
            interconnectLiveDirty = false;
            interconnectLiveLastBroadcastMs = nowMs;
            broadcastInterconnectLive();
        }
    }
#endif
    if (cameraStore != nullptr) {
        cameraStore->tickDiscovery();
    }
}

int WebConsole::activeWebSocketCount() const {
    int count = (int)devicesSocket.count() + (int)consolesSocket.count();
#if defined(BOARD_ROLE_HOST)
    count += (int)interconnectSocket.count();
#endif
    return count;
}

void WebConsole::handleLiveSocketEvent(
    AsyncWebSocket *socket,
    AsyncWebSocketClient *client,
    AwsEventType type,
    void *arg,
    uint8_t *data,
    size_t len
) {
    (void)socket;
    if (client == nullptr) {
        return;
    }
    // Frame-level activity after upgrade (handshake already uses HTTP middleware).
    if (type == WS_EVT_CONNECT || type == WS_EVT_DATA) {
        STATUS_RGB.beginWebRequest();
    }
    if (type == WS_EVT_CONNECT) {
        client->keepAlivePeriod(20);
        STATUS_RGB.endWebRequest();
        return;
    }
    if (type != WS_EVT_DATA || data == nullptr || len == 0 || arg == nullptr) {
        if (type == WS_EVT_DATA) {
            STATUS_RGB.endWebRequest();
        }
        return;
    }
    const AwsFrameInfo *frameInfo = static_cast<const AwsFrameInfo *>(arg);
    if (frameInfo->opcode != WS_TEXT
        || !frameInfo->final
        || frameInfo->index != 0
        || frameInfo->len != len) {
        STATUS_RGB.endWebRequest();
        return;
    }
    if (!websocketPayloadIsPing(data, len)) {
        STATUS_RGB.endWebRequest();
        return;
    }
    client->text("{\"op\":\"pong\"}");
    STATUS_RGB.endWebRequest();
}

void WebConsole::bindDevicesSocket() {
    devicesSocket.handleHandshake([this](AsyncWebServerRequest *request) {
        return authenticatedUser(request, false) != nullptr;
    });
    devicesSocket.onEvent(
        [this](
            AsyncWebSocket *socket,
            AsyncWebSocketClient *client,
            AwsEventType type,
            void *arg,
            uint8_t *data,
            size_t len
        ) { handleLiveSocketEvent(socket, client, type, arg, data, len); }
    );
    server.addHandler(&devicesSocket);
}

void WebConsole::bindConsolesSocket() {
    consolesSocket.handleHandshake([this](AsyncWebServerRequest *request) {
        return authenticatedUser(request, false) != nullptr;
    });
    consolesSocket.onEvent(
        [this](
            AsyncWebSocket *socket,
            AsyncWebSocketClient *client,
            AwsEventType type,
            void *arg,
            uint8_t *data,
            size_t len
        ) { handleLiveSocketEvent(socket, client, type, arg, data, len); }
    );
    server.addHandler(&consolesSocket);
}

#if defined(BOARD_ROLE_HOST)
void WebConsole::bindInterconnectSocket() {
    interconnectSocket.handleHandshake([this](AsyncWebServerRequest *request) {
        return authenticatedUser(request, false) != nullptr;
    });
    interconnectSocket.onEvent(
        [this](
            AsyncWebSocket *socket,
            AsyncWebSocketClient *client,
            AwsEventType type,
            void *arg,
            uint8_t *data,
            size_t len
        ) { handleLiveSocketEvent(socket, client, type, arg, data, len); }
    );
    server.addHandler(&interconnectSocket);
}

void WebConsole::notifyInterconnectLiveChanged() {
    interconnectLiveDirty = true;
}

void WebConsole::broadcastInterconnectLive() {
    if (interconnectSocket.count() == 0 || routerInterconnect == nullptr) {
        return;
    }
    if (routerInterconnect->store() != nullptr && settingsManager != nullptr) {
        routerInterconnect->store()->refreshDeviceCounts(settingsManager->deviceMap());
    }
    PsramJsonBuffer status = routerInterconnect->statusJson();
    if (!status.ok() || status.length() == 0) {
        return;
    }
    PsramJsonBuffer message;
    message += "{\"op\":\"update\",\"interconnect\":";
    message += status.c_str();
    message += "}";
    if (!message.ok()) {
        return;
    }
    interconnectSocket.textAll(message.c_str());
}
#endif

void WebConsole::broadcastConsolesReload() {
    if (consolesSocket.count() == 0) {
        return;
    }
    consolesSocket.textAll("{\"op\":\"reload\"}");
}

void WebConsole::broadcastDeviceUpsert(const uint8_t ieee[8]) {
    if (ieee == nullptr) {
        return;
    }
    uint8_t batch[1][8];
    memcpy(batch[0], ieee, 8);
    broadcastDeviceUpsertBatch(batch, 1);
}

void WebConsole::broadcastDeviceUpsertBatch(const uint8_t ieeeBatch[][8], int count) {
    if (devicesSocket.count() == 0 || settingsManager == nullptr || ieeeBatch == nullptr || count <= 0) {
        return;
    }
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    PsramJsonBuffer message;
    message += "{\"op\":\"upsert\",\"devices\":[";
    int written = 0;
    for (int i = 0; i < count; i++) {
        PsramJsonBuffer deviceJson =
            deviceMap->entryJson(ieeeBatch[i], isDeviceOnline, lastDeviceRssi, appendDeviceTelemetry);
        if (!deviceJson.ok() || deviceJson.length() == 0) {
            continue;
        }
        if (written > 0) {
            message += ",";
        }
        message += deviceJson.c_str();
        written++;
    }
    message += "]}";
    if (!message.ok() || written <= 0) {
        return;
    }
    devicesSocket.textAll(message.c_str());
}

void WebConsole::flushDeviceLiveBroadcastsIfDue() {
    if (tornDown || settingsManager == nullptr || !deviceLiveRateLimit.anyPending()) {
        return;
    }
    const uint32_t nowMs = millis();
    const uint16_t intervalMs = settingsManager->wsBroadcastRateLimitMs();
    uint8_t batch[WsDeviceLiveRateLimit::kMaxPending][8];
    const int count = deviceLiveRateLimit.harvestDue(
        nowMs,
        intervalMs,
        batch,
        WsDeviceLiveRateLimit::kMaxPending
    );
    if (count > 0) {
        broadcastDeviceUpsertBatch(batch, count);
    }
}

void WebConsole::notifyDeviceLiveChanged(const uint8_t ieee[8]) {
    if (ieee == nullptr || devicesSocket.count() == 0) {
        return;
    }
    deviceLiveRateLimit.note(ieee);
    // loop() deadline-pumps so accumulated events flush when the window ends
    // even if no further device events arrive.
    flushDeviceLiveBroadcastsIfDue();
}

void WebConsole::broadcastDeviceRemoved(const uint8_t ieee[8]) {
    if (ieee != nullptr) {
        deviceLiveRateLimit.clearIeee(ieee);
    }
    if (devicesSocket.count() == 0 || settingsManager == nullptr || ieee == nullptr) {
        return;
    }
    String message = "{\"op\":\"remove\",\"ieee\":\"";
    message += settingsManager->deviceMap()->formatIeee(ieee);
    message += "\"}";
    devicesSocket.textAll(message);
}

void WebConsole::broadcastDevicesReload() {
    deviceLiveRateLimit.clearAll();
    if (devicesSocket.count() == 0) {
        return;
    }
    devicesSocket.textAll("{\"op\":\"reload\"}");
}

void WebConsole::handleRoot(AsyncWebServerRequest *request) {
    const UserRecord *user = authenticatedUser(request, false);
    if (user != nullptr && !userIsOperator(user)) {
        request->redirect("/user.html");
        return;
    }
    AsyncWebServerResponse *response = request->beginResponse(
        200,
        kEmbeddedIndexHtmlGzMime,
        kEmbeddedIndexHtmlGz,
        kEmbeddedIndexHtmlGzLen
    );
    if (kEmbeddedWebAssetsGzip) {
        response->addHeader("Content-Encoding", "gzip");
    }
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleUserPage(AsyncWebServerRequest *request) {
    const UserRecord *user = authenticatedUser(request, false);
    if (user != nullptr && userIsOperator(user)) {
        request->redirect("/");
        return;
    }
    AsyncWebServerResponse *response = request->beginResponse(
        200,
        kEmbeddedUserHtmlGzMime,
        kEmbeddedUserHtmlGz,
        kEmbeddedUserHtmlGzLen
    );
    if (kEmbeddedWebAssetsGzip) {
        response->addHeader("Content-Encoding", "gzip");
    }
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

const UserRecord *WebConsole::authenticatedUser(AsyncWebServerRequest *request, bool touchActivity) {
    if (userStore == nullptr || request == nullptr || !request->hasHeader("Cookie")) {
        return nullptr;
    }
    return userStore->sessionUser(request->header("Cookie").c_str(), millis(), nullptr, 0, touchActivity);
}

bool WebConsole::requireUser(AsyncWebServerRequest *request, const UserRecord **userOut, bool touchActivity) {
    const UserRecord *user = authenticatedUser(request, touchActivity);
    if (user == nullptr) {
        request->send(401, "text/plain", "Unauthorized");
        return false;
    }
    if (userOut != nullptr) {
        *userOut = user;
    }
    return true;
}

bool WebConsole::requireAdmin(AsyncWebServerRequest *request, const UserRecord **userOut, bool touchActivity) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, touchActivity)) {
        return false;
    }
    if (!user->isAdmin) {
        request->send(403, "text/plain", "Forbidden");
        return false;
    }
    if (userOut != nullptr) {
        *userOut = user;
    }
    return true;
}

bool WebConsole::requireEditUsers(AsyncWebServerRequest *request, const UserRecord **userOut, bool touchActivity) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, touchActivity)) {
        return false;
    }
    if (!user->isAdmin && !user->editUsers) {
        request->send(403, "text/plain", "Forbidden");
        return false;
    }
    if (userOut != nullptr) {
        *userOut = user;
    }
    return true;
}

bool WebConsole::userCanAddDevices(const UserRecord *user) const {
    return user != nullptr && (user->isAdmin || user->addDevices);
}

bool WebConsole::userCanEditDevices(const UserRecord *user) const {
    return user != nullptr && (user->isAdmin || user->editDevices);
}

bool WebConsole::userCanRemoveDevices(const UserRecord *user) const {
    return user != nullptr && (user->isAdmin || user->removeDevices);
}

bool WebConsole::userCanControlDevices(const UserRecord *user) const {
    return user != nullptr && (user->isAdmin || user->controlDevices);
}

bool WebConsole::userMaySendDeviceCommand(const UserRecord *user) const {
    if (user == nullptr) {
        return false;
    }
    if (user->isAdmin || user->controlDevices) {
        return true;
    }
    if (!userIsOperator(user)) {
        return true;
    }
    return UserStore::consoleIdCount(user) > 0;
}

bool WebConsole::userCanEditConsoles(const UserRecord *user) const {
    return user != nullptr && (user->isAdmin || user->editConsoles);
}

bool WebConsole::userCanEditScenes(const UserRecord *user) const {
    return user != nullptr && (user->isAdmin || user->editScenes);
}

bool WebConsole::userIsOperator(const UserRecord *user) const {
    if (user == nullptr) {
        return false;
    }
    return user->isAdmin || user->editDevices || user->addDevices || user->removeDevices || user->editUsers
        || user->editConsoles || user->editScenes || user->monitor || user->controlDevices;
}

bool WebConsole::requireEditConsoles(AsyncWebServerRequest *request, const UserRecord **userOut, bool touchActivity) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, touchActivity)) {
        return false;
    }
    if (!userCanEditConsoles(user)) {
        request->send(403, "text/plain", "Forbidden");
        return false;
    }
    if (userOut != nullptr) {
        *userOut = user;
    }
    return true;
}

bool WebConsole::requireEditScenes(AsyncWebServerRequest *request, const UserRecord **userOut, bool touchActivity) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, touchActivity)) {
        return false;
    }
    if (!userCanEditScenes(user)) {
        request->send(403, "text/plain", "Forbidden");
        return false;
    }
    if (userOut != nullptr) {
        *userOut = user;
    }
    return true;
}

void WebConsole::sendAuthCookie(AsyncWebServerResponse *response, const char *tokenHex, uint32_t maxAgeSec) {
    String cookie = String(AUTH_COOKIE_NAME) + "=" + tokenHex + "; Path=/; HttpOnly; SameSite=Lax";
    if (maxAgeSec > 0) {
        cookie += "; Max-Age=";
        cookie += String((unsigned long)maxAgeSec);
    }
    response->addHeader("Set-Cookie", cookie);
}

void WebConsole::fillUserFromJson(const char *json, UserRecord *user) {
    UserStore::clearUserRecord(user);
    String userName;
    String themeText;
    extractJsonString(json, "userName", userName);
    strncpy(user->userName, userName.c_str(), sizeof(user->userName) - 1);
    extractJsonBool(json, "isAdmin", user->isAdmin);
    extractJsonBool(json, "editDevices", user->editDevices);
    extractJsonBool(json, "addDevices", user->addDevices);
    extractJsonBool(json, "removeDevices", user->removeDevices);
    extractJsonBool(json, "editUsers", user->editUsers);
    extractJsonBool(json, "editConsoles", user->editConsoles);
    extractJsonBool(json, "editScenes", user->editScenes);
    extractJsonBool(json, "monitor", user->monitor);
    extractJsonBool(json, "controlDevices", user->controlDevices);
    extractJsonBool(json, "isBlocked", user->isBlocked);
    extractJsonString(json, "theme", themeText);
    user->theme = UserStore::themeFromJsonId(themeText.c_str());
    UserStore::parseConsoleIdListFromObject(json, &user->consoleIds);
}

void WebConsole::sendUserWriteResult(AsyncWebServerRequest *request, UserWriteResult result) {
    if (result == UserWriteOk) {
        broadcastConsolesReload();
        request->send(200, "text/plain", "Saved");
        return;
    }
    if (result == UserWriteForbidden) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    if (result == UserWriteLastAdmin) {
        request->send(403, "text/plain", "At least one unlocked admin must remain");
        return;
    }
    if (result == UserWriteNotFound) {
        request->send(404, "text/plain", "User not found");
        return;
    }
    if (result == UserWriteDuplicate) {
        request->send(400, "text/plain", "User already exists");
        return;
    }
    if (result == UserWriteFull) {
        request->send(400, "text/plain", "User table full");
        return;
    }
    if (result == UserWriteNeedPassword) {
        request->send(400, "text/plain", "Need password");
        return;
    }
    if (result == UserWriteOutOfMemory) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    request->send(400, "text/plain", "Bad user name");
}

void WebConsole::sendConsoleWriteResult(AsyncWebServerRequest *request, ConsoleWriteResult result) {
    if (result == ConsoleWriteOk) {
        broadcastConsolesReload();
        request->send(200, "text/plain", "Saved");
        return;
    }
    if (result == ConsoleWriteNotFound) {
        request->send(404, "text/plain", "Console not found");
        return;
    }
    if (result == ConsoleWriteFull) {
        request->send(400, "text/plain", "Console table full");
        return;
    }
    if (result == ConsoleWriteBadName) {
        request->send(400, "text/plain", "Bad console name");
        return;
    }
    if (result == ConsoleWriteBadId) {
        request->send(400, "text/plain", "Bad console id");
        return;
    }
    if (result == ConsoleWriteOutOfMemory) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    if (result == ConsoleWriteParseError) {
        request->send(400, "text/plain", "Bad console JSON");
        return;
    }
    request->send(400, "text/plain", "Bad console");
}

void WebConsole::handleAuthLoginPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (userStore == nullptr) {
        request->send(500, "text/plain", "Users unavailable");
        return;
    }
    String userName;
    String password;
    bool rememberMe = false;
    extractJsonString(body.c_str(), "userName", userName);
    extractJsonString(body.c_str(), "password", password);
    extractJsonBool(body.c_str(), "rememberMe", rememberMe);
    const UserRecord *user = userStore->findByName(userName.c_str());
    if (user == nullptr || user->isBlocked || !userStore->passwordMatches(user, password.c_str())) {
        request->send(401, "text/plain", "Invalid user name or password");
        return;
    }
    char tokenHex[AUTH_SESSION_COOKIE_MAX];
    uint32_t maxAgeSec = 0;
    if (!userStore->startSession(user, rememberMe, millis(), tokenHex, sizeof(tokenHex), &maxAgeSec)) {
        request->send(401, "text/plain", "Invalid user name or password");
        return;
    }
    const String responseBody = "{\"ok\":true}";
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", responseBody);
    sendAuthCookie(response, tokenHex, maxAgeSec);
    request->send(response);
}

void WebConsole::handleAuthLogoutPost(AsyncWebServerRequest *request) {
    if (userStore != nullptr && request->hasHeader("Cookie")) {
        const char *cookie = request->header("Cookie").c_str();
        const char *found = strstr(cookie, AUTH_COOKIE_NAME "=");
        if (found != nullptr) {
            found += strlen(AUTH_COOKIE_NAME "=");
            char tokenHex[AUTH_SESSION_COOKIE_MAX];
            size_t valueIndex = 0;
            while (valueIndex + 1 < sizeof(tokenHex) && found[valueIndex] != '\0' && found[valueIndex] != ';') {
                tokenHex[valueIndex] = found[valueIndex];
                valueIndex++;
            }
            tokenHex[valueIndex] = '\0';
            userStore->endSession(tokenHex);
        }
    }
    AsyncWebServerResponse *response = request->beginResponse(200, "text/plain", "Signed out");
    response->addHeader("Set-Cookie", String(AUTH_COOKIE_NAME) + "=; Path=/; HttpOnly; Max-Age=0");
    request->send(response);
}

void WebConsole::handleAuthMeGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, true)) {
        return;
    }
    PsramJsonBuffer json;
    userStore->appendUserPublicJson(json, user);
    sendJsonDocument(request, std::move(json));
}

void WebConsole::handleAuthTouchPost(AsyncWebServerRequest *request) {
    if (!requireUser(request, nullptr, true)) {
        return;
    }
    request->send(200, "text/plain", "Touched");
}

void WebConsole::handleUsersGet(AsyncWebServerRequest *request) {
    if (!requireEditUsers(request, nullptr)) {
        return;
    }
    sendJsonDocument(request, userStore->listPublicJson());
}

void WebConsole::handleUsersPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *actor = nullptr;
    if (!requireEditUsers(request, &actor)) {
        return;
    }
    if (request->url().indexOf("update") >= 0) {
        handleUsersUpdatePost(request);
        return;
    }
    UserRecord source{};
    fillUserFromJson(body.c_str(), &source);
    String password;
    extractJsonString(body.c_str(), "password", password);
    bool isEdit = false;
    const bool hasIsEdit = extractJsonBool(body.c_str(), "isEdit", isEdit);
    UserWriteResult result = UserWriteOk;
    if (isEdit || (!hasIsEdit && userStore->findByName(source.userName) != nullptr)) {
        result = userStore->updateUser(actor, source.userName, &source, password.c_str());
    } else {
        result = userStore->createUser(actor, &source, password.c_str());
    }
    UserStore::freeConsoleIdList(source.consoleIds);
    sendUserWriteResult(request, result);
}

void WebConsole::handleUsersUpdatePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *actor = nullptr;
    if (!requireEditUsers(request, &actor)) {
        return;
    }
    UserRecord source{};
    fillUserFromJson(body.c_str(), &source);
    String password;
    extractJsonString(body.c_str(), "password", password);
    const UserWriteResult result = userStore->updateUser(actor, source.userName, &source, password.c_str());
    UserStore::freeConsoleIdList(source.consoleIds);
    sendUserWriteResult(request, result);
}

void WebConsole::handleConsolesGet(AsyncWebServerRequest *request) {
    if (!requireEditConsoles(request, nullptr)) {
        return;
    }
    if (consoleStore == nullptr) {
        request->send(500, "text/plain", "Consoles unavailable");
        return;
    }
    sendJsonDocument(request, consoleStore->listSummaryJson(userStore));
}

void WebConsole::handleConsolesStoreGet(AsyncWebServerRequest *request) {
    if (!requireEditConsoles(request, nullptr)) {
        return;
    }
    if (consoleStore == nullptr) {
        request->send(500, "text/plain", "Consoles unavailable");
        return;
    }
    sendJsonDocument(request, consoleStore->listFullJson());
}

void WebConsole::handleConsolesSearchGet(AsyncWebServerRequest *request) {
    if (!requireEditConsoles(request, nullptr)) {
        return;
    }
    if (consoleStore == nullptr) {
        request->send(500, "text/plain", "Consoles unavailable");
        return;
    }
    sendJsonDocument(request, consoleStore->listFullJson());
}

void WebConsole::handleConsolesRestorePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireEditConsoles(request, nullptr)) {
        return;
    }
    if (consoleStore == nullptr) {
        request->send(500, "text/plain", "Consoles unavailable");
        return;
    }
    body.trim();
    if (body.length() == 0 || body.charAt(0) != '[') {
        request->send(400, "text/plain", "Need a consoles JSON array");
        return;
    }
    if (!consoleStore->replaceAllFromJson(body.c_str())) {
        request->send(400, "text/plain", "Need a valid consoles list");
        return;
    }
    broadcastConsolesReload();
    request->send(200, "text/plain", "Restored");
}

void WebConsole::handleConsolesMineGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (consoleStore == nullptr) {
        request->send(500, "text/plain", "Consoles unavailable");
        return;
    }
    sendJsonDocument(request, consoleStore->mineJson(user));
}

void WebConsole::handleConsolesRunActionPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (runConsoleAction == nullptr) {
        request->send(503, "text/plain", "Action runner unavailable");
        return;
    }
    body.trim();
    if (body.length() == 0 || body.charAt(0) != '{') {
        request->send(400, "text/plain", "Need action object");
        return;
    }
    const int status = runConsoleAction(body.c_str());
    if (status == 200) {
        request->send(200, "text/plain", "OK");
        return;
    }
    if (status == 400) {
        request->send(400, "text/plain", "Bad action");
        return;
    }
    if (status == 404) {
        request->send(404, "text/plain", "Not found");
        return;
    }
    request->send(status > 0 ? status : 500, "text/plain", "Action failed");
}


void WebConsole::handleConsolesPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireEditConsoles(request, nullptr)) {
        return;
    }
    if (consoleStore == nullptr) {
        request->send(500, "text/plain", "Consoles unavailable");
        return;
    }
    String name;
    bool active = true;
    extractJsonString(body.c_str(), "name", name);
    extractJsonBool(body.c_str(), "active", active);
    if (name.length() == 0) {
        request->send(400, "text/plain", "Need console name");
        return;
    }
    ConsoleRecord *created = nullptr;
    const ConsoleWriteResult result = consoleStore->createConsole(name.c_str(), active, &created);
    if (result != ConsoleWriteOk || created == nullptr) {
        sendConsoleWriteResult(request, result);
        return;
    }
    broadcastConsolesReload();
    sendJsonDocument(request, consoleStore->consoleFullJson(created));
}

void WebConsole::handleConsoleGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (consoleStore == nullptr) {
        request->send(500, "text/plain", "Consoles unavailable");
        return;
    }
    String consoleId;
    if (request->hasParam("id")) {
        consoleId = request->getParam("id")->value();
    }
    const ConsoleRecord *console = consoleStore->findById(consoleId.c_str());
    if (console == nullptr) {
        request->send(404, "text/plain", "Console not found");
        return;
    }
    if (!userCanEditConsoles(user)) {
        if (!console->active || !UserStore::userHasConsole(user, console->id)) {
            request->send(403, "text/plain", "Forbidden");
            return;
        }
    }
    sendJsonDocument(request, consoleStore->consoleFullJson(console));
}

void WebConsole::handleConsolePut(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireEditConsoles(request, nullptr)) {
        return;
    }
    if (consoleStore == nullptr) {
        request->send(500, "text/plain", "Consoles unavailable");
        return;
    }
    String consoleId;
    extractJsonString(body.c_str(), "id", consoleId);
    if (consoleId.length() == 0) {
        // Create on first Save: full JSON insert, no prior POST /api/consoles.
        sendConsoleWriteResult(
            request,
            consoleStore->replaceConsoleFromJson(nullptr, body.c_str(), false)
        );
        return;
    }
    sendConsoleWriteResult(
        request,
        consoleStore->replaceConsoleFromJson(consoleId.c_str(), body.c_str(), true)
    );
}

void WebConsole::handleConsoleDelete(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireEditConsoles(request, nullptr)) {
        return;
    }
    if (consoleStore == nullptr) {
        request->send(500, "text/plain", "Consoles unavailable");
        return;
    }
    String consoleId;
    extractJsonString(body.c_str(), "id", consoleId);
    const ConsoleWriteResult result = consoleStore->deleteConsole(consoleId.c_str());
    if (result == ConsoleWriteOk) {
        broadcastConsolesReload();
        request->send(200, "text/plain", "Deleted");
        return;
    }
    sendConsoleWriteResult(request, result);
}

void WebConsole::sendAutomationWriteResult(AsyncWebServerRequest *request, AutomationWriteResult result) {
    if (result == AutomationWriteOk) {
        request->send(200, "text/plain", "Saved");
        return;
    }
    if (result == AutomationWriteNotFound) {
        request->send(404, "text/plain", "Automation not found");
        return;
    }
    if (result == AutomationWriteFull) {
        request->send(400, "text/plain", "Automation table full");
        return;
    }
    if (result == AutomationWriteBadName) {
        request->send(400, "text/plain", "Bad automation name");
        return;
    }
    if (result == AutomationWriteOutOfMemory) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    if (result == AutomationWriteValidation) {
        request->send(
            400,
            "text/plain",
            "Invalid automation (need timer, or a listener plus a complete condition value; check actions)"
        );
        return;
    }
    request->send(400, "text/plain", "Bad automation");
}

void WebConsole::handleAutomationsGet(AsyncWebServerRequest *request) {
    if (!requireUser(request, nullptr)) {
        return;
    }
    if (automationStore == nullptr) {
        request->send(500, "text/plain", "Automations unavailable");
        return;
    }
    sendJsonDocument(request, automationStore->listSummaryJson());
}

void WebConsole::handleAutomationActivePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireUser(request, nullptr)) {
        return;
    }
    if (automationStore == nullptr) {
        request->send(500, "text/plain", "Automations unavailable");
        return;
    }
    String name;
    bool active = false;
    extractJsonString(body.c_str(), "name", name);
    extractJsonBool(body.c_str(), "active", active);
    if (name.length() == 0 || !AutomationStore::isNameSafe(name.c_str())) {
        request->send(400, "text/plain", "Need automation name");
        return;
    }
    if (!automationStore->setActive(name.c_str(), active, nullptr)) {
        request->send(404, "text/plain", "Automation not found");
        return;
    }
    request->send(200, "text/plain", "Updated");
}

void WebConsole::handleAutomationsStoreGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (automationStore == nullptr) {
        request->send(500, "text/plain", "Automations unavailable");
        return;
    }
    sendJsonDocument(request, automationStore->listFullJson());
}

void WebConsole::handleAutomationsRestorePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (automationStore == nullptr) {
        request->send(500, "text/plain", "Automations unavailable");
        return;
    }
    body.trim();
    if (body.length() == 0 || body.charAt(0) != '[') {
        LOGGER.error("Automation import failed: body is empty or not a JSON array");
        request->send(400, "text/plain", "Need an automations JSON array");
        return;
    }
    // Import all (Automations page) uses ?merge=1; Maintenance Restore and other callers replace-all.
    const bool mergeImport =
        request->hasParam("merge") && request->getParam("merge")->value() == "1";
    if (mergeImport) {
        if (!automationStore->mergeAllFromJson(body.c_str())) {
            LOGGER.error("Automation import failed: list rejected");
            request->send(400, "text/plain", "Need a valid automations list");
            return;
        }
        LOGGER.info(
            "Automation import merged "
            + String(automationStore->automationCount())
            + " automation(s) on host"
        );
        request->send(200, "text/plain", "Merged");
        return;
    }
    if (!automationStore->replaceAllFromJson(body.c_str())) {
        LOGGER.error("Automation import failed: list rejected");
        request->send(400, "text/plain", "Need a valid automations list");
        return;
    }
    LOGGER.info(
        "Automation import restored "
        + String(automationStore->automationCount())
        + " automation(s)"
    );
    request->send(200, "text/plain", "Restored");
}

void WebConsole::handleAutomationsPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (automationStore == nullptr) {
        request->send(500, "text/plain", "Automations unavailable");
        return;
    }
    String name;
    String title;
    bool active = true;
    extractJsonString(body.c_str(), "name", name);
    extractJsonString(body.c_str(), "title", title);
    extractJsonBool(body.c_str(), "active", active);
    if (name.length() == 0) {
        request->send(400, "text/plain", "Need automation name");
        return;
    }
    if (title.length() == 0) {
        title = name;
    }
    AutomationRecord *created = nullptr;
    const AutomationWriteResult result =
        automationStore->createAutomation(name.c_str(), title.c_str(), active, &created);
    if (result != AutomationWriteOk || created == nullptr) {
        sendAutomationWriteResult(request, result);
        return;
    }
    sendJsonDocument(request, automationStore->automationFullJson(created, true));
}

void WebConsole::handleAutomationGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (automationStore == nullptr) {
        request->send(500, "text/plain", "Automations unavailable");
        return;
    }
    String name;
    if (request->hasParam("name")) {
        name = request->getParam("name")->value();
    }
    const AutomationRecord *automation = automationStore->findByName(name.c_str());
    if (automation == nullptr) {
        request->send(404, "text/plain", "Automation not found");
        return;
    }
    sendJsonDocument(request, automationStore->automationFullJson(automation, true));
}

void WebConsole::handleAutomationPut(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (automationStore == nullptr) {
        request->send(500, "text/plain", "Automations unavailable");
        return;
    }
    String lookupName;
    String name;
    extractJsonString(body.c_str(), "originalName", lookupName);
    extractJsonString(body.c_str(), "name", name);
    if (lookupName.length() == 0) {
        lookupName = name;
    }
    if (name.length() == 0) {
        request->send(400, "text/plain", "Need automation name");
        return;
    }
    const bool exists =
        lookupName.length() > 0 && automationStore->findByName(lookupName.c_str()) != nullptr;
    sendAutomationWriteResult(
        request,
        automationStore->replaceFromJson(
            exists ? lookupName.c_str() : name.c_str(),
            body.c_str(),
            exists
        )
    );
}

void WebConsole::handleAutomationDelete(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (automationStore == nullptr) {
        request->send(500, "text/plain", "Automations unavailable");
        return;
    }
    String name;
    extractJsonString(body.c_str(), "name", name);
    const AutomationWriteResult result = automationStore->deleteAutomation(name.c_str());
    if (result == AutomationWriteOk) {
        request->send(200, "text/plain", "Deleted");
        return;
    }
    sendAutomationWriteResult(request, result);
}

void WebConsole::sendCameraWriteResult(AsyncWebServerRequest *request, CameraWriteResult result) {
    if (result == CameraWriteOk) {
        request->send(200, "text/plain", "Saved");
        return;
    }
    if (result == CameraWriteNotFound) {
        request->send(404, "text/plain", "Camera not found");
        return;
    }
    if (result == CameraWriteFull) {
        request->send(400, "text/plain", "Camera table full");
        return;
    }
    if (result == CameraWriteBadId) {
        request->send(400, "text/plain", "Bad camera id");
        return;
    }
    if (result == CameraWriteBadName) {
        request->send(400, "text/plain", "Bad camera name");
        return;
    }
    if (result == CameraWriteDuplicateId) {
        request->send(409, "text/plain", "Camera id already exists");
        return;
    }
    if (result == CameraWriteOutOfMemory) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    if (result == CameraWriteValidation) {
        request->send(
            400,
            "text/plain",
            "Invalid camera (check name, http(s) snapshot/URL fields; live may be http(s) or rtsp)"
        );
        return;
    }
    request->send(400, "text/plain", "Bad camera");
}

void WebConsole::handleCamerasGet(AsyncWebServerRequest *request) {
    // Cameras section mutate APIs stay admin-only; list is also for Consoles editors (picker).
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (user == nullptr || (!user->isAdmin && !user->editConsoles)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    if (user->isAdmin) {
        cameraStore->refreshAllStatus();
    }
    sendJsonDocument(request, cameraStore->listJson(false));
}

void WebConsole::handleCamerasStoreGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    sendJsonDocument(request, cameraStore->listJson(true));
}

void WebConsole::handleCamerasRestorePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    body.trim();
    if (body.length() == 0 || body.charAt(0) != '[') {
        LOGGER.error("Camera import failed: body is empty or not a JSON array");
        request->send(400, "text/plain", "Need a cameras JSON array");
        return;
    }
    const CameraWriteResult result = cameraStore->replaceAllFromJson(body.c_str());
    if (result != CameraWriteOk) {
        LOGGER.error(String("Camera import failed: ") + CameraStore::writeResultText(result));
        sendCameraWriteResult(request, result);
        return;
    }
    LOGGER.info("Camera import restored " + String(cameraStore->cameraCount()) + " camera(s)");
    request->send(200, "text/plain", "Restored");
}

void WebConsole::handleCamerasPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    CameraRecord *created = nullptr;
    const CameraWriteResult result = cameraStore->createFromJson(body.c_str(), &created);
    if (result != CameraWriteOk || created == nullptr) {
        sendCameraWriteResult(request, result);
        return;
    }
    sendJsonDocument(request, cameraStore->cameraFullJson(created, true));
}

void WebConsole::handleCameraGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    String cameraId;
    if (request->hasParam("id")) {
        cameraId = request->getParam("id")->value();
    }
    const CameraRecord *camera = cameraStore->findById(cameraId.c_str());
    if (camera == nullptr) {
        request->send(404, "text/plain", "Camera not found");
        return;
    }
    sendJsonDocument(request, cameraStore->cameraFullJson(camera, true));
}

void WebConsole::handleCameraPut(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    String lookupId;
    String cameraId;
    extractJsonString(body.c_str(), "originalId", lookupId);
    extractJsonString(body.c_str(), "id", cameraId);
    if (lookupId.length() == 0) {
        lookupId = cameraId;
    }
    if (lookupId.length() == 0) {
        request->send(400, "text/plain", "Need camera id");
        return;
    }
    const bool keepId = cameraId.length() == 0 || cameraId == lookupId;
    sendCameraWriteResult(request, cameraStore->replaceFromJson(lookupId.c_str(), body.c_str(), keepId));
}

void WebConsole::handleCameraDelete(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    String cameraId;
    extractJsonString(body.c_str(), "id", cameraId);
    const CameraWriteResult result = cameraStore->deleteById(cameraId.c_str());
    if (result == CameraWriteOk) {
        request->send(200, "text/plain", "Deleted");
        return;
    }
    sendCameraWriteResult(request, result);
}

void WebConsole::sendSceneWriteResult(AsyncWebServerRequest *request, SceneWriteResult result) {
    if (result == SceneWriteOk) {
        request->send(200, "text/plain", "Saved");
        return;
    }
    if (result == SceneWriteNotFound) {
        request->send(404, "text/plain", "Scene not found");
        return;
    }
    if (result == SceneWriteFull) {
        request->send(507, "text/plain", "Scene store full");
        return;
    }
    if (result == SceneWriteDuplicateId) {
        request->send(409, "text/plain", "Duplicate scene id");
        return;
    }
    if (result == SceneWriteOutOfMemory) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    if (result == SceneWriteBadName || result == SceneWriteBadId || result == SceneWriteValidation
        || result == SceneWriteParseError) {
        request->send(400, "text/plain", SceneStore::writeResultText(result));
        return;
    }
    if (result == SceneWriteSdUnavailable) {
        request->send(503, "text/plain", "SD card unavailable for custom background");
        return;
    }
    if (result == SceneWriteBakeFailed) {
        request->send(500, "text/plain", "Bake write failed");
        return;
    }
    request->send(400, "text/plain", "Bad scene");
}

void WebConsole::handleScenesGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    // List for Scenes editors and Consoles composite scene pickers.
    if (user == nullptr || (!userCanEditScenes(user) && !userCanEditConsoles(user))) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    if (sceneStore == nullptr) {
        request->send(500, "text/plain", "Scenes unavailable");
        return;
    }
    sendJsonDocument(request, sceneStore->listJson());
}

void WebConsole::handleScenesStoreGet(AsyncWebServerRequest *request) {
    if (!requireEditScenes(request, nullptr)) {
        return;
    }
    if (sceneStore == nullptr) {
        request->send(500, "text/plain", "Scenes unavailable");
        return;
    }
    sendJsonDocument(request, sceneStore->exportJson());
}

void WebConsole::handleScenesRestorePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireEditScenes(request, nullptr)) {
        return;
    }
    if (sceneStore == nullptr) {
        request->send(500, "text/plain", "Scenes unavailable");
        return;
    }
    body.trim();
    if (body.length() == 0 || body.charAt(0) != '[') {
        request->send(400, "text/plain", "Need a scenes JSON array");
        return;
    }
    const bool onlyNew = request->hasParam("onlyNew")
        && request->getParam("onlyNew")->value() == "1";
    if (onlyNew) {
        int added = 0;
        int skipped = 0;
        const SceneWriteResult result =
            sceneStore->importOnlyNewFromJson(body.c_str(), &added, &skipped);
        if (result != SceneWriteOk && !(result == SceneWriteFull && added > 0)) {
            sendSceneWriteResult(request, result);
            return;
        }
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        response->addHeader("Cache-Control", "no-store");
        response->print("{\"added\":");
        response->print(added);
        response->print(",\"skipped\":");
        response->print(skipped);
        if (result == SceneWriteFull) {
            response->print(",\"full\":true");
        }
        response->print('}');
        request->send(response);
        return;
    }
    const SceneWriteResult result = sceneStore->replaceAllFromJson(body.c_str());
    if (result != SceneWriteOk) {
        sendSceneWriteResult(request, result);
        return;
    }
    request->send(200, "text/plain", "Restored");
}

void WebConsole::handleScenesPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireEditScenes(request, nullptr)) {
        return;
    }
    if (sceneStore == nullptr) {
        request->send(500, "text/plain", "Scenes unavailable");
        return;
    }
    SceneRecord *created = nullptr;
    const SceneWriteResult result = sceneStore->createFromJson(body.c_str(), &created);
    if (result != SceneWriteOk || created == nullptr) {
        sendSceneWriteResult(request, result);
        return;
    }
    sendJsonDocument(request, sceneStore->sceneFullJson(created));
}

void WebConsole::handleSceneGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    // Full scene for editors; console viewers get bake + pins via bake endpoint / Place payload.
    if (user == nullptr || (!userCanEditScenes(user) && !userCanEditConsoles(user))) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    if (sceneStore == nullptr) {
        request->send(500, "text/plain", "Scenes unavailable");
        return;
    }
    String sceneId;
    if (request->hasParam("id")) {
        sceneId = request->getParam("id")->value();
    }
    const SceneRecord *scene = sceneStore->findById(sceneId.c_str());
    if (scene == nullptr) {
        request->send(404, "text/plain", "Scene not found");
        return;
    }
    sendJsonDocument(request, sceneStore->sceneFullJson(scene));
}

void WebConsole::handleScenePut(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireEditScenes(request, nullptr)) {
        return;
    }
    if (sceneStore == nullptr) {
        request->send(500, "text/plain", "Scenes unavailable");
        return;
    }
    String sceneId;
    if (request->hasParam("id")) {
        sceneId = request->getParam("id")->value();
    }
    const SceneWriteResult result = sceneStore->replaceFromJson(sceneId.c_str(), body.c_str(), true);
    sendSceneWriteResult(request, result);
}

void WebConsole::handleSceneDelete(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireEditScenes(request, nullptr)) {
        return;
    }
    if (sceneStore == nullptr) {
        request->send(500, "text/plain", "Scenes unavailable");
        return;
    }
    String sceneId;
    if (request->hasParam("id")) {
        sceneId = request->getParam("id")->value();
    } else {
        extractJsonString(body.c_str(), "id", sceneId);
    }
    const SceneWriteResult result = sceneStore->deleteById(sceneId.c_str());
    if (result == SceneWriteOk) {
        request->send(200, "text/plain", "Deleted");
        return;
    }
    sendSceneWriteResult(request, result);
}

void WebConsole::handleSceneViewGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (sceneStore == nullptr || user == nullptr) {
        request->send(500, "text/plain", "Scenes unavailable");
        return;
    }
    String sceneId;
    if (request->hasParam("id")) {
        sceneId = request->getParam("id")->value();
    }
    const SceneRecord *scene = sceneStore->findById(sceneId.c_str());
    if (scene == nullptr) {
        request->send(404, "text/plain", "Scene not found");
        return;
    }
    const char *kindText = scene->kind[0] != '\0' ? scene->kind : "plan";
    int refreshInterval = scene->refreshInterval;
    if (refreshInterval < SCENE_REFRESH_INTERVAL_MIN
        || refreshInterval > SCENE_REFRESH_INTERVAL_MAX) {
        refreshInterval = SCENE_REFRESH_INTERVAL_DEFAULT;
    }
    PsramJsonBuffer json;
    json += "{\"id\":\"";
    appendJsonEscaped(json, scene->id, SCENE_ID_BUF);
    json += "\",\"name\":\"";
    appendJsonEscaped(json, scene->name, SCENE_NAME_MAX);
    json += "\",\"kind\":\"";
    appendJsonEscaped(json, kindText, SCENE_KIND_BUF);
    json += "\",\"cameraId\":\"";
    appendJsonEscaped(json, scene->cameraId, CAMERA_ID_BUF);
    json += "\",\"refreshInterval\":";
    json += String(refreshInterval);
    json += ",\"bakePath\":\"";
    appendJsonEscaped(json, scene->bakePath, SCENE_BAKE_PATH_MAX);
    json += "\",\"pins\":";
    json += scene->pinsJson != nullptr ? scene->pinsJson : "[]";
    json += ",\"zones\":";
    json += scene->zonesJson != nullptr ? scene->zonesJson : "[]";
    json += "}";
    sendJsonDocument(request, std::move(json));
}

void WebConsole::handleSceneBakeGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (sceneStore == nullptr || user == nullptr) {
        request->send(500, "text/plain", "Scenes unavailable");
        return;
    }
    String sceneId;
    if (request->hasParam("id")) {
        sceneId = request->getParam("id")->value();
    }
    const SceneRecord *scene = sceneStore->findById(sceneId.c_str());
    if (scene == nullptr || scene->bakePath[0] == '\0') {
        request->send(404, "text/plain", "Bake not found");
        return;
    }
    // Any signed-in user with console access may load bake for Place/user scene cells.
    if (SceneStore::isCustomKind(scene)) {
        uint8_t *imageBytes = nullptr;
        size_t imageLength = 0;
        const char *contentType = "image/jpeg";
        if (!sceneStore->readBakeImage(sceneId.c_str(), &imageBytes, &imageLength, &contentType)
            || imageBytes == nullptr
            || imageLength == 0) {
            request->send(404, "text/plain", "Bake not found");
            return;
        }
        AsyncWebServerResponse *response = request->beginResponse(
            contentType,
            imageLength,
            [imageBytes, imageLength](uint8_t *buffer, size_t maxLen, size_t index) -> size_t {
                if (index >= imageLength) {
                    free(imageBytes);
                    return 0;
                }
                size_t chunk = imageLength - index;
                if (chunk > maxLen) {
                    chunk = maxLen;
                }
                memcpy(buffer, imageBytes + index, chunk);
                if (index + chunk >= imageLength) {
                    free(imageBytes);
                }
                return chunk;
            }
        );
        response->addHeader("Cache-Control", "no-store");
        request->send(response);
        return;
    }
    if (!LittleFS.exists(scene->bakePath)) {
        request->send(404, "text/plain", "Bake not found");
        return;
    }
    request->send(LittleFS, scene->bakePath, "image/jpeg");
}

void WebConsole::handleSceneBakePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireEditScenes(request, nullptr)) {
        return;
    }
    if (sceneStore == nullptr) {
        request->send(500, "text/plain", "Scenes unavailable");
        return;
    }
    String sceneId;
    if (request->hasParam("id")) {
        sceneId = request->getParam("id")->value();
    }
    const SceneWriteResult result = sceneStore->writeBakeJpeg(
        sceneId.c_str(),
        reinterpret_cast<const uint8_t *>(body.c_str()),
        body.length()
    );
    sendSceneWriteResult(request, result);
}

void WebConsole::handleCameraMediaGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (cameraStore == nullptr || user == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    String cameraId;
    if (request->hasParam("id")) {
        cameraId = request->getParam("id")->value();
    }
    const CameraRecord *camera = cameraStore->findById(cameraId.c_str());
    if (camera == nullptr) {
        request->send(404, "text/plain", "Camera not found");
        return;
    }
    if (!CameraStore::userMayView(camera, user->userName, user->isAdmin || user->editConsoles)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    String json = "{\"id\":\"";
    appendJsonEscaped(json, camera->id, CAMERA_ID_BUF);
    json += "\",\"channels\":[";
    for (int channel = 0; channel < CAMERA_CHANNELS; channel++) {
        if (channel > 0) {
            json += ',';
        }
        json += "{\"snapshotUrl\":\"";
        appendJsonEscaped(json, camera->onvif.channels[channel].snapshotUrl, CAMERA_URL_MAX);
        json += "\",\"liveUrl\":\"";
        appendJsonEscaped(json, camera->onvif.channels[channel].liveUrl, CAMERA_URL_MAX);
        json += "\"}";
    }
    json += "]}";
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleCamerasDiscoverGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    PsramJsonBuffer json;
    json += "{\"discovering\":";
    json += cameraStore->isDiscovering() ? "true" : "false";
    json += ",\"cameras\":";
    PsramJsonBuffer camerasJson = cameraStore->discoveredJson();
    if (!camerasJson.ok()) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    json += camerasJson.length() == 0 ? "[]" : camerasJson.c_str();
    json += "}";
    sendJsonDocument(request, std::move(json));
}

void WebConsole::handleCamerasDiscoverStartPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    String typeText;
    extractJsonString(body.c_str(), "type", typeText);
    if (typeText.length() == 0) {
        typeText = "onvif";
    }
    if (typeText != "onvif") {
        request->send(400, "text/plain", "Unsupported camera type");
        return;
    }
    if (!cameraStore->startDiscovery(CAMERA_TYPE_ONVIF)) {
        request->send(500, "text/plain", "Discover start failed");
        return;
    }
    request->send(200, "text/plain", "Started");
}

void WebConsole::handleCamerasTestPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    String errorText;
    if (!queueCameraHeavyOp(CameraHeavyResolve, body.c_str(), &errorText)) {
        request->send(503, "text/plain", errorText.length() > 0 ? errorText : "Camera operation busy");
        return;
    }
    request->send(200, "application/json", "{\"accepted\":true,\"op\":\"resolve\"}");
}

void WebConsole::handleCamerasTestSnapshotsPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    String errorText;
    if (!queueCameraHeavyOp(CameraHeavyTestSnapshots, body.c_str(), &errorText)) {
        request->send(503, "text/plain", errorText.length() > 0 ? errorText : "Camera operation busy");
        return;
    }
    request->send(200, "application/json", "{\"accepted\":true,\"op\":\"test\"}");
}

void WebConsole::handleCamerasTestStatusGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraHeavyRunning) {
        AsyncWebServerResponse *response = request->beginResponse(
            200,
            "application/json",
            "{\"done\":false,\"running\":true}"
        );
        response->addHeader("Cache-Control", "no-store");
        request->send(response);
        return;
    }
    if (!cameraHeavyDone) {
        AsyncWebServerResponse *response = request->beginResponse(
            200,
            "application/json",
            "{\"done\":false,\"running\":false}"
        );
        response->addHeader("Cache-Control", "no-store");
        request->send(response);
        return;
    }
    char *result = cameraHeavyResult;
    cameraHeavyResult = nullptr;
    cameraHeavyDone = false;
    cameraHeavyOp = CameraHeavyNone;
    const char *payload =
        result != nullptr ? result : "{\"ok\":false,\"error\":\"out of memory\",\"done\":true}";
    // Wrap/ensure done:true for the UI — result JSON already has ok/error/channels.
    PsramJsonBuffer wrapped;
    wrapped += "{\"done\":true,\"result\":";
    wrapped += payload;
    wrapped += "}";
    sendJsonDocument(request, std::move(wrapped));
    if (result != nullptr) {
        free(result);
    }
}

void WebConsole::handleCamerasDiscoverStopPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    cameraStore->stopDiscovery();
    request->send(200, "text/plain", "Stopped");
}

void WebConsole::handleCamerasDiscoverClearPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (cameraStore == nullptr) {
        request->send(500, "text/plain", "Cameras unavailable");
        return;
    }
    cameraStore->clearDiscoveryResults();
    request->send(200, "text/plain", "Cleared");
}

void WebConsole::handleUsersDelete(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *actor = nullptr;
    if (!requireEditUsers(request, &actor)) {
        return;
    }
    String userName;
    extractJsonString(body.c_str(), "userName", userName);
    const UserWriteResult result = userStore->deleteUser(actor, userName.c_str());
    if (result == UserWriteOk) {
        broadcastConsolesReload();
        request->send(200, "text/plain", "Deleted");
        return;
    }
    sendUserWriteResult(request, result);
}

void WebConsole::handleWifiGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    GlobalSettings *settings = settingsManager->getSettings();
    String json = "{";
    json += "\"bssid\":\"";
    appendJsonEscaped(json, settings->wifi.bssid, sizeof(settings->wifi.bssid));
    json += "\",\"password\":\"";
    appendJsonEscaped(json, settings->wifi.password, sizeof(settings->wifi.password));
    json += "\",\"deviceName\":\"";
    appendJsonEscaped(json, settings->wifi.deviceName, sizeof(settings->wifi.deviceName));
    json += "\",\"apIp\":\"";
    appendJsonEscaped(json, settings->wifi.apIp, sizeof(settings->wifi.apIp));
    json += "\",\"mode\":\"";
    json += settings->wifi.mode == WifiSettingsModeSta ? "STA" : "AP";
    json += "\",\"otgEnabled\":";
    json += settings->wifi.otgEnabled ? "true" : "false";
    json += "}";
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleWifiPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    String bssid;
    String password;
    String deviceName;
    String apIpText;
    String modeText;
    bool otgEnabled = false;
    bool haveBssid = extractJsonString(body.c_str(), "bssid", bssid);
    if (!haveBssid) {
        haveBssid = extractJsonString(body.c_str(), "bsid", bssid);
    }
    const bool havePassword = extractJsonString(body.c_str(), "password", password);
    const bool haveDeviceName = extractJsonString(body.c_str(), "deviceName", deviceName);
    const bool haveApIp = extractJsonString(body.c_str(), "apIp", apIpText);
    const bool haveMode = extractJsonString(body.c_str(), "mode", modeText);
    extractJsonBool(body.c_str(), "otgEnabled", otgEnabled);
    if (!haveBssid || !havePassword || !haveDeviceName || !haveMode) {
        request->send(400, "text/plain", "Need bssid, password, deviceName, mode");
        return;
    }
    if (!haveApIp || apIpText.length() == 0) {
        apIpText = WIFI_DEFAULT_AP_IP;
    }
    IPAddress apIp;
    if (!apIp.fromString(apIpText)) {
        request->send(400, "text/plain", "apIp must be a dotted IPv4 address");
        return;
    }
    modeText.toUpperCase();
    if (modeText != "AP" && modeText != "STA") {
        request->send(400, "text/plain", "mode must be AP or STA");
        return;
    }
    if (password.length() == 0) {
        password = WIFI_DEFAULT_PASSWORD;
    }

    GlobalSettings *settings = settingsManager->getSettings();
    if (bssid.length() == 0) {
        bssid = WIFI_DEFAULT_BSSID;
    }
    strncpy(settings->wifi.bssid, bssid.c_str(), sizeof(settings->wifi.bssid) - 1);
    settings->wifi.bssid[sizeof(settings->wifi.bssid) - 1] = '\0';
    strncpy(settings->wifi.password, password.c_str(), sizeof(settings->wifi.password) - 1);
    settings->wifi.password[sizeof(settings->wifi.password) - 1] = '\0';
    strncpy(settings->wifi.deviceName, deviceName.c_str(), sizeof(settings->wifi.deviceName) - 1);
    settings->wifi.deviceName[sizeof(settings->wifi.deviceName) - 1] = '\0';
    strncpy(settings->wifi.apIp, apIp.toString().c_str(), sizeof(settings->wifi.apIp) - 1);
    settings->wifi.apIp[sizeof(settings->wifi.apIp) - 1] = '\0';
    settings->wifi.mode = modeText == "STA" ? WifiSettingsModeSta : WifiSettingsModeAp;
    settings->wifi.otgEnabled = otgEnabled;
    settingsManager->saveMain(true);
    request->send(200, "text/plain", "Saved. Device will restart to apply Wi-Fi.");
}

void WebConsole::handleMqttGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    String json = "{";
    appendMqttSettingsJson(json);
    json += "}";
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleMqttPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    String errorText;
    if (!applyMqttJson(body.c_str(), &errorText)) {
        request->send(400, "text/plain", errorText.length() > 0 ? errorText : "Need mqtt settings");
        return;
    }
    settingsManager->saveMain(false);
    if (reloadMqttRuntime != nullptr) {
        reloadMqttRuntime();
    }
    request->send(200, "text/plain", "Saved. MQTT settings applied.");
}

void WebConsole::handleEmailGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    String json = "{";
    appendEmailSettingsJson(json);
    json += "}";
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleEmailPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    String errorText;
    if (!applyEmailJson(body.c_str(), &errorText)) {
        request->send(400, "text/plain", errorText.length() > 0 ? errorText : "Need email settings");
        return;
    }
    settingsManager->saveMain(false);
    if (onEmailSaved != nullptr) {
        onEmailSaved();
    }
    request->send(200, "text/plain", "Saved. E-mail settings applied.");
}

void WebConsole::appendRequestBody(
    AsyncWebServerRequest *request,
    uint8_t *data,
    size_t len,
    size_t index,
    size_t total,
    size_t maxBytes
) {
    if (request == nullptr) {
        return;
    }
    if (index == 0) {
        discardRequestBody(request);
        HttpRequestBody *collector = new HttpRequestBody();
        collector->maxBytes = maxBytes;
        if (total > maxBytes) {
            collector->overflow = true;
        } else if (total > 0 && !collector->text.reserve(total + 1)) {
            collector->allocFailed = true;
        }
        request->_tempObject = collector;
    }
    HttpRequestBody *collector = static_cast<HttpRequestBody *>(request->_tempObject);
    if (collector == nullptr || collector->overflow || collector->allocFailed || data == nullptr || len == 0) {
        return;
    }
    if (collector->text.length() + len > collector->maxBytes) {
        collector->overflow = true;
        collector->text = PsramJsonBuffer();
        collector->text.requireExternalMemory();
        return;
    }
    if (!collector->text.appendBytes(data, len)) {
        collector->allocFailed = true;
        collector->text = PsramJsonBuffer();
        collector->text.requireExternalMemory();
    }
}

void WebConsole::discardRequestBody(AsyncWebServerRequest *request) {
    if (request == nullptr || request->_tempObject == nullptr) {
        return;
    }
    delete static_cast<HttpRequestBody *>(request->_tempObject);
    request->_tempObject = nullptr;
}

bool WebConsole::takeRequestBody(AsyncWebServerRequest *request, PsramJsonBuffer *bodyOut) {
    if (request == nullptr) {
        if (bodyOut != nullptr) {
            bodyOut->clear();
        }
        return true;
    }
    HttpRequestBody *collector = static_cast<HttpRequestBody *>(request->_tempObject);
    request->_tempObject = nullptr;
    if (collector == nullptr) {
        if (bodyOut != nullptr) {
            bodyOut->clear();
        }
        return true;
    }
    if (collector->overflow) {
        delete collector;
        request->send(413, "text/plain", "Request body too large");
        return false;
    }
    if (collector->allocFailed || !collector->text.ok()) {
        delete collector;
        request->send(507, "text/plain", "Out of memory");
        return false;
    }
    if (bodyOut != nullptr) {
        *bodyOut = std::move(collector->text);
    }
    delete collector;
    return true;
}

void WebConsole::sendJsonDocument(AsyncWebServerRequest *request, PsramJsonBuffer json) {
    if (request == nullptr) {
        return;
    }
    if (!json.ok()) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    const size_t length = json.length();
    char *ownedBytes = json.detach(nullptr);
    if (ownedBytes == nullptr) {
        AsyncWebServerResponse *empty = request->beginResponse(200, "application/json", "");
        if (empty != nullptr) {
            empty->addHeader("Cache-Control", "no-store");
            request->send(empty);
            return;
        }
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    std::shared_ptr<OwnedJsonBytes> payload = std::make_shared<OwnedJsonBytes>();
    payload->bytes = ownedBytes;
    payload->length = length;
    AsyncWebServerResponse *response = request->beginResponse(
        "application/json",
        length,
        [payload](uint8_t *buffer, size_t maxLen, size_t index) -> size_t {
            if (payload->bytes == nullptr || index >= payload->length) {
                return 0;
            }
            size_t chunk = payload->length - index;
            if (chunk > maxLen) {
                chunk = maxLen;
            }
            memcpy(buffer, payload->bytes + index, chunk);
            return chunk;
        }
    );
    if (response == nullptr) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleZigbeeGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    GlobalSettings *settings = settingsManager->getSettings();
    String json = "{";
    json += "\"channel\":";
    json += String(settings->zigbee.channel);
    json += ",\"permitJoinOnBootSec\":";
    json += String(settings->zigbee.permitJoinOnBootSec);
    json += "}";
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleZigbeePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    int channel = DEFAULT_ZIGBEE_CHANNEL;
    int permitJoinOnBootSec = DEFAULT_PERMIT_JOIN_SEC;
    if (!extractJsonInt(body.c_str(), "channel", channel)
        || !extractJsonInt(body.c_str(), "permitJoinOnBootSec", permitJoinOnBootSec)) {
        request->send(400, "text/plain", "Need channel, permitJoinOnBootSec");
        return;
    }
    if (channel < 11 || channel > 26) {
        request->send(400, "text/plain", "channel must be 11-26");
        return;
    }
    if (permitJoinOnBootSec < 0 || permitJoinOnBootSec > 254) {
        request->send(400, "text/plain", "permitJoinOnBootSec must be 0-254");
        return;
    }
    GlobalSettings *settings = settingsManager->getSettings();
    settings->zigbee.channel = (uint8_t)channel;
    settings->zigbee.permitJoinOnBootSec = (uint8_t)permitJoinOnBootSec;
    settingsManager->saveMain(false);
    if (applyZigbeeRuntime != nullptr) {
        applyZigbeeRuntime();
    }
    request->send(200, "text/plain", "Saved. ZigBee settings applied.");
}

void WebConsole::setDeviceOnlineHandler(WebConsole::DeviceOnlineFn handler) {
    isDeviceOnline = handler;
}

void WebConsole::setDeviceRssiHandler(WebConsole::DeviceRssiFn handler) {
    lastDeviceRssi = handler;
}

void WebConsole::setGatewayStatusHandler(WebConsole::GatewayStatusFn handler) {
    gatewayStatusJson = handler;
}

void WebConsole::setDeviceTelemetryHandler(WebConsole::DeviceTelemetryFn handler) {
    appendDeviceTelemetry = handler;
}

void WebConsole::setDeviceCommandHandler(WebConsole::DeviceCommandFn handler) {
    applyDeviceCommand = handler;
}

void WebConsole::setDevicesRestoredHandler(WebConsole::DevicesRestoredFn handler) {
    applyDevicesRestored = handler;
}

void WebConsole::setUsersRestoredHandler(WebConsole::UsersRestoredFn handler) {
    applyUsersRestored = handler;
}

void WebConsole::setMqttReloadHandler(WebConsole::VoidApplyFn handler) {
    reloadMqttRuntime = handler;
}

void WebConsole::setZigbeeApplyHandler(WebConsole::VoidApplyFn handler) {
    applyZigbeeRuntime = handler;
}

void WebConsole::setEmailSavedHandler(WebConsole::VoidApplyFn handler) {
    onEmailSaved = handler;
}

void WebConsole::setActionRunner(WebConsole::ActionRunnerFn handler) {
    runConsoleAction = handler;
}

void WebConsole::setDevicesFileHandler(WebConsole::DevicesFileFn handler) {
    devicesFileJson = handler;
}

#if defined(BOARD_ROLE_HOST)
void WebConsole::setHistoryStore(HistoryStore *store) {
    historyStore = store;
}

void WebConsole::setSdCardStorage(SdCardStorage *storage) {
    sdCardStorage = storage;
}

void WebConsole::setRouterInterconnect(RouterInterconnect *interconnect) {
    routerInterconnect = interconnect;
}

void WebConsole::handleInterconnectGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (routerInterconnect == nullptr || routerInterconnect->store() == nullptr) {
        request->send(503, "text/plain", "Interconnect unavailable");
        return;
    }
    if (settingsManager != nullptr) {
        routerInterconnect->store()->refreshDeviceCounts(settingsManager->deviceMap());
    }
    sendJsonDocument(request, routerInterconnect->statusJson());
}

void WebConsole::handleInterconnectPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (routerInterconnect == nullptr || routerInterconnect->store() == nullptr) {
        request->send(503, "text/plain", "Interconnect unavailable");
        return;
    }
    InterconnectStore *store = routerInterconnect->store();

    String action;
    if (extractJsonString(body.c_str(), "action", action)) {
        if (action == "startPairWait") {
            if (store->settings().role != InterconnectRoleExtender) {
                request->send(400, "text/plain", "Pair wait is Extender-only (Repeater)");
                return;
            }
            if (!routerInterconnect->startPairingWait()) {
                request->send(500, "text/plain", "Failed to start pair wait");
                return;
            }
            request->send(200, "application/json", "{\"ok\":true}");
            return;
        }
        if (action == "cancelPairWait") {
            routerInterconnect->cancelPairingWait();
            request->send(200, "application/json", "{\"ok\":true}");
            return;
        }
        if (action == "pairTo") {
            if (store->settings().role != InterconnectRoleMain) {
                request->send(400, "text/plain", "pairTo is Main-only");
                return;
            }
            String ip;
            int port = INTERCONNECT_PORT_DEFAULT;
            int replaceRouterId = 0;
            extractJsonString(body.c_str(), "ip", ip);
            extractJsonInt(body.c_str(), "port", port);
            extractJsonInt(body.c_str(), "replaceRouterId", replaceRouterId);
            if (port <= 0 || port > 65535) {
                request->send(400, "text/plain", "port invalid");
                return;
            }
            if (replaceRouterId > 0) {
                if (!routerInterconnect->startPairReplace(
                        ip.length() > 0 ? ip.c_str() : nullptr,
                        (uint16_t)port,
                        (uint32_t)replaceRouterId
                    )) {
                    request->send(503, "text/plain", "Replace pair busy or rejected");
                    return;
                }
                request->send(
                    200,
                    "application/json",
                    ip.length() > 0 ? "{\"ok\":true,\"queued\":true}" : "{\"ok\":true,\"scanning\":true}"
                );
                return;
            }
            if (ip.length() == 0) {
                if (!routerInterconnect->startSubnetScan((uint16_t)port)) {
                    request->send(503, "text/plain", "Scan could not start");
                    return;
                }
                request->send(200, "application/json", "{\"ok\":true,\"scanning\":true}");
                return;
            }
            if (!routerInterconnect->startPairTo(ip.c_str(), (uint16_t)port)) {
                request->send(503, "text/plain", "Pair queue full or rejected");
                return;
            }
            request->send(200, "application/json", "{\"ok\":true,\"queued\":true}");
            return;
        }
        if (action == "cancelScan") {
            routerInterconnect->cancelSubnetScan();
            request->send(200, "application/json", "{\"ok\":true}");
            return;
        }
        if (action == "acceptScanCandidate") {
            if (!routerInterconnect->acceptScanCandidate()) {
                request->send(400, "text/plain", "No scan candidate");
                return;
            }
            request->send(200, "application/json", "{\"ok\":true,\"queued\":true}");
            return;
        }
        if (action == "rejectScanCandidate") {
            routerInterconnect->rejectScanCandidate();
            request->send(200, "application/json", "{\"ok\":true}");
            return;
        }
        if (action == "deletePeer") {
            if (store->settings().role != InterconnectRoleMain) {
                request->send(400, "text/plain", "deletePeer is Main-only");
                return;
            }
            String macText;
            if (!extractJsonString(body.c_str(), "mac", macText) || macText.length() == 0) {
                request->send(400, "text/plain", "Need mac");
                return;
            }
            InterconnectPeer *peer = store->findByMacText(macText.c_str());
            if (peer == nullptr) {
                request->send(404, "text/plain", "Peer not found");
                return;
            }
            if (!store->removePeerByMac(peer->mac)) {
                request->send(500, "text/plain", "Delete failed");
                return;
            }
            notifyInterconnectLiveChanged();
            request->send(200, "application/json", "{\"ok\":true}");
            return;
        }
        if (action == "setPeerLogTraffic") {
            if (store->settings().role != InterconnectRoleMain) {
                request->send(400, "text/plain", "setPeerLogTraffic is Main-only");
                return;
            }
            String macText;
            if (!extractJsonString(body.c_str(), "mac", macText) || macText.length() == 0) {
                request->send(400, "text/plain", "Need mac");
                return;
            }
            uint8_t mac[6];
            if (!InterconnectStore::parseMacText(macText.c_str(), mac)) {
                request->send(400, "text/plain", "Bad mac");
                return;
            }
            bool enabled = false;
            if (!extractJsonBool(body.c_str(), "enabled", enabled)) {
                request->send(400, "text/plain", "Need enabled boolean");
                return;
            }
            InterconnectPeer *peer = store->findByMac(mac);
            if (peer == nullptr) {
                request->send(404, "text/plain", "Peer not found");
                return;
            }
            peer->logTraffic = enabled;
            store->requestPersist();
            if (routerInterconnect != nullptr) {
                routerInterconnect->pushSharedVariablesToPeer(peer->mac);
            }
            notifyInterconnectLiveChanged();
            char macNorm[18];
            snprintf(
                macNorm,
                sizeof(macNorm),
                "%02x:%02x:%02x:%02x:%02x:%02x",
                peer->mac[0],
                peer->mac[1],
                peer->mac[2],
                peer->mac[3],
                peer->mac[4],
                peer->mac[5]
            );
            char response[96];
            snprintf(
                response,
                sizeof(response),
                "{\"ok\":true,\"mac\":\"%s\",\"logTraffic\":%s}",
                macNorm,
                enabled ? "true" : "false"
            );
            request->send(200, "application/json", response);
            return;
        }
        if (action == "rePair") {
            if (store->settings().role != InterconnectRoleMain) {
                request->send(400, "text/plain", "rePair is Main-only");
                return;
            }
            String macText;
            if (!extractJsonString(body.c_str(), "mac", macText) || macText.length() == 0) {
                request->send(400, "text/plain", "Need mac");
                return;
            }
            uint8_t mac[6];
            if (!InterconnectStore::parseMacText(macText.c_str(), mac)) {
                request->send(400, "text/plain", "Bad mac");
                return;
            }
            InterconnectPeer *peer = store->findByMac(mac);
            if (peer == nullptr) {
                request->send(404, "text/plain", "Peer not found");
                return;
            }
            if (!routerInterconnect->startRePair(mac)) {
                request->send(503, "text/plain", "Re-pair busy or rejected");
                return;
            }
            request->send(200, "application/json", "{\"ok\":true,\"queued\":true}");
            return;
        }
        if (action == "rePairWithNew") {
            if (store->settings().role != InterconnectRoleMain) {
                request->send(400, "text/plain", "rePairWithNew is Main-only");
                return;
            }
            String macText;
            if (!extractJsonString(body.c_str(), "mac", macText) || macText.length() == 0) {
                request->send(400, "text/plain", "Need mac");
                return;
            }
            InterconnectPeer *peer = store->findByMacText(macText.c_str());
            if (peer == nullptr) {
                request->send(404, "text/plain", "Peer not found");
                return;
            }
            String ip;
            int port = store->settings().port;
            extractJsonString(body.c_str(), "ip", ip);
            extractJsonInt(body.c_str(), "port", port);
            if (port <= 0 || port > 65535) {
                request->send(400, "text/plain", "port invalid");
                return;
            }
            if (!routerInterconnect->startPairReplace(
                    ip.length() > 0 ? ip.c_str() : nullptr,
                    (uint16_t)port,
                    peer->routerId
                )) {
                request->send(503, "text/plain", "Re-pair with new busy or rejected");
                return;
            }
            request->send(
                200,
                "application/json",
                ip.length() > 0 ? "{\"ok\":true,\"queued\":true}" : "{\"ok\":true,\"scanning\":true}"
            );
            return;
        }
        request->send(400, "text/plain", "Unknown action");
        return;
    }

    String routerName;
    String roleText;
    int port = store->settings().port;
    int checkAliveSec = store->settings().checkAliveSec;
    if (!extractJsonString(body.c_str(), "routerName", routerName) || routerName.length() == 0
        || routerName.length() > INTERCONNECT_NAME_MAX) {
        request->send(400, "text/plain", "Need routerName (1-32)");
        return;
    }
    if (!extractJsonString(body.c_str(), "role", roleText)) {
        request->send(400, "text/plain", "Need role");
        return;
    }
    InterconnectRole role = InterconnectRoleMain;
    if (roleText == "Extender" || roleText == "Repeater") {
        role = InterconnectRoleExtender;
    } else if (roleText != "Main") {
        request->send(400, "text/plain", "role must be Main or Extender (Repeater)");
        return;
    }
    if (!extractJsonInt(body.c_str(), "port", port) || port <= 0 || port > 65535) {
        request->send(400, "text/plain", "Need port");
        return;
    }
    if (!extractJsonInt(body.c_str(), "checkAliveSec", checkAliveSec)
        || checkAliveSec < INTERCONNECT_CHECK_ALIVE_MIN_SEC
        || checkAliveSec > INTERCONNECT_CHECK_ALIVE_MAX_SEC) {
        request->send(400, "text/plain", "checkAliveSec out of range");
        return;
    }

    const bool roleChanged = role != store->settings().role;
    const uint16_t previousPort = store->settings().port;
    if (roleChanged) {
        store->clearPeers();
        routerInterconnect->cancelPairingWait();
    }
    if (!store->setLocalIdentity(routerName.c_str(), role, (uint16_t)port, (uint16_t)checkAliveSec)) {
        request->send(400, "text/plain", "Invalid interconnect settings");
        return;
    }
    if ((uint16_t)port != previousPort) {
        routerInterconnect->begin();
    }
    if (role == InterconnectRoleMain) {
        routerInterconnect->pushSharedVariablesToAllPeers();
    }
    notifyInterconnectLiveChanged();
    if (roleChanged) {
        settingsManager->requestRestart();
        request->send(200, "text/plain", "Saved. Device will restart to apply router role.");
        return;
    }
    request->send(200, "text/plain", "Saved");
}

void WebConsole::handleInterconnectExportGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (routerInterconnect == nullptr || routerInterconnect->store() == nullptr) {
        request->send(503, "text/plain", "Interconnect unavailable");
        return;
    }
    if (routerInterconnect->store()->settings().role == InterconnectRoleExtender) {
        request->send(403, "text/plain", "Interconnect export is Main-only");
        return;
    }
    sendJsonDocument(request, routerInterconnect->store()->exportJson());
}

void WebConsole::handleInterconnectImportPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    if (routerInterconnect == nullptr || routerInterconnect->store() == nullptr) {
        request->send(503, "text/plain", "Interconnect unavailable");
        return;
    }
    if (routerInterconnect->store()->settings().role == InterconnectRoleExtender) {
        request->send(403, "text/plain", "Interconnect import is Main-only");
        return;
    }
    if (!routerInterconnect->store()->importJson(body.c_str(), false)) {
        request->send(400, "text/plain", "Invalid interconnect import");
        return;
    }
    routerInterconnect->begin();
    request->send(200, "text/plain", "Imported");
}
#endif

void WebConsole::setHardwareApplyHandler(WebConsole::HardwareApplyFn handler) {
    applyHardware = handler;
}

void WebConsole::handleHardwareGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    const uint32_t speedHz = settingsManager->spiSpeedHz();
    const uint32_t rfUpdateSpeedHz = settingsManager->rfUpdateSpiSpeedHz();
    const uint8_t bluePercent = settingsManager->blueLedBrightness();
    const uint8_t greenPercent = settingsManager->greenLedBrightness();
    LOGGER.info(
        "Hardware GET spiSpeedHz=" + String((unsigned long)speedHz)
        + " rfUpdateSpiSpeedHz=" + String((unsigned long)rfUpdateSpeedHz)
        + " blue=" + String(bluePercent) + " green=" + String(greenPercent)
    );
    String json = "{\"spiSpeedHz\":";
    json += String((unsigned long)speedHz);
    json += ",\"rfUpdateSpiSpeedHz\":";
    json += String((unsigned long)rfUpdateSpeedHz);
    json += ",\"blueLedBrightness\":";
    json += String(bluePercent);
    json += ",\"greenLedBrightness\":";
    json += String(greenPercent);
    json += ",\"historyMaxStoreDays\":";
    json += String((unsigned)settingsManager->historyMaxStoreDays());
    json += ",\"historySweepIntervalMin\":";
    json += String((unsigned)settingsManager->historySweepIntervalMin());
    json += ",\"historyMaxSizeKiB\":";
    json += String((unsigned)settingsManager->historyMaxSizeKiB());
    json += ",\"historyMaxSizeKiBMax\":";
    json += String((unsigned)HISTORY_MAX_SIZE_KIB_MAX);
    json += ",\"historyEntrySize\":";
    json += String((unsigned)settingsManager->historyEntrySize());
#if defined(BOARD_HOST_P4)
    json += ",\"historySdBackupIntervalMin\":";
    json += String((unsigned)settingsManager->historySdBackupIntervalMin());
#else
    json += ",\"historyPersistFlash\":";
    json += settingsManager->historyPersistFlash() ? "true" : "false";
    json += ",\"historyFlashBackupIntervalMin\":";
    json += String((unsigned)settingsManager->historyFlashBackupIntervalMin());
#endif
    json += ",\"sdCardUsable\":";
#if defined(BOARD_ROLE_HOST)
    json += (sdCardStorage != nullptr && sdCardStorage->usable()) ? "true" : "false";
#else
    json += "false";
#endif
    json += ",\"lowMemoryThresholdKb\":";
    json += String((unsigned)settingsManager->lowMemoryThresholdKb());
    json += ",\"timeZoneUtcOffsetMin\":";
    json += String((int)settingsManager->timeZoneUtcOffsetMin());
    json += ",\"bornIntervalMin\":";
    json += String((unsigned)settingsManager->getSettings()->mqtt.bornIntervalMin);
    json += "}";
    request->send(200, "application/json", json);
}

static int clampSignedToRange(int value, int minValue, int maxValue) {
    if (value < minValue) {
        return minValue;
    }
    if (value > maxValue) {
        return maxValue;
    }
    return value;
}

static void logHardwareFieldClamp(const char *fieldName, int before, int after) {
    if (before == after) {
        return;
    }
    LOGGER.info(
        String("Hardware clamp ") + fieldName + " " + String(before) + " -> " + String(after)
    );
}

static int nearestHistoryEntrySize(int value) {
    static const int kAllowed[] = {128, 256, 384, 512, 768, 1024, 1536, 2048};
    int best = kAllowed[0];
    int bestDistance = value - best;
    if (bestDistance < 0) {
        bestDistance = -bestDistance;
    }
    int nearestCount = 1;
    for (size_t index = 1; index < sizeof(kAllowed) / sizeof(kAllowed[0]); index++) {
        int distance = value - kAllowed[index];
        if (distance < 0) {
            distance = -distance;
        }
        if (distance < bestDistance) {
            best = kAllowed[index];
            bestDistance = distance;
            nearestCount = 1;
        } else if (distance == bestDistance) {
            nearestCount++;
        }
    }
    if (nearestCount > 1) {
        return DEFAULT_HISTORY_ENTRY_SIZE;
    }
    return best;
}

static bool jsonObjectHasKey(const char *json, const char *key) {
    if (json == nullptr || key == nullptr) {
        return false;
    }
    const String pattern = String("\"") + key + "\"";
    return strstr(json, pattern.c_str()) != nullptr;
}

void WebConsole::handleHardwarePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    int spiSpeedHz = DEFAULT_SPI_SPEED_HZ;
    int rfUpdateSpiSpeedHz = DEFAULT_RF_UPDATE_SPI_SPEED_HZ;
    int blueLedBrightness = DEFAULT_LED_BRIGHTNESS_PERCENT;
    int greenLedBrightness = DEFAULT_LED_BRIGHTNESS_PERCENT;
    if (!extractJsonInt(body.c_str(), "spiSpeedHz", spiSpeedHz)
        || !extractJsonInt(body.c_str(), "blueLedBrightness", blueLedBrightness)
        || !extractJsonInt(body.c_str(), "greenLedBrightness", greenLedBrightness)) {
        request->send(400, "text/plain", "Need spiSpeedHz, blueLedBrightness, greenLedBrightness");
        return;
    }
    extractJsonInt(body.c_str(), "rfUpdateSpiSpeedHz", rfUpdateSpiSpeedHz);
    const uint32_t clamped = SettingsManager::clampSpiSpeedHz((uint32_t)spiSpeedHz);
    if (clamped != (uint32_t)spiSpeedHz) {
        request->send(400, "text/plain", "spiSpeedHz must be 100000-40000000");
        return;
    }
    const uint32_t rfUpdateClamped =
        SettingsManager::clampRfUpdateSpiSpeedHz((uint32_t)rfUpdateSpiSpeedHz);
    if (rfUpdateClamped != (uint32_t)rfUpdateSpiSpeedHz) {
        request->send(400, "text/plain", "rfUpdateSpiSpeedHz must be 100k/200k/500k/1M/2M");
        return;
    }
    if (blueLedBrightness < LED_BRIGHTNESS_PERCENT_MIN || blueLedBrightness > LED_BRIGHTNESS_PERCENT_MAX
        || greenLedBrightness < LED_BRIGHTNESS_PERCENT_MIN || greenLedBrightness > LED_BRIGHTNESS_PERCENT_MAX) {
        request->send(400, "text/plain", "LED brightness must be 1-100");
        return;
    }
    const uint8_t bluePercent = (uint8_t)blueLedBrightness;
    const uint8_t greenPercent = (uint8_t)greenLedBrightness;
    int historyMaxStoreDays = settingsManager->historyMaxStoreDays();
    int historySweepIntervalMin = settingsManager->historySweepIntervalMin();
    int historyMaxSizeKiB = settingsManager->historyMaxSizeKiB();
    int historyEntrySize = settingsManager->historyEntrySize();
    int historySdBackupIntervalMin = settingsManager->historySdBackupIntervalMin();
    int lowMemoryThresholdKb = settingsManager->lowMemoryThresholdKb();
    const bool haveHistoryDays = extractJsonInt(body.c_str(), "historyMaxStoreDays", historyMaxStoreDays);
    const bool haveHistorySweep =
        extractJsonInt(body.c_str(), "historySweepIntervalMin", historySweepIntervalMin);
    const bool haveHistorySize = extractJsonInt(body.c_str(), "historyMaxSizeKiB", historyMaxSizeKiB);
    bool haveHistoryEntry = extractJsonInt(body.c_str(), "historyEntrySize", historyEntrySize);
    const bool haveHistorySdBackup =
        extractJsonInt(body.c_str(), "historySdBackupIntervalMin", historySdBackupIntervalMin);
    bool historyPersistFlash = settingsManager->historyPersistFlash();
    int historyFlashBackupIntervalMin = settingsManager->historyFlashBackupIntervalMin();
    const bool haveHistoryPersistFlash =
        extractJsonBool(body.c_str(), "historyPersistFlash", historyPersistFlash);
    const bool haveHistoryFlashBackup =
        extractJsonInt(body.c_str(), "historyFlashBackupIntervalMin", historyFlashBackupIntervalMin);
    const bool haveLowMemoryThreshold =
        extractJsonInt(body.c_str(), "lowMemoryThresholdKb", lowMemoryThresholdKb);
    int timeZoneUtcOffsetMin = settingsManager->timeZoneUtcOffsetMin();
#if defined(BOARD_ROLE_HOST)
    const bool isExtenderRole = routerInterconnect != nullptr
        && routerInterconnect->store() != nullptr
        && routerInterconnect->store()->settings().role == InterconnectRoleExtender;
#else
    const bool isExtenderRole = false;
#endif
    const bool haveTimeZoneUtcOffsetMin = !isExtenderRole
        && extractJsonInt(body.c_str(), "timeZoneUtcOffsetMin", timeZoneUtcOffsetMin);
    if (haveHistoryDays) {
        const int clampedDays = clampSignedToRange(
            historyMaxStoreDays,
            HISTORY_MAX_STORE_DAYS_MIN,
            HISTORY_MAX_STORE_DAYS_MAX
        );
        logHardwareFieldClamp("historyMaxStoreDays", historyMaxStoreDays, clampedDays);
        historyMaxStoreDays = clampedDays;
    }
    if (haveHistorySweep) {
        const int clampedSweep = clampSignedToRange(
            historySweepIntervalMin,
            HISTORY_SWEEP_INTERVAL_MIN_MIN,
            HISTORY_SWEEP_INTERVAL_MIN_MAX
        );
        logHardwareFieldClamp("historySweepIntervalMin", historySweepIntervalMin, clampedSweep);
        historySweepIntervalMin = clampedSweep;
    }
    if (haveHistorySize) {
        const int clampedSize = clampSignedToRange(
            historyMaxSizeKiB,
            (int)HISTORY_MAX_SIZE_KIB_MIN,
            (int)HISTORY_MAX_SIZE_KIB_MAX
        );
        logHardwareFieldClamp("historyMaxSizeKiB", historyMaxSizeKiB, clampedSize);
        historyMaxSizeKiB = clampedSize;
    }
    if (haveHistoryEntry) {
        const int snappedEntry = nearestHistoryEntrySize(historyEntrySize);
        logHardwareFieldClamp("historyEntrySize", historyEntrySize, snappedEntry);
        historyEntrySize = snappedEntry;
    } else if (jsonObjectHasKey(body.c_str(), "historyEntrySize")) {
        LOGGER.info("Hardware clamp historyEntrySize non-numeric -> 1024");
        historyEntrySize = DEFAULT_HISTORY_ENTRY_SIZE;
        haveHistoryEntry = true;
    }
    if (haveHistorySdBackup) {
        const int clampedSd = clampSignedToRange(
            historySdBackupIntervalMin,
            HISTORY_SD_BACKUP_INTERVAL_MIN_MIN,
            HISTORY_SD_BACKUP_INTERVAL_MIN_MAX
        );
        logHardwareFieldClamp(
            "historySdBackupIntervalMin",
            historySdBackupIntervalMin,
            clampedSd
        );
        historySdBackupIntervalMin = clampedSd;
    }
    if (haveHistoryFlashBackup) {
        const int clampedFlash = clampSignedToRange(
            historyFlashBackupIntervalMin,
            HISTORY_FLASH_BACKUP_INTERVAL_MIN_MIN,
            HISTORY_FLASH_BACKUP_INTERVAL_MIN_MAX
        );
        logHardwareFieldClamp(
            "historyFlashBackupIntervalMin",
            historyFlashBackupIntervalMin,
            clampedFlash
        );
        historyFlashBackupIntervalMin = clampedFlash;
    }
    if (haveLowMemoryThreshold
        && (lowMemoryThresholdKb < LOW_MEMORY_THRESHOLD_KB_MIN
            || lowMemoryThresholdKb > LOW_MEMORY_THRESHOLD_KB_MAX)) {
        request->send(400, "text/plain", "lowMemoryThresholdKb must be 10-32");
        return;
    }
    settingsManager->setSpiSpeedHz(clamped);
    settingsManager->setRfUpdateSpiSpeedHz(rfUpdateClamped);
    settingsManager->setLedBrightness(bluePercent, greenPercent);
    if (haveHistoryDays) {
        settingsManager->setHistoryMaxStoreDays((uint8_t)historyMaxStoreDays);
    }
    if (haveHistorySweep) {
        settingsManager->setHistorySweepIntervalMin((uint8_t)historySweepIntervalMin);
    }
    if (haveHistorySize) {
        settingsManager->setHistoryMaxSizeKiB((uint16_t)historyMaxSizeKiB);
    }
    if (haveHistoryEntry) {
        settingsManager->setHistoryEntrySize((uint16_t)historyEntrySize);
    }
    if (haveHistorySdBackup) {
        settingsManager->setHistorySdBackupIntervalMin((uint16_t)historySdBackupIntervalMin);
    }
#if !defined(BOARD_HOST_P4)
    if (haveHistorySize && historyMaxSizeKiB > (int)HISTORY_FLASH_PERSIST_MAX_KIB) {
        historyPersistFlash = false;
    }
#if defined(BOARD_ROLE_HOST)
    if (sdCardStorage != nullptr && sdCardStorage->usable()) {
        historyPersistFlash = false;
    }
#endif
    if (haveHistoryPersistFlash || haveHistorySize) {
        settingsManager->setHistoryPersistFlash(historyPersistFlash);
    }
    if (haveHistoryFlashBackup) {
        settingsManager->setHistoryFlashBackupIntervalMin((uint16_t)historyFlashBackupIntervalMin);
    }
#else
    (void)historyPersistFlash;
    (void)haveHistoryPersistFlash;
#if defined(BOARD_ROLE_HOST)
    if (sdCardStorage != nullptr && sdCardStorage->usable()) {
        settingsManager->setHistoryPersistFlash(false);
    }
#endif
#endif
    if (haveLowMemoryThreshold) {
        settingsManager->setLowMemoryThresholdKb((uint16_t)lowMemoryThresholdKb);
    }
    if (haveTimeZoneUtcOffsetMin) {
        const int16_t clampedTimeZone =
            SettingsManager::clampTimeZoneUtcOffsetMin(timeZoneUtcOffsetMin);
        logHardwareFieldClamp("timeZoneUtcOffsetMin", timeZoneUtcOffsetMin, (int)clampedTimeZone);
        settingsManager->setTimeZoneUtcOffsetMin(clampedTimeZone);
        configTime((long)clampedTimeZone * 60L, 0, "pool.ntp.org", "time.nist.gov");
    }
    int bornIntervalMin = settingsManager->getSettings()->mqtt.bornIntervalMin;
    if (extractJsonInt(body.c_str(), "bornIntervalMin", bornIntervalMin)) {
        const int clampedBorn = clampBornIntervalMin(bornIntervalMin);
        logHardwareFieldClamp("bornIntervalMin", bornIntervalMin, clampedBorn);
        settingsManager->getSettings()->mqtt.bornIntervalMin = (uint8_t)clampedBorn;
    }
    settingsManager->saveMain(false);
    if (applyHardware != nullptr) {
        applyHardware(clamped, bluePercent, greenPercent);
    }
#if defined(BOARD_ROLE_HOST)
    if (historyStore != nullptr) {
        historyStore->setRetention(
            settingsManager->historyMaxStoreDays(),
            settingsManager->historySweepIntervalMin()
        );
        historyStore->setSdBackupIntervalMin(settingsManager->historySdBackupIntervalMin());
        historyStore->setFlashPersist(
            settingsManager->historyPersistFlash(),
            settingsManager->historyFlashBackupIntervalMin()
        );
    }
#endif
#if defined(BOARD_ROLE_HOST)
    if (haveTimeZoneUtcOffsetMin
        && routerInterconnect != nullptr
        && routerInterconnect->store() != nullptr
        && routerInterconnect->store()->settings().role == InterconnectRoleMain) {
        routerInterconnect->pushSharedVariablesToAllPeers();
    }
#endif
    request->send(200, "text/plain", "Saved. Hardware settings are active now.");
}

#if defined(BOARD_ROLE_HOST)
void WebConsole::handleHistoryGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (historyStore == nullptr || !historyStore->available()) {
        request->send(503, "text/plain", "History unavailable");
        return;
    }
    if (!request->hasParam("ieee") || !request->hasParam("kind")) {
        request->send(400, "text/plain", "Need ieee and kind");
        return;
    }
    const String ieeeText = request->getParam("ieee")->value();
    uint8_t ieee[8];
    if (settingsManager == nullptr || settingsManager->deviceMap() == nullptr
        || !settingsManager->deviceMap()->parseIeee(ieeeText.c_str(), ieee)) {
        request->send(400, "text/plain", "Bad ieee");
        return;
    }
    HistorySeriesKey key{};
    memcpy(key.ieee, ieee, 8);
    const String kindText = request->getParam("kind")->value();
    if (kindText == "main") {
        key.kind = HistorySeriesMainState;
        int channel = 1;
        if (request->hasParam("channel")) {
            channel = request->getParam("channel")->value().toInt();
        }
        if (channel < 1) {
            channel = 1;
        }
        key.channel = (uint8_t)channel;
    } else if (kindText == "reportable") {
        key.kind = HistorySeriesReportable;
        if (!request->hasParam("cluster") || !request->hasParam("attribute")) {
            request->send(400, "text/plain", "Need cluster and attribute");
            return;
        }
        int channel = 1;
        if (request->hasParam("channel")) {
            channel = request->getParam("channel")->value().toInt();
        }
        if (channel < 1) {
            channel = 1;
        }
        if (channel > 255) {
            channel = 255;
        }
        key.channel = (uint8_t)channel;
        key.cluster = (uint16_t)strtoul(request->getParam("cluster")->value().c_str(), nullptr, 0);
        key.attribute = (uint16_t)strtoul(request->getParam("attribute")->value().c_str(), nullptr, 0);
    } else {
        request->send(400, "text/plain", "kind must be main or reportable");
        return;
    }
    const time_t nowUnix = time(nullptr);
    uint32_t toEpoch = HistoryStore::unixToEpoch2010(nowUnix);
    uint32_t fromEpoch = toEpoch > 86400UL ? toEpoch - 86400UL : 0;
    if (request->hasParam("from")) {
        fromEpoch = (uint32_t)strtoul(request->getParam("from")->value().c_str(), nullptr, 10);
    }
    if (request->hasParam("to")) {
        toEpoch = (uint32_t)strtoul(request->getParam("to")->value().c_str(), nullptr, 10);
    }
    // Keep tiny on the AsyncTCP task: heap samples + bounded JSON.
    uint16_t maxPoints = 256;
    if (request->hasParam("maxPoints")) {
        const int parsedMax = request->getParam("maxPoints")->value().toInt();
        if (parsedMax > 0 && parsedMax <= 256) {
            maxPoints = (uint16_t)parsedMax;
        }
    }
    uint8_t beforeCount = 0;
    uint8_t afterCount = 0;
    if (request->hasParam("before")) {
        const int parsedBefore = request->getParam("before")->value().toInt();
        if (parsedBefore > 0) {
            beforeCount = (uint8_t)(parsedBefore > 64 ? 64 : parsedBefore);
        }
    }
    if (request->hasParam("after")) {
        const int parsedAfter = request->getParam("after")->value().toInt();
        if (parsedAfter > 0) {
            afterCount = (uint8_t)(parsedAfter > 64 ? 64 : parsedAfter);
        }
    }
    bool hasBinaryThreshold = false;
    float binaryThreshold = 0.0f;
    if (request->hasParam("binaryThreshold")) {
        const String thresholdText = request->getParam("binaryThreshold")->value();
        const char *start = thresholdText.c_str();
        while (*start == ' ' || *start == '\t') {
            start++;
        }
        char *endPtr = nullptr;
        const float parsedThreshold = strtof(start, &endPtr);
        if (endPtr != start) {
            while (*endPtr == ' ' || *endPtr == '\t') {
                endPtr++;
            }
            if (*endPtr == '\0' && isfinite(parsedThreshold)) {
                hasBinaryThreshold = true;
                binaryThreshold = parsedThreshold;
            }
        }
    }
    HistoryValueType valueType = HistoryValueFloat;
    if (!historyStore->seriesValueType(key, &valueType)) {
        // Unknown series: empty float series keeps chart clients stable.
        valueType = HistoryValueFloat;
    }
    size_t sampleBytes = sizeof(HistoryFloatSample);
    if (valueType == HistoryValueBool) {
        sampleBytes = sizeof(HistoryBoolSample);
    } else if (valueType == HistoryValueInt) {
        sampleBytes = sizeof(HistoryIntSample);
    } else if (valueType == HistoryValueString) {
        sampleBytes = sizeof(HistoryStringSample);
    }
    void *samples = heap_caps_malloc(
        (size_t)maxPoints * sampleBytes,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (samples == nullptr) {
        samples = malloc((size_t)maxPoints * sampleBytes);
    }
    if (samples == nullptr) {
        request->send(503, "text/plain", "History buffer unavailable");
        return;
    }
    uint16_t sampleCount = 0;
    bool queried = false;
    if (valueType == HistoryValueBool) {
        queried = historyStore->queryBool(
            key,
            fromEpoch,
            toEpoch,
            maxPoints,
            (HistoryBoolSample *)samples,
            &sampleCount,
            beforeCount,
            afterCount
        );
    } else if (valueType == HistoryValueInt) {
        queried = historyStore->queryInt(
            key,
            fromEpoch,
            toEpoch,
            maxPoints,
            (HistoryIntSample *)samples,
            &sampleCount,
            beforeCount,
            afterCount
        );
    } else if (valueType == HistoryValueString) {
        queried = historyStore->queryString(
            key,
            fromEpoch,
            toEpoch,
            maxPoints,
            (HistoryStringSample *)samples,
            &sampleCount,
            beforeCount,
            afterCount
        );
    } else {
        queried = historyStore->queryFloat(
            key,
            fromEpoch,
            toEpoch,
            maxPoints,
            (HistoryFloatSample *)samples,
            &sampleCount,
            beforeCount,
            afterCount
        );
    }
    if (!queried) {
        sampleCount = 0;
    }
    HistoryBinarySummary binarySummary{};
    const bool haveBinarySummary = historyStore->queryBinarySummary(
        key,
        fromEpoch,
        toEpoch,
        hasBinaryThreshold,
        binaryThreshold,
        &binarySummary
    ) && binarySummary.valid;
    String json;
    json.reserve((size_t)sampleCount * 48u + 96u);
    json = "{\"valueType\":\"";
    if (valueType == HistoryValueBool) {
        json += "bool";
    } else if (valueType == HistoryValueInt) {
        json += "int";
    } else if (valueType == HistoryValueString) {
        json += "string";
    } else {
        json += "float";
    }
    json += "\",\"points\":[";
    for (uint16_t index = 0; index < sampleCount; index++) {
        if (index > 0) {
            json += ",";
        }
        json += "{\"t\":";
        if (valueType == HistoryValueBool) {
            const HistoryBoolSample *sample = &((HistoryBoolSample *)samples)[index];
            json += String((unsigned long)sample->epoch2010);
            json += ",\"v\":";
            json += sample->value ? "true" : "false";
        } else if (valueType == HistoryValueInt) {
            const HistoryIntSample *sample = &((HistoryIntSample *)samples)[index];
            json += String((unsigned long)sample->epoch2010);
            json += ",\"v\":";
            json += String((long)sample->value);
        } else if (valueType == HistoryValueString) {
            const HistoryStringSample *sample = &((HistoryStringSample *)samples)[index];
            json += String((unsigned long)sample->epoch2010);
            json += ",\"v\":\"";
            appendJsonEscaped(json, sample->value, sizeof(sample->value));
            json += "\"";
        } else {
            const HistoryFloatSample *sample = &((HistoryFloatSample *)samples)[index];
            json += String((unsigned long)sample->epoch2010);
            json += ",\"v\":";
            char floatText[32];
            snprintf(floatText, sizeof(floatText), "%.6g", (double)sample->value);
            json += floatText;
        }
        json += "}";
    }
    json += "]";
    if (haveBinarySummary) {
        char summaryNumber[32];
        json += ",\"binarySummary\":{\"onSeconds\":";
        snprintf(
            summaryNumber,
            sizeof(summaryNumber),
            "%llu",
            (unsigned long long)binarySummary.onSeconds
        );
        json += summaryNumber;
        json += ",\"offSeconds\":";
        snprintf(
            summaryNumber,
            sizeof(summaryNumber),
            "%llu",
            (unsigned long long)binarySummary.offSeconds
        );
        json += summaryNumber;
        json += "}";
    }
    json += "}";
    free(samples);
    request->send(200, "application/json", json);
}
#endif

void WebConsole::appendMqttSettingsJson(String &json) {
    GlobalSettings *settings = settingsManager->getSettings();
    json += "\"serverType\":\"";
    json += mqttServerTypeName(settings->mqtt.serverType);
    json += "\",\"server\":\"";
    appendJsonEscaped(json, settings->mqtt.server, sizeof(settings->mqtt.server));
    json += "\",\"port\":";
    json += String(settings->mqtt.port);
    json += ",\"username\":\"";
    appendJsonEscaped(json, settings->mqtt.username, sizeof(settings->mqtt.username));
    json += "\",\"password\":\"";
    appendJsonEscaped(json, settings->mqtt.password, sizeof(settings->mqtt.password));
    json += "\",\"baseTopic\":\"";
    appendJsonEscaped(json, settings->mqtt.baseTopic, sizeof(settings->mqtt.baseTopic));
    json += "\",\"reconnectIntervalMs\":";
    json += String((long)settings->mqtt.reconnectIntervalMs);
    json += ",\"clientTimeoutMs\":";
    json += String(settings->mqtt.clientTimeoutMs);
    json += ",\"serverBornTopic\":\"";
    appendJsonEscaped(json, settings->mqtt.serverBornTopic, sizeof(settings->mqtt.serverBornTopic));
    json += "\",\"bornIntervalMin\":";
    json += String(settings->mqtt.bornIntervalMin);
}

void WebConsole::appendEmailSettingsJson(String &json, bool exportWithEmptyPassword) {
    GlobalSettings *settings = settingsManager->getSettings();
    json += "\"host\":\"";
    appendJsonEscaped(json, settings->email.host, sizeof(settings->email.host));
    json += "\",\"port\":";
    json += String(settings->email.port);
    json += ",\"encryption\":\"";
    json += emailEncryptionModeName(settings->email.encryption);
    json += "\",\"authEnabled\":";
    json += settings->email.authEnabled ? "true" : "false";
    json += ",\"username\":\"";
    appendJsonEscaped(json, settings->email.username, sizeof(settings->email.username));
    if (exportWithEmptyPassword) {
        json += "\",\"password\":\"\"";
    } else {
        json += "\",\"passwordConfigured\":";
        json += settings->email.password[0] != '\0' ? "true" : "false";
    }
    json += ",\"fromAddress\":\"";
    appendJsonEscaped(json, settings->email.fromAddress, sizeof(settings->email.fromAddress));
    json += "\",\"fromName\":\"";
    appendJsonEscaped(json, settings->email.fromName, sizeof(settings->email.fromName));
    json += "\",\"replyTo\":\"";
    appendJsonEscaped(json, settings->email.replyTo, sizeof(settings->email.replyTo));
    json += "\",\"ehloHostname\":\"";
    appendJsonEscaped(json, settings->email.ehloHostname, sizeof(settings->email.ehloHostname));
    json += "\",\"connectTimeoutMs\":";
    json += String(settings->email.connectTimeoutMs);
    json += ",\"sendTimeoutMs\":";
    json += String(settings->email.sendTimeoutMs);
    json += ",\"checkAccountIntervalMin\":";
    json += String(settings->email.checkAccountIntervalMin);
    json += ",\"configured\":";
    json += SettingsManager::isEmailConfigured(settings->email) ? "true" : "false";
}

bool WebConsole::applyEmailJson(const char *json, String *errorText, bool emptyPasswordMeansKeep) {
    String host;
    String username;
    String password;
    String fromAddress;
    String fromName;
    String replyTo;
    String ehloHostname;
    String encryptionText;
    int port = DEFAULT_EMAIL_SMTP_PORT;
    int connectTimeoutMs = DEFAULT_EMAIL_CONNECT_TIMEOUT_MS;
    int sendTimeoutMs = DEFAULT_EMAIL_SEND_TIMEOUT_MS;
    int checkAccountIntervalMin = DEFAULT_EMAIL_CHECK_ACCOUNT_INTERVAL_MIN;
    bool authEnabled = true;
    EmailEncryptionMode encryption = EmailEncryptionStartTls;

    if (!extractJsonString(json, "host", host)) {
        host = "";
    }
    if (!extractJsonString(json, "fromAddress", fromAddress)) {
        fromAddress = "";
    }
    extractJsonString(json, "username", username);
    const bool havePassword = extractJsonString(json, "password", password);
    extractJsonString(json, "fromName", fromName);
    extractJsonString(json, "replyTo", replyTo);
    extractJsonString(json, "ehloHostname", ehloHostname);
    extractJsonInt(json, "port", port);
    extractJsonInt(json, "connectTimeoutMs", connectTimeoutMs);
    extractJsonInt(json, "sendTimeoutMs", sendTimeoutMs);
    extractJsonInt(json, "checkAccountIntervalMin", checkAccountIntervalMin);
    extractJsonBool(json, "authEnabled", authEnabled);
    if (extractJsonString(json, "encryption", encryptionText)) {
        if (!parseEmailEncryptionMode(encryptionText.c_str(), encryption)) {
            if (errorText != nullptr) {
                *errorText = "encryption must be none, starttls, or ssl";
            }
            return false;
        }
    }
    SettingsManager::clampEmailPort(port);
    SettingsManager::clampEmailTimeoutMs(connectTimeoutMs, DEFAULT_EMAIL_CONNECT_TIMEOUT_MS);
    SettingsManager::clampEmailTimeoutMs(sendTimeoutMs, DEFAULT_EMAIL_SEND_TIMEOUT_MS);
    SettingsManager::clampEmailCheckAccountIntervalMin(checkAccountIntervalMin);

    GlobalSettings *settings = settingsManager->getSettings();
    strncpy(settings->email.host, host.c_str(), sizeof(settings->email.host) - 1);
    settings->email.host[sizeof(settings->email.host) - 1] = '\0';
    settings->email.port = port;
    settings->email.encryption = encryption;
    settings->email.authEnabled = authEnabled;
    strncpy(settings->email.username, username.c_str(), sizeof(settings->email.username) - 1);
    settings->email.username[sizeof(settings->email.username) - 1] = '\0';
    if (havePassword
        && password != EMAIL_PASSWORD_UI_MASK
        && !(emptyPasswordMeansKeep && password.length() == 0)) {
        strncpy(settings->email.password, password.c_str(), sizeof(settings->email.password) - 1);
        settings->email.password[sizeof(settings->email.password) - 1] = '\0';
    }
    strncpy(settings->email.fromAddress, fromAddress.c_str(), sizeof(settings->email.fromAddress) - 1);
    settings->email.fromAddress[sizeof(settings->email.fromAddress) - 1] = '\0';
    strncpy(settings->email.fromName, fromName.c_str(), sizeof(settings->email.fromName) - 1);
    settings->email.fromName[sizeof(settings->email.fromName) - 1] = '\0';
    strncpy(settings->email.replyTo, replyTo.c_str(), sizeof(settings->email.replyTo) - 1);
    settings->email.replyTo[sizeof(settings->email.replyTo) - 1] = '\0';
    strncpy(settings->email.ehloHostname, ehloHostname.c_str(), sizeof(settings->email.ehloHostname) - 1);
    settings->email.ehloHostname[sizeof(settings->email.ehloHostname) - 1] = '\0';
    settings->email.connectTimeoutMs = connectTimeoutMs;
    settings->email.sendTimeoutMs = sendTimeoutMs;
    settings->email.checkAccountIntervalMin = checkAccountIntervalMin;
    return true;
}

bool WebConsole::applyMqttJson(const char *json, String *errorText) {
    String server;
    String username;
    String password;
    String baseTopic;
    String serverBornTopic;
    String serverTypeText;
    int port = DEFAULT_MQTT_PORT;
    int reconnectIntervalMs = DEFAULT_MQTT_RECONNECT_MS;
    int clientTimeoutMs = DEFAULT_MQTT_CLIENT_TIMEOUT_MS;
    int bornIntervalMin = DEFAULT_MQTT_BORN_INTERVAL_MIN;
    bool enabledLegacy = false;
    MqttServerType serverType = MqttServerTypeDisable;
    const bool haveServerType = extractJsonString(json, "serverType", serverTypeText);
    const bool haveEnabled = extractJsonBool(json, "enabled", enabledLegacy);
    const bool haveServer = extractJsonString(json, "server", server);
    const bool haveBaseTopic = extractJsonString(json, "baseTopic", baseTopic);
    extractJsonString(json, "username", username);
    extractJsonString(json, "password", password);
    extractJsonString(json, "serverBornTopic", serverBornTopic);
    extractJsonInt(json, "port", port);
    extractJsonInt(json, "reconnectIntervalMs", reconnectIntervalMs);
    extractJsonInt(json, "clientTimeoutMs", clientTimeoutMs);
    // Interval is edited on Hardware; omit on MQTT save keeps the stored value.
    if (!extractJsonInt(json, "bornIntervalMin", bornIntervalMin)) {
        bornIntervalMin = settingsManager->getSettings()->mqtt.bornIntervalMin;
    }
    if (haveServerType) {
        if (!parseMqttServerType(serverTypeText.c_str(), serverType)) {
            if (errorText != nullptr) {
                *errorText = "serverType must be disable, remote, or local";
            }
            return false;
        }
    } else if (haveEnabled) {
        serverType = enabledLegacy ? MqttServerTypeRemote : MqttServerTypeDisable;
    } else {
        if (errorText != nullptr) {
            *errorText = "Need mqtt serverType";
        }
        return false;
    }
    if (!haveBaseTopic) {
        if (errorText != nullptr) {
            *errorText = "Need mqtt baseTopic";
        }
        return false;
    }
    if (serverType != MqttServerTypeLocal && !haveServer) {
        if (errorText != nullptr) {
            *errorText = "Need mqtt server, baseTopic";
        }
        return false;
    }
    if (!haveServer) {
        server = String(settingsManager->getSettings()->mqtt.server);
    }
    if (server.length() == 0) {
        server = DEFAULT_MQTT_SERVER;
    }
    if (baseTopic.length() == 0) {
        baseTopic = DEFAULT_MQTT_BASE_TOPIC;
    }
    if (port < 1 || port > 65535) {
        if (errorText != nullptr) {
            *errorText = "port must be 1-65535";
        }
        return false;
    }
    if (reconnectIntervalMs < 500) {
        reconnectIntervalMs = DEFAULT_MQTT_RECONNECT_MS;
    }
    SettingsManager::clampMqttClientTimeout(clientTimeoutMs);
    GlobalSettings *settings = settingsManager->getSettings();
    strncpy(settings->mqtt.server, server.c_str(), sizeof(settings->mqtt.server) - 1);
    settings->mqtt.server[sizeof(settings->mqtt.server) - 1] = '\0';
    settings->mqtt.port = port;
    settings->mqtt.reconnectIntervalMs = reconnectIntervalMs;
    settings->mqtt.clientTimeoutMs = clientTimeoutMs;
    settings->mqtt.serverType = serverType;
    strncpy(settings->mqtt.username, username.c_str(), sizeof(settings->mqtt.username) - 1);
    settings->mqtt.username[sizeof(settings->mqtt.username) - 1] = '\0';
    strncpy(settings->mqtt.password, password.c_str(), sizeof(settings->mqtt.password) - 1);
    settings->mqtt.password[sizeof(settings->mqtt.password) - 1] = '\0';
    strncpy(settings->mqtt.baseTopic, baseTopic.c_str(), sizeof(settings->mqtt.baseTopic) - 1);
    settings->mqtt.baseTopic[sizeof(settings->mqtt.baseTopic) - 1] = '\0';
    strncpy(
        settings->mqtt.serverBornTopic,
        serverBornTopic.c_str(),
        sizeof(settings->mqtt.serverBornTopic) - 1
    );
    settings->mqtt.serverBornTopic[sizeof(settings->mqtt.serverBornTopic) - 1] = '\0';
    settings->mqtt.bornIntervalMin = clampBornIntervalMin(bornIntervalMin);
    return true;
}

bool WebConsole::applyZigbeeJson(const char *json, String *errorText) {
    int channel = DEFAULT_ZIGBEE_CHANNEL;
    int permitJoinOnBootSec = DEFAULT_PERMIT_JOIN_SEC;
    if (!extractJsonInt(json, "channel", channel)
        || !extractJsonInt(json, "permitJoinOnBootSec", permitJoinOnBootSec)) {
        if (errorText != nullptr) {
            *errorText = "Need zigbee channel, permitJoinOnBootSec";
        }
        return false;
    }
    if (channel < 11 || channel > 26) {
        if (errorText != nullptr) {
            *errorText = "channel must be 11-26";
        }
        return false;
    }
    if (permitJoinOnBootSec < 0 || permitJoinOnBootSec > 254) {
        if (errorText != nullptr) {
            *errorText = "permitJoinOnBootSec must be 0-254";
        }
        return false;
    }
    GlobalSettings *settings = settingsManager->getSettings();
    settings->zigbee.channel = (uint8_t)channel;
    settings->zigbee.permitJoinOnBootSec = (uint8_t)permitJoinOnBootSec;
    return true;
}

bool WebConsole::applyHardwareJson(const char *json, String *errorText) {
    (void)errorText;
    int spiSpeedHz = (int)settingsManager->spiSpeedHz();
    if (extractJsonInt(json, "spiSpeedHz", spiSpeedHz)) {
        const uint32_t clamped = SettingsManager::clampSpiSpeedHz((uint32_t)spiSpeedHz);
        logHardwareFieldClamp("spiSpeedHz", spiSpeedHz, (int)clamped);
        settingsManager->setSpiSpeedHz(clamped);
    }
    const uint32_t clamped = settingsManager->spiSpeedHz();
    int rfUpdateSpiSpeedHz = (int)settingsManager->rfUpdateSpiSpeedHz();
    if (extractJsonInt(json, "rfUpdateSpiSpeedHz", rfUpdateSpiSpeedHz)) {
        const uint32_t rfUpdateClamped =
            SettingsManager::clampRfUpdateSpiSpeedHz((uint32_t)rfUpdateSpiSpeedHz);
        logHardwareFieldClamp("rfUpdateSpiSpeedHz", rfUpdateSpiSpeedHz, (int)rfUpdateClamped);
        settingsManager->setRfUpdateSpiSpeedHz(rfUpdateClamped);
    }
    uint8_t bluePercent = settingsManager->blueLedBrightness();
    uint8_t greenPercent = settingsManager->greenLedBrightness();
    int blueLedBrightness = bluePercent;
    int greenLedBrightness = greenPercent;
    if (extractJsonInt(json, "blueLedBrightness", blueLedBrightness)) {
        int clampedBlue = blueLedBrightness;
        if (clampedBlue < LED_BRIGHTNESS_PERCENT_MIN || clampedBlue > LED_BRIGHTNESS_PERCENT_MAX) {
            clampedBlue = DEFAULT_LED_BRIGHTNESS_PERCENT;
        }
        logHardwareFieldClamp("blueLedBrightness", blueLedBrightness, clampedBlue);
        bluePercent = (uint8_t)clampedBlue;
    }
    if (extractJsonInt(json, "greenLedBrightness", greenLedBrightness)) {
        int clampedGreen = greenLedBrightness;
        if (clampedGreen < LED_BRIGHTNESS_PERCENT_MIN || clampedGreen > LED_BRIGHTNESS_PERCENT_MAX) {
            clampedGreen = DEFAULT_LED_BRIGHTNESS_PERCENT;
        }
        logHardwareFieldClamp("greenLedBrightness", greenLedBrightness, clampedGreen);
        greenPercent = (uint8_t)clampedGreen;
    }
    int historyMaxStoreDays = settingsManager->historyMaxStoreDays();
    int historySweepIntervalMin = settingsManager->historySweepIntervalMin();
    int historyMaxSizeKiB = settingsManager->historyMaxSizeKiB();
    int historyEntrySize = settingsManager->historyEntrySize();
    if (extractJsonInt(json, "historyMaxStoreDays", historyMaxStoreDays)) {
        const int clampedDays = clampSignedToRange(
            historyMaxStoreDays,
            HISTORY_MAX_STORE_DAYS_MIN,
            HISTORY_MAX_STORE_DAYS_MAX
        );
        logHardwareFieldClamp("historyMaxStoreDays", historyMaxStoreDays, clampedDays);
        settingsManager->setHistoryMaxStoreDays((uint8_t)clampedDays);
    }
    if (extractJsonInt(json, "historySweepIntervalMin", historySweepIntervalMin)) {
        const int clampedSweep = clampSignedToRange(
            historySweepIntervalMin,
            HISTORY_SWEEP_INTERVAL_MIN_MIN,
            HISTORY_SWEEP_INTERVAL_MIN_MAX
        );
        logHardwareFieldClamp("historySweepIntervalMin", historySweepIntervalMin, clampedSweep);
        settingsManager->setHistorySweepIntervalMin((uint8_t)clampedSweep);
    }
    if (extractJsonInt(json, "historyMaxSizeKiB", historyMaxSizeKiB)) {
        const int clampedSize = clampSignedToRange(
            historyMaxSizeKiB,
            (int)HISTORY_MAX_SIZE_KIB_MIN,
            (int)HISTORY_MAX_SIZE_KIB_MAX
        );
        logHardwareFieldClamp("historyMaxSizeKiB", historyMaxSizeKiB, clampedSize);
        historyMaxSizeKiB = clampedSize;
        settingsManager->setHistoryMaxSizeKiB((uint16_t)clampedSize);
    }
    if (extractJsonInt(json, "historyEntrySize", historyEntrySize)) {
        const int snappedEntry = nearestHistoryEntrySize(historyEntrySize);
        logHardwareFieldClamp("historyEntrySize", historyEntrySize, snappedEntry);
        settingsManager->setHistoryEntrySize((uint16_t)snappedEntry);
    } else if (jsonObjectHasKey(json, "historyEntrySize")) {
        LOGGER.info("Hardware clamp historyEntrySize non-numeric -> 1024");
        settingsManager->setHistoryEntrySize(DEFAULT_HISTORY_ENTRY_SIZE);
    }
    int historySdBackupIntervalMin = settingsManager->historySdBackupIntervalMin();
    if (extractJsonInt(json, "historySdBackupIntervalMin", historySdBackupIntervalMin)) {
        const int clampedSd = clampSignedToRange(
            historySdBackupIntervalMin,
            HISTORY_SD_BACKUP_INTERVAL_MIN_MIN,
            HISTORY_SD_BACKUP_INTERVAL_MIN_MAX
        );
        logHardwareFieldClamp(
            "historySdBackupIntervalMin",
            historySdBackupIntervalMin,
            clampedSd
        );
        settingsManager->setHistorySdBackupIntervalMin((uint16_t)clampedSd);
    }
#if !defined(BOARD_HOST_P4)
    bool historyPersistFlash = settingsManager->historyPersistFlash();
    if (extractJsonBool(json, "historyPersistFlash", historyPersistFlash)
        || historyMaxSizeKiB > (int)HISTORY_FLASH_PERSIST_MAX_KIB) {
        if (historyMaxSizeKiB > (int)HISTORY_FLASH_PERSIST_MAX_KIB) {
            historyPersistFlash = false;
        }
        settingsManager->setHistoryPersistFlash(historyPersistFlash);
    }
    int historyFlashBackupIntervalMin = settingsManager->historyFlashBackupIntervalMin();
    if (extractJsonInt(json, "historyFlashBackupIntervalMin", historyFlashBackupIntervalMin)) {
        const int clampedFlash = clampSignedToRange(
            historyFlashBackupIntervalMin,
            HISTORY_FLASH_BACKUP_INTERVAL_MIN_MIN,
            HISTORY_FLASH_BACKUP_INTERVAL_MIN_MAX
        );
        logHardwareFieldClamp(
            "historyFlashBackupIntervalMin",
            historyFlashBackupIntervalMin,
            clampedFlash
        );
        settingsManager->setHistoryFlashBackupIntervalMin((uint16_t)clampedFlash);
    }
#endif
    int lowMemoryThresholdKb = settingsManager->lowMemoryThresholdKb();
    if (extractJsonInt(json, "lowMemoryThresholdKb", lowMemoryThresholdKb)) {
        const int clampedLowMemory = clampSignedToRange(
            lowMemoryThresholdKb,
            LOW_MEMORY_THRESHOLD_KB_MIN,
            LOW_MEMORY_THRESHOLD_KB_MAX
        );
        logHardwareFieldClamp("lowMemoryThresholdKb", lowMemoryThresholdKb, clampedLowMemory);
        settingsManager->setLowMemoryThresholdKb((uint16_t)clampedLowMemory);
    }
    int timeZoneUtcOffsetMin = settingsManager->timeZoneUtcOffsetMin();
    if (extractJsonInt(json, "timeZoneUtcOffsetMin", timeZoneUtcOffsetMin)) {
        const int16_t clampedTimeZone =
            SettingsManager::clampTimeZoneUtcOffsetMin(timeZoneUtcOffsetMin);
        logHardwareFieldClamp("timeZoneUtcOffsetMin", timeZoneUtcOffsetMin, (int)clampedTimeZone);
        settingsManager->setTimeZoneUtcOffsetMin(clampedTimeZone);
        configTime((long)clampedTimeZone * 60L, 0, "pool.ntp.org", "time.nist.gov");
#if defined(BOARD_ROLE_HOST)
        if (routerInterconnect != nullptr
            && routerInterconnect->store() != nullptr
            && routerInterconnect->store()->settings().role == InterconnectRoleMain) {
            routerInterconnect->pushSharedVariablesToAllPeers();
        }
#endif
    }
    settingsManager->setSpiSpeedHz(clamped);
    settingsManager->setLedBrightness(bluePercent, greenPercent);
    if (applyHardware != nullptr) {
        applyHardware(clamped, bluePercent, greenPercent);
    }
#if defined(BOARD_ROLE_HOST)
    if (historyStore != nullptr) {
        historyStore->setRetention(
            settingsManager->historyMaxStoreDays(),
            settingsManager->historySweepIntervalMin()
        );
        historyStore->setSdBackupIntervalMin(settingsManager->historySdBackupIntervalMin());
        historyStore->setFlashPersist(
            settingsManager->historyPersistFlash(),
            settingsManager->historyFlashBackupIntervalMin()
        );
    }
#endif
    return true;
}

void WebConsole::handleSettingsExportGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireAdmin(request, &user)) {
        return;
    }
    PsramJsonBuffer camerasJson;
    if (cameraStore != nullptr) {
        camerasJson = cameraStore->listJson(true);
    } else {
        camerasJson += "[]";
    }
    PsramJsonBuffer scenesJson;
    if (sceneStore != nullptr) {
        scenesJson = sceneStore->exportJson();
    } else {
        scenesJson += "[]";
    }
    PsramJsonBuffer devicesJson = settingsManager->deviceMap()->listStoreJson();
    PsramJsonBuffer usersJson = userStore->listExportJson();
    PsramJsonBuffer consolesJson;
    if (consoleStore != nullptr) {
        consolesJson = consoleStore->listFullJson();
    } else {
        consolesJson += "[]";
    }
    PsramJsonBuffer automationsJson;
    if (automationStore != nullptr) {
        automationsJson = automationStore->listFullJson();
    } else {
        automationsJson += "[]";
    }
    if (!camerasJson.ok() || !scenesJson.ok() || !devicesJson.ok() || !usersJson.ok()
        || !consolesJson.ok() || !automationsJson.ok()) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    GlobalSettings *settings = settingsManager->getSettings();
    PsramJsonBuffer json;
    auto appendNumber = [](PsramJsonBuffer &out, unsigned long value) {
        char digits[16];
        snprintf(digits, sizeof(digits), "%lu", value);
        out += digits;
    };
    json += "{\"version\":\"";
    json += FIRMWARE_VERSION;
    json += "\",\"mqtt\":{";
    String mqttSection;
    appendMqttSettingsJson(mqttSection);
    json += mqttSection;
    json += "},\"email\":{";
    String emailSection;
    appendEmailSettingsJson(emailSection, true);
    json += emailSection;
    json += "},\"zigbee\":{\"channel\":";
    appendNumber(json, settings->zigbee.channel);
    json += ",\"permitJoinOnBootSec\":";
    appendNumber(json, settings->zigbee.permitJoinOnBootSec);
    json += "},\"hardware\":{\"spiSpeedHz\":";
    appendNumber(json, settingsManager->spiSpeedHz());
    json += ",\"rfUpdateSpiSpeedHz\":";
    appendNumber(json, settingsManager->rfUpdateSpiSpeedHz());
    json += ",\"blueLedBrightness\":";
    appendNumber(json, settingsManager->blueLedBrightness());
    json += ",\"greenLedBrightness\":";
    appendNumber(json, settingsManager->greenLedBrightness());
    json += ",\"historyMaxStoreDays\":";
    appendNumber(json, settingsManager->historyMaxStoreDays());
    json += ",\"historySweepIntervalMin\":";
    appendNumber(json, settingsManager->historySweepIntervalMin());
    json += ",\"historyMaxSizeKiB\":";
    appendNumber(json, settingsManager->historyMaxSizeKiB());
    json += ",\"historyEntrySize\":";
    appendNumber(json, settingsManager->historyEntrySize());
    json += ",\"historySdBackupIntervalMin\":";
    appendNumber(json, settingsManager->historySdBackupIntervalMin());
#if !defined(BOARD_HOST_P4)
    json += ",\"historyPersistFlash\":";
    json += settingsManager->historyPersistFlash() ? "true" : "false";
    json += ",\"historyFlashBackupIntervalMin\":";
    appendNumber(json, settingsManager->historyFlashBackupIntervalMin());
#endif
    json += ",\"lowMemoryThresholdKb\":";
    appendNumber(json, settingsManager->lowMemoryThresholdKb());
    json += ",\"timeZoneUtcOffsetMin\":";
    json += String((int)settingsManager->timeZoneUtcOffsetMin());
    json += "},\"ui\":{\"theme\":\"";
    json += UserStore::themeJsonId(user->theme);
    json += "\"},\"devices\":";
    json += devicesJson.c_str();
    json += ",\"users\":";
    json += usersJson.c_str();
    json += ",\"consoles\":";
    json += consolesJson.c_str();
    json += ",\"automations\":";
    json += automationsJson.c_str();
    json += ",\"cameras\":";
    json += camerasJson.c_str();
    json += ",\"scenes\":";
    json += scenesJson.c_str();
#if defined(BOARD_ROLE_HOST)
    if (routerInterconnect != nullptr && routerInterconnect->store() != nullptr) {
        PsramJsonBuffer interconnectJson = routerInterconnect->store()->exportJson();
        if (!interconnectJson.ok()) {
            request->send(507, "text/plain", "Out of memory");
            return;
        }
        json += ",\"interconnect\":";
        json += interconnectJson.c_str();
    }
#endif
    json += "}";
    sendJsonDocument(request, std::move(json));
}

void WebConsole::handleSettingsRestorePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireAdmin(request, &user)) {
        return;
    }
    String errorText;
    String mqttJson;
    String emailJson;
    String zigbeeJson;
    String hardwareJson;
    PsramJsonBuffer devicesJson;
    String uiJson;
    const bool haveMqtt = extractJsonKeyedSlice(body.c_str(), "mqtt", '{', mqttJson);
    const bool haveEmail = extractJsonKeyedSlice(body.c_str(), "email", '{', emailJson);
    const bool haveZigbee = extractJsonKeyedSlice(body.c_str(), "zigbee", '{', zigbeeJson);
    const bool haveHardware = extractJsonKeyedSlice(body.c_str(), "hardware", '{', hardwareJson);
    const bool haveDevices = extractJsonKeyedSlice(body.c_str(), "devices", '[', devicesJson);
    PsramJsonBuffer usersJson;
    PsramJsonBuffer consolesJson;
    PsramJsonBuffer automationsJson;
    PsramJsonBuffer camerasJson;
    PsramJsonBuffer scenesJson;
    const bool haveUi = extractJsonKeyedSlice(body.c_str(), "ui", '{', uiJson);
    const bool haveUsers = extractJsonKeyedSlice(body.c_str(), "users", '[', usersJson);
    const bool haveConsoles = extractJsonKeyedSlice(body.c_str(), "consoles", '[', consolesJson);
    const bool haveAutomations = extractJsonKeyedSlice(body.c_str(), "automations", '[', automationsJson);
    const bool haveCameras = extractJsonKeyedSlice(body.c_str(), "cameras", '[', camerasJson);
    const bool haveScenes = extractJsonKeyedSlice(body.c_str(), "scenes", '[', scenesJson);
    String interconnectJson;
#if defined(BOARD_ROLE_HOST)
    const bool haveInterconnect = extractJsonKeyedSlice(body.c_str(), "interconnect", '{', interconnectJson);
#else
    const bool haveInterconnect = false;
#endif
    if (!devicesJson.ok() || !usersJson.ok() || !consolesJson.ok() || !automationsJson.ok()
        || !camerasJson.ok() || !scenesJson.ok()) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    if (haveMqtt && !applyMqttJson(mqttJson.c_str(), &errorText)) {
        request->send(400, "text/plain", errorText);
        return;
    }
    if (haveEmail && !applyEmailJson(emailJson.c_str(), &errorText, true)) {
        request->send(400, "text/plain", errorText);
        return;
    }
    if (haveZigbee && !applyZigbeeJson(zigbeeJson.c_str(), &errorText)) {
        request->send(400, "text/plain", errorText);
        return;
    }
    if (haveHardware && !applyHardwareJson(hardwareJson.c_str(), &errorText)) {
        request->send(400, "text/plain", errorText);
        return;
    }
    char actorName[USER_NAME_MAX];
    strncpy(actorName, user->userName, sizeof(actorName) - 1);
    actorName[sizeof(actorName) - 1] = '\0';
    char removedUserNames[USER_STORE_MAX][USER_NAME_MAX];
    int removedUserCount = 0;
    if (haveUsers
        && !userStore->replaceFromExportJson(
            usersJson.c_str(),
            removedUserNames,
            &removedUserCount,
            USER_STORE_MAX
        )) {
        request->send(400, "text/plain", "Need a valid users list with at least one unlocked admin");
        return;
    }
    if (haveUsers && applyUsersRestored != nullptr
        && !applyUsersRestored(removedUserNames, removedUserCount)) {
        request->send(503, "text/plain", "Slave is not ready to store the user list");
        return;
    }
    if (haveConsoles) {
        if (consoleStore == nullptr || !consoleStore->replaceAllFromJson(consolesJson.c_str())) {
            request->send(400, "text/plain", "Need a valid consoles list");
            return;
        }
    }
    if (haveAutomations) {
        if (automationStore == nullptr || !automationStore->replaceAllFromJson(automationsJson.c_str())) {
            LOGGER.error("Settings restore failed: automations list rejected");
            request->send(400, "text/plain", "Need a valid automations list");
            return;
        }
    }
    if (haveCameras) {
        if (cameraStore == nullptr) {
            request->send(500, "text/plain", "Cameras unavailable");
            return;
        }
        const CameraWriteResult camerasResult = cameraStore->replaceAllFromJson(camerasJson.c_str());
        if (camerasResult != CameraWriteOk) {
            LOGGER.error(
                String("Settings restore failed: cameras list rejected (")
                + CameraStore::writeResultText(camerasResult) + ")"
            );
            request->send(400, "text/plain", "Need a valid cameras list");
            return;
        }
    }
    if (haveScenes) {
        if (sceneStore == nullptr) {
            request->send(500, "text/plain", "Scenes unavailable");
            return;
        }
        const SceneWriteResult scenesResult = sceneStore->replaceAllFromJson(scenesJson.c_str());
        if (scenesResult != SceneWriteOk) {
            LOGGER.error(
                String("Settings restore failed: scenes list rejected (")
                + SceneStore::writeResultText(scenesResult) + ")"
            );
            request->send(400, "text/plain", "Need a valid scenes list");
            return;
        }
    }
#if defined(BOARD_ROLE_HOST)
    if (haveInterconnect) {
        if (routerInterconnect == nullptr || routerInterconnect->store() == nullptr) {
            request->send(503, "text/plain", "Interconnect unavailable");
            return;
        }
        if (!routerInterconnect->store()->importJson(interconnectJson.c_str(), false)) {
            request->send(400, "text/plain", "Need a valid interconnect section");
            return;
        }
        routerInterconnect->begin();
    }
#endif
    if (haveUi && !applyThemeJson(uiJson.c_str(), userStore->findByName(actorName), &errorText)) {
        request->send(400, "text/plain", errorText);
        return;
    }
    if (haveDevices) {
        DeviceTopicMap *deviceMap = settingsManager->deviceMap();
        const int previousCount = deviceMap->usedCount();
        uint8_t (*previousIeees)[8] = nullptr;
        if (previousCount > 0) {
            previousIeees = (uint8_t (*)[8])malloc((size_t)previousCount * 8);
            if (previousIeees == nullptr) {
                request->send(503, "text/plain", "Out of memory for device restore");
                return;
            }
            int copied = 0;
            for (DeviceTopicEntry *entry = deviceMap->first(); entry != nullptr;
                entry = DeviceTopicMap::nextEntry(entry)) {
                if (!entry->used) {
                    continue;
                }
                memcpy(previousIeees[copied], entry->ieee, 8);
                copied++;
            }
        }
        deviceMap->replaceFromJson(devicesJson.c_str());
        int removedCount = 0;
        uint8_t (*removedIeees)[8] = nullptr;
        if (previousCount > 0 && previousIeees != nullptr) {
            removedIeees = (uint8_t (*)[8])malloc((size_t)previousCount * 8);
            if (removedIeees == nullptr) {
                free(previousIeees);
                request->send(503, "text/plain", "Out of memory for device restore");
                return;
            }
            for (int i = 0; i < previousCount; i++) {
                if (deviceMap->findByIeee(previousIeees[i]) == nullptr) {
                    memcpy(removedIeees[removedCount], previousIeees[i], 8);
                    removedCount++;
                }
            }
        }
        const bool restoreOk =
            applyDevicesRestored == nullptr || applyDevicesRestored(removedIeees, removedCount);
        free(previousIeees);
        free(removedIeees);
        if (applyDevicesRestored != nullptr && !restoreOk) {
            request->send(503, "text/plain", "Slave is not ready to store the device list");
            return;
        }
        if (applyDevicesRestored == nullptr) {
            settingsManager->saveDevicesJson();
        }
        broadcastDevicesReload();
    }
    if (haveConsoles || haveUsers) {
        broadcastConsolesReload();
    }
    if (haveMqtt || haveZigbee) {
        settingsManager->saveMain(true);
        request->send(200, "text/plain", "Restored. Device will restart to apply settings.");
        return;
    }
    if (haveEmail || haveHardware || haveUi) {
        settingsManager->saveMain(false);
        if (haveEmail && onEmailSaved != nullptr) {
            onEmailSaved();
        }
    }
    request->send(200, "text/plain", "Restored");
}

#if defined(BOARD_ROLE_HOST)
bool WebConsole::isMainRoleForFullBackup() const {
    if (routerInterconnect == nullptr || routerInterconnect->store() == nullptr) {
        return true;
    }
    return routerInterconnect->store()->settings().role != InterconnectRoleExtender;
}

PsramJsonBuffer WebConsole::buildFullBackupSettingsJson(
    const UserRecord *user,
    bool includeWifi,
    bool includeSecrets,
    const char *passphrase,
    String *errorText
) {
    PsramJsonBuffer empty;
    empty.requireExternalMemory();
    if (errorText != nullptr) {
        errorText->clear();
    }
    PsramJsonBuffer camerasJson;
    if (cameraStore != nullptr) {
        camerasJson = cameraStore->listJson(true);
    } else {
        camerasJson += "[]";
    }
    PsramJsonBuffer scenesJson;
    if (sceneStore != nullptr) {
        scenesJson = sceneStore->exportJson();
    } else {
        scenesJson += "[]";
    }
    PsramJsonBuffer devicesJson = settingsManager->deviceMap()->listStoreJson();
    PsramJsonBuffer usersJson = userStore->listExportJson();
    PsramJsonBuffer consolesJson;
    if (consoleStore != nullptr) {
        consolesJson = consoleStore->listFullJson();
    } else {
        consolesJson += "[]";
    }
    PsramJsonBuffer automationsJson;
    if (automationStore != nullptr) {
        automationsJson = automationStore->listFullJson();
    } else {
        automationsJson += "[]";
    }
    if (!camerasJson.ok() || !scenesJson.ok() || !devicesJson.ok() || !usersJson.ok()
        || !consolesJson.ok() || !automationsJson.ok()) {
        if (errorText != nullptr) {
            *errorText = "Out of memory";
        }
        return empty;
    }

    GlobalSettings *settings = settingsManager->getSettings();
    PsramJsonBuffer json;
    json.requireExternalMemory();
    auto appendNumber = [](PsramJsonBuffer &out, unsigned long value) {
        char digits[16];
        snprintf(digits, sizeof(digits), "%lu", value);
        out += digits;
    };
    json += "{\"version\":\"";
    json += FIRMWARE_VERSION;
    json += "\",\"mqtt\":{";
    String mqttSection;
    appendMqttSettingsJson(mqttSection);
    json += mqttSection;
    json += "},\"email\":{";
    String emailSection;
    appendEmailSettingsJson(emailSection, true);
    json += emailSection;
    json += "},\"zigbee\":{\"channel\":";
    appendNumber(json, settings->zigbee.channel);
    json += ",\"permitJoinOnBootSec\":";
    appendNumber(json, settings->zigbee.permitJoinOnBootSec);
    json += "},\"hardware\":{\"spiSpeedHz\":";
    appendNumber(json, settingsManager->spiSpeedHz());
    json += ",\"rfUpdateSpiSpeedHz\":";
    appendNumber(json, settingsManager->rfUpdateSpiSpeedHz());
    json += ",\"blueLedBrightness\":";
    appendNumber(json, settingsManager->blueLedBrightness());
    json += ",\"greenLedBrightness\":";
    appendNumber(json, settingsManager->greenLedBrightness());
    json += ",\"historyMaxStoreDays\":";
    appendNumber(json, settingsManager->historyMaxStoreDays());
    json += ",\"historySweepIntervalMin\":";
    appendNumber(json, settingsManager->historySweepIntervalMin());
    json += ",\"historyMaxSizeKiB\":";
    appendNumber(json, settingsManager->historyMaxSizeKiB());
    json += ",\"historyEntrySize\":";
    appendNumber(json, settingsManager->historyEntrySize());
    json += ",\"historySdBackupIntervalMin\":";
    appendNumber(json, settingsManager->historySdBackupIntervalMin());
#if !defined(BOARD_HOST_P4)
    json += ",\"historyPersistFlash\":";
    json += settingsManager->historyPersistFlash() ? "true" : "false";
    json += ",\"historyFlashBackupIntervalMin\":";
    appendNumber(json, settingsManager->historyFlashBackupIntervalMin());
#endif
    json += ",\"lowMemoryThresholdKb\":";
    appendNumber(json, settingsManager->lowMemoryThresholdKb());
    json += ",\"timeZoneUtcOffsetMin\":";
    json += String((int)settingsManager->timeZoneUtcOffsetMin());
    json += "},\"ui\":{\"theme\":\"";
    json += UserStore::themeJsonId(user != nullptr ? user->theme : UI_THEME_LIGHT);
    json += "\"},\"devices\":";
    json += devicesJson.c_str();
    json += ",\"users\":";
    json += usersJson.c_str();
    json += ",\"consoles\":";
    json += consolesJson.c_str();
    json += ",\"automations\":";
    json += automationsJson.c_str();
    json += ",\"cameras\":";
    json += camerasJson.c_str();
    json += ",\"scenes\":";
    json += scenesJson.c_str();
    if (routerInterconnect != nullptr && routerInterconnect->store() != nullptr) {
        PsramJsonBuffer interconnectJson = routerInterconnect->store()->exportJson();
        if (!interconnectJson.ok()) {
            if (errorText != nullptr) {
                *errorText = "Out of memory";
            }
            return empty;
        }
        json += ",\"interconnect\":";
        json += interconnectJson.c_str();
    }
    if (includeWifi) {
        json += ",\"wifi\":{\"bssid\":\"";
        appendJsonEscaped(json, settings->wifi.bssid, sizeof(settings->wifi.bssid));
        json += "\",\"deviceName\":\"";
        appendJsonEscaped(json, settings->wifi.deviceName, sizeof(settings->wifi.deviceName));
        json += "\",\"apIp\":\"";
        appendJsonEscaped(json, settings->wifi.apIp, sizeof(settings->wifi.apIp));
        json += "\",\"mode\":\"";
        json += settings->wifi.mode == WifiSettingsModeSta ? "STA" : "AP";
        json += "\",\"otgEnabled\":";
        json += settings->wifi.otgEnabled ? "true" : "false";
        json += "}";
    }
    if (includeSecrets) {
        if (passphrase == nullptr || passphrase[0] == '\0') {
            if (errorText != nullptr) {
                *errorText = "Passphrase required when including important passwords";
            }
            return empty;
        }
        uint8_t salt[16];
        fullBackupRandomSalt(salt);
        char saltHex[33];
        static const char *kHex = "0123456789abcdef";
        for (size_t index = 0; index < sizeof(salt); index++) {
            saltHex[index * 2] = kHex[(salt[index] >> 4) & 0x0f];
            saltHex[index * 2 + 1] = kHex[salt[index] & 0x0f];
        }
        saltHex[32] = '\0';
        String emailCipher;
        if (!fullBackupEncryptSecretField(passphrase, settings->email.password, salt, emailCipher)) {
            if (errorText != nullptr) {
                *errorText = "Failed to encrypt e-mail password";
            }
            return empty;
        }
        json += ",\"secrets\":{\"iter\":";
        appendNumber(json, (unsigned long)fullBackupSecretIterations());
        json += ",\"salt\":\"";
        json += saltHex;
        json += "\",\"emailPassword\":";
        json += emailCipher;
        if (includeWifi) {
            String wifiCipher;
            if (!fullBackupEncryptSecretField(passphrase, settings->wifi.password, salt, wifiCipher)) {
                if (errorText != nullptr) {
                    *errorText = "Failed to encrypt Wi-Fi password";
                }
                return empty;
            }
            json += ",\"wifiPassword\":";
            json += wifiCipher;
        }
        json += "}";
    }
    json += "}";
    if (!json.ok()) {
        if (errorText != nullptr) {
            *errorText = "Out of memory";
        }
        return empty;
    }
    return json;
}

void WebConsole::handleFullBackupPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireAdmin(request, &user)) {
        return;
    }
    if (!isMainRoleForFullBackup()) {
        request->send(403, "text/plain", "Full backup is Main-only");
        return;
    }
    bool includeWifi = true;
    bool includeHistory = true;
    bool includeSecrets = true;
    extractJsonBool(body.c_str(), "includeWifi", includeWifi);
    extractJsonBool(body.c_str(), "includeHistory", includeHistory);
    extractJsonBool(body.c_str(), "includeSecrets", includeSecrets);
    String passphrase;
    extractJsonString(body.c_str(), "passphrase", passphrase);
    String errorText;
    PsramJsonBuffer settingsJson = buildFullBackupSettingsJson(
        user,
        includeWifi,
        includeSecrets,
        passphrase.c_str(),
        &errorText
    );
    if (!settingsJson.ok() || settingsJson.length() == 0) {
        request->send(400, "text/plain", errorText.length() > 0 ? errorText : "Failed to build settings");
        return;
    }
    FullBackupOptions options;
    options.includeWifi = includeWifi;
    options.includeHistory = includeHistory;
    options.includeSecrets = includeSecrets;
    std::shared_ptr<FullBackupStreamSession> stream = std::make_shared<FullBackupStreamSession>();
    if (!stream->begin(
            static_cast<PsramJsonBuffer &&>(settingsJson),
            options,
            sceneStore,
            historyStore,
            FIRMWARE_VERSION
        )) {
        request->send(
            500,
            "text/plain",
            stream->errorText()[0] != '\0' ? stream->errorText() : "Failed to start backup"
        );
        return;
    }
    // Prefer 8 KiB work chunks; AsyncWebServer picks maxLen per callback (often smaller).
    AsyncWebServerResponse *response = request->beginChunkedResponse(
        "application/zip",
        [stream](uint8_t *buffer, size_t maxLen, size_t /*index*/) -> size_t {
            if (stream == nullptr || buffer == nullptr || maxLen == 0) {
                return 0;
            }
            size_t room = maxLen;
            if (room > FullBackupStreamSession::kWorkBufferMax) {
                room = FullBackupStreamSession::kWorkBufferMax;
            }
            const size_t written = stream->fill(buffer, room);
            if (!stream->ok()) {
                return 0;
            }
            return written;
        }
    );
    if (response == nullptr) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    response->addHeader("Cache-Control", "no-store");
    response->addHeader("Content-Disposition", "attachment; filename=\"full-backup.zip\"");
    request->send(response);
}

namespace {

struct FullRestoreBakeContext {
    SceneStore *sceneStore = nullptr;
    bool ok = true;
};

bool fullRestoreWriteBakeVisitor(
    const char *path,
    const uint8_t *data,
    size_t length,
    void *context
) {
    auto *ctx = static_cast<FullRestoreBakeContext *>(context);
    if (ctx == nullptr || ctx->sceneStore == nullptr || path == nullptr) {
        return true;
    }
    const char *planPrefix = "scenes/bakes/";
    const char *customPrefix = "scenes/custom/";
    const char *fileName = nullptr;
    if (strncmp(path, planPrefix, 13) == 0) {
        fileName = path + 13;
    } else if (strncmp(path, customPrefix, 14) == 0) {
        fileName = path + 14;
    } else {
        return true;
    }
    const char *dot = strrchr(fileName, '.');
    if (dot == nullptr) {
        return true;
    }
    if (strcmp(dot, ".jpg") != 0 && strcmp(dot, ".jpeg") != 0 && strcmp(dot, ".png") != 0) {
        return true;
    }
    char sceneId[SCENE_ID_BUF];
    const size_t idLen = (size_t)(dot - fileName);
    if (idLen == 0 || idLen >= sizeof(sceneId)) {
        return true;
    }
    memcpy(sceneId, fileName, idLen);
    sceneId[idLen] = '\0';
    const SceneWriteResult writeResult = ctx->sceneStore->writeBakeJpeg(sceneId, data, length);
    if (writeResult == SceneWriteSdUnavailable) {
        LOGGER.error("Full restore: SD unavailable for custom background " + String(sceneId));
        ctx->ok = false;
        return false;
    }
    if (writeResult != SceneWriteOk) {
        ctx->ok = false;
        return false;
    }
    return true;
}

bool queryFlagTrue(AsyncWebServerRequest *request, const char *name, bool defaultValue) {
    if (request == nullptr || name == nullptr || !request->hasParam(name)) {
        return defaultValue;
    }
    const String value = request->getParam(name)->value();
    if (value == "0" || value.equalsIgnoreCase("false") || value.equalsIgnoreCase("off")) {
        return false;
    }
    if (value == "1" || value.equalsIgnoreCase("true") || value.equalsIgnoreCase("on")) {
        return true;
    }
    return defaultValue;
}

}  // namespace

void WebConsole::handleFullRestorePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireAdmin(request, &user)) {
        return;
    }
    if (!isMainRoleForFullBackup()) {
        request->send(403, "text/plain", "Full restore is Main-only");
        return;
    }
    if (body.length() == 0) {
        request->send(400, "text/plain", "Need ZIP body");
        return;
    }

    const bool importWifi = queryFlagTrue(request, "importWifi", true);
    const bool importEmail = queryFlagTrue(request, "importEmail", true);
    const bool importHistory = queryFlagTrue(request, "importHistory", true);
    const bool continueWithoutSecrets = queryFlagTrue(request, "continueWithoutSecrets", false);
    String passphrase;
    if (request->hasHeader("X-Full-Backup-Passphrase")) {
        passphrase = request->getHeader("X-Full-Backup-Passphrase")->value();
    }

    StoreZipReader zip;
    if (!zip.open((const uint8_t *)body.c_str(), body.length())) {
        request->send(400, "text/plain", "Invalid ZIP archive");
        return;
    }
    const uint8_t *settingsBytes = nullptr;
    size_t settingsLen = 0;
    if (!zip.findFile("settings.json", &settingsBytes, &settingsLen)
        || settingsBytes == nullptr
        || settingsLen == 0) {
        request->send(400, "text/plain", "ZIP missing settings.json");
        return;
    }
    PsramJsonBuffer settingsJson;
    settingsJson.requireExternalMemory();
    if (!settingsJson.appendBytes(settingsBytes, settingsLen)) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }

    char wifiPassword[64];
    char emailPassword[64];
    wifiPassword[0] = '\0';
    emailPassword[0] = '\0';
    bool hadSecrets = false;
    const bool decryptOk = fullBackupDecryptSecrets(
        settingsJson.c_str(),
        passphrase.c_str(),
        wifiPassword,
        sizeof(wifiPassword),
        emailPassword,
        sizeof(emailPassword),
        &hadSecrets
    );
    if (hadSecrets && !decryptOk && !continueWithoutSecrets) {
        request->send(409, "text/plain", "bad_passphrase");
        return;
    }
    const bool applySecrets = hadSecrets && decryptOk;

    // Validate core slices exist before wipe.
    String mqttJson;
    String emailJson;
    String zigbeeJson;
    String hardwareJson;
    String wifiJson;
    String uiJson;
    String interconnectJson;
    PsramJsonBuffer devicesJson;
    PsramJsonBuffer usersJson;
    PsramJsonBuffer consolesJson;
    PsramJsonBuffer automationsJson;
    PsramJsonBuffer camerasJson;
    PsramJsonBuffer scenesJson;
    const bool haveMqtt = extractJsonKeyedSlice(settingsJson.c_str(), "mqtt", '{', mqttJson);
    const bool haveEmail = extractJsonKeyedSlice(settingsJson.c_str(), "email", '{', emailJson);
    const bool haveZigbee = extractJsonKeyedSlice(settingsJson.c_str(), "zigbee", '{', zigbeeJson);
    const bool haveHardware = extractJsonKeyedSlice(settingsJson.c_str(), "hardware", '{', hardwareJson);
    const bool haveWifi = extractJsonKeyedSlice(settingsJson.c_str(), "wifi", '{', wifiJson);
    const bool haveDevices = extractJsonKeyedSlice(settingsJson.c_str(), "devices", '[', devicesJson);
    const bool haveUsers = extractJsonKeyedSlice(settingsJson.c_str(), "users", '[', usersJson);
    const bool haveConsoles = extractJsonKeyedSlice(settingsJson.c_str(), "consoles", '[', consolesJson);
    const bool haveAutomations =
        extractJsonKeyedSlice(settingsJson.c_str(), "automations", '[', automationsJson);
    const bool haveCameras = extractJsonKeyedSlice(settingsJson.c_str(), "cameras", '[', camerasJson);
    const bool haveScenes = extractJsonKeyedSlice(settingsJson.c_str(), "scenes", '[', scenesJson);
    const bool haveUi = extractJsonKeyedSlice(settingsJson.c_str(), "ui", '{', uiJson);
    const bool haveInterconnect =
        extractJsonKeyedSlice(settingsJson.c_str(), "interconnect", '{', interconnectJson);
    if (!devicesJson.ok() || !usersJson.ok() || !consolesJson.ok() || !automationsJson.ok()
        || !camerasJson.ok() || !scenesJson.ok()) {
        request->send(507, "text/plain", "Out of memory");
        return;
    }
    if (!haveUsers) {
        request->send(400, "text/plain", "Backup missing users");
        return;
    }

    // Capture current device IEEEs so slave publishes deletes after wipe+replace.
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    const int previousDeviceCount = deviceMap->usedCount();
    uint8_t (*previousIeees)[8] = nullptr;
    if (previousDeviceCount > 0) {
        previousIeees = (uint8_t (*)[8])malloc((size_t)previousDeviceCount * 8);
        if (previousIeees == nullptr) {
            request->send(503, "text/plain", "Out of memory for device wipe");
            return;
        }
        int copied = 0;
        for (DeviceTopicEntry *entry = deviceMap->first(); entry != nullptr;
             entry = DeviceTopicMap::nextEntry(entry)) {
            if (!entry->used) {
                continue;
            }
            memcpy(previousIeees[copied], entry->ieee, 8);
            copied++;
        }
    }

    // Wipe owned collections before apply.
    if (sceneStore != nullptr) {
        sceneStore->wipeAllIncludingBakes();
    }
    if (cameraStore != nullptr && cameraStore->replaceAllFromJson("[]") != CameraWriteOk) {
        free(previousIeees);
        request->send(500, "text/plain", "Failed to wipe cameras");
        return;
    }
    if (automationStore != nullptr && !automationStore->replaceAllFromJson("[]")) {
        free(previousIeees);
        request->send(500, "text/plain", "Failed to wipe automations");
        return;
    }
    if (consoleStore != nullptr && !consoleStore->replaceAllFromJson("[]")) {
        free(previousIeees);
        request->send(500, "text/plain", "Failed to wipe consoles");
        return;
    }
    deviceMap->clearAll();

    String errorText;
    if (haveMqtt && !applyMqttJson(mqttJson.c_str(), &errorText)) {
        request->send(400, "text/plain", errorText);
        return;
    }
    if (importEmail && haveEmail) {
        if (!applyEmailJson(emailJson.c_str(), &errorText, true)) {
            request->send(400, "text/plain", errorText);
            return;
        }
        if (applySecrets && emailPassword[0] != '\0') {
            GlobalSettings *settings = settingsManager->getSettings();
            strncpy(settings->email.password, emailPassword, sizeof(settings->email.password) - 1);
            settings->email.password[sizeof(settings->email.password) - 1] = '\0';
        }
    }
    if (haveZigbee && !applyZigbeeJson(zigbeeJson.c_str(), &errorText)) {
        request->send(400, "text/plain", errorText);
        return;
    }
    if (haveHardware && !applyHardwareJson(hardwareJson.c_str(), &errorText)) {
        request->send(400, "text/plain", errorText);
        return;
    }
    if (importWifi && haveWifi) {
        GlobalSettings *settings = settingsManager->getSettings();
        String bssid;
        String deviceName;
        String apIpText;
        String modeText;
        bool otgEnabled = settings->wifi.otgEnabled;
        extractJsonString(wifiJson.c_str(), "bssid", bssid);
        extractJsonString(wifiJson.c_str(), "deviceName", deviceName);
        extractJsonString(wifiJson.c_str(), "apIp", apIpText);
        extractJsonString(wifiJson.c_str(), "mode", modeText);
        extractJsonBool(wifiJson.c_str(), "otgEnabled", otgEnabled);
        if (bssid.length() == 0) {
            bssid = WIFI_DEFAULT_BSSID;
        }
        if (deviceName.length() > 0) {
            strncpy(settings->wifi.deviceName, deviceName.c_str(), sizeof(settings->wifi.deviceName) - 1);
            settings->wifi.deviceName[sizeof(settings->wifi.deviceName) - 1] = '\0';
        }
        strncpy(settings->wifi.bssid, bssid.c_str(), sizeof(settings->wifi.bssid) - 1);
        settings->wifi.bssid[sizeof(settings->wifi.bssid) - 1] = '\0';
        if (apIpText.length() == 0) {
            apIpText = WIFI_DEFAULT_AP_IP;
        }
        IPAddress apIp;
        if (apIp.fromString(apIpText)) {
            strncpy(settings->wifi.apIp, apIp.toString().c_str(), sizeof(settings->wifi.apIp) - 1);
            settings->wifi.apIp[sizeof(settings->wifi.apIp) - 1] = '\0';
        }
        modeText.toUpperCase();
        if (modeText == "STA" || modeText == "AP") {
            settings->wifi.mode = modeText == "STA" ? WifiSettingsModeSta : WifiSettingsModeAp;
        }
        settings->wifi.otgEnabled = otgEnabled;
        if (applySecrets && wifiPassword[0] != '\0') {
            strncpy(settings->wifi.password, wifiPassword, sizeof(settings->wifi.password) - 1);
            settings->wifi.password[sizeof(settings->wifi.password) - 1] = '\0';
        }
    }

    char actorName[USER_NAME_MAX];
    strncpy(actorName, user->userName, sizeof(actorName) - 1);
    actorName[sizeof(actorName) - 1] = '\0';
    char removedUserNames[USER_STORE_MAX][USER_NAME_MAX];
    int removedUserCount = 0;
    if (!userStore->replaceFromExportJson(
            usersJson.c_str(),
            removedUserNames,
            &removedUserCount,
            USER_STORE_MAX
        )) {
        request->send(400, "text/plain", "Need a valid users list with at least one unlocked admin");
        return;
    }
    if (applyUsersRestored != nullptr
        && !applyUsersRestored(removedUserNames, removedUserCount)) {
        request->send(503, "text/plain", "Slave is not ready to store the user list");
        return;
    }
    if (haveConsoles) {
        if (consoleStore == nullptr || !consoleStore->replaceAllFromJson(consolesJson.c_str())) {
            request->send(400, "text/plain", "Need a valid consoles list");
            return;
        }
    }
    if (haveAutomations) {
        if (automationStore == nullptr
            || !automationStore->replaceAllFromJson(automationsJson.c_str())) {
            request->send(400, "text/plain", "Need a valid automations list");
            return;
        }
    }
    if (haveCameras) {
        if (cameraStore == nullptr) {
            request->send(500, "text/plain", "Cameras unavailable");
            return;
        }
        if (cameraStore->replaceAllFromJson(camerasJson.c_str()) != CameraWriteOk) {
            request->send(400, "text/plain", "Need a valid cameras list");
            return;
        }
    }
    if (haveScenes) {
        if (sceneStore == nullptr) {
            request->send(500, "text/plain", "Scenes unavailable");
            return;
        }
        if (sceneStore->replaceAllFromJson(scenesJson.c_str()) != SceneWriteOk) {
            request->send(400, "text/plain", "Need a valid scenes list");
            return;
        }
        FullRestoreBakeContext bakeCtx;
        bakeCtx.sceneStore = sceneStore;
        zip.forEach(fullRestoreWriteBakeVisitor, &bakeCtx);
        if (!bakeCtx.ok) {
            request->send(500, "text/plain", "Failed to restore scene bake images");
            return;
        }
    }
    if (haveInterconnect) {
        if (routerInterconnect == nullptr || routerInterconnect->store() == nullptr) {
            request->send(503, "text/plain", "Interconnect unavailable");
            return;
        }
        if (!routerInterconnect->store()->importJson(interconnectJson.c_str(), false)) {
            request->send(400, "text/plain", "Need a valid interconnect section");
            return;
        }
        routerInterconnect->begin();
    }
    if (haveUi) {
        applyThemeJson(uiJson.c_str(), userStore->findByName(actorName), &errorText);
    }

    if (haveDevices) {
        deviceMap->replaceFromJson(devicesJson.c_str());
    }
    int removedDeviceCount = 0;
    uint8_t (*removedIeees)[8] = nullptr;
    if (previousDeviceCount > 0 && previousIeees != nullptr) {
        removedIeees = (uint8_t (*)[8])malloc((size_t)previousDeviceCount * 8);
        if (removedIeees == nullptr) {
            free(previousIeees);
            request->send(503, "text/plain", "Out of memory for device restore");
            return;
        }
        for (int i = 0; i < previousDeviceCount; i++) {
            if (deviceMap->findByIeee(previousIeees[i]) == nullptr) {
                memcpy(removedIeees[removedDeviceCount], previousIeees[i], 8);
                removedDeviceCount++;
            }
        }
    }
    const bool devicesRestoreOk =
        applyDevicesRestored == nullptr
        || applyDevicesRestored(removedIeees, removedDeviceCount);
    free(previousIeees);
    free(removedIeees);
    if (applyDevicesRestored != nullptr && !devicesRestoreOk) {
        request->send(503, "text/plain", "Slave is not ready to store the device list");
        return;
    }
    if (applyDevicesRestored == nullptr) {
        settingsManager->saveDevicesJson();
    }

    if (historyStore != nullptr) {
        const uint16_t maxKiB = settingsManager->historyMaxSizeKiB();
        const uint16_t entrySize = settingsManager->historyEntrySize();
        if (importHistory) {
            const uint8_t *historyBytes = nullptr;
            size_t historyLen = 0;
            if (zip.findFile("history/snapshot.bin", &historyBytes, &historyLen)
                && historyBytes != nullptr
                && historyLen > 0) {
                if (!historyStore->importSnapshotFromHeap(historyBytes, historyLen)) {
                    request->send(400, "text/plain", "Failed to import history snapshot");
                    return;
                }
            } else {
                historyStore->wipeAllSamples(maxKiB, entrySize);
            }
        } else {
            historyStore->wipeAllSamples(maxKiB, entrySize);
        }
    }

    broadcastDevicesReload();
    broadcastConsolesReload();
    if (importEmail && haveEmail && onEmailSaved != nullptr) {
        onEmailSaved();
    }
    settingsManager->saveMain(true);
    settingsManager->requestRestart();
    request->send(200, "text/plain", "Restored. Device will restart.");
}
#endif

bool WebConsole::applyThemeJson(const char *json, UserRecord *user, String *errorText) {
    String themeText;
    if (user == nullptr) {
        if (errorText != nullptr) {
            *errorText = "Need signed-in user";
        }
        return false;
    }
    if (!extractJsonString(json, "theme", themeText)) {
        if (errorText != nullptr) {
            *errorText = "Need ui theme";
        }
        return false;
    }
    themeText.toLowerCase();
    if (themeText != "light" && themeText != "dark") {
        if (errorText != nullptr) {
            *errorText = "theme must be light or dark";
        }
        return false;
    }
    user->theme = UserStore::themeFromJsonId(themeText.c_str());
    userStore->noteRecordChanged(user);
    return true;
}

void WebConsole::handleThemeGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    String json = "{\"theme\":\"";
    json += UserStore::themeJsonId(user->theme);
    json += "\"}";
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleThemePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    String errorText;
    if (!applyThemeJson(body.c_str(), userStore->findByName(user->userName), &errorText)) {
        request->send(400, "text/plain", errorText);
        return;
    }
    request->send(200, "text/plain", "Saved");
}

void WebConsole::setDeviceServices(
    FoundDeviceList *foundList,
    WebConsole::SearchStartFn startSearchFn,
    WebConsole::SearchStopFn stopSearchFn,
    WebConsole::DeviceUpsertedFn upserted,
    WebConsole::DeviceRemovedFn removed
) {
    foundDevices = foundList;
    startSearch = startSearchFn;
    stopSearch = stopSearchFn;
    onDeviceUpserted = upserted;
    onDeviceRemoved = removed;
}

void WebConsole::handleDevicesGet(AsyncWebServerRequest *request) {
    if (!requireUser(request, nullptr, false)) {
        return;
    }
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    sendJsonDocument(request, deviceMap->listJson(isDeviceOnline, lastDeviceRssi, appendDeviceTelemetry));
}

void WebConsole::handleDeviceTypesGet(AsyncWebServerRequest *request) {
    if (!requireUser(request, nullptr)) {
        return;
    }
    size_t count = 0;
    const ZigbeeDeviceTypeInfo *catalog = zigbeeDeviceTypeCatalog(&count);
    String json = "[";
    for (size_t i = 0; i < count; i++) {
        if (i > 0) {
            json += ",";
        }
        json += "{\"id\":\"";
        json += catalog[i].jsonId;
        json += "\",\"label\":\"";
        appendJsonEscaped(json, catalog[i].label, strlen(catalog[i].label));
        json += "\",\"cluster\":";
        if (catalog[i].clusterId == kZigbeeDeviceTypeNoCluster) {
            json += "null";
        } else {
            json += String((unsigned)catalog[i].clusterId);
        }
        json += "}";
    }
    json += "]";
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleDevicesPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    String ieeeText;
    String friendlyName;
    String stateTopic;
    String commandTopic;
    String availability;
    String transportText;
    const bool haveIeee = extractJsonString(body.c_str(), "ieee", ieeeText);
    const bool haveTransport = extractJsonString(body.c_str(), "transport", transportText);
    extractJsonString(body.c_str(), "name", friendlyName);
    extractJsonString(body.c_str(), "friendlyName", friendlyName);
    extractJsonString(body.c_str(), "state", stateTopic);
    extractJsonString(body.c_str(), "command", commandTopic);
    extractJsonString(body.c_str(), "availability", availability);
    int parsedChannels = DEVICE_CHANNEL_COUNT_DEFAULT;
    if (!extractJsonInt(body.c_str(), "channels", parsedChannels)) {
        parsedChannels = DEVICE_CHANNEL_COUNT_DEFAULT;
    }
    if (friendlyName.length() == 0) {
        request->send(400, "text/plain", "Need friendly name");
        return;
    }
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    uint8_t ieee[8];
    memset(ieee, 0, sizeof(ieee));
    DeviceTopicEntry *existing = nullptr;
    bool isEdit = false;
    if (haveIeee && ieeeText.length() > 0) {
        if (!deviceMap->parseIeee(ieeeText.c_str(), ieee)) {
            request->send(400, "text/plain", "Bad IEEE");
            return;
        }
        existing = deviceMap->findByIeee(ieee);
        isEdit = existing != nullptr && existing->used;
    }
    if (isEdit) {
        if (!userCanEditDevices(user)) {
            request->send(403, "text/plain", "Forbidden");
            return;
        }
    } else if (!userCanAddDevices(user)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    const uint8_t requestedTransport = deviceTransportFromJsonId(transportText.c_str());
    const uint8_t storedTransport =
        isEdit ? clampDeviceTransport(existing->transport) : DeviceTransportZigbee;
    uint8_t transport = storedTransport;
    if (!isEdit) {
        transport = haveTransport ? requestedTransport : DeviceTransportZigbee;
    } else if (haveTransport) {
        transport = requestedTransport;
    }
    if (!isEdit && transport == DeviceTransportMqtt && (!haveIeee || ieeeText.length() == 0)) {
        bool allocated = false;
        for (int attempt = 0; attempt < 64 && !allocated; attempt++) {
            ieee[0] = 0xFE;
            ieee[1] = 0xFF;
            for (int byteIndex = 2; byteIndex < 8; byteIndex++) {
                ieee[byteIndex] = (uint8_t)(esp_random() & 0xFF);
            }
            if (deviceMap->findByIeee(ieee) == nullptr) {
                allocated = true;
            }
        }
        if (!allocated) {
            request->send(500, "text/plain", "Could not allocate MQTT device id");
            return;
        }
    } else if (!haveIeee || ieeeText.length() == 0) {
        request->send(400, "text/plain", "Need ieee");
        return;
    }
    const uint8_t storedType = isEdit ? existing->zigbeeType : ZigbeeDeviceTypeUnknown;
    DeviceTopicEntry *entry = deviceMap->upsert(
        ieee,
        friendlyName.c_str(),
        stateTopic.c_str(),
        commandTopic.c_str(),
        availability.c_str(),
        DeviceTopicMap::normalizeChannelCount(parsedChannels)
    );
    if (entry == nullptr) {
        request->send(400, "text/plain", "Device map full");
        return;
    }
    entry->transport = transport;
    bool parsedFullControl = false;
    if (extractJsonBool(body.c_str(), "fullControl", parsedFullControl)) {
        entry->fullControl = parsedFullControl ? 1 : 0;
    }
    bool parsedDebug = false;
    if (extractJsonBool(body.c_str(), "debug", parsedDebug)) {
        entry->debug = parsedDebug ? 1 : 0;
    } else if (!isEdit) {
        entry->debug = 0;
    }
    if (transport == DeviceTransportMqtt) {
        // Editable on create and later edit (unlike transport, which stays fixed).
        bool parsedZigbeeProtocol = false;
        if (extractJsonBool(body.c_str(), "zigbeeProtocol", parsedZigbeeProtocol)) {
            entry->zigbeeProtocol = parsedZigbeeProtocol ? 1 : 0;
        } else if (!isEdit) {
            entry->zigbeeProtocol = 0;
        }
    } else {
        entry->zigbeeProtocol = 0;
        bool parsedPublishToMqtt = false;
        if (extractJsonBool(body.c_str(), "publishToMqtt", parsedPublishToMqtt)) {
            entry->publishToMqtt = parsedPublishToMqtt ? 1 : 0;
        } else if (!isEdit) {
            entry->publishToMqtt = 0;
        }
    }
    String typeText;
    const bool haveType = extractJsonString(body.c_str(), "type", typeText);
    if (transport == DeviceTransportMqtt) {
        if (haveType) {
            entry->zigbeeType = zigbeeDeviceTypeFromJsonId(typeText.c_str());
        } else if (isEdit) {
            entry->zigbeeType = storedType;
        } else {
            entry->zigbeeType = ZigbeeDeviceTypeUnknown;
        }
    } else if (haveType) {
        entry->zigbeeType = zigbeeDeviceTypeFromJsonId(typeText.c_str());
        if (entry->zigbeeType == ZigbeeDeviceTypeUnknown && storedType != ZigbeeDeviceTypeUnknown) {
            entry->zigbeeType = storedType;
        }
    } else if (storedType != ZigbeeDeviceTypeUnknown) {
        entry->zigbeeType = storedType;
    } else if (foundDevices != nullptr) {
        entry->zigbeeType = foundDevices->zigbeeTypeForIeee(ieee);
    }
    const uint8_t storedManufacturer =
        isEdit ? existing->manufacturer : DeviceManufacturerUnknown;
    if (isEdit && storedManufacturer != DeviceManufacturerUnknown) {
        entry->manufacturer = storedManufacturer;
    } else {
        String manufacturerText;
        if (extractJsonString(body.c_str(), "manufacturer", manufacturerText)
            && manufacturerText.length() > 0) {
            entry->manufacturer = deviceManufacturerFromJsonId(manufacturerText.c_str());
        } else if (foundDevices != nullptr) {
            entry->manufacturer = deviceManufacturerFromJoinString(
                foundDevices->manufacturerForIeee(ieee)
            );
        } else {
            entry->manufacturer = DeviceManufacturerUnknown;
        }
    }
    userDataClearFieldDefs(&entry->userDataFields, &entry->userDataFieldCount);
    if (zigbeeDeviceTypeIsUserData(entry->zigbeeType)) {
        String fieldsSlice;
        if (extractJsonKeyedSlice(body.c_str(), "userDataFields", '[', fieldsSlice)
            && fieldsSlice.length() > 0) {
            userDataAssignFieldsFromJson(
                &entry->userDataFields,
                &entry->userDataFieldCount,
                fieldsSlice.c_str()
            );
        }
    }
    deviceCustomCommandClear(&entry->customCommands, &entry->customCommandCount);
    String customCommandsSlice;
    if (extractJsonKeyedSlice(body.c_str(), "customCommands", '[', customCommandsSlice)) {
        bool customValid = true;
        if (customCommandsSlice.length() > 0) {
            if (!deviceCustomCommandAssignFromJson(
                    &entry->customCommands,
                    &entry->customCommandCount,
                    customCommandsSlice.c_str(),
                    &customValid
                )
                || !customValid
                || !deviceCustomCommandDefsValidForPath(
                        entry->customCommands,
                        entry->customCommandCount,
                        deviceCustomCommandPathIsZigbee(entry->transport, entry->zigbeeProtocol)
                    )) {
                deviceCustomCommandClear(&entry->customCommands, &entry->customCommandCount);
                request->send(400, "text/plain", "Invalid customCommands");
                return;
            }
        }
    }
    reportableDataClear(&entry->reportableData, &entry->reportableDataCount);
    String reportableSlice;
    const bool haveReportable =
        extractJsonKeyedSlice(body.c_str(), "reportableData", '[', reportableSlice);
    if (haveReportable) {
        if (reportableSlice.length() > 0) {
            reportableDataAssignFromJson(
                &entry->reportableData,
                &entry->reportableDataCount,
                reportableSlice.c_str()
            );
        }
    } else if (!isEdit) {
        reportableDataAssignSeeded(
            &entry->reportableData,
            &entry->reportableDataCount,
            entry->manufacturer,
            entry->zigbeeType
        );
    } else if (existing != nullptr && existing->reportableDataCount > 0) {
        reportableDataCopy(
            &entry->reportableData,
            &entry->reportableDataCount,
            existing->reportableData,
            existing->reportableDataCount
        );
    }
    double historyEpsilonValue = -1.0;
    if (extractJsonDouble(body.c_str(), "historyEpsilon", historyEpsilonValue)) {
        entry->historyEpsilon = (float)historyEpsilonValue;
    } else if (!isEdit) {
        entry->historyEpsilon = -1.0f;
    } else if (existing != nullptr) {
        entry->historyEpsilon = existing->historyEpsilon;
    }
    int parsedHistoryChannels = 0;
    if (extractJsonIntRoot(body.c_str(), "historyChannels", parsedHistoryChannels)) {
        entry->historyChannelMask = parsedHistoryChannels > 0
            ? (uint16_t)(parsedHistoryChannels > 0xFFFF ? 0xFFFF : parsedHistoryChannels)
            : 0;
    } else if (!isEdit) {
        entry->historyChannelMask = 0;
    } else if (existing != nullptr) {
        entry->historyChannelMask = existing->historyChannelMask;
    }
    int parsedRouterId = 0;
    if (extractJsonInt(body.c_str(), "routerId", parsedRouterId) && parsedRouterId >= 0) {
        entry->routerId = (uint32_t)parsedRouterId;
    } else if (!isEdit && foundDevices != nullptr) {
        entry->routerId = foundDevices->routerIdForIeee(ieee);
    } else if (isEdit && existing != nullptr) {
        entry->routerId = existing->routerId;
    } else {
        entry->routerId = 0;
    }
    if (transport != DeviceTransportMqtt) {
        int parsedNwk = 0;
        uint16_t shortAddr = 0;
        if (extractJsonInt(body.c_str(), "nwk", parsedNwk)
            && parsedNwk > 0
            && parsedNwk <= 0xFFFF) {
            shortAddr = (uint16_t)parsedNwk;
        } else if (!isEdit && foundDevices != nullptr) {
            shortAddr = foundDevices->shortAddrForIeee(ieee);
        }
        if (DeviceTopicMap::isUsableShortAddr(shortAddr)) {
            deviceMap->applyLastKnownShort(ieee, shortAddr);
        }
    }
    if (foundDevices != nullptr) {
        foundDevices->removeIeee(ieee);
    }
    if (onDeviceUpserted != nullptr && !onDeviceUpserted(entry)) {
        request->send(503, "text/plain", "Slave is not ready to store the device");
        return;
    }
#if defined(BOARD_ROLE_HOST)
    if (historyStore != nullptr) {
        historyStore->syncSeriesFromDevices(deviceMap);
    }
#endif
    broadcastDeviceUpsert(ieee);
    request->send(200, "text/plain", "Saved");
}

void WebConsole::handleDevicesDelete(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (!userCanRemoveDevices(user)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    String ieeeText;
    if (!extractJsonString(body.c_str(), "ieee", ieeeText)) {
        request->send(400, "text/plain", "Need ieee");
        return;
    }
    uint8_t ieee[8];
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    if (!deviceMap->parseIeee(ieeeText.c_str(), ieee)) {
        request->send(400, "text/plain", "Bad IEEE");
        return;
    }
    DeviceTopicEntry *existing = deviceMap->findByIeee(ieee);
    if (existing == nullptr || !existing->used) {
        request->send(404, "text/plain", "Device not found");
        return;
    }
    const uint8_t transport = clampDeviceTransport(existing->transport);
    if (!deviceMap->removeByIeee(ieee)) {
        request->send(404, "text/plain", "Device not found");
        return;
    }
    if (onDeviceRemoved != nullptr && !onDeviceRemoved(ieee, transport)) {
        request->send(503, "text/plain", "Slave is not ready to store the device");
        return;
    }
#if defined(BOARD_ROLE_HOST)
    if (historyStore != nullptr) {
        historyStore->syncSeriesFromDevices(deviceMap);
    }
#endif
    broadcastDeviceRemoved(ieee);
    request->send(200, "text/plain", "Deleted");
}

void WebConsole::handleDevicesConfigureGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) {
        return;
    }
    if (!userCanControlDevices(user)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    String ieeeText;
    if (request->hasParam("ieee")) {
        ieeeText = request->getParam("ieee")->value();
    }
    if (ieeeText.length() == 0) {
        request->send(400, "text/plain", "Need ieee");
        return;
    }
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    uint8_t ieee[8];
    if (!deviceMap->parseIeee(ieeeText.c_str(), ieee)) {
        request->send(400, "text/plain", "Bad IEEE");
        return;
    }
    DeviceTopicEntry *entry = deviceMap->findByIeee(ieee);
    if (entry == nullptr || !entry->used) {
        request->send(404, "text/plain", "Device not found");
        return;
    }
    if (!deviceHasConfigurableAttrs(
            entry->transport,
            entry->manufacturer,
            entry->zigbeeType
        )) {
        request->send(400, "text/plain", "No configurable attributes");
        return;
    }
    const DeviceConfigAttr *matched[kDeviceConfigMatchMax];
    const size_t attrCount = deviceConfigCollectFor(
        entry->manufacturer,
        entry->zigbeeType,
        nullptr,
        matched,
        kDeviceConfigMatchMax
    );
    if (attrCount == 0) {
        request->send(400, "text/plain", "No configurable attributes");
        return;
    }
    uint16_t clusterIds[8];
    uint16_t attributeIds[8];
    const uint8_t readCount = attrCount > 8 ? 8 : (uint8_t)attrCount;
    for (uint8_t index = 0; index < readCount; index++) {
        clusterIds[index] = matched[index]->clusterId;
        attributeIds[index] = matched[index]->attributeId;
    }
    ZIGBEE_SPI_PROXY.beginConfigReads(ieee, clusterIds, attributeIds, readCount);
    for (uint8_t index = 0; index < readCount; index++) {
        ZIGBEE_SPI_PROXY.readAttribute(
            ieee,
            matched[index]->endpoint,
            matched[index]->clusterId,
            matched[index]->attributeId
        );
    }
    const unsigned long startedMs = millis();
    while (!ZIGBEE_SPI_PROXY.configReadsComplete(startedMs, 2500UL)) {
        INTER_CHIP_HOST.pump();
        delay(10);
    }
    String json = "{\"ieee\":\"";
    json += ieeeText;
    json += "\",\"attrs\":[";
    for (size_t index = 0; index < attrCount; index++) {
        const DeviceConfigAttr *attr = matched[index];
        if (index > 0) {
            json += ',';
        }
        json += "{\"id\":\"";
        json += attr->id;
        json += "\",\"label\":\"";
        json += attr->label;
        json += "\",\"type\":\"";
        json += deviceConfigValueTypeJsonId(attr->valueType);
        json += "\"";
        if (attr->valueType == DeviceConfigValueEnum && attr->choices != nullptr) {
            json += ",\"choices\":[";
            for (uint8_t choiceIndex = 0; choiceIndex < attr->choiceCount; choiceIndex++) {
                if (choiceIndex > 0) {
                    json += ',';
                }
                json += "{\"label\":\"";
                json += attr->choices[choiceIndex].label;
                json += "\",\"value\":";
                json += String((unsigned long)attr->choices[choiceIndex].value);
                json += '}';
            }
            json += ']';
        }
        uint32_t value = 0;
        bool haveValue = false;
        ZIGBEE_SPI_PROXY.configReadValue(
            ieee,
            attr->clusterId,
            attr->attributeId,
            &value,
            &haveValue
        );
        if (haveValue) {
            json += ",\"value\":";
            if (attr->valueType == DeviceConfigValueBool) {
                json += value != 0 ? "true" : "false";
            } else if (attr->valueType == DeviceConfigValueInt8) {
                json += String((long)(int8_t)value);
            } else if (attr->valueType == DeviceConfigValueInt16) {
                json += String((long)(int16_t)value);
            } else {
                json += String((unsigned long)value);
            }
        } else {
            json += ",\"value\":null,\"error\":\"unavailable\"";
        }
        json += '}';
    }
    json += "]}";
    ZIGBEE_SPI_PROXY.clearConfigReads();
    request->send(200, "application/json", json);
}

void WebConsole::handleDevicesConfigurePost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (!userCanControlDevices(user)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    String ieeeText;
    if (!extractJsonString(body.c_str(), "ieee", ieeeText) || ieeeText.length() == 0) {
        request->send(400, "text/plain", "Need ieee");
        return;
    }
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    uint8_t ieee[8];
    if (!deviceMap->parseIeee(ieeeText.c_str(), ieee)) {
        request->send(400, "text/plain", "Bad IEEE");
        return;
    }
    DeviceTopicEntry *entry = deviceMap->findByIeee(ieee);
    if (entry == nullptr || !entry->used) {
        request->send(404, "text/plain", "Device not found");
        return;
    }
    if (!deviceHasConfigurableAttrs(
            entry->transport,
            entry->manufacturer,
            entry->zigbeeType
        )) {
        request->send(400, "text/plain", "No configurable attributes");
        return;
    }
    String changesSlice;
    if (!extractJsonKeyedSlice(body.c_str(), "changes", '[', changesSlice)) {
        request->send(400, "text/plain", "Need changes");
        return;
    }
    if (changesSlice.length() == 0 || changesSlice == "[]") {
        request->send(200, "text/plain", "No changes");
        return;
    }
    const char *cursor = changesSlice.c_str();
    int writeCount = 0;
    while (cursor != nullptr && *cursor != '\0') {
        const char *objectStart = strchr(cursor, '{');
        if (objectStart == nullptr) {
            break;
        }
        const char *objectEnd = strchr(objectStart, '}');
        if (objectEnd == nullptr) {
            break;
        }
        String object = String(objectStart).substring(0, (unsigned int)(objectEnd - objectStart + 1));
        String configId;
        if (!extractJsonString(object.c_str(), "id", configId) || configId.length() == 0) {
            request->send(400, "text/plain", "Invalid change id");
            return;
        }
        const DeviceConfigAttr *attr = deviceConfigFindAttr(
            entry->manufacturer,
            entry->zigbeeType,
            nullptr,
            configId.c_str()
        );
        if (attr == nullptr) {
            request->send(400, "text/plain", "Unknown attribute");
            return;
        }
        uint32_t attributeValue = 0;
        if (attr->valueType == DeviceConfigValueBool) {
            bool boolValue = false;
            if (!extractJsonBool(object.c_str(), "value", boolValue)) {
                request->send(400, "text/plain", "Invalid bool value");
                return;
            }
            attributeValue = boolValue ? 1u : 0u;
        } else if (attr->valueType == DeviceConfigValueEnum) {
            int parsedValue = 0;
            if (!extractJsonInt(object.c_str(), "value", parsedValue)) {
                request->send(400, "text/plain", "Invalid enum value");
                return;
            }
            bool allowed = false;
            for (uint8_t choiceIndex = 0; choiceIndex < attr->choiceCount; choiceIndex++) {
                if ((uint32_t)parsedValue == attr->choices[choiceIndex].value) {
                    allowed = true;
                    break;
                }
            }
            if (!allowed) {
                request->send(400, "text/plain", "Invalid enum value");
                return;
            }
            attributeValue = (uint32_t)parsedValue;
        } else {
            int parsedValue = 0;
            if (!extractJsonInt(object.c_str(), "value", parsedValue)) {
                request->send(400, "text/plain", "Invalid value");
                return;
            }
            attributeValue = (uint32_t)parsedValue;
        }
        if (!ZIGBEE_SPI_PROXY.writeAttribute(
                ieee,
                attr->endpoint,
                attr->clusterId,
                attr->attributeId,
                attr->zclDataType,
                attributeValue
            )) {
            request->send(503, "text/plain", "Write failed");
            return;
        }
        writeCount++;
        cursor = objectEnd + 1;
    }
    if (writeCount == 0) {
        request->send(400, "text/plain", "Need changes");
        return;
    }
    request->send(200, "text/plain", "Saved");
}

void WebConsole::handleDevicesCommandPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (!userMaySendDeviceCommand(user)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    if (applyDeviceCommand == nullptr) {
        request->send(503, "text/plain", "Command path is not ready");
        return;
    }
    String ieeeText;
    String payload;
    if (!extractJsonString(body.c_str(), "ieee", ieeeText)) {
        request->send(400, "text/plain", "Need ieee");
        return;
    }
    extractJsonString(body.c_str(), "payload", payload);
    int channel = 0;
    if (!extractJsonInt(body.c_str(), "channel", channel)) {
        channel = 0;
    }
    const int status = applyDeviceCommand(ieeeText.c_str(), payload.c_str(), channel);
    if (status == 404) {
        request->send(404, "text/plain", "Device not found");
        return;
    }
    if (status == 400) {
        request->send(400, "text/plain", "Need payload");
        return;
    }
    if (status != 200) {
        request->send(status, "text/plain", "Command failed");
        return;
    }
    request->send(200, "text/plain", "Sent");
}

void WebConsole::handleDevicesFoundGet(AsyncWebServerRequest *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) {
        return;
    }
    if (!userCanAddDevices(user)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    if (foundDevices == nullptr) {
        request->send(200, "application/json", "[]");
        return;
    }
    sendJsonDocument(request, foundDevices->listJson(settingsManager->deviceMap()));
}

void WebConsole::handleDevicesSearchPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (!userCanAddDevices(user)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    bool extendersOnly = false;
    extractJsonBool(body.c_str(), "extendersOnly", extendersOnly);
    if (startSearch == nullptr || !startSearch(extendersOnly)) {
        LOGGER.warning(extendersOnly ? "Extender search did not start" : "Device search did not start");
        if (extendersOnly) {
            request->send(400, "text/plain", "No paired Extenders");
            return;
        }
        request->send(500, "text/plain", "Slave is not ready for pairing");
        return;
    }
    LOGGER.info(extendersOnly ? "Extender search started" : "Device search started");
    request->send(200, "text/plain", extendersOnly ? "Extender search started" : "Search started");
}

void WebConsole::handleDevicesStoreGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    PsramJsonBuffer json;
    if (devicesFileJson != nullptr) {
        json = devicesFileJson();
    } else {
        json += "[]";
    }
    sendJsonDocument(request, std::move(json));
}

void WebConsole::handleGatewayStatusGet(AsyncWebServerRequest *request) {
    if (!requireUser(request, nullptr, false)) {
        return;
    }
    String json = gatewayStatusJson != nullptr ? gatewayStatusJson() : String("{}");
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleDevicesSearchStopPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (!userCanAddDevices(user)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    if (stopSearch != nullptr) {
        stopSearch();
    }
    request->send(200, "text/plain", "Search stopped");
}

void WebConsole::handleDevicesRebindPost(AsyncWebServerRequest *request) {
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        return;
    }
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user)) {
        return;
    }
    if (!userCanEditDevices(user)) {
        request->send(403, "text/plain", "Forbidden");
        return;
    }
    String ieeeText;
    if (!extractJsonString(body.c_str(), "ieee", ieeeText) || ieeeText.length() == 0) {
        request->send(400, "text/plain", "Need ieee");
        return;
    }
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    uint8_t ieee[8];
    if (!deviceMap->parseIeee(ieeeText.c_str(), ieee)) {
        request->send(400, "text/plain", "Bad IEEE");
        return;
    }
    DeviceTopicEntry *entry = deviceMap->findByIeee(ieee);
    if (entry == nullptr || !entry->used) {
        request->send(404, "text/plain", "Device not found");
        return;
    }
    if (clampDeviceTransport(entry->transport) == DeviceTransportMqtt) {
        request->send(400, "text/plain", "MQTT devices cannot rebind");
        return;
    }
    uint8_t outcome = SPI_REBIND_OUTCOME_FAILED;
    // Local and remote rebind both wait up to 30s; remote targets only the device's routerId.
    const bool ok = ZIGBEE_SPI_PROXY.rebindDevice(ieee, &outcome, INTERCONNECT_REBIND_WAIT_MS);
    String json = "{\"ieee\":\"";
    json += ieeeText;
    json += "\",\"outcome\":\"";
    if (ok && outcome == SPI_REBIND_OUTCOME_IMMEDIATE_OK) {
        json += "immediateOk";
    } else if (ok && outcome == SPI_REBIND_OUTCOME_PAIRING_FALLBACK) {
        json += "pairingFallback";
    } else {
        json += "failed";
    }
    json += "\"}";
    if (!ok || outcome == SPI_REBIND_OUTCOME_FAILED) {
        request->send(502, "application/json", json);
        return;
    }
    request->send(200, "application/json", json);
}

void WebConsole::handleLogGet(AsyncWebServerRequest *request) {
    if (!requireUser(request, nullptr, false)) {
        return;
    }
    size_t start = 0;
    size_t length = 0;
    LOGGER.snapshotRingTail(Logger::kWebViewMaxBytes, &start, &length);
    AsyncWebServerResponse *response = request->beginResponse(
        "text/plain",
        length,
        [start, length](uint8_t *buffer, size_t maxLen, size_t index) -> size_t {
            return LOGGER.copyRingSlice(start, length, index, reinterpret_cast<char *>(buffer), maxLen);
        }
    );
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleLogDownloadGet(AsyncWebServerRequest *request) {
    if (!requireUser(request, nullptr, false)) {
        return;
    }
    size_t start = 0;
    size_t length = 0;
    // Full ring (not kWebViewMaxBytes). Route must use AsyncURIMatcher::exact so
    // /api/log BackwardCompatible matching cannot steal this path.
    LOGGER.snapshotRing(&start, &length);
    AsyncWebServerResponse *response = request->beginResponse(
        "text/plain",
        length,
        [start, length](uint8_t *buffer, size_t maxLen, size_t index) -> size_t {
            return LOGGER.copyRingSlice(start, length, index, reinterpret_cast<char *>(buffer), maxLen);
        }
    );
    response->addHeader("Cache-Control", "no-store");
    response->addHeader("Content-Disposition", "attachment; filename=\"z2m-log.txt\"");
    response->addHeader("X-Log-Ring-Capacity", String((unsigned long)LOGGER.ringCapacityBytes()));
    response->addHeader("X-Log-Ring-Used", String((unsigned long)length));
    request->send(response);
}

void WebConsole::handleVersionGet(AsyncWebServerRequest *request) {
    if (!requireUser(request, nullptr)) {
        return;
    }
    String json = "{\"version\":\"";
    json += FIRMWARE_VERSION;
    json += "\",\"masterVersion\":\"";
    json += FIRMWARE_VERSION;
    json += "\"}";
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleFirmwareUpdateStatusGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr, false)) {
        return;
    }
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", FIRMWARE_OTA.statusJson());
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::appendSlaveResetPauseJson(String &json) const {
    const bool active = INTER_CHIP_HOST.isSlaveResetPaused();
    const uint32_t remainingMs = INTER_CHIP_HOST.slaveResetPauseRemainingMs();
    json = "{\"active\":";
    json += active ? "true" : "false";
    json += ",\"remainingMs\":";
    json += String((unsigned long)remainingMs);
    json += "}";
}

void WebConsole::handleSlaveResetPauseGet(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr, false)) {
        return;
    }
    String json;
    appendSlaveResetPauseJson(json);
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleSlaveResetPausePost(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    PsramJsonBuffer body;
    if (!takeRequestBody(request, &body)) {
        request->send(400, "text/plain", "Bad body");
        return;
    }
    bool active = false;
    if (!extractJsonBool(body.c_str(), "active", active)) {
        request->send(400, "text/plain", "Need active");
        return;
    }
    if (active) {
        INTER_CHIP_HOST.startSlaveResetPause();
    } else {
        INTER_CHIP_HOST.cancelSlaveResetPause();
    }
    String json;
    appendSlaveResetPauseJson(json);
    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", json);
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void WebConsole::handleRebootPost(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    settingsManager->requestRestart();
    request->send(200, "text/plain", "Reboot scheduled.");
}

void WebConsole::handleOtaUpload(
    AsyncWebServerRequest *request,
    const String &filename,
    size_t index,
    uint8_t *data,
    size_t len,
    bool final,
    int command
) {
    (void)filename;
    (void)command;
    if (index == 0) {
        const UserRecord *user = authenticatedUser(request);
        if (user == nullptr || !user->isAdmin) {
            otaFailed = true;
            return;
        }
        otaStarted = true;
        otaFailed = false;
        otaCommand = U_FLASH;
        LOGGER.info("HTTP OTA firmware start");
        const size_t contentLength = request != nullptr ? request->contentLength() : 0;
        if (!FIRMWARE_OTA.beginStaging(contentLength)) {
            otaFailed = true;
            return;
        }
    }
    if (otaFailed) {
        return;
    }
    if (!FIRMWARE_OTA.writeStaging(data, len)) {
        otaFailed = true;
    }
    if (final && !otaFailed && !FIRMWARE_OTA.finishStaging()) {
        otaFailed = true;
    }
}

void WebConsole::handleOtaDone(AsyncWebServerRequest *request) {
    if (!requireAdmin(request, nullptr)) {
        return;
    }
    const FirmwareOta::Phase phase = FIRMWARE_OTA.phase();
    const bool stagingAccepted = phase == FirmwareOta::Phase::Preparing
        || phase == FirmwareOta::Phase::Slave
        || phase == FirmwareOta::Phase::VerifyingSlave
        || phase == FirmwareOta::Phase::Host
        || phase == FirmwareOta::Phase::Rebooting
        || phase == FirmwareOta::Phase::Done;
    if (!otaStarted || otaFailed || !stagingAccepted) {
        String errorMessage = "Upload failed";
        if (FIRMWARE_OTA.phase() == FirmwareOta::Phase::Failed) {
            errorMessage = FIRMWARE_OTA.statusJson();
        }
        LOGGER.error("HTTP firmware staging failed");
        FIRMWARE_OTA.abortStaging();
        otaStarted = false;
        otaFailed = false;
        request->send(500, "text/plain", errorMessage);
        return;
    }
    otaStarted = false;
    request->send(200, "text/plain", "Firmware stored. Applying present images.");
}

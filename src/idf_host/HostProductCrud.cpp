#include "HostProductApi.h"

#if defined(BOARD_ROLE_HOST)

#include "AutomationStore.h"
#include "CameraStore.h"
#include "ConsoleStore.h"
#include "Defines.h"
#include "SpiProtocol.h"
#include "WiFi.h"
#include "ZigbeeSpiProxy.h"
#include "FirmwareOta.h"
#include "DeviceConfigCatalog.h"
#include "DeviceTopicMap.h"
#include "FullBackup.h"
#include "HostAuth.h"
#include "HostBootId.h"
#include "HostHttpServer.h"
#include "HostDeviceCommand.h"
#include "HostDeviceSearch.h"
#include "HostInterconnectMain.h"
#include "HostMqttProduct.h"
#include "HostServices.h"
#include "InterChipHost.h"
#include "StatusRgb.h"
#include "InterconnectStore.h"
#include "JsonField.h"
#include "Logger.h"
#include "PsramJsonBuffer.h"
#include "HistoryStore.h"
#include "RouterInterconnect.h"
#include "SceneStore.h"
#include "SettingsManager.h"
#include "UserStore.h"
#include "ZigbeeDeviceType.h"

#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"

#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"

#include "GlobalSettings.h"

static const char *kLogTag = "host_crud";

static esp_err_t sendText(httpd_req_t *request, const char *status, const char *type, const char *body) {
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, type);
    return httpd_resp_send(request, body, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t sendJsonBuffer(httpd_req_t *request, const PsramJsonBuffer &json) {
    if (!json.ok()) {
        hostLogJsonAllocOom("sendJsonBuffer");
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, json.c_str(), json.length());
}

static bool readCookieHeader(httpd_req_t *request, char **outHeader) {
    *outHeader = nullptr;
    const size_t cookieLen = httpd_req_get_hdr_value_len(request, "Cookie") + 1;
    if (cookieLen <= 1) {
        return false;
    }
    char *cookieHeader = static_cast<char *>(malloc(cookieLen));
    if (cookieHeader == nullptr) {
        return false;
    }
    if (httpd_req_get_hdr_value_str(request, "Cookie", cookieHeader, cookieLen) != ESP_OK) {
        free(cookieHeader);
        return false;
    }
    *outHeader = cookieHeader;
    return true;
}

static const UserRecord *sessionActor(httpd_req_t *request, bool *isAdminOut) {
    if (isAdminOut != nullptr) {
        *isAdminOut = false;
    }
    char *cookieHeader = nullptr;
    if (!readCookieHeader(request, &cookieHeader)) {
        return nullptr;
    }
    char userName[USER_NAME_MAX] = {};
    bool isAdmin = false;
    const bool ok = hostAuthSessionUser(cookieHeader, userName, sizeof(userName), &isAdmin);
    free(cookieHeader);
    if (!ok) {
        return nullptr;
    }
    if (isAdminOut != nullptr) {
        *isAdminOut = isAdmin;
    }
    UserStore *users = hostProductUserStore();
    if (users == nullptr) {
        return nullptr;
    }
    const UserRecord *actor = users->findByName(userName);
    if (actor == nullptr && isAdmin) {
        actor = users->findByName("admin");
    }
    return actor;
}

static bool requireUser(httpd_req_t *request, const UserRecord **outActor, bool requireAdmin) {
    bool isAdmin = false;
    const UserRecord *actor = sessionActor(request, &isAdmin);
    if (actor == nullptr && !isAdmin) {
        sendText(request, "401 Unauthorized", "text/plain", "Unauthorized");
        return false;
    }
    if (requireAdmin && !(isAdmin || (actor != nullptr && actor->isAdmin))) {
        sendText(request, "403 Forbidden", "text/plain", "Forbidden");
        return false;
    }
    if (outActor != nullptr) {
        *outActor = actor;
    }
    return true;
}

static bool requireEditConsoles(httpd_req_t *request, const UserRecord **outActor) {
    const UserRecord *actor = nullptr;
    if (!requireUser(request, &actor, false)) {
        return false;
    }
    if (actor == nullptr || (!actor->isAdmin && !actor->editConsoles)) {
        sendText(request, "403 Forbidden", "text/plain", "Forbidden");
        return false;
    }
    if (outActor != nullptr) {
        *outActor = actor;
    }
    return true;
}

static bool requireEditScenes(httpd_req_t *request, const UserRecord **outActor) {
    const UserRecord *actor = nullptr;
    if (!requireUser(request, &actor, false)) {
        return false;
    }
    if (actor == nullptr || (!actor->isAdmin && !actor->editScenes)) {
        sendText(request, "403 Forbidden", "text/plain", "Forbidden");
        return false;
    }
    if (outActor != nullptr) {
        *outActor = actor;
    }
    return true;
}

static bool readBodyPsram(httpd_req_t *request, PsramJsonBuffer *out) {
    out->clear();
    out->requireExternalMemory();
    const size_t total = request->content_len;
    if (total == 0) {
        return true;
    }
    if (!out->reserve(total + 1)) {
        hostLogJsonAllocOom("readBodyPsram.reserve");
        sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
        return false;
    }
    size_t received = 0;
    uint8_t *chunk = (uint8_t *)heap_caps_malloc(16 * 1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (chunk == nullptr) {
        chunk = (uint8_t *)malloc(16 * 1024);
    }
    if (chunk == nullptr) {
        hostLogJsonAllocOom("readBodyPsram.chunk");
        sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
        return false;
    }
    constexpr size_t kChunkCap = 16 * 1024;
    while (received < total) {
        const size_t want = (total - received) < kChunkCap ? (total - received) : kChunkCap;
        const int got = httpd_req_recv(request, (char *)chunk, want);
        if (got <= 0) {
            free(chunk);
            sendText(request, "400 Bad Request", "text/plain", "Bad body");
            return false;
        }
        if (!out->appendBytes(chunk, (size_t)got)) {
            free(chunk);
            hostLogJsonAllocOom("readBodyPsram.append");
            sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
            return false;
        }
        received += (size_t)got;
    }
    free(chunk);
    return true;
}

static bool queryParam(httpd_req_t *request, const char *key, String &out) {
    out = "";
    char value[256];
    if (!hostHttpQueryParam(request, key, value, sizeof(value))) {
        return false;
    }
    out = value;
    return true;
}

static bool queryFlagIsOne(httpd_req_t *request, const char *key) {
    String value;
    return queryParam(request, key, value) && value == "1";
}

static esp_err_t sendConsoleWriteResult(httpd_req_t *request, ConsoleWriteResult result) {
    if (result == ConsoleWriteOk) {
        hostHttpBroadcastConsolesReload();
        return sendText(request, "200 OK", "text/plain", "Saved");
    }
    if (result == ConsoleWriteNotFound) {
        return sendText(request, "404 Not Found", "text/plain", "Console not found");
    }
    if (result == ConsoleWriteFull) {
        return sendText(request, "400 Bad Request", "text/plain", "Console table full");
    }
    if (result == ConsoleWriteBadId) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad console id");
    }
    if (result == ConsoleWriteBadName) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad console name");
    }
    if (result == ConsoleWriteOutOfMemory) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    return sendText(request, "400 Bad Request", "text/plain", "Bad console");
}

static esp_err_t sendAutomationWriteResult(httpd_req_t *request, AutomationWriteResult result) {
    if (result == AutomationWriteOk) {
        return sendText(request, "200 OK", "text/plain", "Saved");
    }
    if (result == AutomationWriteNotFound) {
        return sendText(request, "404 Not Found", "text/plain", "Automation not found");
    }
    if (result == AutomationWriteFull) {
        return sendText(request, "400 Bad Request", "text/plain", "Automation table full");
    }
    if (result == AutomationWriteBadName) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad automation name");
    }
    if (result == AutomationWriteOutOfMemory) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    if (result == AutomationWriteValidation) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            "Invalid automation (need timer, or a listener plus a complete condition value; check actions)"
        );
    }
    return sendText(request, "400 Bad Request", "text/plain", "Bad automation");
}

static esp_err_t sendCameraWriteResult(httpd_req_t *request, CameraWriteResult result) {
    if (result == CameraWriteOk) {
        return sendText(request, "200 OK", "text/plain", "Saved");
    }
    if (result == CameraWriteNotFound) {
        return sendText(request, "404 Not Found", "text/plain", "Camera not found");
    }
    if (result == CameraWriteFull) {
        return sendText(request, "400 Bad Request", "text/plain", "Camera table full");
    }
    if (result == CameraWriteBadId) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad camera id");
    }
    if (result == CameraWriteBadName) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad camera name");
    }
    if (result == CameraWriteDuplicateId) {
        return sendText(request, "409 Conflict", "text/plain", "Camera id already exists");
    }
    if (result == CameraWriteOutOfMemory) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    if (result == CameraWriteValidation) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            "Invalid camera (check name, http(s) snapshot/URL fields; live may be http(s) or rtsp)"
        );
    }
    return sendText(request, "400 Bad Request", "text/plain", "Bad camera");
}

static esp_err_t sendSceneWriteResult(httpd_req_t *request, SceneWriteResult result) {
    if (result == SceneWriteOk) {
        return sendText(request, "200 OK", "text/plain", "Saved");
    }
    if (result == SceneWriteNotFound) {
        return sendText(request, "404 Not Found", "text/plain", "Scene not found");
    }
    if (result == SceneWriteFull) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Scene store full");
    }
    if (result == SceneWriteDuplicateId) {
        return sendText(request, "409 Conflict", "text/plain", "Duplicate scene id");
    }
    if (result == SceneWriteOutOfMemory) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    if (result == SceneWriteSdUnavailable) {
        return sendText(request, "503 Service Unavailable", "text/plain", "SD card unavailable for custom background");
    }
    if (result == SceneWriteBakeFailed) {
        return sendText(request, "500 Internal Server Error", "text/plain", "Bake write failed");
    }
    if (result == SceneWriteBadName || result == SceneWriteBadId || result == SceneWriteValidation
        || result == SceneWriteParseError) {
        return sendText(request, "400 Bad Request", "text/plain", SceneStore::writeResultText(result));
    }
    return sendText(request, "400 Bad Request", "text/plain", "Bad scene");
}

// ---- Consoles CRUD ----
static esp_err_t handleConsolesPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireEditConsoles(request, nullptr)) return ESP_OK;
    ConsoleStore *store = hostProductConsoleStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Consoles unavailable");
    String name;
    bool active = true;
    extractJsonString(body.c_str(), "name", name);
    extractJsonBool(body.c_str(), "active", active);
    if (name.length() == 0) return sendText(request, "400 Bad Request", "text/plain", "Need console name");
    ConsoleRecord *created = nullptr;
    const ConsoleWriteResult result = store->createConsole(name.c_str(), active, &created);
    if (result != ConsoleWriteOk || created == nullptr) return sendConsoleWriteResult(request, result);
    hostHttpBroadcastConsolesReload();
    return sendJsonBuffer(request, store->consoleFullJson(created));
}

static esp_err_t handleConsoleGet(httpd_req_t *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    ConsoleStore *store = hostProductConsoleStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Consoles unavailable");
    String consoleId;
    queryParam(request, "id", consoleId);
    const ConsoleRecord *console = store->findById(consoleId.c_str());
    if (console == nullptr) return sendText(request, "404 Not Found", "text/plain", "Console not found");
    if (user == nullptr || (!user->isAdmin && !user->editConsoles)) {
        if (!console->active || !UserStore::userHasConsole(user, console->id)) {
            return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
        }
    }
    return sendJsonBuffer(request, store->consoleFullJson(console));
}

static esp_err_t handleConsolesSearchGet(httpd_req_t *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user == nullptr || (!user->isAdmin && !user->editConsoles)) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    ConsoleStore *store = hostProductConsoleStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Consoles unavailable");
    return sendJsonBuffer(request, store->listFullJson());
}

static esp_err_t handleConsolePut(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireEditConsoles(request, nullptr)) return ESP_OK;
    ConsoleStore *store = hostProductConsoleStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Consoles unavailable");
    String consoleId;
    extractJsonString(body.c_str(), "id", consoleId);
    if (consoleId.length() == 0) {
        return sendConsoleWriteResult(request, store->replaceConsoleFromJson(nullptr, body.c_str(), false));
    }
    return sendConsoleWriteResult(request, store->replaceConsoleFromJson(consoleId.c_str(), body.c_str(), true));
}

static esp_err_t handleConsoleDelete(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireEditConsoles(request, nullptr)) return ESP_OK;
    ConsoleStore *store = hostProductConsoleStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Consoles unavailable");
    String consoleId;
    extractJsonString(body.c_str(), "id", consoleId);
    const ConsoleWriteResult result = store->deleteConsole(consoleId.c_str());
    if (result == ConsoleWriteOk) {
        hostHttpBroadcastConsolesReload();
        return sendText(request, "200 OK", "text/plain", "Deleted");
    }
    return sendConsoleWriteResult(request, result);
}

static esp_err_t handleConsolesRunActionPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, false)) return ESP_OK;
    const int status = hostProductRunActionJson(body.c_str());
    if (status == 400) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid action object");
    }
    if (status == 503) {
        return sendText(request, "503 Service Unavailable", "text/plain", "Action runner unavailable");
    }
    return sendText(request, "200 OK", "text/plain", "Queued");
}

// ---- Automations CRUD ----
static esp_err_t handleAutomationsPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    AutomationStore *store = hostProductAutomationStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Automations unavailable");
    String name;
    String title;
    bool active = true;
    extractJsonString(body.c_str(), "name", name);
    extractJsonString(body.c_str(), "title", title);
    extractJsonBool(body.c_str(), "active", active);
    if (name.length() == 0) return sendText(request, "400 Bad Request", "text/plain", "Need automation name");
    if (title.length() == 0) title = name;
    AutomationRecord *created = nullptr;
    const AutomationWriteResult result = store->createAutomation(name.c_str(), title.c_str(), active, &created);
    if (result != AutomationWriteOk || created == nullptr) return sendAutomationWriteResult(request, result);
    return sendJsonBuffer(request, store->automationFullJson(created, true));
}

static esp_err_t handleAutomationGet(httpd_req_t *request) {
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    AutomationStore *store = hostProductAutomationStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Automations unavailable");
    String name;
    queryParam(request, "name", name);
    const AutomationRecord *automation = store->findByName(name.c_str());
    if (automation == nullptr) return sendText(request, "404 Not Found", "text/plain", "Automation not found");
    return sendJsonBuffer(request, store->automationFullJson(automation, true));
}

static esp_err_t handleAutomationPut(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    AutomationStore *store = hostProductAutomationStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Automations unavailable");
    String lookupName;
    String name;
    extractJsonString(body.c_str(), "originalName", lookupName);
    extractJsonString(body.c_str(), "name", name);
    if (lookupName.length() == 0) lookupName = name;
    if (name.length() == 0) return sendText(request, "400 Bad Request", "text/plain", "Need automation name");
    const bool exists = lookupName.length() > 0 && store->findByName(lookupName.c_str()) != nullptr;
    return sendAutomationWriteResult(
        request,
        store->replaceFromJson(exists ? lookupName.c_str() : name.c_str(), body.c_str(), exists)
    );
}

static esp_err_t handleAutomationDelete(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    AutomationStore *store = hostProductAutomationStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Automations unavailable");
    String name;
    extractJsonString(body.c_str(), "name", name);
    const AutomationWriteResult result = store->deleteAutomation(name.c_str());
    if (result == AutomationWriteOk) return sendText(request, "200 OK", "text/plain", "Deleted");
    return sendAutomationWriteResult(request, result);
}

static esp_err_t handleAutomationActivePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, false)) return ESP_OK;
    AutomationStore *store = hostProductAutomationStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Automations unavailable");
    String name;
    bool active = false;
    extractJsonString(body.c_str(), "name", name);
    extractJsonBool(body.c_str(), "active", active);
    if (name.length() == 0 || !AutomationStore::isNameSafe(name.c_str())) {
        return sendText(request, "400 Bad Request", "text/plain", "Need automation name");
    }
    if (!store->setActive(name.c_str(), active, nullptr)) {
        return sendText(request, "404 Not Found", "text/plain", "Automation not found");
    }
    return sendText(request, "200 OK", "text/plain", "Updated");
}


enum CameraHeavyOp : uint8_t {
    CameraHeavyNone = 0,
    CameraHeavyResolve = 1,
    CameraHeavyTestSnapshots = 2
};

static volatile CameraHeavyOp s_cameraHeavyOp = CameraHeavyNone;
static volatile bool s_cameraHeavyRunning = false;
static volatile bool s_cameraHeavyDone = false;
static char *s_cameraHeavyBody = nullptr;
static char *s_cameraHeavyResult = nullptr;
static TaskHandle_t s_cameraHeavyTask = nullptr;

static bool cameraHeavyBodyNeedsHttps(const char *body) {
    return body != nullptr && strstr(body, "https://") != nullptr;
}

static void cameraHeavyWorkerTask(void * /*param*/) {
    char *body = s_cameraHeavyBody;
    s_cameraHeavyBody = nullptr;
    const CameraHeavyOp op = s_cameraHeavyOp;
    CameraStore *store = hostProductCameraStore();
    PsramJsonBuffer json;
    if (store == nullptr) {
        json += "{\"ok\":false,\"error\":\"Cameras unavailable\"}";
    } else if (op == CameraHeavyResolve) {
        json = store->testOnvifJson(body);
    } else if (op == CameraHeavyTestSnapshots) {
        json = store->testSnapshotsJson(body);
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
    s_cameraHeavyResult = result;
    s_cameraHeavyRunning = false;
    s_cameraHeavyDone = true;
    s_cameraHeavyTask = nullptr;
    vTaskDelete(nullptr);
}

static bool queueCameraHeavyOp(CameraHeavyOp op, const char *body, String *errorOut) {
    if (op == CameraHeavyNone) {
        if (errorOut) *errorOut = "bad op";
        return false;
    }
    if (s_cameraHeavyRunning) {
        if (errorOut) *errorOut = "Camera operation busy";
        return false;
    }
    if (s_cameraHeavyDone || s_cameraHeavyResult != nullptr) {
        if (s_cameraHeavyResult != nullptr) {
            free(s_cameraHeavyResult);
            s_cameraHeavyResult = nullptr;
        }
        s_cameraHeavyDone = false;
        s_cameraHeavyOp = CameraHeavyNone;
    }
    const size_t bodyBytes = (body != nullptr ? strlen(body) : 0) + 1;
    char *copy = static_cast<char *>(heap_caps_malloc(bodyBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (copy == nullptr) {
        copy = static_cast<char *>(malloc(bodyBytes));
    }
    if (copy == nullptr) {
        if (errorOut) *errorOut = "Out of memory";
        return false;
    }
    if (body != nullptr) {
        memcpy(copy, body, bodyBytes - 1);
    }
    copy[bodyBytes - 1] = '\0';
    s_cameraHeavyBody = copy;
    s_cameraHeavyResult = nullptr;
    s_cameraHeavyOp = op;
    s_cameraHeavyDone = false;
    s_cameraHeavyRunning = true;
    const bool needsHttps = cameraHeavyBodyNeedsHttps(copy);
    const uint32_t stackWords = needsHttps ? (32u * 1024u / sizeof(StackType_t)) : (16u * 1024u / sizeof(StackType_t));
    const BaseType_t created = xTaskCreatePinnedToCore(
        cameraHeavyWorkerTask, "camOnvif", stackWords, nullptr, 1, &s_cameraHeavyTask, 1
    );
    if (created != pdPASS) {
        s_cameraHeavyRunning = false;
        s_cameraHeavyTask = nullptr;
        free(s_cameraHeavyBody);
        s_cameraHeavyBody = nullptr;
        s_cameraHeavyOp = CameraHeavyNone;
        if (errorOut) *errorOut = "Camera worker start failed";
        return false;
    }
    return true;
}

// ---- Cameras CRUD + discover/media/test ----
static esp_err_t handleCamerasPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    CameraRecord *created = nullptr;
    const CameraWriteResult result = store->createFromJson(body.c_str(), &created);
    if (result != CameraWriteOk || created == nullptr) return sendCameraWriteResult(request, result);
    return sendJsonBuffer(request, store->cameraFullJson(created, true));
}

static esp_err_t handleCameraGet(httpd_req_t *request) {
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    String cameraId;
    queryParam(request, "id", cameraId);
    const CameraRecord *camera = store->findById(cameraId.c_str());
    if (camera == nullptr) return sendText(request, "404 Not Found", "text/plain", "Camera not found");
    return sendJsonBuffer(request, store->cameraFullJson(camera, true));
}

static esp_err_t handleCameraPut(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    String lookupId;
    String cameraId;
    extractJsonString(body.c_str(), "originalId", lookupId);
    extractJsonString(body.c_str(), "id", cameraId);
    if (lookupId.length() == 0) lookupId = cameraId;
    if (lookupId.length() == 0) return sendText(request, "400 Bad Request", "text/plain", "Need camera id");
    const bool keepId = cameraId.length() == 0 || cameraId == lookupId;
    return sendCameraWriteResult(request, store->replaceFromJson(lookupId.c_str(), body.c_str(), keepId));
}

static esp_err_t handleCameraDelete(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    String cameraId;
    extractJsonString(body.c_str(), "id", cameraId);
    const CameraWriteResult result = store->deleteById(cameraId.c_str());
    if (result == CameraWriteOk) return sendText(request, "200 OK", "text/plain", "Deleted");
    return sendCameraWriteResult(request, result);
}

static esp_err_t handleCameraMediaGet(httpd_req_t *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr || user == nullptr) {
        return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    }
    String cameraId;
    queryParam(request, "id", cameraId);
    const CameraRecord *camera = store->findById(cameraId.c_str());
    if (camera == nullptr) {
        return sendText(request, "404 Not Found", "text/plain", "Camera not found");
    }
    if (!CameraStore::userMayView(camera, user->userName, user->isAdmin || user->editConsoles)) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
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
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, json.c_str(), json.length());
}

static esp_err_t handleCamerasDiscoverGet(httpd_req_t *request) {
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    PsramJsonBuffer json;
    json.requireExternalMemory();
    if (!json.reserve(512)) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    json += "{\"discovering\":";
    json += store->isDiscovering() ? "true" : "false";
    json += ",\"cameras\":";
    PsramJsonBuffer camerasJson = store->discoveredJson();
    if (!camerasJson.ok()) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    json += camerasJson.length() == 0 ? "[]" : camerasJson.c_str();
    json += "}";
    return sendJsonBuffer(request, json);
}

static esp_err_t handleCamerasDiscoverStartPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    String typeText;
    extractJsonString(body.c_str(), "type", typeText);
    if (typeText.length() == 0) {
        typeText = "onvif";
    }
    if (typeText != "onvif") {
        return sendText(request, "400 Bad Request", "text/plain", "Unsupported camera type");
    }
    if (!store->startDiscovery(CAMERA_TYPE_ONVIF)) {
        return sendText(request, "500 Internal Server Error", "text/plain", "Discover start failed");
    }
    return sendText(request, "200 OK", "text/plain", "Started");
}

static esp_err_t handleCamerasDiscoverStopPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    readBodyPsram(request, &body);
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    store->stopDiscovery();
    return sendText(request, "200 OK", "text/plain", "Stopped");
}

static esp_err_t handleCamerasDiscoverClearPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    readBodyPsram(request, &body);
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    store->clearDiscoveryResults();
    return sendText(request, "200 OK", "text/plain", "Cleared");
}

static esp_err_t handleCamerasTestPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    String errorText;
    if (!queueCameraHeavyOp(CameraHeavyResolve, body.c_str(), &errorText)) {
        return sendText(request, "503 Service Unavailable", "text/plain", errorText.length() > 0 ? errorText.c_str() : "Camera operation busy");
    }
    return sendText(request, "200 OK", "application/json", "{\"accepted\":true,\"op\":\"resolve\"}");
}

static esp_err_t handleCamerasTestSnapshotsPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    CameraStore *store = hostProductCameraStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
    String errorText;
    if (!queueCameraHeavyOp(CameraHeavyTestSnapshots, body.c_str(), &errorText)) {
        return sendText(request, "503 Service Unavailable", "text/plain", errorText.length() > 0 ? errorText.c_str() : "Camera operation busy");
    }
    return sendText(request, "200 OK", "application/json", "{\"accepted\":true,\"op\":\"test\"}");
}

static esp_err_t handleCamerasTestStatusGet(httpd_req_t *request) {
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    if (s_cameraHeavyRunning) {
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_send(request, "{\"done\":false,\"running\":true}", HTTPD_RESP_USE_STRLEN);
    }
    if (!s_cameraHeavyDone) {
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_send(request, "{\"done\":false,\"running\":false}", HTTPD_RESP_USE_STRLEN);
    }
    char *result = s_cameraHeavyResult;
    s_cameraHeavyResult = nullptr;
    s_cameraHeavyDone = false;
    s_cameraHeavyOp = CameraHeavyNone;
    const char *payload = result != nullptr ? result : "{\"ok\":false,\"error\":\"out of memory\",\"done\":true}";
    PsramJsonBuffer wrapped;
    wrapped += "{\"done\":true,\"result\":";
    wrapped += payload;
    wrapped += "}";
    esp_err_t err = sendJsonBuffer(request, wrapped);
    if (result != nullptr) {
        free(result);
    }
    return err;
}

// ---- Scenes CRUD + bake/view ----
static esp_err_t handleScenesPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireEditScenes(request, nullptr)) return ESP_OK;
    SceneStore *store = hostProductSceneStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Scenes unavailable");
    SceneRecord *created = nullptr;
    const SceneWriteResult result = store->createFromJson(body.c_str(), &created);
    if (result != SceneWriteOk || created == nullptr) return sendSceneWriteResult(request, result);
    return sendJsonBuffer(request, store->sceneFullJson(created));
}

static esp_err_t handleSceneGet(httpd_req_t *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user == nullptr || (!user->editScenes && !user->editConsoles && !user->isAdmin)) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    SceneStore *store = hostProductSceneStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Scenes unavailable");
    String sceneId;
    queryParam(request, "id", sceneId);
    const SceneRecord *scene = store->findById(sceneId.c_str());
    if (scene == nullptr) return sendText(request, "404 Not Found", "text/plain", "Scene not found");
    return sendJsonBuffer(request, store->sceneFullJson(scene));
}

static esp_err_t handleScenePut(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireEditScenes(request, nullptr)) return ESP_OK;
    SceneStore *store = hostProductSceneStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Scenes unavailable");
    String sceneId;
    if (!queryParam(request, "id", sceneId)) {
        extractJsonString(body.c_str(), "id", sceneId);
    }
    return sendSceneWriteResult(request, store->replaceFromJson(sceneId.c_str(), body.c_str(), true));
}

static esp_err_t handleSceneDelete(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireEditScenes(request, nullptr)) return ESP_OK;
    SceneStore *store = hostProductSceneStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Scenes unavailable");
    String sceneId;
    if (!queryParam(request, "id", sceneId)) {
        extractJsonString(body.c_str(), "id", sceneId);
    }
    const SceneWriteResult result = store->deleteById(sceneId.c_str());
    if (result == SceneWriteOk) return sendText(request, "200 OK", "text/plain", "Deleted");
    return sendSceneWriteResult(request, result);
}

static esp_err_t handleSceneViewGet(httpd_req_t *request) {
    if (!requireUser(request, nullptr, false)) return ESP_OK;
    SceneStore *store = hostProductSceneStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Scenes unavailable");
    String sceneId;
    queryParam(request, "id", sceneId);
    const SceneRecord *scene = store->findById(sceneId.c_str());
    if (scene == nullptr) return sendText(request, "404 Not Found", "text/plain", "Scene not found");
    return sendJsonBuffer(request, store->sceneFullJson(scene));
}

static esp_err_t handleSceneBakeGet(httpd_req_t *request) {
    if (!requireUser(request, nullptr, false)) return ESP_OK;
    SceneStore *store = hostProductSceneStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Scenes unavailable");
    String sceneId;
    queryParam(request, "id", sceneId);
    uint8_t *bytes = nullptr;
    size_t size = 0;
    const char *contentType = "image/jpeg";
    if (!store->readBakeImage(sceneId.c_str(), &bytes, &size, &contentType) || bytes == nullptr || size == 0) {
        return sendText(request, "404 Not Found", "text/plain", "Bake not found");
    }
    httpd_resp_set_type(request, contentType != nullptr ? contentType : "image/jpeg");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
#if defined(BOARD_HOST_S3)
    // S3: one-shot send of a large bake JPEG fills lwIP TCP_SND_BUF from internal
    // DRAM (lab: console with 2 images dropped free heap ~36 KiB). Chunk + yield
    // so the stack can drain; bake bytes themselves stay in PSRAM.
    constexpr size_t kChunkBytes = 4096;
    esp_err_t err = ESP_OK;
    size_t offset = 0;
    while (offset < size) {
        size_t chunk = size - offset;
        if (chunk > kChunkBytes) {
            chunk = kChunkBytes;
        }
        err = httpd_resp_send_chunk(
            request,
            reinterpret_cast<const char *>(bytes + offset),
            chunk
        );
        if (err != ESP_OK) {
            ESP_LOGW(
                kLogTag,
                "scene bake chunk send failed at %u/%u: %s",
                (unsigned)offset,
                (unsigned)size,
                esp_err_to_name(err)
            );
            httpd_resp_send_chunk(request, nullptr, 0);
            break;
        }
        offset += chunk;
        if (offset < size) {
            vTaskDelay(1);
        }
    }
    if (err == ESP_OK) {
        err = httpd_resp_send_chunk(request, nullptr, 0);
    }
#else
    const esp_err_t err = httpd_resp_send(request, reinterpret_cast<const char *>(bytes), size);
#endif
    free(bytes);
    return err;
}

static esp_err_t handleSceneBakePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireEditScenes(request, nullptr)) return ESP_OK;
    SceneStore *store = hostProductSceneStore();
    if (store == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Scenes unavailable");
    String sceneId;
    queryParam(request, "id", sceneId);
    return sendSceneWriteResult(
        request,
        store->writeBakeJpeg(
            sceneId.c_str(),
            reinterpret_cast<const uint8_t *>(body.c_str()),
            body.length()
        )
    );
}

// ---- Devices ----
static esp_err_t handleDevicesPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireUser(request, nullptr, false)) {
        return ESP_OK;
    }
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return sendText(request, "500 Internal Server Error", "text/plain", "Devices unavailable");
    }
    // Single-device upsert (Arduino WebConsole::handleDevicesPost) — not replace-all.
    String ieeeText;
    String friendlyName;
    String transportText;
    String stateTopic;
    String commandTopic;
    String availability;
    const bool haveIeee = extractJsonString(body.c_str(), "ieee", ieeeText);
    const bool haveTransport = extractJsonString(body.c_str(), "transport", transportText);
    extractJsonString(body.c_str(), "name", friendlyName);
    extractJsonString(body.c_str(), "friendlyName", friendlyName);
    // UI sends state/command; accept stateTopic/commandTopic as aliases.
    if (!extractJsonString(body.c_str(), "state", stateTopic)) {
        extractJsonString(body.c_str(), "stateTopic", stateTopic);
    }
    if (!extractJsonString(body.c_str(), "command", commandTopic)) {
        extractJsonString(body.c_str(), "commandTopic", commandTopic);
    }
    extractJsonString(body.c_str(), "availability", availability);
    int parsedChannels = DEVICE_CHANNEL_COUNT_DEFAULT;
    if (!extractJsonInt(body.c_str(), "channels", parsedChannels)) {
        parsedChannels = DEVICE_CHANNEL_COUNT_DEFAULT;
    }
    if (friendlyName.length() == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "Need friendly name");
    }
    DeviceTopicMap *deviceMap = settings->deviceMap();
    uint8_t ieee[8];
    memset(ieee, 0, sizeof(ieee));
    DeviceTopicEntry *existing = nullptr;
    if (haveIeee && ieeeText.length() > 0) {
        if (!deviceMap->parseIeee(ieeeText.c_str(), ieee)) {
            return sendText(request, "400 Bad Request", "text/plain", "Bad IEEE");
        }
        existing = deviceMap->findByIeee(ieee);
    }
    const bool isEdit = existing != nullptr && existing->used;
    const uint8_t requestedTransport = deviceTransportFromJsonId(transportText.c_str());
    uint8_t transport = isEdit ? clampDeviceTransport(existing->transport) : DeviceTransportZigbee;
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
            return sendText(request, "500 Internal Server Error", "text/plain", "Could not allocate MQTT device id");
        }
    } else if (!haveIeee || ieeeText.length() == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "Need ieee");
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
        return sendText(request, "400 Bad Request", "text/plain", "Device map full");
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
                return sendText(request, "400 Bad Request", "text/plain", "Invalid customCommands");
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
    } else if (!isEdit && transport != DeviceTransportMqtt) {
        entry->routerId = hostDeviceSearchRouterIdForIeee(ieee);
    } else if (isEdit && existing != nullptr) {
        entry->routerId = existing->routerId;
    } else {
        entry->routerId = 0;
    }
    if (transport != DeviceTransportMqtt) {
        int parsedNwk = 0;
        if (extractJsonInt(body.c_str(), "nwk", parsedNwk)
            && parsedNwk > 0
            && parsedNwk <= 0xFFFF) {
            deviceMap->applyLastKnownShort(ieee, (uint16_t)parsedNwk);
        }
    }
    settings->saveDevicesJson();
    hostMqttProductSubscribeDeviceCommands();
    if (transport != DeviceTransportMqtt) {
        hostDeviceRegistryUpsert(ieee);
    }
    HistoryStore *historyStore = hostProductHistoryStore();
    if (historyStore != nullptr) {
        historyStore->syncSeriesFromDevices(deviceMap);
    }
    hostDeviceSearchForgetIeee(ieee);
    hostHttpNotifyDeviceLiveChanged(ieee);
    return sendText(request, "200 OK", "text/plain", "Saved");
}

static esp_err_t handleDevicesDelete(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user == nullptr || (!user->isAdmin && !user->removeDevices)) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Devices unavailable");
    String ieeeText;
    if (!extractJsonString(body.c_str(), "ieee", ieeeText)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need ieee");
    }
    DeviceTopicMap *deviceMap = settings->deviceMap();
    uint8_t ieee[8];
    if (!deviceMap->parseIeee(ieeeText.c_str(), ieee)) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad IEEE");
    }
    DeviceTopicEntry *existing = deviceMap->findByIeee(ieee);
    if (existing == nullptr || !existing->used) {
        return sendText(request, "404 Not Found", "text/plain", "Device not found");
    }
    const uint8_t transport = clampDeviceTransport(existing->transport);
    if (!deviceMap->removeByIeee(ieee)) {
        return sendText(request, "404 Not Found", "text/plain", "Device not found");
    }
    settings->saveDevicesJson();
    hostMqttProductSubscribeDeviceCommands();
    if (transport == DeviceTransportMqtt) {
        ZIGBEE_SPI_PROXY.forgetDeviceTelemetry(ieee);
    } else if (!ZIGBEE_SPI_PROXY.enqueueDeviceDelete(ieee)) {
        return sendText(request, "503 Service Unavailable", "text/plain", "Slave is not ready to store the device");
    }
    HistoryStore *historyStore = hostProductHistoryStore();
    if (historyStore != nullptr) {
        historyStore->syncSeriesFromDevices(deviceMap);
    }
    hostHttpBroadcastDeviceRemoved(ieee);
    return sendText(request, "200 OK", "text/plain", "Deleted");
}

static esp_err_t handleDeviceTypesGet(httpd_req_t *request) {
    if (!requireUser(request, nullptr, false)) return ESP_OK;
    size_t count = 0;
    const ZigbeeDeviceTypeInfo *catalog = zigbeeDeviceTypeCatalog(&count);
    PsramJsonBuffer json;
    json.requireExternalMemory();
    json += "[";
    for (size_t i = 0; i < count; i++) {
        if (i > 0) {
            json += ",";
        }
        json += "{\"id\":\"";
        appendJsonEscaped(json, catalog[i].jsonId, 64);
        json += "\",\"label\":\"";
        appendJsonEscaped(json, catalog[i].label, 64);
        json += "\",\"cluster\":";
        if (catalog[i].clusterId == kZigbeeDeviceTypeNoCluster) {
            json += "null";
        } else {
            char digits[16];
            snprintf(digits, sizeof(digits), "%u", (unsigned)catalog[i].clusterId);
            json += digits;
        }
        json += "}";
    }
    json += "]";
    return sendJsonBuffer(request, json);
}

static esp_err_t handleDevicesConfigureGet(httpd_req_t *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user != nullptr && !user->isAdmin && !user->controlDevices) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    String ieeeText;
    queryParam(request, "ieee", ieeeText);
    if (ieeeText.length() == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "Need ieee");
    }
    SettingsManager *settingsManager = hostProductSettingsManager();
    if (settingsManager == nullptr) {
        return sendText(request, "500 Internal Server Error", "text/plain", "Unavailable");
    }
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    uint8_t ieee[8];
    if (!deviceMap->parseIeee(ieeeText.c_str(), ieee)) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad IEEE");
    }
    DeviceTopicEntry *entry = deviceMap->findByIeee(ieee);
    if (entry == nullptr || !entry->used) {
        return sendText(request, "404 Not Found", "text/plain", "Device not found");
    }
    if (!deviceHasConfigurableAttrs(entry->transport, entry->manufacturer, entry->zigbeeType)) {
        return sendText(request, "400 Bad Request", "text/plain", "No configurable attributes");
    }
    const DeviceConfigAttr *matched[kDeviceConfigMatchMax];
    const size_t attrCount = deviceConfigCollectFor(
        entry->manufacturer, entry->zigbeeType, nullptr, matched, kDeviceConfigMatchMax
    );
    if (attrCount == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "No configurable attributes");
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
        ZIGBEE_SPI_PROXY.configReadValue(ieee, attr->clusterId, attr->attributeId, &value, &haveValue);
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
    return sendText(request, "200 OK", "application/json", json.c_str());
}

static esp_err_t handleDevicesConfigurePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user != nullptr && !user->isAdmin && !user->controlDevices) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    String ieeeText;
    if (!extractJsonString(body.c_str(), "ieee", ieeeText) || ieeeText.length() == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "Need ieee");
    }
    SettingsManager *settingsManager = hostProductSettingsManager();
    if (settingsManager == nullptr) {
        return sendText(request, "500 Internal Server Error", "text/plain", "Unavailable");
    }
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    uint8_t ieee[8];
    if (!deviceMap->parseIeee(ieeeText.c_str(), ieee)) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad IEEE");
    }
    DeviceTopicEntry *entry = deviceMap->findByIeee(ieee);
    if (entry == nullptr || !entry->used) {
        return sendText(request, "404 Not Found", "text/plain", "Device not found");
    }
    if (!deviceHasConfigurableAttrs(entry->transport, entry->manufacturer, entry->zigbeeType)) {
        return sendText(request, "400 Bad Request", "text/plain", "No configurable attributes");
    }
    String changesSlice;
    if (!extractJsonKeyedSlice(body.c_str(), "changes", '[', changesSlice)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need changes");
    }
    if (changesSlice.length() == 0 || changesSlice == "[]") {
        return sendText(request, "200 OK", "text/plain", "No changes");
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
            return sendText(request, "400 Bad Request", "text/plain", "Invalid change id");
        }
        const DeviceConfigAttr *attr = deviceConfigFindAttr(
            entry->manufacturer, entry->zigbeeType, nullptr, configId.c_str()
        );
        if (attr == nullptr) {
            return sendText(request, "400 Bad Request", "text/plain", "Unknown attribute");
        }
        uint32_t attributeValue = 0;
        if (attr->valueType == DeviceConfigValueBool) {
            bool boolValue = false;
            if (!extractJsonBool(object.c_str(), "value", boolValue)) {
                return sendText(request, "400 Bad Request", "text/plain", "Invalid bool value");
            }
            attributeValue = boolValue ? 1u : 0u;
        } else if (attr->valueType == DeviceConfigValueEnum) {
            int parsedValue = 0;
            if (!extractJsonInt(object.c_str(), "value", parsedValue)) {
                return sendText(request, "400 Bad Request", "text/plain", "Invalid enum value");
            }
            bool allowed = false;
            for (uint8_t choiceIndex = 0; choiceIndex < attr->choiceCount; choiceIndex++) {
                if ((uint32_t)parsedValue == attr->choices[choiceIndex].value) {
                    allowed = true;
                    break;
                }
            }
            if (!allowed) {
                return sendText(request, "400 Bad Request", "text/plain", "Invalid enum value");
            }
            attributeValue = (uint32_t)parsedValue;
        } else {
            int parsedValue = 0;
            if (!extractJsonInt(object.c_str(), "value", parsedValue)) {
                return sendText(request, "400 Bad Request", "text/plain", "Invalid value");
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
            return sendText(request, "503 Service Unavailable", "text/plain", "Write failed");
        }
        writeCount++;
        cursor = objectEnd + 1;
    }
    if (writeCount == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "Need changes");
    }
    return sendText(request, "200 OK", "text/plain", "Saved");
}

static esp_err_t handleDevicesCommandPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user != nullptr && !user->isAdmin && !user->controlDevices) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    String ieeeText;
    String payload;
    if (!extractJsonString(body.c_str(), "ieee", ieeeText)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need ieee");
    }
    extractJsonString(body.c_str(), "payload", payload);
    int channel = 0;
    extractJsonInt(body.c_str(), "channel", channel);
    const int status = hostDeviceApplyCommand(ieeeText.c_str(), payload.c_str(), channel);
    if (status == 404) {
        return sendText(request, "404 Not Found", "text/plain", "Device not found");
    }
    if (status == 400) {
        return sendText(request, "400 Bad Request", "text/plain", "Need payload");
    }
    if (status != 200) {
        return sendText(request, "503 Service Unavailable", "text/plain", "Command failed");
    }
    return sendText(request, "200 OK", "text/plain", "Sent");
}

static esp_err_t handleDevicesSearchPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    readBodyPsram(request, &body);
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user != nullptr && !user->isAdmin && !user->addDevices) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    bool extendersOnly = false;
    extractJsonBool(body.c_str(), "extendersOnly", extendersOnly);
    if (!hostDeviceSearchStart(extendersOnly)) {
        LOGGER.warning(extendersOnly ? "Extender search did not start" : "Device search did not start");
        if (extendersOnly) {
            return sendText(request, "400 Bad Request", "text/plain", "No paired Extenders");
        }
        return sendText(request, "500 Internal Server Error", "text/plain", "Slave is not ready for pairing");
    }
    LOGGER.info(extendersOnly ? "Extender search started" : "Device search started");
    return sendText(request, "200 OK", "text/plain", extendersOnly ? "Extender search started" : "Search started");
}

static esp_err_t handleDevicesSearchStopPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    readBodyPsram(request, &body);
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user != nullptr && !user->isAdmin && !user->addDevices) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    hostDeviceSearchStop();
    return sendText(request, "200 OK", "text/plain", "Search stopped");
}

static esp_err_t handleDevicesSearchStatusGet(httpd_req_t *request) {
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user != nullptr && !user->isAdmin && !user->addDevices) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    return sendJsonBuffer(request, hostDeviceSearchStatusJson());
}

static bool s_rebindFallbackActive = false;
static uint8_t s_rebindFallbackIeee[8] = {};
static uint32_t s_rebindFallbackRouterId = 0;

static esp_err_t handleDevicesRebindPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user != nullptr && !user->isAdmin && !user->editDevices) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    String ieeeText;
    if (!extractJsonString(body.c_str(), "ieee", ieeeText) || ieeeText.length() == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "Need ieee");
    }
    SettingsManager *settingsManager = hostProductSettingsManager();
    if (settingsManager == nullptr) {
        return sendText(request, "500 Internal Server Error", "text/plain", "Unavailable");
    }
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    uint8_t ieee[8];
    if (!deviceMap->parseIeee(ieeeText.c_str(), ieee)) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad IEEE");
    }
    DeviceTopicEntry *entry = deviceMap->findByIeee(ieee);
    if (entry == nullptr || !entry->used) {
        return sendText(request, "404 Not Found", "text/plain", "Device not found");
    }
    if (clampDeviceTransport(entry->transport) == DeviceTransportMqtt) {
        return sendText(request, "400 Bad Request", "text/plain", "MQTT devices cannot rebind");
    }
    const uint32_t fallbackRouterId = entry->routerId;
    uint8_t outcome = SPI_REBIND_OUTCOME_FAILED;
    const bool ok = ZIGBEE_SPI_PROXY.rebindDevice(ieee, &outcome, INTERCONNECT_REBIND_WAIT_MS);
    if (ok && outcome == SPI_REBIND_OUTCOME_PAIRING_FALLBACK) {
        memcpy(s_rebindFallbackIeee, ieee, 8);
        s_rebindFallbackRouterId = fallbackRouterId;
        s_rebindFallbackActive = true;
    } else if (s_rebindFallbackActive && memcmp(s_rebindFallbackIeee, ieee, 8) == 0) {
        s_rebindFallbackActive = false;
    }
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
        return sendText(request, "502 Bad Gateway", "application/json", json.c_str());
    }
    return sendText(request, "200 OK", "application/json", json.c_str());
}

static esp_err_t handleDevicesRebindCancelPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    const UserRecord *user = nullptr;
    if (!requireUser(request, &user, false)) return ESP_OK;
    if (user != nullptr && !user->isAdmin && !user->editDevices) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    String ieeeText;
    if (!extractJsonString(body.c_str(), "ieee", ieeeText) || ieeeText.length() == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "Need ieee");
    }
    SettingsManager *settingsManager = hostProductSettingsManager();
    if (settingsManager == nullptr) {
        return sendText(request, "500 Internal Server Error", "text/plain", "Unavailable");
    }
    uint8_t ieee[8];
    if (!settingsManager->deviceMap()->parseIeee(ieeeText.c_str(), ieee)) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad IEEE");
    }
    bool cancelled = false;
    if (s_rebindFallbackActive && memcmp(s_rebindFallbackIeee, ieee, 8) == 0) {
        bool stopped = false;
        if (s_rebindFallbackRouterId == 0) {
            stopped = ZIGBEE_SPI_PROXY.closeJoin();
        } else {
            RouterInterconnect *router = hostInterconnectMainRouter();
            stopped = router != nullptr && router->stopSearchOnRouter(s_rebindFallbackRouterId);
        }
        if (!stopped) {
            return sendText(request, "502 Bad Gateway", "text/plain", "Rebind cancel failed");
        }
        s_rebindFallbackActive = false;
        cancelled = true;
    }
    String json = "{\"ieee\":\"";
    json += ieeeText;
    json += "\",\"cancelled\":";
    json += cancelled ? "true" : "false";
    json += "}";
    return sendText(request, "200 OK", "application/json", json.c_str());
}

static esp_err_t handleInterconnectExportGet(httpd_req_t *request) {
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    InterconnectStore *store = hostProductInterconnectStore();
    if (store == nullptr) return sendText(request, "503 Service Unavailable", "text/plain", "Interconnect unavailable");
    return sendJsonBuffer(request, store->exportJson());
}

static esp_err_t handleInterconnectImportPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    InterconnectStore *store = hostProductInterconnectStore();
    if (store == nullptr) return sendText(request, "503 Service Unavailable", "text/plain", "Interconnect unavailable");
    if (!store->importJson(body.c_str(), false)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid interconnect object");
    }
    store->requestPersist();
    return sendText(request, "200 OK", "text/plain", "Imported");
}

static esp_err_t handleSlaveResetPausePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) return ESP_OK;
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    bool active = false;
    if (!extractJsonBool(body.c_str(), "active", active)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need active");
    }
    if (active) {
        INTER_CHIP_HOST.startSlaveResetPause();
    } else {
        INTER_CHIP_HOST.cancelSlaveResetPause();
    }
    char json[96];
    snprintf(
        json,
        sizeof(json),
        "{\"active\":%s,\"remainingMs\":%lu}",
        INTER_CHIP_HOST.isSlaveResetPaused() ? "true" : "false",
        (unsigned long)INTER_CHIP_HOST.slaveResetPauseRemainingMs()
    );
    return sendText(request, "200 OK", "application/json", json);
}

static esp_err_t handleUpdateStatusGet(httpd_req_t *request) {
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    const String json = FIRMWARE_OTA.statusJson();
    return httpd_resp_send(request, json.c_str(), json.length());
}

static esp_err_t handleHwAliasGet(httpd_req_t *request) {
    // Alias of /api/hardware GET — redirect by reusing status shape from settings.
    if (!requireUser(request, nullptr, true)) return ESP_OK;
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) return sendText(request, "500 Internal Server Error", "text/plain", "Unavailable");
    PsramJsonBuffer json;
    json.requireExternalMemory();
    char digits[24];
    json += "{\"spiSpeedHz\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)settings->spiSpeedHz());
    json += digits;
    json += ",\"blueLedBrightness\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)settings->blueLedBrightness());
    json += digits;
    json += ",\"greenLedBrightness\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)settings->greenLedBrightness());
    json += digits;
    json += "}";
    return sendJsonBuffer(request, json);
}

static PsramJsonBuffer buildFullBackupSettingsJson(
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
    SettingsManager *settingsManager = hostProductSettingsManager();
    if (settingsManager == nullptr) {
        if (errorText != nullptr) {
            *errorText = "Settings unavailable";
        }
        return empty;
    }
    CameraStore *cameras = hostProductCameraStore();
    SceneStore *scenes = hostProductSceneStore();
    UserStore *users = hostProductUserStore();
    ConsoleStore *consoles = hostProductConsoleStore();
    AutomationStore *automations = hostProductAutomationStore();
    InterconnectStore *interconnect = hostProductInterconnectStore();

    PsramJsonBuffer camerasJson = cameras != nullptr ? cameras->listJson(true) : PsramJsonBuffer();
    if (cameras == nullptr) {
        camerasJson += "[]";
    }
    PsramJsonBuffer scenesJson = scenes != nullptr ? scenes->exportJson() : PsramJsonBuffer();
    if (scenes == nullptr) {
        scenesJson += "[]";
    }
    PsramJsonBuffer devicesJson = settingsManager->deviceMap()->listStoreJson();
    PsramJsonBuffer usersJson = users != nullptr ? users->listExportJson() : PsramJsonBuffer();
    if (users == nullptr) {
        usersJson += "[]";
    }
    PsramJsonBuffer consolesJson = consoles != nullptr ? consoles->listFullJson() : PsramJsonBuffer();
    if (consoles == nullptr) {
        consolesJson += "[]";
    }
    PsramJsonBuffer automationsJson =
        automations != nullptr ? automations->listFullJson() : PsramJsonBuffer();
    if (automations == nullptr) {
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
    // Field order and sections match WebConsole::buildFullBackupSettingsJson.
    json += "{\"version\":\"";
    json += FIRMWARE_VERSION;
    json += "\",\"mqtt\":{\"serverType\":\"";
    json += mqttServerTypeName(settings->mqtt.serverType);
    json += "\",\"server\":\"";
    json += settings->mqtt.server;
    json += "\",\"port\":";
    appendNumber(json, (unsigned long)settings->mqtt.port);
    json += ",\"username\":\"";
    json += settings->mqtt.username;
    json += "\",\"password\":\"";
    json += settings->mqtt.password;
    json += "\",\"baseTopic\":\"";
    json += settings->mqtt.baseTopic;
    json += "\",\"reconnectIntervalMs\":";
    appendNumber(json, (unsigned long)settings->mqtt.reconnectIntervalMs);
    json += ",\"clientTimeoutMs\":";
    appendNumber(json, (unsigned long)settings->mqtt.clientTimeoutMs);
    json += ",\"serverBornTopic\":\"";
    json += settings->mqtt.serverBornTopic;
    json += "\",\"bornIntervalMin\":";
    appendNumber(json, (unsigned long)settings->mqtt.bornIntervalMin);
    json += "},\"email\":{\"host\":\"";
    json += settings->email.host;
    json += "\",\"port\":";
    appendNumber(json, (unsigned long)settings->email.port);
    json += ",\"encryption\":\"";
    json += emailEncryptionModeName(settings->email.encryption);
    json += "\",\"authEnabled\":";
    json += settings->email.authEnabled ? "true" : "false";
    json += ",\"username\":\"";
    json += settings->email.username;
    json += "\",\"password\":\"\",\"fromAddress\":\"";
    json += settings->email.fromAddress;
    json += "\",\"fromName\":\"";
    json += settings->email.fromName;
    json += "\",\"replyTo\":\"";
    json += settings->email.replyTo;
    json += "\",\"ehloHostname\":\"";
    json += settings->email.ehloHostname;
    json += "\",\"connectTimeoutMs\":";
    appendNumber(json, (unsigned long)settings->email.connectTimeoutMs);
    json += ",\"sendTimeoutMs\":";
    appendNumber(json, (unsigned long)settings->email.sendTimeoutMs);
    json += ",\"checkAccountIntervalMin\":";
    appendNumber(json, (unsigned long)settings->email.checkAccountIntervalMin);
    json += "},\"zigbee\":{\"channel\":";
    appendNumber(json, settings->zigbee.channel);
    json += ",\"permitJoinOnBootSec\":";
    appendNumber(json, settings->zigbee.permitJoinOnBootSec);
    json += "},\"hardware\":{\"spiSpeedHz\":";
    appendNumber(json, (unsigned long)settingsManager->spiSpeedHz());
    json += ",\"rfUpdateSpiSpeedHz\":";
    appendNumber(json, (unsigned long)settingsManager->rfUpdateSpiSpeedHz());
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
    json += ",\"statusBroadcastMinIntervalMs\":";
    appendNumber(json, settingsManager->statusBroadcastMinIntervalMs());
    json += ",\"timeZoneUtcOffsetMin\":";
    json += String((int)settingsManager->timeZoneUtcOffsetMin());
    json += "},\"ui\":{\"theme\":\"light\"},\"devices\":";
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
    if (interconnect != nullptr) {
        PsramJsonBuffer interconnectJson = interconnect->exportJson();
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
        json += settings->wifi.bssid;
        json += "\",\"deviceName\":\"";
        json += settings->wifi.deviceName;
        json += "\",\"apIp\":\"";
        json += settings->wifi.apIp;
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
    return json;
}

static esp_err_t handleFullBackupPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireUser(request, nullptr, true)) {
        return ESP_OK;
    }
    RouterInterconnect *router = hostInterconnectMainRouter();
    if (router != nullptr && router->store() != nullptr
        && router->store()->settings().role == InterconnectRoleExtender) {
        return sendText(request, "403 Forbidden", "text/plain", "Full backup is Main-only");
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
        includeWifi,
        includeSecrets,
        passphrase.c_str(),
        &errorText
    );
    if (!settingsJson.ok() || settingsJson.length() == 0) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            errorText.length() > 0 ? errorText.c_str() : "Failed to build settings"
        );
    }
    FullBackupOptions options;
    options.includeWifi = includeWifi;
    options.includeHistory = includeHistory;
    options.includeSecrets = includeSecrets;
    FullBackupStreamSession stream;
    SceneStore *scenes = hostProductSceneStore();
    HistoryStore *history = hostProductHistoryStore();
    if (!stream.begin(
            static_cast<PsramJsonBuffer &&>(settingsJson),
            options,
            scenes,
            history,
            FIRMWARE_VERSION
        )) {
        return sendText(
            request,
            "500 Internal Server Error",
            "text/plain",
            stream.errorText()[0] != '\0' ? stream.errorText() : "Failed to start backup"
        );
    }
    httpd_resp_set_type(request, "application/zip");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "Content-Disposition", "attachment; filename=\"full-backup.zip\"");
    uint8_t chunk[FullBackupStreamSession::kWorkBufferMax];
    while (!stream.finished()) {
        const size_t written = stream.fill(chunk, sizeof(chunk));
        if (!stream.ok()) {
            httpd_resp_send_chunk(request, nullptr, 0);
            return ESP_FAIL;
        }
        if (written == 0) {
            break;
        }
        if (httpd_resp_send_chunk(request, (const char *)chunk, written) != ESP_OK) {
            return ESP_FAIL;
        }
    }
    httpd_resp_send_chunk(request, nullptr, 0);
    return ESP_OK;
}

static esp_err_t handleFullRestorePost(httpd_req_t *request) {
    return hostProductHandleFullRestorePost(request);
}

static esp_err_t ledWrappedUriHandler(httpd_req_t *request) {
    auto *inner = reinterpret_cast<esp_err_t (*)(httpd_req_t *)>(request->user_ctx);
    // Match the old AsyncWebServer response behavior: close each HTTP connection
    // after its response instead of accumulating idle keep-alive sessions.
    httpd_resp_set_hdr(request, "Connection", "close");
    httpd_resp_set_hdr(request, kHostBootIdHeader, hostBootId());
    STATUS_RGB.beginWebRequest();
    const esp_err_t err = inner != nullptr ? inner(request) : ESP_FAIL;
    STATUS_RGB.endWebRequest();
    return err;
}

static void registerUri(httpd_handle_t server, const char *uri, httpd_method_t method, esp_err_t (*handler)(httpd_req_t *)) {
    httpd_uri_t route = {};
    route.uri = uri;
    route.method = method;
    route.handler = ledWrappedUriHandler;
    route.user_ctx = reinterpret_cast<void *>(handler);
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &route));
}

void hostProductRegisterCrudRoutes(httpd_handle_t server) {
    if (server == nullptr) {
        return;
    }
    registerUri(server, "/api/consoles", HTTP_POST, handleConsolesPost);
    registerUri(server, "/api/consoles", HTTP_DELETE, handleConsoleDelete);
    registerUri(server, "/api/consoles/item", HTTP_GET, handleConsoleGet);
    registerUri(server, "/api/consoles/search", HTTP_GET, handleConsolesSearchGet);
    registerUri(server, "/api/consoles/update", HTTP_POST, handleConsolePut);
    registerUri(server, "/api/consoles/run-action", HTTP_POST, handleConsolesRunActionPost);

    registerUri(server, "/api/automations", HTTP_POST, handleAutomationsPost);
    registerUri(server, "/api/automations", HTTP_DELETE, handleAutomationDelete);
    registerUri(server, "/api/automations/item", HTTP_GET, handleAutomationGet);
    registerUri(server, "/api/automations/update", HTTP_POST, handleAutomationPut);
    registerUri(server, "/api/automations/active", HTTP_POST, handleAutomationActivePost);

    registerUri(server, "/api/cameras", HTTP_POST, handleCamerasPost);
    registerUri(server, "/api/cameras", HTTP_DELETE, handleCameraDelete);
    registerUri(server, "/api/cameras/item", HTTP_GET, handleCameraGet);
    registerUri(server, "/api/cameras/update", HTTP_POST, handleCameraPut);
    registerUri(server, "/api/cameras/media", HTTP_GET, handleCameraMediaGet);
    registerUri(server, "/api/cameras/discover", HTTP_GET, handleCamerasDiscoverGet);
    registerUri(server, "/api/cameras/discover/start", HTTP_POST, handleCamerasDiscoverStartPost);
    registerUri(server, "/api/cameras/discover/stop", HTTP_POST, handleCamerasDiscoverStopPost);
    registerUri(server, "/api/cameras/discover/clear", HTTP_POST, handleCamerasDiscoverClearPost);
    registerUri(server, "/api/cameras/test", HTTP_POST, handleCamerasTestPost);
    registerUri(server, "/api/cameras/test-snapshots", HTTP_POST, handleCamerasTestSnapshotsPost);
    registerUri(server, "/api/cameras/test/status", HTTP_GET, handleCamerasTestStatusGet);

    registerUri(server, "/api/scenes", HTTP_POST, handleScenesPost);
    registerUri(server, "/api/scenes", HTTP_DELETE, handleSceneDelete);
    registerUri(server, "/api/scenes/item", HTTP_GET, handleSceneGet);
    registerUri(server, "/api/scenes/update", HTTP_POST, handleScenePut);
    registerUri(server, "/api/scenes/view", HTTP_GET, handleSceneViewGet);
    registerUri(server, "/api/scenes/bake", HTTP_GET, handleSceneBakeGet);
    registerUri(server, "/api/scenes/bake", HTTP_POST, handleSceneBakePost);

    registerUri(server, "/api/devices", HTTP_POST, handleDevicesPost);
    registerUri(server, "/api/devices", HTTP_DELETE, handleDevicesDelete);
    registerUri(server, "/api/device-types", HTTP_GET, handleDeviceTypesGet);
    registerUri(server, "/api/devices/configure", HTTP_GET, handleDevicesConfigureGet);
    registerUri(server, "/api/devices/configure", HTTP_POST, handleDevicesConfigurePost);
    registerUri(server, "/api/devices/command", HTTP_POST, handleDevicesCommandPost);
    registerUri(server, "/api/devices/search", HTTP_POST, handleDevicesSearchPost);
    registerUri(server, "/api/devices/search/status", HTTP_GET, handleDevicesSearchStatusGet);
    registerUri(server, "/api/devices/search/stop", HTTP_POST, handleDevicesSearchStopPost);
    registerUri(server, "/api/devices/rebind", HTTP_POST, handleDevicesRebindPost);
    registerUri(server, "/api/devices/rebind/cancel", HTTP_POST, handleDevicesRebindCancelPost);

    registerUri(server, "/api/interconnect/export", HTTP_GET, handleInterconnectExportGet);
    registerUri(server, "/api/interconnect/import", HTTP_POST, handleInterconnectImportPost);
    registerUri(server, "/api/slave-reset-pause", HTTP_POST, handleSlaveResetPausePost);
    registerUri(server, "/api/update/status", HTTP_GET, handleUpdateStatusGet);
    registerUri(server, "/api/hw", HTTP_GET, handleHwAliasGet);
    registerUri(server, "/api/full-backup", HTTP_POST, handleFullBackupPost);
    registerUri(server, "/api/full-restore", HTTP_POST, handleFullRestorePost);

    ESP_LOGI(kLogTag, "CRUD/routes from master gap registered");
}

#endif

#pragma once

#include <ESPAsyncWebServer.h>
#include <AsyncWebSocket.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "SettingsManager.h"
#include "FoundDeviceList.h"
#include "UserStore.h"
#include "ConsoleStore.h"
#include "AutomationStore.h"
#include "CameraStore.h"
#include "SceneStore.h"
#include "PsramJsonBuffer.h"
#include "WsDeviceLiveRateLimit.h"
#if defined(BOARD_ROLE_HOST)
#include "HistoryStore.h"
#include "RouterInterconnect.h"
#include "SdCardStorage.h"
#endif

class WebConsole {
public:
    using SearchStartFn = bool (*)(bool extendersOnly);
    using SearchStopFn = void (*)();
    using DeviceUpsertedFn = bool (*)(const DeviceTopicEntry *entry);
    using DeviceRemovedFn = bool (*)(const uint8_t ieee[8], uint8_t transport);
    using HardwareApplyFn = void (*)(uint32_t spiSpeedHz, uint8_t blueLedBrightness, uint8_t greenLedBrightness);
    using DeviceOnlineFn = bool (*)(const uint8_t ieee[8]);
    using DeviceRssiFn = bool (*)(const uint8_t ieee[8], int8_t *rssiDbm);
    using DevicesFileFn = PsramJsonBuffer (*)();
    using GatewayStatusFn = String (*)();
    using DeviceTelemetryFn = void (*)(const uint8_t ieee[8], PsramJsonBuffer &json);
    using DeviceCommandFn = int (*)(const char *ieeeText, const char *payload, int channel);
    using DevicesRestoredFn = bool (*)(const uint8_t (*removedIeees)[8], int removedCount);
    using UsersRestoredFn = bool (*)(const char (*removedNames)[USER_NAME_MAX], int removedCount);
    using VoidApplyFn = void (*)();
    using ActionRunnerFn = int (*)(const char *actionObjectJson);

    explicit WebConsole(
        SettingsManager *settingsManager,
        UserStore *userStore,
        ConsoleStore *consoleStore,
        AutomationStore *automationStore,
        CameraStore *cameraStore = nullptr,
        SceneStore *sceneStore = nullptr
    );

    void begin();
    void rebind();
    void tearDown();
    bool isTornDown() const;
    void loop();
    int activeWebSocketCount() const;
    void notifyDeviceLiveChanged(const uint8_t ieee[8]);
    void broadcastDeviceRemoved(const uint8_t ieee[8]);
    void broadcastDevicesReload();
    void broadcastConsolesReload();
#if defined(BOARD_ROLE_HOST)
    void notifyInterconnectLiveChanged();
#endif
    void setDeviceServices(
        FoundDeviceList *foundDevices,
        SearchStartFn startSearch,
        SearchStopFn stopSearch,
        DeviceUpsertedFn onDeviceUpserted,
        DeviceRemovedFn onDeviceRemoved
    );
    void setHardwareApplyHandler(HardwareApplyFn handler);
    void setDeviceOnlineHandler(DeviceOnlineFn handler);
    void setDeviceRssiHandler(DeviceRssiFn handler);
    void setDevicesFileHandler(DevicesFileFn handler);
    void setGatewayStatusHandler(GatewayStatusFn handler);
    void setDeviceTelemetryHandler(DeviceTelemetryFn handler);
    void setDeviceCommandHandler(DeviceCommandFn handler);
    void setDevicesRestoredHandler(DevicesRestoredFn handler);
    void setUsersRestoredHandler(UsersRestoredFn handler);
    void setMqttReloadHandler(VoidApplyFn handler);
    void setZigbeeApplyHandler(VoidApplyFn handler);
    void setEmailSavedHandler(VoidApplyFn handler);
    void setActionRunner(ActionRunnerFn handler);
#if defined(BOARD_ROLE_HOST)
    void setHistoryStore(HistoryStore *store);
    void setSdCardStorage(SdCardStorage *storage);
    void setRouterInterconnect(RouterInterconnect *interconnect);
#endif

private:
    SettingsManager *settingsManager;
    UserStore *userStore;
    ConsoleStore *consoleStore;
    AutomationStore *automationStore;
    CameraStore *cameraStore;
    SceneStore *sceneStore;
    FoundDeviceList *foundDevices = nullptr;
    SearchStartFn startSearch = nullptr;
    SearchStopFn stopSearch = nullptr;
    DeviceUpsertedFn onDeviceUpserted = nullptr;
    DeviceRemovedFn onDeviceRemoved = nullptr;
    HardwareApplyFn applyHardware = nullptr;
    DeviceOnlineFn isDeviceOnline = nullptr;
    DeviceRssiFn lastDeviceRssi = nullptr;
    DevicesFileFn devicesFileJson = nullptr;
    GatewayStatusFn gatewayStatusJson = nullptr;
    DeviceTelemetryFn appendDeviceTelemetry = nullptr;
    DeviceCommandFn applyDeviceCommand = nullptr;
    DevicesRestoredFn applyDevicesRestored = nullptr;
    UsersRestoredFn applyUsersRestored = nullptr;
    VoidApplyFn reloadMqttRuntime = nullptr;
    VoidApplyFn applyZigbeeRuntime = nullptr;
    VoidApplyFn onEmailSaved = nullptr;
    ActionRunnerFn runConsoleAction = nullptr;
#if defined(BOARD_ROLE_HOST)
    HistoryStore *historyStore = nullptr;
    SdCardStorage *sdCardStorage = nullptr;
    RouterInterconnect *routerInterconnect = nullptr;
#endif
    AsyncWebServer server;
    AsyncWebSocket devicesSocket;
    AsyncWebSocket consolesSocket;
#if defined(BOARD_ROLE_HOST)
    AsyncWebSocket interconnectSocket;
    bool interconnectLiveDirty = false;
    uint32_t interconnectLiveLastBroadcastMs = 0;
#endif
    WsDeviceLiveRateLimit deviceLiveRateLimit;
    bool otaStarted = false;
    bool otaFailed = false;
    bool tornDown = false;
    int otaCommand = 0;

    void bindDevicesSocket();
    void bindConsolesSocket();
#if defined(BOARD_ROLE_HOST)
    void bindInterconnectSocket();
    void broadcastInterconnectLive();
#endif
    void handleLiveSocketEvent(
        AsyncWebSocket *socket,
        AsyncWebSocketClient *client,
        AwsEventType type,
        void *arg,
        uint8_t *data,
        size_t len
    );
    void broadcastDeviceUpsert(const uint8_t ieee[8]);
    void broadcastDeviceUpsertBatch(const uint8_t ieeeBatch[][8], int count);
    void flushDeviceLiveBroadcastsIfDue();
    void handleRoot(AsyncWebServerRequest *request);
    void handleUserPage(AsyncWebServerRequest *request);
    void handleWifiGet(AsyncWebServerRequest *request);
    void handleWifiPost(AsyncWebServerRequest *request);
    void handleMqttGet(AsyncWebServerRequest *request);
    void handleMqttPost(AsyncWebServerRequest *request);
    void handleEmailGet(AsyncWebServerRequest *request);
    void handleEmailPost(AsyncWebServerRequest *request);
    void handleZigbeeGet(AsyncWebServerRequest *request);
    void handleZigbeePost(AsyncWebServerRequest *request);
    void handleHardwareGet(AsyncWebServerRequest *request);
    void handleHardwarePost(AsyncWebServerRequest *request);
#if defined(BOARD_ROLE_HOST)
    void handleHistoryGet(AsyncWebServerRequest *request);
    void handleInterconnectGet(AsyncWebServerRequest *request);
    void handleInterconnectPost(AsyncWebServerRequest *request);
    void handleInterconnectExportGet(AsyncWebServerRequest *request);
    void handleInterconnectImportPost(AsyncWebServerRequest *request);
#endif
    void handleSettingsExportGet(AsyncWebServerRequest *request);
    void handleSettingsRestorePost(AsyncWebServerRequest *request);
#if defined(BOARD_ROLE_HOST)
    void handleFullBackupPost(AsyncWebServerRequest *request);
    void handleFullRestorePost(AsyncWebServerRequest *request);
    bool isMainRoleForFullBackup() const;
    PsramJsonBuffer buildFullBackupSettingsJson(
        const UserRecord *user,
        bool includeWifi,
        bool includeSecrets,
        const char *passphrase,
        String *errorText
    );
#endif

    void handleThemeGet(AsyncWebServerRequest *request);
    void handleThemePost(AsyncWebServerRequest *request);
    bool applyThemeJson(const char *json, UserRecord *user, String *errorText);
    const UserRecord *authenticatedUser(AsyncWebServerRequest *request, bool touchActivity = true);
    bool requireUser(AsyncWebServerRequest *request, const UserRecord **userOut, bool touchActivity = true);
    bool requireAdmin(AsyncWebServerRequest *request, const UserRecord **userOut, bool touchActivity = true);
    bool requireEditUsers(AsyncWebServerRequest *request, const UserRecord **userOut, bool touchActivity = true);
    bool requireEditConsoles(AsyncWebServerRequest *request, const UserRecord **userOut, bool touchActivity = true);
    bool requireEditScenes(AsyncWebServerRequest *request, const UserRecord **userOut, bool touchActivity = true);
    bool userCanAddDevices(const UserRecord *user) const;
    bool userCanEditDevices(const UserRecord *user) const;
    bool userCanRemoveDevices(const UserRecord *user) const;
    bool userCanControlDevices(const UserRecord *user) const;
    bool userMaySendDeviceCommand(const UserRecord *user) const;
    bool userIsOperator(const UserRecord *user) const;
    bool userCanEditConsoles(const UserRecord *user) const;
    bool userCanEditScenes(const UserRecord *user) const;
    void sendAuthCookie(AsyncWebServerResponse *response, const char *tokenHex, uint32_t maxAgeSec);
    void handleAuthLoginPost(AsyncWebServerRequest *request);
    void handleAuthLogoutPost(AsyncWebServerRequest *request);
    void handleAuthMeGet(AsyncWebServerRequest *request);
    void handleAuthTouchPost(AsyncWebServerRequest *request);
    void handleUsersGet(AsyncWebServerRequest *request);
    void handleUsersPost(AsyncWebServerRequest *request);
    void handleUsersUpdatePost(AsyncWebServerRequest *request);
    void handleUsersDelete(AsyncWebServerRequest *request);
    void handleConsolesGet(AsyncWebServerRequest *request);
    void handleConsolesMineGet(AsyncWebServerRequest *request);
    void handleConsolesRunActionPost(AsyncWebServerRequest *request);
    void handleConsolesPost(AsyncWebServerRequest *request);
    void handleConsolesStoreGet(AsyncWebServerRequest *request);
    void handleConsolesSearchGet(AsyncWebServerRequest *request);
    void handleConsolesRestorePost(AsyncWebServerRequest *request);
    void handleConsoleGet(AsyncWebServerRequest *request);
    void handleConsolePut(AsyncWebServerRequest *request);
    void handleConsoleDelete(AsyncWebServerRequest *request);
    void handleAutomationsGet(AsyncWebServerRequest *request);
    void handleAutomationsPost(AsyncWebServerRequest *request);
    void handleAutomationsStoreGet(AsyncWebServerRequest *request);
    void handleAutomationsRestorePost(AsyncWebServerRequest *request);
    void handleAutomationGet(AsyncWebServerRequest *request);
    void handleAutomationPut(AsyncWebServerRequest *request);
    void handleAutomationActivePost(AsyncWebServerRequest *request);
    void handleAutomationDelete(AsyncWebServerRequest *request);
    void handleCamerasGet(AsyncWebServerRequest *request);
    void handleCamerasPost(AsyncWebServerRequest *request);
    void handleCamerasStoreGet(AsyncWebServerRequest *request);
    void handleCamerasRestorePost(AsyncWebServerRequest *request);
    void handleCameraGet(AsyncWebServerRequest *request);
    void handleCameraPut(AsyncWebServerRequest *request);
    void handleCameraDelete(AsyncWebServerRequest *request);
    void handleCameraMediaGet(AsyncWebServerRequest *request);
    void handleScenesGet(AsyncWebServerRequest *request);
    void handleScenesPost(AsyncWebServerRequest *request);
    void handleScenesStoreGet(AsyncWebServerRequest *request);
    void handleScenesRestorePost(AsyncWebServerRequest *request);
    void handleSceneGet(AsyncWebServerRequest *request);
    void handleScenePut(AsyncWebServerRequest *request);
    void handleSceneDelete(AsyncWebServerRequest *request);
    void handleSceneBakeGet(AsyncWebServerRequest *request);
    void handleSceneBakePost(AsyncWebServerRequest *request);
    void handleSceneViewGet(AsyncWebServerRequest *request);
    void sendSceneWriteResult(AsyncWebServerRequest *request, SceneWriteResult result);
    void handleCamerasDiscoverGet(AsyncWebServerRequest *request);
    void handleCamerasDiscoverStartPost(AsyncWebServerRequest *request);
    void handleCamerasDiscoverStopPost(AsyncWebServerRequest *request);
    void handleCamerasDiscoverClearPost(AsyncWebServerRequest *request);
    void handleCamerasTestPost(AsyncWebServerRequest *request);
    void handleCamerasTestSnapshotsPost(AsyncWebServerRequest *request);
    void handleCamerasTestStatusGet(AsyncWebServerRequest *request);
    void sendCameraWriteResult(AsyncWebServerRequest *request, CameraWriteResult result);
    // ONVIF Resolve/Test: never hold AsyncWebServerRequest across the worker (UAF / client gone).
    // POST accepts the job immediately; UI polls GET /api/cameras/test/status for JSON result.
    enum CameraHeavyOp : uint8_t {
        CameraHeavyNone = 0,
        CameraHeavyResolve,
        CameraHeavyTestSnapshots
    };
    bool queueCameraHeavyOp(CameraHeavyOp op, const char *body, String *errorOut);
    void sendJsonDocument(AsyncWebServerRequest *request, PsramJsonBuffer json);
    void clearCameraHeavyOp();
    static void cameraHeavyWorkerTask(void *param);
    CameraHeavyOp cameraHeavyOp = CameraHeavyNone;
    char *cameraHeavyBody = nullptr;
    char *cameraHeavyResult = nullptr;
    volatile bool cameraHeavyRunning = false;
    volatile bool cameraHeavyDone = false;
    TaskHandle_t cameraHeavyTask = nullptr;
    void fillUserFromJson(const char *json, UserRecord *user);
    void sendUserWriteResult(AsyncWebServerRequest *request, UserWriteResult result);
    void sendConsoleWriteResult(AsyncWebServerRequest *request, ConsoleWriteResult result);
    void sendAutomationWriteResult(AsyncWebServerRequest *request, AutomationWriteResult result);
    void appendMqttSettingsJson(String &json);
    bool applyMqttJson(const char *json, String *errorText);
    void appendEmailSettingsJson(String &json, bool exportWithEmptyPassword = false);
    bool applyEmailJson(const char *json, String *errorText, bool emptyPasswordMeansKeep = false);
    bool applyZigbeeJson(const char *json, String *errorText);
    bool applyHardwareJson(const char *json, String *errorText);
    void handleDevicesGet(AsyncWebServerRequest *request);
    void handleDeviceTypesGet(AsyncWebServerRequest *request);
    void handleDevicesPost(AsyncWebServerRequest *request);
    void handleDevicesDelete(AsyncWebServerRequest *request);
    void handleDevicesFoundGet(AsyncWebServerRequest *request);
    void handleDevicesSearchPost(AsyncWebServerRequest *request);
    void handleDevicesSearchStopPost(AsyncWebServerRequest *request);
    void handleDevicesStoreGet(AsyncWebServerRequest *request);
    void handleDevicesCommandPost(AsyncWebServerRequest *request);
    void handleDevicesConfigureGet(AsyncWebServerRequest *request);
    void handleDevicesConfigurePost(AsyncWebServerRequest *request);
    void handleDevicesRebindPost(AsyncWebServerRequest *request);
    void handleGatewayStatusGet(AsyncWebServerRequest *request);
    static constexpr size_t kHttpBodyMaxSmall = 16 * 1024;
    static constexpr size_t kHttpBodyMaxRestore = 256 * 1024;
    static constexpr size_t kHttpBodyMaxFullBackup = 4 * 1024 * 1024;

    void appendRequestBody(
        AsyncWebServerRequest *request,
        uint8_t *data,
        size_t len,
        size_t index,
        size_t total,
        size_t maxBytes
    );
    bool takeRequestBody(AsyncWebServerRequest *request, PsramJsonBuffer *bodyOut);
    void discardRequestBody(AsyncWebServerRequest *request);
    void handleLogGet(AsyncWebServerRequest *request);
    void handleLogDownloadGet(AsyncWebServerRequest *request);
    void handleVersionGet(AsyncWebServerRequest *request);
    void handleFirmwareUpdateStatusGet(AsyncWebServerRequest *request);
    void handleSlaveResetPauseGet(AsyncWebServerRequest *request);
    void handleSlaveResetPausePost(AsyncWebServerRequest *request);
    void handleRebootPost(AsyncWebServerRequest *request);
    void appendSlaveResetPauseJson(String &json) const;
    void handleOtaUpload(
        AsyncWebServerRequest *request,
        const String &filename,
        size_t index,
        uint8_t *data,
        size_t len,
        bool final,
        int command
    );
    void handleOtaDone(AsyncWebServerRequest *request);
};

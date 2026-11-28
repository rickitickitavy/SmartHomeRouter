#pragma once

#if defined(BOARD_ROLE_HOST)

#include "GlobalSettings.h"
#include "PsramJsonBuffer.h"
#include "SettingsManager.h"
#include "esp_http_server.h"

#include <stdbool.h>

bool hostProductBegin(void);
void hostProductProbeSdAfterWifi(void);
void hostProductRegisterRoutes(httpd_handle_t server);
void hostProductRegisterCrudRoutes(httpd_handle_t server);
void hostProductTick(void);
int hostProductRunActionJson(const char *actionObjectJson);
const EmailSettings *hostProductEmailSettings(void);
SettingsManager *hostProductSettingsManager(void);
const GlobalSettings *hostProductGlobalSettings(void);
class UserStore;
class ConsoleStore;
class AutomationStore;
class SceneStore;
class CameraStore;
class InterconnectStore;
class HistoryStore;
UserStore *hostProductUserStore(void);
ConsoleStore *hostProductConsoleStore(void);
AutomationStore *hostProductAutomationStore(void);
SceneStore *hostProductSceneStore(void);
CameraStore *hostProductCameraStore(void);
InterconnectStore *hostProductInterconnectStore(void);
HistoryStore *hostProductHistoryStore(void);
class EmailSender;
EmailSender *hostProductEmailSender(void);
bool hostProductBuildGatewayStatusJson(PsramJsonBuffer *out);
esp_err_t hostProductHandleFullRestorePost(httpd_req_t *request);
esp_err_t hostProductHandleFirmwareUploadPost(httpd_req_t *request);

#endif

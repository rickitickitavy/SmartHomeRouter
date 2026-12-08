#include "AutomationStore.h"
#include "DeviceTopicMap.h"
#include "DeviceCustomCommand.h"
#include "AutomationParam.h"
#include "JsonField.h"
#include "Logger.h"

#include <LittleFS.h>
#include <ctype.h>
#include <esp_heap_caps.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace {

const char *automationWriteResultText(AutomationWriteResult result) {
    switch (result) {
        case AutomationWriteOk:
            return "ok";
        case AutomationWriteNotFound:
            return "not found";
        case AutomationWriteFull:
            return "store full";
        case AutomationWriteBadName:
            return "bad name";
        case AutomationWriteOutOfMemory:
            return "out of memory";
        case AutomationWriteParseError:
            return "parse error";
        case AutomationWriteValidation:
            return "validation failed";
        default:
            return "unknown error";
    }
}

}  // namespace

AutomationStore::AutomationStore()
    : head(nullptr), deviceMap(nullptr), storedCount(0), persistEnabled(false), persistPending(false) {
}

AutomationStore::~AutomationStore() {
    clearAll();
}

bool AutomationStore::heapAllowsAllocation(size_t bytes) {
    if (bytes == 0) {
        return true;
    }
    const size_t freeHeap = ESP.getFreeHeap();
    const size_t maxBlock = ESP.getMaxAllocHeap();
    if (maxBlock < bytes || freeHeap < bytes) {
        return false;
    }
    if (freeHeap - bytes < AUTOMATION_HEAP_RESERVE_BYTES) {
        return false;
    }
    return true;
}

bool AutomationStore::psramAllowsAllocation(size_t bytes) {
    if (bytes == 0) {
        return true;
    }
    const size_t freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const size_t maxBlock = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    return freePsram >= bytes && maxBlock >= bytes;
}

void *AutomationStore::allocateEmailMemory(size_t bytes) {
    if (bytes == 0 || !psramAllowsAllocation(bytes)) {
        return nullptr;
    }
    void *block = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (block == nullptr) {
        block = ps_malloc(bytes);
    }
    return block;
}

char *AutomationStore::duplicateBoundedString(const char *source, size_t maxLength) {
    const char *text = source != nullptr ? source : "";
    size_t length = strlen(text);
    if (length > maxLength) {
        length = maxLength;
    }
    if (!heapAllowsAllocation(length + 1)) {
        return nullptr;
    }
    char *copy = (char *)malloc(length + 1);
    if (copy == nullptr) {
        return nullptr;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

char *AutomationStore::duplicateEmailString(const char *source, size_t maxLength) {
    const char *text = source != nullptr ? source : "";
    size_t length = strlen(text);
    if (length > maxLength) {
        length = maxLength;
    }
    char *copy = (char *)allocateEmailMemory(length + 1);
    if (copy == nullptr) {
        return nullptr;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

void AutomationStore::freeEmailCameraAttachList(AutomationEmailCameraAttach *&head) {
    while (head != nullptr) {
        AutomationEmailCameraAttach *next = head->next;
        free(head->cameraId);
        free(head);
        head = next;
    }
    head = nullptr;
}

void AutomationStore::freeEmailParamList(AutomationEmailParam *&head) {
    while (head != nullptr) {
        AutomationEmailParam *next = head->next;
        free(head->ieeeText);
        free(head->param);
        free(head->title);
        free(head);
        head = next;
    }
    head = nullptr;
}

bool AutomationStore::isNameSafe(const char *name) {
    if (name == nullptr || name[0] == '\0' || strlen(name) >= AUTOMATION_NAME_MAX) {
        return false;
    }
    for (const char *cursor = name; *cursor != '\0'; cursor++) {
        const unsigned char character = (unsigned char)*cursor;
        if (isalnum(character) || character == '-' || character == '_' || character == '.'
            || character == ' ') {
            continue;
        }
        return false;
    }
    return true;
}

bool AutomationStore::isCurrentTimeIeee(const char *ieeeText) {
    return ieeeText != nullptr && strcmp(ieeeText, AUTOMATION_IEEE_CURRENT_TIME) == 0;
}

bool AutomationStore::isTimeOfDayValue(const char *value) {
    if (value == nullptr) {
        return false;
    }
    const size_t length = strlen(value);
    if (length != 5 && length != 8) {
        return false;
    }
    if (value[2] != ':') {
        return false;
    }
    if (length == 8 && value[5] != ':') {
        return false;
    }
    for (size_t index = 0; index < length; index++) {
        if (index == 2 || (length == 8 && index == 5)) {
            continue;
        }
        if (value[index] < '0' || value[index] > '9') {
            return false;
        }
    }
    const int hours = (value[0] - '0') * 10 + (value[1] - '0');
    const int minutes = (value[3] - '0') * 10 + (value[4] - '0');
    if (hours < 0 || hours > 23 || minutes < 0 || minutes > 59) {
        return false;
    }
    if (length == 8) {
        const int seconds = (value[6] - '0') * 10 + (value[7] - '0');
        if (seconds < 0 || seconds > 59) {
            return false;
        }
    }
    return true;
}

bool AutomationStore::normalizeTimeOfDayValue(const char *value, char *out, size_t outLen) {
    if (out == nullptr || outLen < 6 || !isTimeOfDayValue(value)) {
        return false;
    }
    out[0] = value[0];
    out[1] = value[1];
    out[2] = ':';
    out[3] = value[3];
    out[4] = value[4];
    out[5] = '\0';
    return true;
}

bool AutomationStore::isDayOfWeekValue(const char *value) {
    if (value == nullptr || value[0] == '\0' || value[1] != '\0') {
        return false;
    }
    return value[0] >= '1' && value[0] <= '7';
}

bool AutomationStore::isScheduleTimeParam(const char *param) {
    if (param == nullptr || param[0] == '\0') {
        return true;
    }
    return strcmp(param, AUTOMATION_PARAM_TIME_OF_DAY) == 0
        || strcmp(param, AUTOMATION_PARAM_DAY_OF_WEEK) == 0;
}

bool AutomationStore::conditionUsesCurrentTime(const AutomationCondition *node) {
    if (node == nullptr) {
        return false;
    }
    for (const AutomationCondition *sibling = node; sibling != nullptr; sibling = sibling->nextSibling) {
        if (sibling->kind == AutomationConditionComparison) {
            if (isCurrentTimeIeee(sibling->ieeeText)) {
                return true;
            }
            continue;
        }
        if (conditionUsesCurrentTime(sibling->children)) {
            return true;
        }
    }
    return false;
}

bool AutomationStore::conditionHasScheduleComparison(const AutomationCondition *node) {
    if (node == nullptr) {
        return false;
    }
    for (const AutomationCondition *sibling = node; sibling != nullptr; sibling = sibling->nextSibling) {
        if (sibling->kind == AutomationConditionComparison) {
            if (!isCurrentTimeIeee(sibling->ieeeText) || !isScheduleTimeParam(sibling->param)) {
                continue;
            }
            if (sibling->cmp != AutomationCmpEqual
                && sibling->cmp != AutomationCmpGreater
                && sibling->cmp != AutomationCmpLess) {
                continue;
            }
            if (sibling->param != nullptr
                && strcmp(sibling->param, AUTOMATION_PARAM_DAY_OF_WEEK) == 0) {
                if (isDayOfWeekValue(sibling->value)) {
                    return true;
                }
                continue;
            }
            if (isTimeOfDayValue(sibling->value)) {
                return true;
            }
            continue;
        }
        if (conditionHasScheduleComparison(sibling->children)) {
            return true;
        }
    }
    return false;
}

void AutomationStore::freeListenerList(AutomationListener *&listHead) {
    while (listHead != nullptr) {
        AutomationListener *next = listHead->next;
        free(listHead->ieeeText);
        free(listHead->param);
        free(listHead);
        listHead = next;
    }
    listHead = nullptr;
}

void AutomationStore::freeConditionTree(AutomationCondition *&root) {
    if (root == nullptr) {
        return;
    }
    freeConditionTree(root->children);
    freeConditionTree(root->nextSibling);
    free(root->ieeeText);
    free(root->param);
    free(root->value);
    free(root);
    root = nullptr;
}

void AutomationStore::freeActionList(AutomationAction *&listHead) {
    while (listHead != nullptr) {
        AutomationAction *next = listHead->next;
        free(listHead->ieeeText);
        free(listHead->param);
        free(listHead->payload);
        free(listHead->customValue);
        free(listHead->deviceCustomName);
        free(listHead->automationName);
        free(listHead->emailReceivers);
        free(listHead->emailTheme);
        free(listHead->emailMessage);
        freeEmailParamList(listHead->emailParams);
        freeEmailCameraAttachList(listHead->emailCameraAttaches);
        free(listHead);
        listHead = next;
    }
    listHead = nullptr;
}

void AutomationStore::freeAutomation(AutomationRecord *automation) {
    if (automation == nullptr) {
        return;
    }
    free(automation->name);
    free(automation->title);
    free(automation->group);
    freeListenerList(automation->listen);
    freeConditionTree(automation->condition);
    freeActionList(automation->actions);
    free(automation);
}

void AutomationStore::freeAutomationList(AutomationRecord *&listHead) {
    while (listHead != nullptr) {
        AutomationRecord *next = listHead->next;
        freeAutomation(listHead);
        listHead = next;
    }
    listHead = nullptr;
}

void AutomationStore::clearAll() {
    freeAutomationList(head);
    storedCount = 0;
}

int AutomationStore::automationCount() const {
    return storedCount;
}

AutomationRecord *AutomationStore::first() {
    return head;
}

const AutomationRecord *AutomationStore::first() const {
    return head;
}

AutomationRecord *AutomationStore::findByName(const char *name) {
    return const_cast<AutomationRecord *>(static_cast<const AutomationStore *>(this)->findByName(name));
}

const AutomationRecord *AutomationStore::findByName(const char *name) const {
    if (name == nullptr || name[0] == '\0') {
        return nullptr;
    }
    for (const AutomationRecord *automation = head; automation != nullptr; automation = automation->next) {
        if (automation->name != nullptr && strcmp(automation->name, name) == 0) {
            return automation;
        }
    }
    return nullptr;
}

void AutomationStore::setDeviceMap(DeviceTopicMap *devices) {
    deviceMap = devices;
}

bool AutomationStore::parseSingleActionJson(const char *actionObjectJson, AutomationAction **outActions) {
    if (outActions == nullptr || actionObjectJson == nullptr) {
        return false;
    }
    *outActions = nullptr;
    String wrapped = "{\"actions\":[";
    wrapped += actionObjectJson;
    wrapped += "]}";
    return parseActions(wrapped.c_str(), outActions);
}

bool AutomationStore::cloneSingleAction(const AutomationAction *source, AutomationAction **outAction) {
    if (outAction == nullptr || source == nullptr) {
        return false;
    }
    *outAction = nullptr;
    PsramJsonBuffer json;
    appendActionJson(json, source);
    if (!json.ok() || json.length() == 0) {
        return false;
    }
    AutomationAction *parsed = nullptr;
    if (!parseSingleActionJson(json.c_str(), &parsed) || parsed == nullptr) {
        freeActionList(parsed);
        return false;
    }
    AutomationAction *extra = parsed->next;
    parsed->next = nullptr;
    if (extra != nullptr) {
        freeActionList(extra);
    }
    *outAction = parsed;
    return true;
}

bool AutomationStore::begin(bool persistToLittleFs) {
    persistEnabled = persistToLittleFs;
    if (!persistEnabled) {
        return true;
    }
    if (loadFromFile()) {
        LOGGER.info("Loaded " + String(storedCount) + " automation(s)");
        return true;
    }
    clearAll();
    return true;
}

void AutomationStore::requestPersist() {
    persistPending = true;
}

void AutomationStore::persistIfDue() {
    if (!persistPending) {
        return;
    }
    if (!persistEnabled) {
        persistPending = false;
        return;
    }
    persistPending = false;
    if (!saveToFile()) {
        LOGGER.error("Automation store write failed");
        persistPending = true;
        return;
    }
    LOGGER.info("Automation store saved " + String(storedCount) + " automation(s)");
}

bool AutomationStore::saveToFile() const {
    File file = LittleFS.open(AUTOMATIONS_STORE_PATH, "w");
    if (!file) {
        LOGGER.error("Automations file write failed");
        return false;
    }
    PsramJsonBuffer json;
    json += "[";
    bool first = true;
    for (const AutomationRecord *automation = head; automation != nullptr; automation = automation->next) {
        if (!first) {
            json += ",";
        }
        first = false;
        appendAutomationFull(json, automation, false);
    }
    json += "]";
    const bool written = json.ok() && json.writeToFile(file);
    file.close();
    return written;
}

bool AutomationStore::loadFromFile() {
    File file = LittleFS.open(AUTOMATIONS_STORE_PATH, "r");
    if (!file) {
        return false;
    }
    PsramJsonBuffer json;
    const bool loaded = json.assignFromFile(file);
    file.close();
    if (!loaded || !json.ok()) {
        LOGGER.error("Automations file read failed (PSRAM/heap)");
        return false;
    }
    json.trim();
    if (json.length() == 0) {
        // Empty file = no automations yet (fresh FS / truncated write).
        return true;
    }
    if (json.charAt(0) != '[') {
        LOGGER.error("Automations file invalid (empty or not a JSON array)");
        return false;
    }
    if (!replaceAllFromJson(json.c_str())) {
        LOGGER.error("Automations file load/import rejected");
        return false;
    }
    return true;
}

int AutomationStore::countConditionNodes(const AutomationCondition *node) {
    if (node == nullptr) {
        return 0;
    }
    int count = 0;
    for (const AutomationCondition *sibling = node; sibling != nullptr; sibling = sibling->nextSibling) {
        if (sibling->kind == AutomationConditionComparison) {
            count++;
        } else {
            count += countConditionNodes(sibling->children);
        }
    }
    return count;
}

bool AutomationStore::conditionIsComplete(const AutomationCondition *node) {
    if (node == nullptr) {
        return false;
    }
    for (const AutomationCondition *sibling = node; sibling != nullptr; sibling = sibling->nextSibling) {
        if (sibling->kind == AutomationConditionComparison) {
            if (sibling->ieeeText != nullptr && sibling->ieeeText[0] != '\0'
                && sibling->value != nullptr && sibling->value[0] != '\0') {
                return true;
            }
            continue;
        }
        if (conditionIsComplete(sibling->children)) {
            return true;
        }
    }
    return false;
}

static bool validateConditionTree(const AutomationCondition *node) {
    if (node == nullptr) {
        return true;
    }
    for (const AutomationCondition *sibling = node; sibling != nullptr; sibling = sibling->nextSibling) {
        if (sibling->kind == AutomationConditionComparison) {
            if (AutomationStore::isCurrentTimeIeee(sibling->ieeeText)) {
                if (sibling->cmp != AutomationCmpEqual
                    && sibling->cmp != AutomationCmpGreater
                    && sibling->cmp != AutomationCmpLess) {
                    return false;
                }
                if (!AutomationStore::isScheduleTimeParam(sibling->param)) {
                    return false;
                }
                if (sibling->param != nullptr
                    && strcmp(sibling->param, AUTOMATION_PARAM_DAY_OF_WEEK) == 0) {
                    if (!AutomationStore::isDayOfWeekValue(sibling->value)) {
                        return false;
                    }
                } else if (!AutomationStore::isTimeOfDayValue(sibling->value)) {
                    return false;
                }
            }
            continue;
        }
        if (!validateConditionTree(sibling->children)) {
            return false;
        }
    }
    return true;
}

static bool validateTypedListener(const AutomationListener *listener) {
    if (listener == nullptr) {
        return false;
    }
    if (listener->param == nullptr || listener->param[0] == '\0') {
        return true;
    }
    if (automationParamIsCustom(listener->param)) {
        return listener->hasCluster && listener->hasAttrId;
    }
    return automationParamIsKnownKey(listener->param);
}

static bool validateTypedConditionNode(const AutomationCondition *node) {
    if (node == nullptr) {
        return true;
    }
    for (const AutomationCondition *sibling = node; sibling != nullptr; sibling = sibling->nextSibling) {
        if (sibling->kind == AutomationConditionComparison) {
            if (sibling->param != nullptr && sibling->param[0] != '\0') {
                if (automationParamIsCustom(sibling->param)) {
                    if (!sibling->hasCluster || !sibling->hasAttrId) {
                        return false;
                    }
                    if (sibling->cmp != AutomationCmpEqual
                        && sibling->cmp != AutomationCmpGreater
                        && sibling->cmp != AutomationCmpLess) {
                        return false;
                    }
                    if (sibling->value == nullptr || sibling->value[0] == '\0') {
                        return false;
                    }
                    // GREATER/LESS need numbers; EQUAL may be a status string (e.g. DRY).
                    if (sibling->cmp == AutomationCmpGreater || sibling->cmp == AutomationCmpLess) {
                        double unused = 0;
                        if (!automationParseNumericVal(sibling->value, unused)) {
                            return false;
                        }
                    }
                } else if (AutomationStore::isCurrentTimeIeee(sibling->ieeeText)
                    && AutomationStore::isScheduleTimeParam(sibling->param)) {
                    // Validated in validateConditionTree.
                } else if (!automationParamIsKnownKey(sibling->param)) {
                    return false;
                }
            }
            continue;
        }
        if (!validateTypedConditionNode(sibling->children)) {
            return false;
        }
    }
    return true;
}

static bool validateTypedActions(const AutomationAction *actions, DeviceTopicMap *devices) {
    for (const AutomationAction *action = actions; action != nullptr; action = action->next) {
        if (action->target != AutomationTargetDevice) {
            continue;
        }
        if (action->hasDeviceCustomCommand || automationParamIsDeviceCmd(action->param)) {
            if (!action->hasDeviceCustomCommand
                || action->deviceCustomName == nullptr
                || action->deviceCustomName[0] == '\0') {
                return false;
            }
            if (devices == nullptr || action->ieeeText == nullptr) {
                return false;
            }
            uint8_t ieee[8];
            if (!devices->parseIeee(action->ieeeText, ieee)) {
                return false;
            }
            const DeviceTopicEntry *entry = devices->findByIeee(ieee);
            if (entry == nullptr || !entry->used) {
                return false;
            }
            const DeviceCustomCommandDef *command = deviceCustomCommandFindByName(
                entry->customCommands,
                entry->customCommandCount,
                action->deviceCustomName
            );
            if (command == nullptr) {
                return false;
            }
            if (deviceCustomCommandPathIsZigbee(entry->transport, entry->zigbeeProtocol)
                && !deviceCustomCommandZigbeePathComplete(command)) {
                return false;
            }
            if (command->hasParam) {
                char encoded[32];
                if (!deviceCustomCommandEncodeValue(
                        (DeviceCustomCommandParamType)command->paramType,
                        action->customValue,
                        encoded,
                        sizeof(encoded)
                    )) {
                    return false;
                }
            }
            continue;
        }
        if (action->hasCustomCommand || automationParamIsCustom(action->param)) {
            if (!action->hasCustomCommand || action->customCluster == 0) {
                return false;
            }
            continue;
        }
        // Catalog commands, typed command/value text, or any non-empty wire payload.
        if (!automationActionPayloadOk(action->payload)) {
            return false;
        }
    }
    return true;
}

bool AutomationStore::validateAutomation(const AutomationRecord *automation) const {
    if (automation == nullptr || !isNameSafe(automation->name)) {
        return false;
    }
    if (!validateConditionTree(automation->condition)) {
        return false;
    }
    if (!validateTypedConditionNode(automation->condition)) {
        return false;
    }
    for (const AutomationListener *listener = automation->listen; listener != nullptr; listener = listener->next) {
        if (!validateTypedListener(listener)) {
            return false;
        }
    }
    if (!validateTypedActions(automation->actions, deviceMap)) {
        return false;
    }
    if (automation->timer.use
        && (automation->timer.autoRestart || automation->timer.startOnBoot)
        && automation->timer.defaultTime == 0) {
        return false;
    }
    if (automation->useTimeChange) {
        if (!automation->useCondition || automation->actions == nullptr) {
            return false;
        }
        return conditionHasScheduleComparison(automation->condition);
    }
    if (automation->timer.use) {
        return true;
    }
    if (!automation->useCondition) {
        return automation->listen != nullptr;
    }
    if (automation->listen == nullptr) {
        return false;
    }
    return conditionIsComplete(automation->condition);
}

const char *AutomationStore::compareOpToText(AutomationCompareOp op) {
    switch (op) {
        case AutomationCmpGreater: return "GREATER";
        case AutomationCmpLess: return "LESS";
        case AutomationCmpContains: return "CONTAINS";
        case AutomationCmpStarts: return "STARTS";
        case AutomationCmpEnds: return "ENDS";
        case AutomationCmpEqual:
        default: return "EQUAL";
    }
}

bool AutomationStore::compareOpFromText(const char *text, AutomationCompareOp &op) {
    if (text == nullptr) {
        return false;
    }
    if (strcmp(text, "EQUAL") == 0) {
        op = AutomationCmpEqual;
        return true;
    }
    if (strcmp(text, "GREATER") == 0) {
        op = AutomationCmpGreater;
        return true;
    }
    if (strcmp(text, "LESS") == 0) {
        op = AutomationCmpLess;
        return true;
    }
    if (strcmp(text, "CONTAINS") == 0) {
        op = AutomationCmpContains;
        return true;
    }
    if (strcmp(text, "STARTS") == 0) {
        op = AutomationCmpStarts;
        return true;
    }
    if (strcmp(text, "ENDS") == 0) {
        op = AutomationCmpEnds;
        return true;
    }
    return false;
}

const char *AutomationStore::containerOpToText(AutomationContainerOp op) {
    switch (op) {
        case AutomationContainerOr: return "OR";
        case AutomationContainerXor: return "XOR";
        case AutomationContainerAnd:
        default: return "AND";
    }
}

bool AutomationStore::containerOpFromText(const char *text, AutomationContainerOp &op) {
    if (text == nullptr) {
        return false;
    }
    if (strcmp(text, "AND") == 0) {
        op = AutomationContainerAnd;
        return true;
    }
    if (strcmp(text, "OR") == 0) {
        op = AutomationContainerOr;
        return true;
    }
    if (strcmp(text, "XOR") == 0) {
        op = AutomationContainerXor;
        return true;
    }
    return false;
}

const char *AutomationStore::automationOpToText(AutomationAutomationOp op) {
    switch (op) {
        case AutomationOpDisable: return "DISABLE";
        case AutomationOpStopTimer: return "STOP TIMER";
        case AutomationOpStartTimer: return "START TIMER";
        case AutomationOpRestartTimer: return "RESTART TIMER";
        case AutomationOpRun: return "RUN";
        case AutomationOpEnable:
        default: return "ENABLE";
    }
}

bool AutomationStore::automationOpFromText(const char *text, AutomationAutomationOp &op) {
    if (text == nullptr) {
        return false;
    }
    if (strcmp(text, "ENABLE") == 0) {
        op = AutomationOpEnable;
        return true;
    }
    if (strcmp(text, "DISABLE") == 0) {
        op = AutomationOpDisable;
        return true;
    }
    if (strcmp(text, "STOP TIMER") == 0) {
        op = AutomationOpStopTimer;
        return true;
    }
    if (strcmp(text, "START TIMER") == 0) {
        op = AutomationOpStartTimer;
        return true;
    }
    if (strcmp(text, "RESTART TIMER") == 0) {
        op = AutomationOpRestartTimer;
        return true;
    }
    if (strcmp(text, "RUN") == 0) {
        op = AutomationOpRun;
        return true;
    }
    return false;
}

bool AutomationStore::parseTimer(const char *objectJson, AutomationTimer &timer) {
    memset(&timer, 0, sizeof(timer));
    String timerJson;
    if (!extractJsonKeyedSlice(objectJson, "timer", '{', timerJson)) {
        return true;
    }
    extractJsonBool(timerJson.c_str(), "use", timer.use);
    extractJsonBool(timerJson.c_str(), "autoRestart", timer.autoRestart);
    extractJsonBool(timerJson.c_str(), "startOnBoot", timer.startOnBoot);
    int defaultTime = 0;
    if (extractJsonInt(timerJson.c_str(), "defaultTime", defaultTime) && defaultTime > 0) {
        timer.defaultTime = (uint32_t)defaultTime;
    }
    return true;
}

bool AutomationStore::parseListeners(const char *objectJson, AutomationListener **outListeners) {
    if (outListeners == nullptr) {
        return false;
    }
    *outListeners = nullptr;
    String listenJson;
    if (!extractJsonKeyedSlice(objectJson, "listen", '[', listenJson)) {
        return true;
    }
    AutomationListener *tail = nullptr;
    const char *cursor = listenJson.c_str();
    while (cursor != nullptr && *cursor != '\0') {
        const char *objectStart = strchr(cursor, '{');
        if (objectStart == nullptr) {
            break;
        }
        int depth = 0;
        bool inString = false;
        bool escape = false;
        const char *objectEnd = nullptr;
        for (const char *scan = objectStart; *scan != '\0'; scan++) {
            const char character = *scan;
            if (inString) {
                if (escape) {
                    escape = false;
                    continue;
                }
                if (character == '\\') {
                    escape = true;
                    continue;
                }
                if (character == '"') {
                    inString = false;
                }
                continue;
            }
            if (character == '"') {
                inString = true;
                continue;
            }
            if (character == '{') {
                depth++;
                continue;
            }
            if (character == '}') {
                depth--;
                if (depth == 0) {
                    objectEnd = scan;
                    break;
                }
            }
        }
        if (objectEnd == nullptr) {
            freeListenerList(*outListeners);
            return false;
        }
        String object = String(objectStart).substring(0, (unsigned int)(objectEnd - objectStart + 1));
        String ieeeText;
        if (!extractJsonString(object.c_str(), "ieee", ieeeText) || ieeeText.length() == 0) {
            freeListenerList(*outListeners);
            return false;
        }
        if (!heapAllowsAllocation(sizeof(AutomationListener))) {
            freeListenerList(*outListeners);
            return false;
        }
        AutomationListener *listener = (AutomationListener *)malloc(sizeof(AutomationListener));
        if (listener == nullptr) {
            freeListenerList(*outListeners);
            return false;
        }
        memset(listener, 0, sizeof(*listener));
        listener->ieeeText = duplicateBoundedString(ieeeText.c_str(), IEEE_TEXT_MAX - 1);
        if (listener->ieeeText == nullptr) {
            free(listener);
            freeListenerList(*outListeners);
            return false;
        }
        listener->channel = 0;
        if (strstr(object.c_str(), "\"channel\"") != nullptr) {
            int channel = 1;
            if (extractJsonInt(object.c_str(), "channel", channel) && channel > 0) {
                if (channel > DEVICE_CHANNEL_COUNT_MAX) {
                    channel = DEVICE_CHANNEL_COUNT_MAX;
                }
                listener->channel = (uint8_t)channel;
            }
        }
        String paramText;
        if (extractJsonString(object.c_str(), "param", paramText) && paramText.length() > 0) {
            listener->param = duplicateBoundedString(paramText.c_str(), AUTOMATION_PARAM_KEY_MAX - 1);
            if (listener->param == nullptr) {
                freeListenerList(*outListeners);
                free(listener->ieeeText);
                free(listener);
                return false;
            }
        }
        int cluster = 0;
        if (extractJsonInt(object.c_str(), "cluster", cluster) && cluster > 0) {
            listener->hasCluster = true;
            listener->cluster = (uint16_t)cluster;
        }
        if (strstr(object.c_str(), "\"attrId\"") != nullptr) {
            int attrId = 0;
            if (extractJsonInt(object.c_str(), "attrId", attrId)) {
                listener->hasAttrId = true;
                listener->attrId = (uint16_t)attrId;
            }
        }
        uint16_t reportableCluster = 0;
        uint16_t reportableAttr = 0;
        if (automationParamParseReportable(listener->param, &reportableCluster, &reportableAttr)) {
            if (!listener->hasCluster) {
                listener->hasCluster = true;
                listener->cluster = reportableCluster;
            }
            if (!listener->hasAttrId) {
                listener->hasAttrId = true;
                listener->attrId = reportableAttr;
            }
        }
        listener->eventType = AutomationListenEventChange;
        String eventTypeText;
        if (extractJsonString(object.c_str(), "eventType", eventTypeText)) {
            if (eventTypeText.equalsIgnoreCase("any")) {
                listener->eventType = AutomationListenEventAny;
            } else {
                listener->eventType = AutomationListenEventChange;
            }
        }
        if (tail == nullptr) {
            *outListeners = listener;
        } else {
            tail->next = listener;
        }
        tail = listener;
        cursor = objectEnd + 1;
    }
    return true;
}

bool AutomationStore::parseCondition(const char *conditionJson, AutomationCondition **outCondition, int depth) {
    if (outCondition == nullptr) {
        return false;
    }
    *outCondition = nullptr;
    if (conditionJson == nullptr || conditionJson[0] == '\0') {
        return true;
    }
    if (depth > AUTOMATION_CONDITION_DEPTH_MAX) {
        return false;
    }
    if (!heapAllowsAllocation(sizeof(AutomationCondition))) {
        return false;
    }
    AutomationCondition *condition = (AutomationCondition *)malloc(sizeof(AutomationCondition));
    if (condition == nullptr) {
        return false;
    }
    memset(condition, 0, sizeof(*condition));
    String kindText;
    if (!extractJsonString(conditionJson, "kind", kindText)) {
        free(condition);
        return false;
    }
    extractJsonBool(conditionJson, "not", condition->notFlag);
    if (kindText == "comparison") {
        condition->kind = AutomationConditionComparison;
        String ieeeText;
        String cmpText;
        String valueText;
        if (!extractJsonString(conditionJson, "ieee", ieeeText)
            || !extractJsonString(conditionJson, "cmp", cmpText)
            || !extractJsonString(conditionJson, "value", valueText)
            || !compareOpFromText(cmpText.c_str(), condition->cmp)) {
            free(condition);
            return false;
        }
        condition->ieeeText = duplicateBoundedString(ieeeText.c_str(), IEEE_TEXT_MAX - 1);
        if (condition->ieeeText == nullptr) {
            freeConditionTree(condition);
            return false;
        }
        if (isCurrentTimeIeee(condition->ieeeText)) {
            char normalizedTime[8];
            if (normalizeTimeOfDayValue(valueText.c_str(), normalizedTime, sizeof(normalizedTime))) {
                condition->value = duplicateBoundedString(normalizedTime, AUTOMATION_VALUE_MAX - 1);
            } else {
                condition->value = duplicateBoundedString(valueText.c_str(), AUTOMATION_VALUE_MAX - 1);
            }
        } else {
            condition->value = duplicateBoundedString(valueText.c_str(), AUTOMATION_VALUE_MAX - 1);
        }
        if (condition->value == nullptr) {
            freeConditionTree(condition);
            return false;
        }
        int channel = 1;
        extractJsonInt(conditionJson, "channel", channel);
        if (channel < 1) {
            channel = 1;
        }
        if (channel > DEVICE_CHANNEL_COUNT_MAX) {
            channel = DEVICE_CHANNEL_COUNT_MAX;
        }
        condition->channel = (uint8_t)channel;
        String paramText;
        if (extractJsonString(conditionJson, "param", paramText) && paramText.length() > 0) {
            condition->param = duplicateBoundedString(paramText.c_str(), AUTOMATION_PARAM_KEY_MAX - 1);
            if (condition->param == nullptr) {
                freeConditionTree(condition);
                return false;
            }
        } else if (isCurrentTimeIeee(condition->ieeeText)) {
            condition->param = duplicateBoundedString(
                AUTOMATION_PARAM_TIME_OF_DAY,
                AUTOMATION_PARAM_KEY_MAX - 1
            );
            if (condition->param == nullptr) {
                freeConditionTree(condition);
                return false;
            }
        }
        int cluster = 0;
        if (extractJsonInt(conditionJson, "cluster", cluster) && cluster > 0) {
            condition->hasCluster = true;
            condition->cluster = (uint16_t)cluster;
        }
        if (strstr(conditionJson, "\"attrId\"") != nullptr) {
            int attrId = 0;
            if (extractJsonInt(conditionJson, "attrId", attrId)) {
                condition->hasAttrId = true;
                condition->attrId = (uint16_t)attrId;
            }
        }
        uint16_t reportableCluster = 0;
        uint16_t reportableAttr = 0;
        if (automationParamParseReportable(condition->param, &reportableCluster, &reportableAttr)) {
            if (!condition->hasCluster) {
                condition->hasCluster = true;
                condition->cluster = reportableCluster;
            }
            if (!condition->hasAttrId) {
                condition->hasAttrId = true;
                condition->attrId = reportableAttr;
            }
        }
        *outCondition = condition;
        return true;
    }
    if (kindText != "container") {
        free(condition);
        return false;
    }
    condition->kind = AutomationConditionContainer;
    String opText;
    if (!extractJsonString(conditionJson, "op", opText) || !containerOpFromText(opText.c_str(), condition->containerOp)) {
        free(condition);
        return false;
    }
    String childrenJson;
    if (extractJsonKeyedSlice(conditionJson, "children", '[', childrenJson)) {
        AutomationCondition *tail = nullptr;
        int childCount = 0;
        const char *cursor = childrenJson.c_str();
        while (cursor != nullptr && *cursor != '\0') {
            const char *objectStart = strchr(cursor, '{');
            if (objectStart == nullptr) {
                break;
            }
            int nest = 0;
            bool inString = false;
            bool escape = false;
            const char *objectEnd = nullptr;
            for (const char *scan = objectStart; *scan != '\0'; scan++) {
                const char character = *scan;
                if (inString) {
                    if (escape) {
                        escape = false;
                        continue;
                    }
                    if (character == '\\') {
                        escape = true;
                        continue;
                    }
                    if (character == '"') {
                        inString = false;
                    }
                    continue;
                }
                if (character == '"') {
                    inString = true;
                    continue;
                }
                if (character == '{') {
                    nest++;
                    continue;
                }
                if (character == '}') {
                    nest--;
                    if (nest == 0) {
                        objectEnd = scan;
                        break;
                    }
                }
            }
            if (objectEnd == nullptr || childCount >= AUTOMATION_CONTAINER_CHILDREN_MAX) {
                freeConditionTree(condition);
                return false;
            }
            String childObject = String(objectStart).substring(0, (unsigned int)(objectEnd - objectStart + 1));
            AutomationCondition *child = nullptr;
            if (!parseCondition(childObject.c_str(), &child, depth + 1) || child == nullptr) {
                freeConditionTree(condition);
                return false;
            }
            if (tail == nullptr) {
                condition->children = child;
            } else {
                tail->nextSibling = child;
            }
            tail = child;
            childCount++;
            cursor = objectEnd + 1;
        }
    }
    *outCondition = condition;
    return true;
}

bool AutomationStore::parseActions(const char *objectJson, AutomationAction **outActions) {
    if (outActions == nullptr) {
        return false;
    }
    *outActions = nullptr;
    String actionsJson;
    if (!extractJsonKeyedSlice(objectJson, "actions", '[', actionsJson)) {
        return true;
    }
    AutomationAction *tail = nullptr;
    const char *cursor = actionsJson.c_str();
    while (cursor != nullptr && *cursor != '\0') {
        const char *objectStart = strchr(cursor, '{');
        if (objectStart == nullptr) {
            break;
        }
        int depth = 0;
        bool inString = false;
        bool escape = false;
        const char *objectEnd = nullptr;
        for (const char *scan = objectStart; *scan != '\0'; scan++) {
            const char character = *scan;
            if (inString) {
                if (escape) {
                    escape = false;
                    continue;
                }
                if (character == '\\') {
                    escape = true;
                    continue;
                }
                if (character == '"') {
                    inString = false;
                }
                continue;
            }
            if (character == '"') {
                inString = true;
                continue;
            }
            if (character == '{') {
                depth++;
                continue;
            }
            if (character == '}') {
                depth--;
                if (depth == 0) {
                    objectEnd = scan;
                    break;
                }
            }
        }
        if (objectEnd == nullptr) {
            freeActionList(*outActions);
            return false;
        }
        String object = String(objectStart).substring(0, (unsigned int)(objectEnd - objectStart + 1));
        String targetText;
        extractJsonString(object.c_str(), "target", targetText);
        const bool isEmailTarget = targetText == "e-mail";
        // All action nodes + their strings live in PSRAM (rare-path). Listeners/conditions stay on heap.
        AutomationAction *action = (AutomationAction *)allocateEmailMemory(sizeof(AutomationAction));
        if (action == nullptr) {
            freeActionList(*outActions);
            return false;
        }
        memset(action, 0, sizeof(*action));
        if (targetText.length() == 0 || targetText == "device") {
            action->target = AutomationTargetDevice;
            String ieeeText;
            String payload;
            const bool haveIeee = extractJsonString(object.c_str(), "ieee", ieeeText) && ieeeText.length() > 0;
            const bool havePayload = extractJsonString(object.c_str(), "payload", payload);
            int customCluster = 0;
            int customCommand = 0;
            String customValue;
            const bool haveCustomCluster =
                extractJsonInt(object.c_str(), "cluster", customCluster) && customCluster > 0;
            const bool haveCustomCommand =
                strstr(object.c_str(), "\"command\"") != nullptr
                && extractJsonInt(object.c_str(), "command", customCommand);
            extractJsonString(object.c_str(), "value", customValue);
            String paramText;
            extractJsonString(object.c_str(), "param", paramText);
            const bool isCustomParam = automationParamIsCustom(paramText.c_str());
            const bool isDeviceCmd = automationParamIsDeviceCmd(paramText.c_str());
            String deviceCmdName;
            extractJsonString(object.c_str(), "command", deviceCmdName);
            deviceCmdName.trim();
            if (!haveIeee) {
                free(action);
                freeActionList(*outActions);
                return false;
            }
            if (isDeviceCmd) {
                if (deviceCmdName.length() == 0
                    || !deviceCustomCommandNameValid(deviceCmdName.c_str())) {
                    free(action);
                    freeActionList(*outActions);
                    return false;
                }
                action->hasDeviceCustomCommand = true;
                action->deviceCustomName = duplicateEmailString(
                    deviceCmdName.c_str(),
                    kDeviceCustomCommandNameMaxChars
                );
                if (action->deviceCustomName == nullptr) {
                    free(action);
                    freeActionList(*outActions);
                    return false;
                }
                if (customValue.length() > 0) {
                    action->customValue = duplicateEmailString(
                        customValue.c_str(),
                        AUTOMATION_VALUE_MAX - 1
                    );
                    if (action->customValue == nullptr) {
                        free(action->deviceCustomName);
                        free(action);
                        freeActionList(*outActions);
                        return false;
                    }
                }
                action->payload = duplicateEmailString(deviceCmdName.c_str(), AUTOMATION_VALUE_MAX - 1);
                if (action->payload == nullptr) {
                    free(action->deviceCustomName);
                    free(action->customValue);
                    free(action);
                    freeActionList(*outActions);
                    return false;
                }
            } else if (isCustomParam || (haveCustomCluster && haveCustomCommand)) {
                if (!haveCustomCluster || !haveCustomCommand) {
                    free(action);
                    freeActionList(*outActions);
                    return false;
                }
                action->hasCustomCommand = true;
                action->customCluster = (uint16_t)customCluster;
                action->customCommand = (uint16_t)customCommand;
                action->customValue = duplicateEmailString(
                    customValue.c_str(),
                    AUTOMATION_VALUE_MAX - 1
                );
                if (action->customValue == nullptr) {
                    free(action);
                    freeActionList(*outActions);
                    return false;
                }
                char builtPayload[AUTOMATION_VALUE_MAX];
                if (!automationBuildCustomPayload(
                        action->customCluster,
                        action->customCommand,
                        action->customValue,
                        builtPayload,
                        sizeof(builtPayload)
                    )) {
                    free(action->customValue);
                    free(action);
                    freeActionList(*outActions);
                    return false;
                }
                action->payload = duplicateEmailString(builtPayload, AUTOMATION_VALUE_MAX - 1);
            } else {
                if (!havePayload) {
                    free(action);
                    freeActionList(*outActions);
                    return false;
                }
                action->payload = duplicateEmailString(payload.c_str(), AUTOMATION_VALUE_MAX - 1);
            }
            action->ieeeText = duplicateEmailString(ieeeText.c_str(), IEEE_TEXT_MAX - 1);
            if (action->ieeeText == nullptr || action->payload == nullptr) {
                free(action->ieeeText);
                free(action->payload);
                free(action->customValue);
                free(action->deviceCustomName);
                free(action);
                freeActionList(*outActions);
                return false;
            }
            if (paramText.length() > 0) {
                action->param = duplicateEmailString(paramText.c_str(), AUTOMATION_PARAM_KEY_MAX - 1);
                if (action->param == nullptr) {
                    free(action->ieeeText);
                    free(action->payload);
                    free(action->customValue);
                    free(action->deviceCustomName);
                    free(action);
                    freeActionList(*outActions);
                    return false;
                }
            }
            int channel = 1;
            extractJsonInt(object.c_str(), "channel", channel);
            if (channel < 1) {
                channel = 1;
            }
            action->channel = (uint8_t)channel;
        } else if (targetText == "automation") {
            action->target = AutomationTargetAutomation;
            String nameText;
            String opText;
            if (!extractJsonString(object.c_str(), "name", nameText)
                || !extractJsonString(object.c_str(), "op", opText)
                || !automationOpFromText(opText.c_str(), action->automationOp)
                || !isNameSafe(nameText.c_str())) {
                free(action);
                freeActionList(*outActions);
                return false;
            }
            action->automationName = duplicateEmailString(nameText.c_str(), AUTOMATION_NAME_MAX - 1);
            if (action->automationName == nullptr) {
                free(action);
                freeActionList(*outActions);
                return false;
            }
            int startTime = 0;
            if (extractJsonInt(object.c_str(), "time", startTime) && startTime > 0) {
                action->hasStartTime = true;
                action->startTime = (uint32_t)startTime;
            }
        } else if (isEmailTarget) {
            action->target = AutomationTargetEmail;
            String receiversText;
            String themeText;
            String messageText;
            extractJsonString(object.c_str(), "receivers", receiversText);
            extractJsonString(object.c_str(), "theme", themeText);
            extractJsonString(object.c_str(), "message", messageText);
            action->emailReceivers =
                duplicateEmailString(receiversText.c_str(), AUTOMATION_EMAIL_RECEIVERS_MAX - 1);
            action->emailTheme = duplicateEmailString(themeText.c_str(), AUTOMATION_EMAIL_THEME_MAX - 1);
            action->emailMessage =
                duplicateEmailString(messageText.c_str(), AUTOMATION_EMAIL_MESSAGE_MAX - 1);
            if (action->emailReceivers == nullptr
                || action->emailTheme == nullptr
                || action->emailMessage == nullptr) {
                freeActionList(*outActions);
                free(action->emailReceivers);
                free(action->emailTheme);
                free(action->emailMessage);
                free(action);
                return false;
            }
            action->emailCameraAttaches = nullptr;
            String cameraAttachesJson;
            AutomationEmailCameraAttach *attachTail = nullptr;
            int attachCount = 0;
            if (extractJsonKeyedSlice(object.c_str(), "cameraAttaches", '[', cameraAttachesJson)) {
                const char *attachCursor = cameraAttachesJson.c_str();
                while (attachCursor != nullptr && *attachCursor != '\0') {
                    const char *attachObjectStart = strchr(attachCursor, '{');
                    if (attachObjectStart == nullptr) {
                        break;
                    }
                    int attachDepth = 0;
                    bool attachInString = false;
                    bool attachEscape = false;
                    const char *attachObjectEnd = nullptr;
                    for (const char *scan = attachObjectStart; *scan != '\0'; scan++) {
                        const char character = *scan;
                        if (attachInString) {
                            if (attachEscape) {
                                attachEscape = false;
                                continue;
                            }
                            if (character == '\\') {
                                attachEscape = true;
                                continue;
                            }
                            if (character == '"') {
                                attachInString = false;
                            }
                            continue;
                        }
                        if (character == '"') {
                            attachInString = true;
                            continue;
                        }
                        if (character == '{') {
                            attachDepth++;
                        } else if (character == '}') {
                            attachDepth--;
                            if (attachDepth == 0) {
                                attachObjectEnd = scan;
                                break;
                            }
                        }
                    }
                    if (attachObjectEnd == nullptr) {
                        break;
                    }
                    if (attachCount >= AUTOMATION_EMAIL_CAMERA_ATTACHES_MAX) {
                        freeEmailCameraAttachList(action->emailCameraAttaches);
                        freeActionList(*outActions);
                        free(action->emailReceivers);
                        free(action->emailTheme);
                        free(action->emailMessage);
                        free(action);
                        return false;
                    }
                    String attachObject = String(attachObjectStart).substring(
                        0,
                        (unsigned int)(attachObjectEnd - attachObjectStart + 1)
                    );
                    String attachCameraId;
                    extractJsonString(attachObject.c_str(), "cameraId", attachCameraId);
                    int attachChannel = 1;
                    extractJsonInt(attachObject.c_str(), "channel", attachChannel);
                    if (attachCameraId.length() == 0) {
                        attachCursor = attachObjectEnd + 1;
                        continue;
                    }
                    AutomationEmailCameraAttach *attachNode =
                        (AutomationEmailCameraAttach *)allocateEmailMemory(
                            sizeof(AutomationEmailCameraAttach)
                        );
                    if (attachNode == nullptr) {
                        freeEmailCameraAttachList(action->emailCameraAttaches);
                        freeActionList(*outActions);
                        free(action->emailReceivers);
                        free(action->emailTheme);
                        free(action->emailMessage);
                        free(action);
                        return false;
                    }
                    memset(attachNode, 0, sizeof(*attachNode));
                    attachNode->cameraId =
                        duplicateEmailString(attachCameraId.c_str(), CAMERA_ID_BUF - 1);
                    if (attachNode->cameraId == nullptr) {
                        free(attachNode);
                        freeEmailCameraAttachList(action->emailCameraAttaches);
                        freeActionList(*outActions);
                        free(action->emailReceivers);
                        free(action->emailTheme);
                        free(action->emailMessage);
                        free(action);
                        return false;
                    }
                    attachNode->channel = attachChannel == 2 ? 2 : 1;
                    if (attachTail == nullptr) {
                        action->emailCameraAttaches = attachNode;
                    } else {
                        attachTail->next = attachNode;
                    }
                    attachTail = attachNode;
                    attachCount++;
                    attachCursor = attachObjectEnd + 1;
                }
            } else {
                // Legacy single attachCamera / cameraId / cameraChannel.
                bool attachCamera = false;
                extractJsonBool(object.c_str(), "attachCamera", attachCamera);
                String cameraIdText;
                extractJsonString(object.c_str(), "cameraId", cameraIdText);
                int cameraChannel = 1;
                extractJsonInt(object.c_str(), "cameraChannel", cameraChannel);
                if (attachCamera && cameraIdText.length() > 0) {
                    AutomationEmailCameraAttach *attachNode =
                        (AutomationEmailCameraAttach *)allocateEmailMemory(
                            sizeof(AutomationEmailCameraAttach)
                        );
                    if (attachNode == nullptr) {
                        freeActionList(*outActions);
                        free(action->emailReceivers);
                        free(action->emailTheme);
                        free(action->emailMessage);
                        free(action);
                        return false;
                    }
                    memset(attachNode, 0, sizeof(*attachNode));
                    attachNode->cameraId =
                        duplicateEmailString(cameraIdText.c_str(), CAMERA_ID_BUF - 1);
                    if (attachNode->cameraId == nullptr) {
                        free(attachNode);
                        freeActionList(*outActions);
                        free(action->emailReceivers);
                        free(action->emailTheme);
                        free(action->emailMessage);
                        free(action);
                        return false;
                    }
                    attachNode->channel = cameraChannel == 2 ? 2 : 1;
                    action->emailCameraAttaches = attachNode;
                }
            }
            String parametersJson;
            if (extractJsonKeyedSlice(object.c_str(), "parameters", '[', parametersJson)) {
                AutomationEmailParam *paramTail = nullptr;
                int paramCount = 0;
                const char *paramCursor = parametersJson.c_str();
                while (paramCursor != nullptr && *paramCursor != '\0') {
                    const char *paramObjectStart = strchr(paramCursor, '{');
                    if (paramObjectStart == nullptr) {
                        break;
                    }
                    int paramDepth = 0;
                    bool paramInString = false;
                    bool paramEscape = false;
                    const char *paramObjectEnd = nullptr;
                    for (const char *scan = paramObjectStart; *scan != '\0'; scan++) {
                        const char character = *scan;
                        if (paramInString) {
                            if (paramEscape) {
                                paramEscape = false;
                                continue;
                            }
                            if (character == '\\') {
                                paramEscape = true;
                                continue;
                            }
                            if (character == '"') {
                                paramInString = false;
                            }
                            continue;
                        }
                        if (character == '"') {
                            paramInString = true;
                            continue;
                        }
                        if (character == '{') {
                            paramDepth++;
                            continue;
                        }
                        if (character == '}') {
                            paramDepth--;
                            if (paramDepth == 0) {
                                paramObjectEnd = scan;
                                break;
                            }
                        }
                    }
                    if (paramObjectEnd == nullptr) {
                        freeActionList(*outActions);
                        free(action->emailReceivers);
                        free(action->emailTheme);
                        free(action->emailMessage);
                        freeEmailParamList(action->emailParams);
                        free(action);
                        return false;
                    }
                    if (paramCount >= AUTOMATION_EMAIL_PARAMS_MAX) {
                        freeActionList(*outActions);
                        free(action->emailReceivers);
                        free(action->emailTheme);
                        free(action->emailMessage);
                        freeEmailParamList(action->emailParams);
                        free(action);
                        return false;
                    }
                    String paramObject =
                        String(paramObjectStart).substring(0, (unsigned int)(paramObjectEnd - paramObjectStart + 1));
                    AutomationEmailParam *emailParam =
                        (AutomationEmailParam *)allocateEmailMemory(sizeof(AutomationEmailParam));
                    if (emailParam == nullptr) {
                        freeActionList(*outActions);
                        free(action->emailReceivers);
                        free(action->emailTheme);
                        free(action->emailMessage);
                        freeEmailParamList(action->emailParams);
                        free(action);
                        return false;
                    }
                    memset(emailParam, 0, sizeof(*emailParam));
                    String ieeeText;
                    String paramText;
                    String titleText;
                    extractJsonString(paramObject.c_str(), "ieee", ieeeText);
                    extractJsonString(paramObject.c_str(), "param", paramText);
                    extractJsonString(paramObject.c_str(), "title", titleText);
                    int channel = 1;
                    extractJsonInt(paramObject.c_str(), "channel", channel);
                    if (channel < 1) {
                        channel = 1;
                    }
                    emailParam->channel = (uint8_t)channel;
                    emailParam->ieeeText = duplicateEmailString(ieeeText.c_str(), IEEE_TEXT_MAX - 1);
                    emailParam->title =
                        duplicateEmailString(titleText.c_str(), AUTOMATION_EMAIL_PARAM_TITLE_MAX - 1);
                    if (emailParam->ieeeText == nullptr || emailParam->title == nullptr) {
                        free(emailParam->ieeeText);
                        free(emailParam->title);
                        free(emailParam);
                        freeActionList(*outActions);
                        free(action->emailReceivers);
                        free(action->emailTheme);
                        free(action->emailMessage);
                        freeEmailParamList(action->emailParams);
                        free(action);
                        return false;
                    }
                    if (paramText.length() > 0) {
                        emailParam->param =
                            duplicateEmailString(paramText.c_str(), AUTOMATION_PARAM_KEY_MAX - 1);
                        if (emailParam->param == nullptr) {
                            free(emailParam->ieeeText);
                            free(emailParam->title);
                            free(emailParam);
                            freeActionList(*outActions);
                            free(action->emailReceivers);
                            free(action->emailTheme);
                            free(action->emailMessage);
                            freeEmailParamList(action->emailParams);
                            free(action);
                            return false;
                        }
                    }
                    int customCluster = 0;
                    int customAttrId = 0;
                    if (extractJsonInt(paramObject.c_str(), "cluster", customCluster) && customCluster > 0) {
                        emailParam->hasCluster = true;
                        emailParam->cluster = (uint16_t)customCluster;
                    }
                    if (extractJsonInt(paramObject.c_str(), "attrId", customAttrId) && customAttrId >= 0) {
                        emailParam->hasAttrId = true;
                        emailParam->attrId = (uint16_t)customAttrId;
                    }
                    if (paramTail == nullptr) {
                        action->emailParams = emailParam;
                    } else {
                        paramTail->next = emailParam;
                    }
                    paramTail = emailParam;
                    paramCount++;
                    paramCursor = paramObjectEnd + 1;
                }
            }
        } else {
            free(action);
            freeActionList(*outActions);
            return false;
        }
        if (tail == nullptr) {
            *outActions = action;
        } else {
            tail->next = action;
        }
        tail = action;
        cursor = objectEnd + 1;
    }
    return true;
}

AutomationWriteResult AutomationStore::parseOneAutomation(
    const char *objectJson,
    AutomationRecord **outAutomation,
    bool requireName
) {
    if (outAutomation == nullptr || objectJson == nullptr) {
        return AutomationWriteParseError;
    }
    *outAutomation = nullptr;
    String nameText;
    String titleText;
    String groupText;
    const bool haveName = extractJsonString(objectJson, "name", nameText);
    extractJsonString(objectJson, "title", titleText);
    extractJsonString(objectJson, "group", groupText);
    if (requireName && (!haveName || !isNameSafe(nameText.c_str()))) {
        return AutomationWriteBadName;
    }
    if (haveName && !isNameSafe(nameText.c_str())) {
        return AutomationWriteBadName;
    }
    if (groupText.length() > 0 && !isNameSafe(groupText.c_str())) {
        return AutomationWriteBadName;
    }
    if (!heapAllowsAllocation(sizeof(AutomationRecord))) {
        return AutomationWriteOutOfMemory;
    }
    AutomationRecord *automation = (AutomationRecord *)malloc(sizeof(AutomationRecord));
    if (automation == nullptr) {
        return AutomationWriteOutOfMemory;
    }
    memset(automation, 0, sizeof(*automation));
    if (haveName) {
        automation->name = duplicateBoundedString(nameText.c_str(), AUTOMATION_NAME_MAX - 1);
        if (automation->name == nullptr) {
            free(automation);
            return AutomationWriteOutOfMemory;
        }
    }
    automation->title = duplicateBoundedString(titleText.c_str(), AUTOMATION_TITLE_MAX - 1);
    automation->group = duplicateBoundedString(groupText.c_str(), AUTOMATION_GROUP_MAX - 1);
    if (automation->title == nullptr || automation->group == nullptr) {
        freeAutomation(automation);
        return AutomationWriteOutOfMemory;
    }
    bool active = false;
    extractJsonBool(objectJson, "active", active);
    automation->active = active;
    bool useCondition = true;
    if (!extractJsonBool(objectJson, "useCondition", useCondition)) {
        useCondition = true;
    }
    automation->useCondition = useCondition;
    bool useTimeChange = false;
    if (!extractJsonBool(objectJson, "useTimeChange", useTimeChange)) {
        useTimeChange = false;
    }
    automation->useTimeChange = useTimeChange;
    bool debugEnabled = false;
    if (!extractJsonBool(objectJson, "debug", debugEnabled)) {
        debugEnabled = false;
    }
    automation->debug = debugEnabled;
    int minTriggerIntervalSec = 0;
    if (extractJsonInt(objectJson, "minTriggerIntervalSec", minTriggerIntervalSec) && minTriggerIntervalSec > 0) {
        automation->minTriggerIntervalSec = (uint32_t)minTriggerIntervalSec;
    } else {
        automation->minTriggerIntervalSec = 0;
    }
    if (!parseTimer(objectJson, automation->timer)
        || !parseListeners(objectJson, &automation->listen)
        || !parseActions(objectJson, &automation->actions)) {
        freeAutomation(automation);
        return AutomationWriteParseError;
    }
    String conditionJson;
    if (extractJsonKeyedSlice(objectJson, "condition", '{', conditionJson)) {
        if (!parseCondition(conditionJson.c_str(), &automation->condition, 1)) {
            freeAutomation(automation);
            return AutomationWriteParseError;
        }
    }
    if (!validateAutomation(automation)) {
        freeAutomation(automation);
        return AutomationWriteValidation;
    }
    *outAutomation = automation;
    return AutomationWriteOk;
}

bool AutomationStore::replaceAllFromJson(const String &json) {
    return replaceAllFromJson(json.c_str());
}

bool AutomationStore::replaceAllFromJson(const char *json) {
    AutomationRecord *newHead = nullptr;
    AutomationRecord *tail = nullptr;
    int count = 0;
    if (json == nullptr) {
        return false;
    }
    const char *cursor = json;
    PsramJsonBuffer object;
    while (cursor != nullptr && *cursor != '\0' && count < AUTOMATION_STORE_MAX) {
        const char *objectStart = strchr(cursor, '{');
        if (objectStart == nullptr) {
            break;
        }
        int depth = 0;
        bool inString = false;
        bool escape = false;
        const char *objectEnd = nullptr;
        for (const char *scan = objectStart; *scan != '\0'; scan++) {
            const char character = *scan;
            if (inString) {
                if (escape) {
                    escape = false;
                    continue;
                }
                if (character == '\\') {
                    escape = true;
                    continue;
                }
                if (character == '"') {
                    inString = false;
                }
                continue;
            }
            if (character == '"') {
                inString = true;
                continue;
            }
            if (character == '{') {
                depth++;
                continue;
            }
            if (character == '}') {
                depth--;
                if (depth == 0) {
                    objectEnd = scan;
                    break;
                }
            }
        }
        if (objectEnd == nullptr) {
            LOGGER.error(
                "Automation import failed: truncated JSON object at index " + String(count)
            );
            freeAutomationList(newHead);
            return false;
        }
        if (!object.assignSlice(objectStart, objectEnd)) {
            LOGGER.error(
                "Automation import failed: out of memory for object at index " + String(count)
            );
            freeAutomationList(newHead);
            return false;
        }
        AutomationRecord *automation = nullptr;
        const AutomationWriteResult parseResult = parseOneAutomation(object.c_str(), &automation, true);
        if (parseResult != AutomationWriteOk || automation == nullptr) {
            String nameHint;
            extractJsonString(object.c_str(), "name", nameHint);
            String message = "Automation import failed at index " + String(count);
            if (nameHint.length() > 0) {
                message += " name=";
                message += nameHint;
            }
            message += ": ";
            message += automationWriteResultText(parseResult);
            LOGGER.error(message);
            freeAutomationList(newHead);
            return false;
        }
        if (tail == nullptr) {
            newHead = automation;
        } else {
            tail->next = automation;
        }
        tail = automation;
        count++;
        cursor = objectEnd + 1;
    }
    clearAll();
    head = newHead;
    storedCount = count;
    if (persistEnabled) {
        requestPersist();
    }
    return true;
}

bool AutomationStore::mergeAllFromJson(const String &json) {
    return mergeAllFromJson(json.c_str());
}

bool AutomationStore::mergeAllFromJson(const char *json) {
    // Pass 1: validate every object without mutating the live store.
    int count = 0;
    int newNameCount = 0;
    const char *cursor = json;
    PsramJsonBuffer object;
    while (cursor != nullptr && *cursor != '\0') {
        const char *objectStart = strchr(cursor, '{');
        if (objectStart == nullptr) {
            break;
        }
        int depth = 0;
        bool inString = false;
        bool escape = false;
        const char *objectEnd = nullptr;
        for (const char *scan = objectStart; *scan != '\0'; scan++) {
            const char character = *scan;
            if (inString) {
                if (escape) {
                    escape = false;
                    continue;
                }
                if (character == '\\') {
                    escape = true;
                    continue;
                }
                if (character == '"') {
                    inString = false;
                }
                continue;
            }
            if (character == '"') {
                inString = true;
                continue;
            }
            if (character == '{') {
                depth++;
                continue;
            }
            if (character == '}') {
                depth--;
                if (depth == 0) {
                    objectEnd = scan;
                    break;
                }
            }
        }
        if (objectEnd == nullptr) {
            LOGGER.error(
                "Automation merge import failed: truncated JSON object at index " + String(count)
            );
            return false;
        }
        if (!object.assignSlice(objectStart, objectEnd)) {
            LOGGER.error(
                "Automation merge import failed: out of memory for object at index " + String(count)
            );
            return false;
        }
        AutomationRecord *parsed = nullptr;
        const AutomationWriteResult parseResult = parseOneAutomation(object.c_str(), &parsed, false);
        if (parseResult != AutomationWriteOk || parsed == nullptr) {
            LOGGER.error(
                String("Automation merge import failed at index ")
                + String(count)
                + ": "
                + automationWriteResultText(parseResult)
            );
            return false;
        }
        if (parsed->name == nullptr || !validateAutomation(parsed)) {
            freeAutomation(parsed);
            LOGGER.error(
                "Automation merge import failed at index " + String(count) + ": validation"
            );
            return false;
        }
        if (findByName(parsed->name) == nullptr) {
            newNameCount++;
        }
        freeAutomation(parsed);
        count++;
        cursor = objectEnd + 1;
    }
    if (count == 0) {
        LOGGER.error("Automation merge import failed: no automations in file");
        return false;
    }
    if (storedCount + newNameCount > AUTOMATION_STORE_MAX) {
        LOGGER.error("Automation merge import failed: store would exceed max");
        return false;
    }

    // Pass 2: upsert after the file is known-good.
    cursor = json;
    int index = 0;
    while (cursor != nullptr && *cursor != '\0' && index < count) {
        const char *objectStart = strchr(cursor, '{');
        if (objectStart == nullptr) {
            break;
        }
        int depth = 0;
        bool inString = false;
        bool escape = false;
        const char *objectEnd = nullptr;
        for (const char *scan = objectStart; *scan != '\0'; scan++) {
            const char character = *scan;
            if (inString) {
                if (escape) {
                    escape = false;
                    continue;
                }
                if (character == '\\') {
                    escape = true;
                    continue;
                }
                if (character == '"') {
                    inString = false;
                }
                continue;
            }
            if (character == '"') {
                inString = true;
                continue;
            }
            if (character == '{') {
                depth++;
                continue;
            }
            if (character == '}') {
                depth--;
                if (depth == 0) {
                    objectEnd = scan;
                    break;
                }
            }
        }
        if (objectEnd == nullptr) {
            LOGGER.error("Automation merge import apply failed: truncated object");
            return false;
        }
        if (!object.assignSlice(objectStart, objectEnd)) {
            LOGGER.error("Automation merge import apply failed: out of memory for object");
            return false;
        }
        String nameHint;
        if (!extractJsonString(object.c_str(), "name", nameHint) || nameHint.length() == 0) {
            LOGGER.error("Automation merge import apply failed: missing name");
            return false;
        }
        const AutomationWriteResult writeResult =
            replaceFromJson(nameHint.c_str(), object.c_str(), false);
        if (writeResult != AutomationWriteOk) {
            LOGGER.error(
                String("Automation merge import apply failed at index ")
                + String(index)
                + " name="
                + nameHint
                + ": "
                + automationWriteResultText(writeResult)
            );
            return false;
        }
        index++;
        cursor = objectEnd + 1;
    }
    if (persistEnabled) {
        requestPersist();
    }
    return true;
}

AutomationWriteResult AutomationStore::createAutomation(
    const char *name,
    const char *title,
    bool active,
    AutomationRecord **createdOut
) {
    if (storedCount >= AUTOMATION_STORE_MAX) {
        return AutomationWriteFull;
    }
    if (!isNameSafe(name) || findByName(name) != nullptr) {
        return AutomationWriteBadName;
    }
    if (!heapAllowsAllocation(sizeof(AutomationRecord))) {
        return AutomationWriteOutOfMemory;
    }
    AutomationRecord *automation = (AutomationRecord *)malloc(sizeof(AutomationRecord));
    if (automation == nullptr) {
        return AutomationWriteOutOfMemory;
    }
    memset(automation, 0, sizeof(*automation));
    automation->name = duplicateBoundedString(name, AUTOMATION_NAME_MAX - 1);
    automation->title = duplicateBoundedString(title != nullptr ? title : "", AUTOMATION_TITLE_MAX - 1);
    automation->group = duplicateBoundedString("", AUTOMATION_GROUP_MAX - 1);
    if (automation->name == nullptr || automation->title == nullptr || automation->group == nullptr) {
        freeAutomation(automation);
        return AutomationWriteOutOfMemory;
    }
    automation->active = active;
    automation->useCondition = false;
    automation->useTimeChange = false;
    automation->debug = false;
    automation->timer.use = false;
    automation->timer.startOnBoot = false;
    automation->next = nullptr;
    if (head == nullptr) {
        head = automation;
    } else {
        AutomationRecord *tail = head;
        while (tail->next != nullptr) {
            tail = tail->next;
        }
        tail->next = automation;
    }
    storedCount++;
    if (persistEnabled) {
        requestPersist();
    }
    if (createdOut != nullptr) {
        *createdOut = automation;
    }
    return AutomationWriteOk;
}

AutomationWriteResult AutomationStore::replaceFromJson(const char *name, const char *json, bool keepName) {
    AutomationRecord *parsed = nullptr;
    const AutomationWriteResult parseResult = parseOneAutomation(json, &parsed, false);
    if (parseResult != AutomationWriteOk || parsed == nullptr) {
        return parseResult;
    }
    AutomationRecord *existing = nullptr;
    if (name != nullptr && name[0] != '\0') {
        existing = findByName(name);
    }
    if (existing == nullptr && keepName) {
        freeAutomation(parsed);
        return AutomationWriteNotFound;
    }
    if (parsed->name == nullptr) {
        if (name != nullptr && isNameSafe(name)) {
            parsed->name = duplicateBoundedString(name, AUTOMATION_NAME_MAX - 1);
        }
        if (parsed->name == nullptr) {
            freeAutomation(parsed);
            return AutomationWriteBadName;
        }
    }
    if (!validateAutomation(parsed)) {
        freeAutomation(parsed);
        return AutomationWriteValidation;
    }
    if (existing != nullptr) {
        if (parsed->name != nullptr && existing->name != nullptr
            && strcmp(existing->name, parsed->name) != 0
            && findByName(parsed->name) != nullptr) {
            freeAutomation(parsed);
            return AutomationWriteBadName;
        }
        const bool wasActive = existing->active;
        free(existing->name);
        free(existing->title);
        free(existing->group);
        freeListenerList(existing->listen);
        freeConditionTree(existing->condition);
        freeActionList(existing->actions);
        existing->name = parsed->name;
        existing->title = parsed->title;
        existing->group = parsed->group;
        existing->active = parsed->active;
        existing->useCondition = parsed->useCondition;
        existing->useTimeChange = parsed->useTimeChange;
        existing->debug = parsed->debug;
        existing->minTriggerIntervalSec = parsed->minTriggerIntervalSec;
        existing->timer.use = parsed->timer.use;
        existing->timer.autoRestart = parsed->timer.autoRestart;
        existing->timer.startOnBoot = parsed->timer.startOnBoot;
        existing->timer.defaultTime = parsed->timer.defaultTime;
        existing->listen = parsed->listen;
        existing->condition = parsed->condition;
        existing->actions = parsed->actions;
        parsed->name = nullptr;
        parsed->title = nullptr;
        parsed->group = nullptr;
        parsed->listen = nullptr;
        parsed->condition = nullptr;
        parsed->actions = nullptr;
        freeAutomation(parsed);
        if (!wasActive && existing->active && existing->timer.use && existing->timer.defaultTime > 0
            && (existing->timer.autoRestart || existing->timer.startOnBoot)) {
            existing->timer.timeLeft = existing->timer.defaultTime;
            existing->timer.counting = true;
        }
        if (!existing->active) {
            stopTimer(existing);
        }
        if (persistEnabled) {
            requestPersist();
        }
        return AutomationWriteOk;
    }
    if (storedCount >= AUTOMATION_STORE_MAX) {
        freeAutomation(parsed);
        return AutomationWriteFull;
    }
    if (findByName(parsed->name) != nullptr) {
        freeAutomation(parsed);
        return AutomationWriteBadName;
    }
    parsed->next = nullptr;
    if (head == nullptr) {
        head = parsed;
    } else {
        AutomationRecord *tail = head;
        while (tail->next != nullptr) {
            tail = tail->next;
        }
        tail->next = parsed;
    }
    storedCount++;
    if (parsed->active && parsed->timer.use && parsed->timer.defaultTime > 0
        && (parsed->timer.autoRestart || parsed->timer.startOnBoot)) {
        parsed->timer.timeLeft = parsed->timer.defaultTime;
        parsed->timer.counting = true;
    }
    if (persistEnabled) {
        requestPersist();
    }
    return AutomationWriteOk;
}

AutomationWriteResult AutomationStore::deleteAutomation(const char *name) {
    if (name == nullptr || name[0] == '\0') {
        return AutomationWriteBadName;
    }
    AutomationRecord *previous = nullptr;
    AutomationRecord *current = head;
    while (current != nullptr) {
        if (current->name != nullptr && strcmp(current->name, name) == 0) {
            if (previous == nullptr) {
                head = current->next;
            } else {
                previous->next = current->next;
            }
            freeAutomation(current);
            storedCount--;
            if (persistEnabled) {
                requestPersist();
            }
            return AutomationWriteOk;
        }
        previous = current;
        current = current->next;
    }
    return AutomationWriteNotFound;
}

bool AutomationStore::setActive(const char *name, bool active, bool *becameActiveOut) {
    if (becameActiveOut != nullptr) {
        *becameActiveOut = false;
    }
    AutomationRecord *automation = findByName(name);
    if (automation == nullptr) {
        return false;
    }
    const bool wasActive = automation->active;
    automation->active = active;
    if (!wasActive && active) {
        if (becameActiveOut != nullptr) {
            *becameActiveOut = true;
        }
        automation->lastConditionTrue = false;
        if (automation->timer.use && automation->timer.defaultTime > 0
            && (automation->timer.autoRestart || automation->timer.startOnBoot)) {
            automation->timer.timeLeft = automation->timer.defaultTime;
            automation->timer.counting = true;
        }
    }
    if (!active) {
        stopTimer(automation);
        automation->lastConditionTrue = false;
    }
    if (persistEnabled) {
        requestPersist();
    }
    return true;
}

void AutomationStore::stopTimer(AutomationRecord *automation) {
    if (automation == nullptr) {
        return;
    }
    automation->timer.counting = false;
    automation->timer.timeLeft = 0;
}

bool AutomationStore::startTimer(AutomationRecord *automation, uint32_t secondsOrZero) {
    if (automation == nullptr || !automation->active || !automation->timer.use) {
        return false;
    }
    uint32_t seconds = secondsOrZero;
    if (seconds == 0) {
        seconds = automation->timer.defaultTime;
    }
    if (seconds == 0) {
        return false;
    }
    automation->timer.timeLeft = seconds;
    automation->timer.counting = true;
    return true;
}

void AutomationStore::restartTimer(AutomationRecord *automation, uint32_t secondsOrZero) {
    stopTimer(automation);
    startTimer(automation, secondsOrZero);
}

void AutomationStore::appendConditionJson(PsramJsonBuffer &json, const AutomationCondition *condition) {
    if (condition == nullptr) {
        json += "null";
        return;
    }
    json += "{\"kind\":\"";
    json += condition->kind == AutomationConditionComparison ? "comparison" : "container";
    json += "\",\"not\":";
    json += condition->notFlag ? "true" : "false";
    if (condition->kind == AutomationConditionComparison) {
        json += ",\"ieee\":\"";
        appendJsonEscaped(json, condition->ieeeText, IEEE_TEXT_MAX);
        json += "\",\"channel\":";
        json += String((unsigned)condition->channel);
        if (condition->param != nullptr && condition->param[0] != '\0') {
            json += ",\"param\":\"";
            appendJsonEscaped(json, condition->param, AUTOMATION_PARAM_KEY_MAX);
            json += "\"";
        }
        if (condition->hasCluster) {
            json += ",\"cluster\":";
            json += String((unsigned)condition->cluster);
        }
        if (condition->hasAttrId) {
            json += ",\"attrId\":";
            json += String((unsigned)condition->attrId);
        }
        json += ",\"cmp\":\"";
        json += compareOpToText(condition->cmp);
        json += "\",\"value\":\"";
        appendJsonEscaped(json, condition->value, AUTOMATION_VALUE_MAX);
        json += "\"}";
        return;
    }
    json += ",\"op\":\"";
    json += containerOpToText(condition->containerOp);
    json += "\",\"children\":[";
    bool first = true;
    for (const AutomationCondition *child = condition->children; child != nullptr; child = child->nextSibling) {
        if (!first) {
            json += ",";
        }
        first = false;
        appendConditionJson(json, child);
    }
    json += "]}";
}

void AutomationStore::appendActionJson(PsramJsonBuffer &json, const AutomationAction *action) {
    if (action == nullptr) {
        return;
    }
    if (action->target == AutomationTargetDevice) {
        json += "{\"target\":\"device\",\"ieee\":\"";
        appendJsonEscaped(json, action->ieeeText, IEEE_TEXT_MAX);
        json += "\",\"channel\":";
        json += String((unsigned)action->channel);
        if (action->param != nullptr && action->param[0] != '\0') {
            json += ",\"param\":\"";
            appendJsonEscaped(json, action->param, AUTOMATION_PARAM_KEY_MAX);
            json += "\"";
        }
        if (action->hasDeviceCustomCommand) {
            json += ",\"command\":\"";
            appendJsonEscaped(
                json,
                action->deviceCustomName,
                kDeviceCustomCommandNameMaxChars
            );
            json += "\"";
            if (action->customValue != nullptr) {
                json += ",\"value\":\"";
                appendJsonEscaped(json, action->customValue, AUTOMATION_VALUE_MAX);
                json += "\"";
            }
        } else if (action->hasCustomCommand) {
            json += ",\"cluster\":";
            json += String((unsigned)action->customCluster);
            json += ",\"command\":";
            json += String((unsigned)action->customCommand);
            json += ",\"value\":\"";
            appendJsonEscaped(
                json,
                action->customValue != nullptr ? action->customValue : "",
                AUTOMATION_VALUE_MAX
            );
            json += "\"";
        }
        json += ",\"payload\":\"";
        appendJsonEscaped(json, action->payload, AUTOMATION_VALUE_MAX);
        json += "\"}";
        return;
    }
    if (action->target == AutomationTargetEmail) {
        json += "{\"target\":\"e-mail\",\"receivers\":\"";
        appendJsonEscaped(json, action->emailReceivers, AUTOMATION_EMAIL_RECEIVERS_MAX);
        json += "\",\"theme\":\"";
        appendJsonEscaped(json, action->emailTheme, AUTOMATION_EMAIL_THEME_MAX);
        json += "\",\"message\":\"";
        appendJsonEscaped(json, action->emailMessage, AUTOMATION_EMAIL_MESSAGE_MAX);
        json += "\",\"parameters\":[";
        bool firstParam = true;
        for (const AutomationEmailParam *emailParam = action->emailParams; emailParam != nullptr;
             emailParam = emailParam->next) {
            if (!firstParam) {
                json += ",";
            }
            firstParam = false;
            json += "{\"ieee\":\"";
            appendJsonEscaped(json, emailParam->ieeeText, IEEE_TEXT_MAX);
            json += "\",\"channel\":";
            json += String((unsigned)emailParam->channel);
            if (emailParam->param != nullptr && emailParam->param[0] != '\0') {
                json += ",\"param\":\"";
                appendJsonEscaped(json, emailParam->param, AUTOMATION_PARAM_KEY_MAX);
                json += "\"";
            }
            if (emailParam->hasCluster) {
                json += ",\"cluster\":";
                json += String((unsigned)emailParam->cluster);
            }
            if (emailParam->hasAttrId) {
                json += ",\"attrId\":";
                json += String((unsigned)emailParam->attrId);
            }
            json += ",\"title\":\"";
            appendJsonEscaped(json, emailParam->title, AUTOMATION_EMAIL_PARAM_TITLE_MAX);
            json += "\"}";
        }
        json += "]";
        json += ",\"cameraAttaches\":[";
        bool firstAttach = true;
        for (const AutomationEmailCameraAttach *attach = action->emailCameraAttaches;
             attach != nullptr;
             attach = attach->next) {
            if (!firstAttach) {
                json += ",";
            }
            firstAttach = false;
            json += "{\"cameraId\":\"";
            appendJsonEscaped(
                json,
                attach->cameraId != nullptr ? attach->cameraId : "",
                CAMERA_ID_BUF
            );
            json += "\",\"channel\":";
            json += String((unsigned)(attach->channel == 2 ? 2 : 1));
            json += "}";
        }
        json += "]}";
        return;
    }
    json += "{\"target\":\"automation\",\"name\":\"";
    appendJsonEscaped(json, action->automationName, AUTOMATION_NAME_MAX);
    json += "\",\"op\":\"";
    json += automationOpToText(action->automationOp);
    json += "\"";
    if (action->hasStartTime) {
        json += ",\"time\":";
        json += String((unsigned long)action->startTime);
    }
    json += "}";
}

void AutomationStore::appendAutomationFull(PsramJsonBuffer &json, const AutomationRecord *automation, bool includeRuntime) {
    if (automation == nullptr) {
        return;
    }
    json += "{\"name\":\"";
    appendJsonEscaped(json, automation->name, AUTOMATION_NAME_MAX);
    json += "\",\"title\":\"";
    appendJsonEscaped(json, automation->title, AUTOMATION_TITLE_MAX);
    json += "\",\"group\":\"";
    appendJsonEscaped(json, automation->group != nullptr ? automation->group : "", AUTOMATION_GROUP_MAX);
    json += "\",\"active\":";
    json += automation->active ? "true" : "false";
    json += ",\"useCondition\":";
    json += automation->useCondition ? "true" : "false";
    json += ",\"useTimeChange\":";
    json += automation->useTimeChange ? "true" : "false";
    json += ",\"debug\":";
    json += automation->debug ? "true" : "false";
    json += ",\"minTriggerIntervalSec\":";
    json += String((unsigned long)automation->minTriggerIntervalSec);
    json += ",\"timer\":{\"use\":";
    json += automation->timer.use ? "true" : "false";
    json += ",\"autoRestart\":";
    json += automation->timer.autoRestart ? "true" : "false";
    json += ",\"startOnBoot\":";
    json += automation->timer.startOnBoot ? "true" : "false";
    json += ",\"defaultTime\":";
    json += String((unsigned long)automation->timer.defaultTime);
    if (includeRuntime) {
        json += ",\"counting\":";
        json += automation->timer.counting ? "true" : "false";
        json += ",\"timeLeft\":";
        json += String((unsigned long)automation->timer.timeLeft);
    }
    json += "},\"listen\":[";
    bool firstListen = true;
    for (const AutomationListener *listener = automation->listen; listener != nullptr; listener = listener->next) {
        if (!firstListen) {
            json += ",";
        }
        firstListen = false;
        json += "{\"ieee\":\"";
        appendJsonEscaped(json, listener->ieeeText, IEEE_TEXT_MAX);
        json += "\"";
        if (listener->channel > 0) {
            json += ",\"channel\":";
            json += String((unsigned)listener->channel);
        }
        if (listener->param != nullptr && listener->param[0] != '\0') {
            json += ",\"param\":\"";
            appendJsonEscaped(json, listener->param, AUTOMATION_PARAM_KEY_MAX);
            json += "\"";
        }
        if (listener->hasCluster) {
            json += ",\"cluster\":";
            json += String((unsigned)listener->cluster);
        }
        if (listener->hasAttrId) {
            json += ",\"attrId\":";
            json += String((unsigned)listener->attrId);
        }
        json += ",\"eventType\":\"";
        json += listener->eventType == AutomationListenEventAny ? "any" : "change";
        json += "\"";
        json += "}";
    }
    json += "],\"condition\":";
    appendConditionJson(json, automation->condition);
    json += ",\"actions\":[";
    bool firstAction = true;
    for (const AutomationAction *action = automation->actions; action != nullptr; action = action->next) {
        if (!firstAction) {
            json += ",";
        }
        firstAction = false;
        appendActionJson(json, action);
    }
    json += "]}";
}

PsramJsonBuffer AutomationStore::automationFullJson(const AutomationRecord *automation, bool includeRuntime) const {
    PsramJsonBuffer json;
    appendAutomationFull(json, automation, includeRuntime);
    return json;
}

PsramJsonBuffer AutomationStore::listFullJson() const {
    PsramJsonBuffer json;
    json += "[";
    bool first = true;
    for (const AutomationRecord *automation = head; automation != nullptr; automation = automation->next) {
        if (!first) {
            json += ",";
        }
        first = false;
        appendAutomationFull(json, automation, false);
    }
    json += "]";
    return json;
}

PsramJsonBuffer AutomationStore::listSummaryJson() const {
    PsramJsonBuffer json;
    json += "[";
    bool first = true;
    for (const AutomationRecord *automation = head; automation != nullptr; automation = automation->next) {
        if (!first) {
            json += ",";
        }
        first = false;
        json += "{\"name\":\"";
        appendJsonEscaped(json, automation->name, AUTOMATION_NAME_MAX);
        json += "\",\"title\":\"";
        appendJsonEscaped(json, automation->title, AUTOMATION_TITLE_MAX);
        json += "\",\"group\":\"";
        appendJsonEscaped(json, automation->group != nullptr ? automation->group : "", AUTOMATION_GROUP_MAX);
        json += "\",\"active\":";
        json += automation->active ? "true" : "false";
        json += ",\"minTriggerIntervalSec\":";
        json += String((unsigned long)automation->minTriggerIntervalSec);
        json += ",\"timer\":{\"use\":";
        json += automation->timer.use ? "true" : "false";
        json += ",\"startOnBoot\":";
        json += automation->timer.startOnBoot ? "true" : "false";
        json += ",\"defaultTime\":";
        json += String((unsigned long)automation->timer.defaultTime);
        json += ",\"counting\":";
        json += automation->timer.counting ? "true" : "false";
        json += ",\"timeLeft\":";
        json += String((unsigned long)automation->timer.timeLeft);
        json += "}";
        if (automation->lastActivationMs > 1700000000UL) {
            const time_t stamp = (time_t)automation->lastActivationMs;
            struct tm timeInfo;
            char stampText[32];
            stampText[0] = '\0';
            if (localtime_r(&stamp, &timeInfo) != nullptr) {
                snprintf(
                    stampText,
                    sizeof(stampText),
                    "%04d-%02d-%02d %02d:%02d:%02d",
                    timeInfo.tm_year + 1900,
                    timeInfo.tm_mon + 1,
                    timeInfo.tm_mday,
                    timeInfo.tm_hour,
                    timeInfo.tm_min,
                    timeInfo.tm_sec
                );
            }
            if (stampText[0] != '\0') {
                json += ",\"lastActivation\":\"";
                appendJsonEscaped(json, stampText, sizeof(stampText));
                json += "\"";
            } else {
                json += ",\"lastActivation\":null";
            }
        } else {
            json += ",\"lastActivation\":null";
        }
        json += "}";
    }
    json += "]";
    return json;
}

#include "AutomationEngine.h"
#include "DeviceCustomCommand.h"
#include "AutomationParam.h"
#include "DeviceTopicMap.h"
#include "CameraStore.h"
#include "EmailSender.h"
#include "Logger.h"
#include "ZigbeeSpiProxy.h"
#if defined(BOARD_ROLE_HOST)
#include "ActionCommandQueue.h"
extern ActionCommandQueue actionCommandQueue;
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace {
constexpr unsigned long AUTOMATION_START_ON_BOOT_DELAY_MS = 20000UL;
}

AutomationEngine::AutomationEngine()
    : store(nullptr),
      spiProxy(nullptr),
      topicMap(nullptr),
      deviceCommand(nullptr),
      emailSender(nullptr),
      cameraStore(nullptr),
      lastTickMs(0),
      lastTimeChangeMinuteKey(-1),
      actionDepth(0),
      bootStartApplied(false) {
}

void AutomationEngine::begin(
    AutomationStore *automationStore,
    ZigbeeSpiProxy *proxy,
    DeviceTopicMap *map,
    DeviceCommandFn commandFn,
    EmailSender *sender,
    CameraStore *cameras
) {
    store = automationStore;
    spiProxy = proxy;
    topicMap = map;
    deviceCommand = commandFn;
    emailSender = sender;
    cameraStore = cameras;
    lastTickMs = millis();
    bootStartApplied = false;
}

void AutomationEngine::applyStartOnBootTimers() {
    if (store == nullptr || bootStartApplied) {
        return;
    }
    if (millis() < AUTOMATION_START_ON_BOOT_DELAY_MS) {
        return;
    }
    bootStartApplied = true;
    for (AutomationRecord *automation = store->first(); automation != nullptr; automation = automation->next) {
        if (!automation->active || !automation->timer.use || !automation->timer.startOnBoot) {
            continue;
        }
        if (automation->timer.counting || automation->timer.defaultTime == 0) {
            continue;
        }
        store->startTimer(automation, 0);
        LOGGER.info(
            String("Automation timer start-on-boot: ")
            + (automation->name != nullptr ? automation->name : "?")
        );
    }
}

uint16_t AutomationEngine::parseClusterFromState(const char *state) {
    if (state == nullptr) {
        return 0;
    }
    const char *clusterMark = strstr(state, "cl=0x");
    if (clusterMark == nullptr) {
        clusterMark = strstr(state, "cl=");
        if (clusterMark == nullptr) {
            return 0;
        }
        clusterMark += 3;
        return (uint16_t)strtoul(clusterMark, nullptr, 0);
    }
    clusterMark += 5;
    return (uint16_t)strtoul(clusterMark, nullptr, 16);
}

bool AutomationEngine::compareValues(AutomationCompareOp op, const char *left, const char *right) {
    if (left == nullptr) {
        left = "";
    }
    if (right == nullptr) {
        right = "";
    }
    double leftNumber = 0;
    double rightNumber = 0;
    // Parse embedded numbers so legacy "BATTERY 66" / "66%" still compare with GREATER/LESS.
    const bool bothNumeric =
        automationParseNumericVal(left, leftNumber) && automationParseNumericVal(right, rightNumber);
    const bool bothTimeOfDay =
        AutomationStore::isTimeOfDayValue(left) && AutomationStore::isTimeOfDayValue(right);
    switch (op) {
        case AutomationCmpEqual:
            return strcmp(left, right) == 0;
        case AutomationCmpGreater:
            // HH:MM must win over numeric parse ("17:13" would otherwise become 17).
            if (bothTimeOfDay) {
                return strcmp(left, right) > 0;
            }
            if (bothNumeric) {
                return leftNumber > rightNumber;
            }
            return false;
        case AutomationCmpLess:
            if (bothTimeOfDay) {
                return strcmp(left, right) < 0;
            }
            if (bothNumeric) {
                return leftNumber < rightNumber;
            }
            return false;
        case AutomationCmpContains:
            return strstr(left, right) != nullptr;
        case AutomationCmpStarts:
            return strncmp(left, right, strlen(right)) == 0;
        case AutomationCmpEnds: {
            const size_t leftLength = strlen(left);
            const size_t rightLength = strlen(right);
            if (rightLength > leftLength) {
                return false;
            }
            return strcmp(left + (leftLength - rightLength), right) == 0;
        }
        default:
            return false;
    }
}

bool AutomationEngine::resolveStatus(
    const char *ieeeText,
    uint8_t channel,
    bool hasCluster,
    uint16_t cluster,
    const char *param,
    char *out,
    size_t outLen
) const {
    if (out == nullptr || outLen == 0 || spiProxy == nullptr || topicMap == nullptr || ieeeText == nullptr) {
        return false;
    }
    out[0] = '\0';
    uint8_t ieee[8];
    if (!topicMap->parseIeee(ieeeText, ieee)) {
        return false;
    }
    if (!spiProxy->copyEndpointStateForParam(ieee, channel, param, out, outLen)) {
        return false;
    }
    // Reportable values are already selected by cluster/attr; converted text has no cl=.
    if (hasCluster && !automationParamIsReportable(param)) {
        const uint16_t parsedCluster = parseClusterFromState(out);
        if (parsedCluster != 0 && parsedCluster != cluster) {
            out[0] = '\0';
            return false;
        }
    }
    return out[0] != '\0';
}

bool AutomationEngine::formatCurrentTimeOfDay(char *out, size_t outLen) const {
    if (out == nullptr || outLen < 6) {
        return false;
    }
    const time_t wallClock = time(nullptr);
    if (wallClock < 1700000000) {
        out[0] = '\0';
        return false;
    }
    struct tm timeInfo;
    if (localtime_r(&wallClock, &timeInfo) == nullptr) {
        out[0] = '\0';
        return false;
    }
    snprintf(out, outLen, "%02d:%02d", timeInfo.tm_hour, timeInfo.tm_min);
    return true;
}

bool AutomationEngine::formatCurrentDayOfWeek(char *out, size_t outLen) const {
    if (out == nullptr || outLen < 2) {
        return false;
    }
    const time_t wallClock = time(nullptr);
    if (wallClock < 1700000000) {
        out[0] = '\0';
        return false;
    }
    struct tm timeInfo;
    if (localtime_r(&wallClock, &timeInfo) == nullptr) {
        out[0] = '\0';
        return false;
    }
    // tm_wday: Sunday=0 … Saturday=6 → Monday=1 … Sunday=7
    const int dayOfWeek = timeInfo.tm_wday == 0 ? 7 : timeInfo.tm_wday;
    snprintf(out, outLen, "%d", dayOfWeek);
    return true;
}

bool AutomationEngine::evaluateComparison(
    const AutomationCondition *condition,
    const AutomationRecord *automation
) const {
    if (condition == nullptr) {
        return false;
    }
    char statusText[SPI_DEVICE_MESSAGE_MAX];
    statusText[0] = '\0';
    char compareText[SPI_DEVICE_MESSAGE_MAX];
    compareText[0] = '\0';
    const char *rightValue = condition->value;
    bool resolved = false;
    if (AutomationStore::isCurrentTimeIeee(condition->ieeeText)) {
        const bool scheduleCmp = condition->cmp == AutomationCmpEqual
            || condition->cmp == AutomationCmpGreater
            || condition->cmp == AutomationCmpLess;
        const bool dayOfWeek = condition->param != nullptr
            && strcmp(condition->param, AUTOMATION_PARAM_DAY_OF_WEEK) == 0;
        if (scheduleCmp && dayOfWeek && AutomationStore::isDayOfWeekValue(condition->value)
            && formatCurrentDayOfWeek(statusText, sizeof(statusText))) {
            resolved = true;
        } else if (scheduleCmp && AutomationStore::isScheduleTimeParam(condition->param)
            && !dayOfWeek
            && AutomationStore::normalizeTimeOfDayValue(
                condition->value,
                compareText,
                sizeof(compareText)
            )
            && formatCurrentTimeOfDay(statusText, sizeof(statusText))) {
            rightValue = compareText;
            resolved = true;
        }
    } else if (resolveStatus(
            condition->ieeeText,
            condition->channel,
            condition->hasCluster,
            condition->cluster,
            condition->param,
            statusText,
            sizeof(statusText)
        )) {
        resolved = true;
    }
    bool result = false;
    if (resolved && automationParamIsCustom(condition->param)) {
        double liveVal = 0;
        double compareVal = 0;
        const bool bothNumeric =
            automationParseNumericVal(statusText, liveVal)
            && automationParseNumericVal(rightValue, compareVal);
        if (bothNumeric
            && (condition->cmp == AutomationCmpGreater
                || condition->cmp == AutomationCmpLess
                || condition->cmp == AutomationCmpEqual)) {
            char liveNumber[32];
            char compareNumber[32];
            snprintf(liveNumber, sizeof(liveNumber), "%.6g", liveVal);
            snprintf(compareNumber, sizeof(compareNumber), "%.6g", compareVal);
            result = compareValues(condition->cmp, liveNumber, compareNumber);
        } else {
            // EQUAL (and string ops) against interpreted text such as DRY/LEAK/ON.
            result = compareValues(condition->cmp, statusText, rightValue);
        }
    } else if (resolved) {
        result = compareValues(condition->cmp, statusText, rightValue);
    }
    if (automation != nullptr && automation->debug) {
        LOGGER.info(
            String("Automation debug ")
            + (automation->name != nullptr ? automation->name : "?")
            + " compare "
            + (condition->ieeeText != nullptr ? condition->ieeeText : "?")
            + " ch"
            + String((unsigned)condition->channel)
            + (condition->param != nullptr ? String(" param=") + condition->param : String(""))
            + " live="
            + (resolved ? statusText : "(unresolved)")
            + " "
            + AutomationStore::compareOpToText(condition->cmp)
            + " "
            + (rightValue != nullptr ? rightValue : "")
            + " -> "
            + (result ? "true" : "false")
        );
    }
    return result;
}

bool AutomationEngine::evaluateCondition(
    const AutomationCondition *condition,
    const AutomationRecord *automation
) const {
    if (condition == nullptr) {
        return true;
    }
    bool result = false;
    if (condition->kind == AutomationConditionComparison) {
        result = evaluateComparison(condition, automation);
    } else {
        int trueCount = 0;
        int childCount = 0;
        for (const AutomationCondition *child = condition->children; child != nullptr; child = child->nextSibling) {
            childCount++;
            if (evaluateCondition(child, automation)) {
                trueCount++;
            }
        }
        switch (condition->containerOp) {
            case AutomationContainerOr:
                result = trueCount > 0;
                break;
            case AutomationContainerXor:
                result = trueCount == 1;
                break;
            case AutomationContainerAnd:
            default:
                result = childCount > 0 && trueCount == childCount;
                if (childCount == 0) {
                    result = true;
                }
                break;
        }
        if (automation != nullptr && automation->debug) {
            LOGGER.info(
                String("Automation debug ")
                + (automation->name != nullptr ? automation->name : "?")
                + " container trueCount="
                + String(trueCount)
                + "/"
                + String(childCount)
                + " -> "
                + (result ? "true" : "false")
            );
        }
    }
    if (condition->notFlag) {
        result = !result;
    }
    return result;
}

void AutomationEngine::runAction(const AutomationAction *action) {
    if (action == nullptr) {
        return;
    }
#if defined(BOARD_ROLE_HOST)
    const uint8_t enqueueDepth = actionDepth < 255 ? (uint8_t)(actionDepth + 1) : 255;
    if (!actionCommandQueue.enqueueAction(store, action, enqueueDepth)) {
        // Overflow or OOM: drop silently per action-command-queue spec.
    }
#else
    applyAction(action);
#endif
}

void AutomationEngine::applyQueuedAction(const AutomationAction *action, uint8_t depth) {
    const uint8_t previousDepth = actionDepth;
    actionDepth = depth;
    applyAction(action);
    actionDepth = previousDepth;
}

void AutomationEngine::applyAction(const AutomationAction *action) {
    if (action == nullptr || store == nullptr) {
        return;
    }
    if (action->target == AutomationTargetEmail) {
        if (emailSender == nullptr) {
            LOGGER.warning("Email action ignored: sender unavailable");
            return;
        }
        String body;
        if (action->emailMessage != nullptr && action->emailMessage[0] != '\0') {
            body += action->emailMessage;
            body += '\n';
        }
        for (const AutomationEmailParam *emailParam = action->emailParams; emailParam != nullptr;
             emailParam = emailParam->next) {
            const char *title = emailParam->title != nullptr ? emailParam->title : "";
            char liveValue[AUTOMATION_VALUE_MAX];
            liveValue[0] = '\0';
            resolveStatus(
                emailParam->ieeeText,
                emailParam->channel,
                emailParam->hasCluster,
                emailParam->cluster,
                emailParam->param,
                liveValue,
                sizeof(liveValue)
            );
            body += title;
            body += ": ";
            body += liveValue;
            body += '\n';
        }
        EmailSender::JpegPart jpegParts[AUTOMATION_EMAIL_CAMERA_ATTACHES_MAX];
        memset(jpegParts, 0, sizeof(jpegParts));
        int jpegCount = 0;
        for (const AutomationEmailCameraAttach *attach = action->emailCameraAttaches;
             attach != nullptr && jpegCount < AUTOMATION_EMAIL_CAMERA_ATTACHES_MAX;
             attach = attach->next) {
            if (cameraStore == nullptr || attach->cameraId == nullptr || attach->cameraId[0] == '\0') {
                LOGGER.warning("Email camera attach skipped: camera not configured");
                continue;
            }
            size_t jpegSize = 0;
            uint8_t *jpegAttachment = cameraStore->fetchSnapshotJpeg(
                attach->cameraId,
                attach->channel == 2 ? 2 : 1,
                &jpegSize
            );
            if (jpegAttachment == nullptr) {
                LOGGER.warning(
                    String("Email camera attach skipped: snapshot fetch failed for ")
                    + attach->cameraId
                );
                continue;
            }
            jpegParts[jpegCount].data = jpegAttachment;
            jpegParts[jpegCount].size = jpegSize;
            jpegCount++;
        }
        if (!emailSender->enqueue(
                action->emailReceivers != nullptr ? action->emailReceivers : "",
                action->emailTheme != nullptr ? action->emailTheme : "",
                body.c_str(),
                jpegCount > 0 ? jpegParts : nullptr,
                jpegCount
            )) {
            for (int index = 0; index < jpegCount; index++) {
                free(jpegParts[index].data);
                jpegParts[index].data = nullptr;
            }
        }
        return;
    }
    if (action->target == AutomationTargetDevice) {
        if (deviceCommand == nullptr || action->ieeeText == nullptr) {
            return;
        }
        if (action->hasDeviceCustomCommand) {
            if (topicMap == nullptr || action->deviceCustomName == nullptr) {
                return;
            }
            uint8_t ieee[8];
            if (!topicMap->parseIeee(action->ieeeText, ieee)) {
                return;
            }
            const DeviceTopicEntry *entry = topicMap->findByIeee(ieee);
            if (entry == nullptr || !entry->used) {
                return;
            }
            const DeviceCustomCommandDef *command = deviceCustomCommandFindByName(
                entry->customCommands,
                entry->customCommandCount,
                action->deviceCustomName
            );
            if (command == nullptr) {
                return;
            }
            char customPayload[AUTOMATION_VALUE_MAX];
            const uint8_t invocationChannel =
                action->channel > 0 && action->channel <= 240 ? (uint8_t)action->channel : 0;
            const uint8_t commandEndpoint = deviceCustomCommandResolveEndpoint(
                command,
                invocationChannel,
                entry->channelCount
            );
            if (!deviceCustomCommandBuildPayloadForTransport(
                    entry->transport,
                    deviceUsesZigbeeMqttProtocol(entry),
                    command,
                    action->customValue,
                    customPayload,
                    sizeof(customPayload),
                    commandEndpoint
                )) {
                return;
            }
            // Custom-command body owns ep; pass resolved endpoint for topic/SPI routing.
            deviceCommand(action->ieeeText, customPayload, (int)commandEndpoint);
            return;
        }
        if (action->hasCustomCommand) {
            char customPayload[AUTOMATION_VALUE_MAX];
            if (!automationBuildCustomPayload(
                    action->customCluster,
                    action->customCommand,
                    action->customValue,
                    customPayload,
                    sizeof(customPayload)
                )) {
                return;
            }
            deviceCommand(action->ieeeText, customPayload, (int)action->channel);
            return;
        }
        if (action->payload == nullptr) {
            return;
        }
        deviceCommand(action->ieeeText, action->payload, (int)action->channel);
        return;
    }
    AutomationRecord *target = store->findByName(action->automationName);
    if (target == nullptr) {
        LOGGER.warning("Automation action target missing");
        return;
    }
    switch (action->automationOp) {
        case AutomationOpEnable:
            store->setActive(target->name, true, nullptr);
            break;
        case AutomationOpDisable:
            store->setActive(target->name, false, nullptr);
            break;
        case AutomationOpStopTimer:
            if (!target->timer.use) {
                return;
            }
            store->stopTimer(target);
            break;
        case AutomationOpStartTimer:
            if (!target->active || !target->timer.use) {
                return;
            }
            store->startTimer(target, action->hasStartTime ? action->startTime : 0);
            break;
        case AutomationOpRestartTimer:
            if (!target->active || !target->timer.use) {
                return;
            }
            store->restartTimer(target, action->hasStartTime ? action->startTime : 0);
            break;
        case AutomationOpRun:
            if (!target->active) {
                return;
            }
            runActions(target);
            break;
        default:
            break;
    }
}

void AutomationEngine::runActions(AutomationRecord *automation) {
    if (automation == nullptr || !automation->active || actionDepth >= 4) {
        return;
    }
    actionDepth++;
#if defined(BOARD_ROLE_HOST)
    const uint8_t enqueueDepth = actionDepth;
    for (const AutomationAction *action = automation->actions; action != nullptr; action = action->next) {
        if (!actionCommandQueue.enqueueAction(store, action, enqueueDepth)) {
            // Overflow or OOM: drop silently per action-command-queue spec.
        }
    }
#else
    for (const AutomationAction *action = automation->actions; action != nullptr; action = action->next) {
        applyAction(action);
    }
#endif
    const time_t wallClock = time(nullptr);
    automation->lastActivationMs = (wallClock > 1700000000) ? (unsigned long)wallClock : 0UL;
    actionDepth--;
}

bool AutomationEngine::isMinTriggerIntervalBlocking(const AutomationRecord *automation) const {
    if (automation == nullptr || automation->minTriggerIntervalSec == 0) {
        return false;
    }
    if (automation->lastActivationMs <= 1700000000UL) {
        return false;
    }
    const time_t now = time(nullptr);
    if (now <= 1700000000) {
        return false;
    }
    const unsigned long elapsed = (unsigned long)now - automation->lastActivationMs;
    return elapsed < (unsigned long)automation->minTriggerIntervalSec;
}

void AutomationEngine::evaluateAndMaybeRun(AutomationRecord *automation, bool requireConditionRisingEdge) {
    if (automation == nullptr || !automation->active || store == nullptr) {
        return;
    }
    if (isMinTriggerIntervalBlocking(automation)) {
        return;
    }
    if (!automation->useCondition) {
        if (automation->debug) {
            LOGGER.info(
                String("Automation debug ")
                + (automation->name != nullptr ? automation->name : "?")
                + " useCondition=false -> true"
            );
        }
        LOGGER.info(
            String("Automation ran")
            + (automation->timer.use
                ? String(" (timer)")
                : (automation->useTimeChange ? String(" (time)") : String("")))
            + ": "
            + (automation->name != nullptr ? automation->name : "?")
        );
        automation->lastConditionTrue = true;
        runActions(automation);
        return;
    }
    const bool hasCompleteCondition = AutomationStore::conditionIsComplete(automation->condition);
    if (!automation->timer.use && !automation->useTimeChange && !hasCompleteCondition) {
        return;
    }
    // Timer with no complete condition tree: treat conditions as TRUE (timer-only automations).
    if (automation->timer.use && !hasCompleteCondition) {
        if (automation->debug) {
            LOGGER.info(
                String("Automation debug ")
                + (automation->name != nullptr ? automation->name : "?")
                + " empty condition on timer -> true"
            );
        }
        LOGGER.info(String("Automation ran (timer): ") + (automation->name != nullptr ? automation->name : "?"));
        automation->lastConditionTrue = true;
        runActions(automation);
        return;
    }
    const bool conditionTrue = evaluateCondition(automation->condition, automation);
    const bool risingEdge = conditionTrue && !automation->lastConditionTrue;
    automation->lastConditionTrue = conditionTrue;
    if (!conditionTrue) {
        return;
    }
    // Status path: require false→true unless a matching listen entry used eventType=any
    // (then re-fire while the condition stays true). Timer ticks pass false here.
    if (requireConditionRisingEdge && !risingEdge) {
        return;
    }
    LOGGER.info(
        String("Automation ran")
        + (automation->useTimeChange ? String(" (time)") : String(""))
        + ": "
        + (automation->name != nullptr ? automation->name : "?")
    );
    runActions(automation);
}

void AutomationEngine::evaluateTimeChangeTriggers() {
    if (store == nullptr) {
        return;
    }
    const time_t wallClock = time(nullptr);
    if (wallClock < 1700000000) {
        return;
    }
    struct tm timeInfo;
    if (localtime_r(&wallClock, &timeInfo) == nullptr) {
        return;
    }
    const int minuteKey = timeInfo.tm_yday * 1440 + timeInfo.tm_hour * 60 + timeInfo.tm_min;
    if (lastTimeChangeMinuteKey < 0) {
        lastTimeChangeMinuteKey = minuteKey;
        return;
    }
    if (minuteKey == lastTimeChangeMinuteKey) {
        return;
    }
    lastTimeChangeMinuteKey = minuteKey;
    for (AutomationRecord *automation = store->first(); automation != nullptr; automation = automation->next) {
        if (!automation->active || !automation->useTimeChange) {
            continue;
        }
        evaluateAndMaybeRun(automation, false);
    }
}

bool AutomationEngine::listenerMatchesEvent(
    const AutomationListener *listener,
    uint8_t endpoint,
    uint16_t clusterOr0,
    const char *newState
) {
    if (listener == nullptr) {
        return false;
    }
    if (listener->channel > 0 && listener->channel != endpoint) {
        return false;
    }
    uint16_t effectiveCluster = clusterOr0;
    if (effectiveCluster == 0) {
        effectiveCluster = automationInferClusterFromInterpretedState(newState);
    }
    uint16_t reportableCluster = 0;
    uint16_t reportableAttr = 0;
    if (automationParamParseReportable(listener->param, &reportableCluster, &reportableAttr)) {
        if (effectiveCluster == 0
            || !automationClusterIdMatches(reportableCluster, effectiveCluster)) {
            return false;
        }
        uint16_t attrFromState = automationParseAttrIdFromState(newState);
        if (attrFromState == 0) {
            attrFromState = automationInferAttrIdFromInterpretedState(newState);
        }
        if (attrFromState != 0 && !automationAttrIdMatches(reportableAttr, attrFromState)) {
            return false;
        }
        return true;
    }
    if (listener->hasCluster && effectiveCluster != 0
        && !automationClusterIdMatches(listener->cluster, effectiveCluster)) {
        return false;
    }
    if (listener->hasCluster && effectiveCluster == 0) {
        return false;
    }
    if (listener->hasAttrId) {
        uint16_t attrFromState = automationParseAttrIdFromState(newState);
        if (attrFromState == 0) {
            attrFromState = automationInferAttrIdFromInterpretedState(newState);
        }
        if (attrFromState != 0 && !automationAttrIdMatches(listener->attrId, attrFromState)) {
            return false;
        }
        if (attrFromState == 0
            && listener->param != nullptr
            && !automationStateMatchesParam(listener->param, effectiveCluster, newState)) {
            return false;
        }
    } else if (listener->param != nullptr && listener->param[0] != '\0'
        && !automationParamIsCustom(listener->param)) {
        if (!automationStateMatchesParam(listener->param, effectiveCluster, newState)) {
            return false;
        }
    }
    return true;
}

void AutomationEngine::evaluateMatching(
    const char *ieeeText,
    uint8_t endpoint,
    uint16_t clusterOr0,
    bool fromTimer,
    AutomationRecord *only
) {
    if (store == nullptr) {
        return;
    }
    for (AutomationRecord *automation = store->first(); automation != nullptr; automation = automation->next) {
        if (only != nullptr && automation != only) {
            continue;
        }
        if (!automation->active) {
            continue;
        }
        if (fromTimer) {
            evaluateAndMaybeRun(automation);
            continue;
        }
        bool matched = false;
        for (const AutomationListener *listener = automation->listen; listener != nullptr; listener = listener->next) {
            if (listener->ieeeText == nullptr || ieeeText == nullptr) {
                continue;
            }
            if (strcasecmp(listener->ieeeText, ieeeText) != 0) {
                continue;
            }
            if (!listenerMatchesEvent(listener, endpoint, clusterOr0, nullptr)) {
                continue;
            }
            matched = true;
            break;
        }
        if (matched) {
            evaluateAndMaybeRun(automation, true);
        }
    }
}

void AutomationEngine::onStatusChanged(
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t clusterOr0,
    const char *newState,
    bool valueChanged
) {
    if (topicMap == nullptr || ieee == nullptr || store == nullptr) {
        return;
    }
    const String ieeeText = topicMap->formatIeee(ieee);
    for (AutomationRecord *automation = store->first(); automation != nullptr; automation = automation->next) {
        if (!automation->active) {
            continue;
        }
        bool matched = false;
        bool admittedByAnyEvent = false;
        for (const AutomationListener *listener = automation->listen; listener != nullptr; listener = listener->next) {
            if (listener->ieeeText == nullptr) {
                continue;
            }
            if (strcasecmp(listener->ieeeText, ieeeText.c_str()) != 0) {
                continue;
            }
            if (!listenerMatchesEvent(listener, endpoint, clusterOr0, newState)) {
                continue;
            }
            if (listener->eventType == AutomationListenEventChange && !valueChanged) {
                continue;
            }
            matched = true;
            if (listener->eventType == AutomationListenEventAny) {
                admittedByAnyEvent = true;
            }
            if (automation->debug) {
                LOGGER.info(
                    String("Automation debug ")
                    + (automation->name != nullptr ? automation->name : "?")
                    + " trigger match "
                    + ieeeText
                    + " ep"
                    + String((unsigned)endpoint)
                    + " cluster="
                    + String((unsigned)clusterOr0)
                    + (listener->param != nullptr ? String(" param=") + listener->param : String(""))
                    + " eventType="
                    + (listener->eventType == AutomationListenEventAny ? "any" : "change")
                );
            }
            // Keep scanning so a later eventType=any can admit re-fire while true.
        }
        if (matched) {
            // Rising-edge required only when no matching any-event listener admitted this report.
            evaluateAndMaybeRun(automation, !admittedByAnyEvent);
        }
    }
}

void AutomationEngine::tick() {
    if (store == nullptr) {
        return;
    }
    applyStartOnBootTimers();
    const unsigned long now = millis();
    if (lastTickMs == 0) {
        lastTickMs = now;
        return;
    }
    if ((long)(now - lastTickMs) < 1000L) {
        return;
    }
    uint32_t elapsedSeconds = (uint32_t)((now - lastTickMs) / 1000UL);
    if (elapsedSeconds == 0) {
        return;
    }
    lastTickMs += elapsedSeconds * 1000UL;
    for (AutomationRecord *automation = store->first(); automation != nullptr; automation = automation->next) {
        if (!automation->active || !automation->timer.use || !automation->timer.counting) {
            continue;
        }
        if (automation->timer.timeLeft > elapsedSeconds) {
            automation->timer.timeLeft -= elapsedSeconds;
            continue;
        }
        automation->timer.timeLeft = 0;
        automation->timer.counting = false;
        evaluateAndMaybeRun(automation);
        if (automation->active && automation->timer.autoRestart && automation->timer.defaultTime > 0) {
            automation->timer.timeLeft = automation->timer.defaultTime;
            automation->timer.counting = true;
        }
    }
    evaluateTimeChangeTriggers();
}

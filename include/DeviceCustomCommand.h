#pragma once

#include "GlobalSettings.h"
#include "JsonField.h"

#include <Arduino.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

constexpr uint8_t kDeviceCustomCommandMaxCount = 8;
constexpr size_t kDeviceCustomCommandNameMaxChars = 20;
constexpr size_t kDeviceCustomCommandNameMaxLen = kDeviceCustomCommandNameMaxChars + 1;
constexpr size_t kDeviceCustomCommandValueMaxChars = 15;
constexpr size_t kDeviceCustomCommandValueMaxLen = kDeviceCustomCommandValueMaxChars + 1;

enum DeviceCustomCommandParamType : uint8_t {
    DeviceCustomCommandParamNone = 0,
    DeviceCustomCommandParamInt = 1,
    DeviceCustomCommandParamBool = 2,
    DeviceCustomCommandParamFloat = 3,
    DeviceCustomCommandParamString = 4
};

struct __attribute__((packed)) DeviceCustomCommandDef {
    uint8_t hasParam;
    uint8_t paramType;
    uint8_t zigbeeConfigured;
    uint8_t commandId;
    uint8_t endpoint; // ZCL ep 0…240; missing/invalid on load defaults to 1
    uint16_t cluster;
    uint32_t constValue;
    char name[kDeviceCustomCommandNameMaxLen];
};

inline bool deviceCustomCommandDeviceIsMultichannel(uint8_t channelCount) {
    return channelCount >= 2 && channelCount <= DEVICE_CHANNEL_COUNT_MAX;
}

// Stored command ep is authoritative. Invocation channel overwrites only on
// multichannel devices (automation / Devices … menu channel pick).
inline uint8_t deviceCustomCommandResolveEndpoint(
    const DeviceCustomCommandDef *command,
    uint8_t invocationChannel,
    uint8_t deviceChannelCount
) {
    uint8_t stored = 1;
    if (command != nullptr && command->endpoint <= 240) {
        stored = command->endpoint;
    }
    if (deviceCustomCommandDeviceIsMultichannel(deviceChannelCount)
        && invocationChannel >= 1
        && invocationChannel <= 240) {
        return invocationChannel;
    }
    return stored;
}

inline DeviceCustomCommandParamType deviceCustomCommandParamTypeFromText(const char *text) {
    if (text == nullptr || text[0] == '\0') {
        return DeviceCustomCommandParamNone;
    }
    if (strcasecmp(text, "int") == 0) {
        return DeviceCustomCommandParamInt;
    }
    if (strcasecmp(text, "bool") == 0) {
        return DeviceCustomCommandParamBool;
    }
    if (strcasecmp(text, "float") == 0) {
        return DeviceCustomCommandParamFloat;
    }
    if (strcasecmp(text, "string") == 0) {
        return DeviceCustomCommandParamString;
    }
    return DeviceCustomCommandParamNone;
}

inline const char *deviceCustomCommandParamTypeJsonId(DeviceCustomCommandParamType type) {
    switch (type) {
        case DeviceCustomCommandParamInt:
            return "int";
        case DeviceCustomCommandParamBool:
            return "bool";
        case DeviceCustomCommandParamFloat:
            return "float";
        case DeviceCustomCommandParamString:
            return "string";
        default:
            return "";
    }
}

inline void deviceCustomCommandCopyName(char *destination, const char *source) {
    if (destination == nullptr) {
        return;
    }
    destination[0] = '\0';
    if (source == nullptr) {
        return;
    }
    size_t copyLen = 0;
    while (source[copyLen] != '\0' && copyLen < kDeviceCustomCommandNameMaxChars) {
        destination[copyLen] = source[copyLen];
        copyLen++;
    }
    destination[copyLen] = '\0';
}

inline void deviceCustomCommandClear(
    DeviceCustomCommandDef **commands,
    uint8_t *commandCount
) {
    if (commands != nullptr) {
        free(*commands);
        *commands = nullptr;
    }
    if (commandCount != nullptr) {
        *commandCount = 0;
    }
}

inline bool deviceCustomCommandCopy(
    DeviceCustomCommandDef **destinationCommands,
    uint8_t *destinationCount,
    const DeviceCustomCommandDef *sourceCommands,
    uint8_t sourceCount
) {
    if (destinationCommands == nullptr || destinationCount == nullptr) {
        return false;
    }
    deviceCustomCommandClear(destinationCommands, destinationCount);
    if (sourceCount == 0 || sourceCommands == nullptr) {
        return true;
    }
    if (sourceCount > kDeviceCustomCommandMaxCount) {
        sourceCount = kDeviceCustomCommandMaxCount;
    }
    DeviceCustomCommandDef *copy = (DeviceCustomCommandDef *)malloc(
        (size_t)sourceCount * sizeof(DeviceCustomCommandDef)
    );
    if (copy == nullptr) {
        return false;
    }
    memcpy(copy, sourceCommands, (size_t)sourceCount * sizeof(DeviceCustomCommandDef));
    *destinationCommands = copy;
    *destinationCount = sourceCount;
    return true;
}

inline const DeviceCustomCommandDef *deviceCustomCommandFindByName(
    const DeviceCustomCommandDef *commands,
    uint8_t commandCount,
    const char *name
) {
    if (commands == nullptr || name == nullptr || name[0] == '\0') {
        return nullptr;
    }
    for (uint8_t index = 0; index < commandCount; index++) {
        if (strcmp(commands[index].name, name) == 0) {
            return &commands[index];
        }
    }
    return nullptr;
}

inline bool deviceCustomCommandNameValid(const char *name) {
    if (name == nullptr || name[0] == '\0') {
        return false;
    }
    size_t length = 0;
    while (name[length] != '\0') {
        length++;
        if (length > kDeviceCustomCommandNameMaxChars) {
            return false;
        }
    }
    return true;
}

inline bool deviceCustomCommandZigbeePathComplete(const DeviceCustomCommandDef *command) {
    if (command == nullptr || command->zigbeeConfigured == 0) {
        return false;
    }
    if (command->hasParam) {
        const DeviceCustomCommandParamType type =
            (DeviceCustomCommandParamType)command->paramType;
        return type == DeviceCustomCommandParamInt || type == DeviceCustomCommandParamBool;
    }
    return command->paramType == DeviceCustomCommandParamNone;
}

inline bool deviceCustomCommandDefsValid(
    const DeviceCustomCommandDef *commands,
    uint8_t commandCount
) {
    if (commandCount > kDeviceCustomCommandMaxCount) {
        return false;
    }
    if (commandCount == 0) {
        return true;
    }
    if (commands == nullptr) {
        return false;
    }
    for (uint8_t index = 0; index < commandCount; index++) {
        if (!deviceCustomCommandNameValid(commands[index].name)) {
            return false;
        }
        for (uint8_t prior = 0; prior < index; prior++) {
            if (strcmp(commands[prior].name, commands[index].name) == 0) {
                return false;
            }
        }
        if (commands[index].hasParam) {
            const DeviceCustomCommandParamType type =
                (DeviceCustomCommandParamType)commands[index].paramType;
            if (type != DeviceCustomCommandParamInt
                && type != DeviceCustomCommandParamBool
                && type != DeviceCustomCommandParamFloat
                && type != DeviceCustomCommandParamString) {
                return false;
            }
        } else if (commands[index].paramType != DeviceCustomCommandParamNone) {
            return false;
        }
        if (commands[index].zigbeeConfigured != 0
            && !deviceCustomCommandZigbeePathComplete(&commands[index])) {
            return false;
        }
    }
    return true;
}

inline bool deviceCustomCommandDefsValidForPath(
    const DeviceCustomCommandDef *commands,
    uint8_t commandCount,
    bool zigbeePath
) {
    if (!deviceCustomCommandDefsValid(commands, commandCount)) {
        return false;
    }
    if (!zigbeePath || commandCount == 0) {
        return true;
    }
    if (commands == nullptr) {
        return false;
    }
    for (uint8_t index = 0; index < commandCount; index++) {
        if (!deviceCustomCommandZigbeePathComplete(&commands[index])) {
            return false;
        }
    }
    return true;
}

inline bool deviceCustomCommandPathIsZigbee(uint8_t transport, uint8_t zigbeeProtocol) {
    if (clampDeviceTransport(transport) != DeviceTransportMqtt) {
        return true;
    }
    return zigbeeProtocol != 0;
}

inline const char *deviceCustomCommandFindJsonObjectEnd(const char *objectStart) {
    if (objectStart == nullptr || *objectStart != '{') {
        return nullptr;
    }
    int depth = 0;
    bool inString = false;
    bool escape = false;
    for (const char *cursor = objectStart; *cursor != '\0'; cursor++) {
        const char character = *cursor;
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
        if (character == '{' || character == '[') {
            depth++;
            continue;
        }
        if (character == '}' || character == ']') {
            depth--;
            if (depth == 0 && character == '}') {
                return cursor;
            }
        }
    }
    return nullptr;
}

inline uint8_t deviceCustomCommandParseJson(
    const char *json,
    DeviceCustomCommandDef *outCommands,
    uint8_t maxCount,
    bool *outValid
) {
    if (outValid != nullptr) {
        *outValid = true;
    }
    if (json == nullptr || outCommands == nullptr || maxCount == 0) {
        return 0;
    }
    uint8_t count = 0;
    const char *cursor = json;
    while (cursor != nullptr && *cursor != '\0') {
        const char *objectStart = strchr(cursor, '{');
        if (objectStart == nullptr) {
            break;
        }
        const char *objectEnd = deviceCustomCommandFindJsonObjectEnd(objectStart);
        if (objectEnd == nullptr) {
            if (outValid != nullptr) {
                *outValid = false;
            }
            return 0;
        }
        if (count >= maxCount) {
            if (outValid != nullptr) {
                *outValid = false;
            }
            return 0;
        }
        String object = String(objectStart).substring(0, (unsigned int)(objectEnd - objectStart + 1));
        String nameText;
        String typeText;
        bool hasParam = false;
        int clusterValue = 0;
        int commandValue = 0;
        int constValue = 0;
        int endpointValue = 1;
        extractJsonString(object.c_str(), "name", nameText);
        extractJsonBool(object.c_str(), "hasParam", hasParam);
        extractJsonString(object.c_str(), "paramType", typeText);
        const bool haveCluster = extractJsonInt(object.c_str(), "cluster", clusterValue);
        bool haveCommand = extractJsonInt(object.c_str(), "command", commandValue);
        if (!haveCommand) {
            haveCommand = extractJsonInt(object.c_str(), "cmd", commandValue);
        }
        bool haveEndpoint = extractJsonInt(object.c_str(), "ep", endpointValue);
        if (!haveEndpoint) {
            haveEndpoint = extractJsonInt(object.c_str(), "endpoint", endpointValue);
        }
        extractJsonInt(object.c_str(), "constValue", constValue);
        nameText.trim();
        DeviceCustomCommandDef &command = outCommands[count];
        memset(&command, 0, sizeof(command));
        deviceCustomCommandCopyName(command.name, nameText.c_str());
        command.hasParam = hasParam ? 1 : 0;
        if (command.hasParam) {
            command.paramType = (uint8_t)deviceCustomCommandParamTypeFromText(typeText.c_str());
            if (command.paramType == DeviceCustomCommandParamNone) {
                if (outValid != nullptr) {
                    *outValid = false;
                }
                return 0;
            }
        } else {
            command.paramType = DeviceCustomCommandParamNone;
        }
        if (haveCluster && clusterValue >= 0 && clusterValue <= 0xFFFF) {
            command.cluster = (uint16_t)clusterValue;
        }
        if (haveCommand && commandValue >= 0 && commandValue <= 0xFF) {
            command.commandId = (uint8_t)commandValue;
        }
        if (!haveEndpoint || endpointValue < 0 || endpointValue > 240) {
            command.endpoint = 1;
        } else {
            command.endpoint = (uint8_t)endpointValue;
        }
        if (constValue < 0) {
            constValue = 0;
        }
        command.constValue = (uint32_t)constValue;
        command.zigbeeConfigured = (haveCluster && haveCommand) ? 1 : 0;
        count++;
        cursor = objectEnd + 1;
    }
    if (!deviceCustomCommandDefsValid(outCommands, count)) {
        if (outValid != nullptr) {
            *outValid = false;
        }
        return 0;
    }
    return count;
}

inline bool deviceCustomCommandAssignFromJson(
    DeviceCustomCommandDef **commands,
    uint8_t *commandCount,
    const char *json,
    bool *outValid
) {
    if (commands == nullptr || commandCount == nullptr) {
        return false;
    }
    DeviceCustomCommandDef parsed[kDeviceCustomCommandMaxCount];
    bool valid = true;
    const uint8_t count =
        deviceCustomCommandParseJson(json, parsed, kDeviceCustomCommandMaxCount, &valid);
    if (outValid != nullptr) {
        *outValid = valid;
    }
    if (!valid) {
        deviceCustomCommandClear(commands, commandCount);
        return false;
    }
    return deviceCustomCommandCopy(commands, commandCount, parsed, count);
}

inline String deviceCustomCommandsToJson(
    const DeviceCustomCommandDef *commands,
    uint8_t commandCount
) {
    String json = "[";
    if (commands == nullptr) {
        commandCount = 0;
    }
    for (uint8_t index = 0; index < commandCount; index++) {
        if (index > 0) {
            json += ",";
        }
        json += "{\"name\":\"";
        appendJsonEscaped(json, commands[index].name, kDeviceCustomCommandNameMaxChars);
        json += "\",\"hasParam\":";
        json += commands[index].hasParam ? "true" : "false";
        if (commands[index].hasParam) {
            json += ",\"paramType\":\"";
            json += deviceCustomCommandParamTypeJsonId(
                (DeviceCustomCommandParamType)commands[index].paramType
            );
            json += "\"";
        }
        if (commands[index].zigbeeConfigured != 0 || commands[index].cluster != 0) {
            json += ",\"cluster\":";
            json += String((unsigned)commands[index].cluster);
            json += ",\"command\":";
            json += String((unsigned)commands[index].commandId);
            json += ",\"ep\":";
            json += String(
                (unsigned)(commands[index].endpoint <= 240
                    ? commands[index].endpoint
                    : 1)
            );
            if (!commands[index].hasParam) {
                json += ",\"constValue\":";
                json += String((unsigned long)commands[index].constValue);
            }
        }
        json += "}";
    }
    json += "]";
    return json;
}

inline bool deviceCustomCommandEncodeValue(
    DeviceCustomCommandParamType type,
    const char *valueText,
    char *out,
    size_t outLen
) {
    if (out == nullptr || outLen < 2) {
        return false;
    }
    out[0] = '\0';
    if (type == DeviceCustomCommandParamNone) {
        return true;
    }
    if (valueText == nullptr) {
        return false;
    }
    String trimmed = String(valueText);
    trimmed.trim();
    if (trimmed.length() == 0) {
        return false;
    }
    switch (type) {
        case DeviceCustomCommandParamInt: {
            char *end = nullptr;
            long value = strtol(trimmed.c_str(), &end, 10);
            if (end == trimmed.c_str() || (end != nullptr && *end != '\0')) {
                return false;
            }
            snprintf(out, outLen, "%ld", value);
            return true;
        }
        case DeviceCustomCommandParamBool: {
            if (trimmed.equalsIgnoreCase("ON") || trimmed.equalsIgnoreCase("true")
                || trimmed == "1") {
                snprintf(out, outLen, "ON");
                return true;
            }
            if (trimmed.equalsIgnoreCase("OFF") || trimmed.equalsIgnoreCase("false")
                || trimmed == "0") {
                snprintf(out, outLen, "OFF");
                return true;
            }
            return false;
        }
        case DeviceCustomCommandParamFloat: {
            char *end = nullptr;
            double value = strtod(trimmed.c_str(), &end);
            if (end == trimmed.c_str() || (end != nullptr && *end != '\0')) {
                return false;
            }
            snprintf(out, outLen, "%.2f", value);
            return true;
        }
        case DeviceCustomCommandParamString: {
            if (trimmed.length() > kDeviceCustomCommandValueMaxChars) {
                return false;
            }
            snprintf(out, outLen, "%s", trimmed.c_str());
            return true;
        }
        default:
            return false;
    }
}

inline bool deviceCustomCommandBuildMqttPayload(
    const char *commandName,
    bool hasParam,
    DeviceCustomCommandParamType paramType,
    const char *valueText,
    char *out,
    size_t outLen
) {
    if (out == nullptr || outLen < 4 || !deviceCustomCommandNameValid(commandName)) {
        return false;
    }
    if (!hasParam) {
        snprintf(out, outLen, "%s", commandName);
        return true;
    }
    char encoded[kDeviceCustomCommandValueMaxLen + 8];
    if (!deviceCustomCommandEncodeValue(paramType, valueText, encoded, sizeof(encoded))) {
        return false;
    }
    snprintf(out, outLen, "%s=%s", commandName, encoded);
    return true;
}

inline bool deviceCustomCommandResolveCommandValue(
    const DeviceCustomCommandDef *command,
    const char *valueText,
    uint32_t *outValue,
    bool *outHasValue
) {
    if (command == nullptr || outValue == nullptr || outHasValue == nullptr) {
        return false;
    }
    *outHasValue = false;
    *outValue = 0;
    // ONLY hasParam decides whether a ZCL val is sent.
    // false → no val= (constValue is not placed on the wire).
    // true → runtime parameter supplies val (including 0 for bool OFF / int 0).
    if (!command->hasParam) {
        return true;
    }
    const DeviceCustomCommandParamType paramType =
        (DeviceCustomCommandParamType)command->paramType;
    if (valueText == nullptr) {
        return false;
    }
    String trimmed = String(valueText);
    trimmed.trim();
    if (trimmed.length() == 0) {
        return false;
    }
    if (paramType == DeviceCustomCommandParamInt) {
        char *end = nullptr;
        long parsed = strtol(trimmed.c_str(), &end, 0);
        if (end == trimmed.c_str() || (end != nullptr && *end != '\0') || parsed < 0) {
            return false;
        }
        *outValue = (uint32_t)parsed;
        *outHasValue = true;
        return true;
    }
    if (paramType == DeviceCustomCommandParamBool) {
        if (trimmed.equalsIgnoreCase("ON") || trimmed.equalsIgnoreCase("true")
            || trimmed == "1") {
            *outValue = 1;
            *outHasValue = true;
            return true;
        }
        if (trimmed.equalsIgnoreCase("OFF") || trimmed.equalsIgnoreCase("false")
            || trimmed == "0") {
            *outValue = 0;
            *outHasValue = true;
            return true;
        }
        return false;
    }
    return false;
}

inline bool deviceCustomCommandBuildZclCommandBody(
    const DeviceCustomCommandDef *command,
    const char *valueText,
    uint8_t endpoint,
    char *out,
    size_t outLen
) {
    if (out == nullptr || outLen < 20 || !deviceCustomCommandZigbeePathComplete(command)) {
        return false;
    }
    uint32_t commandValue = 0;
    bool hasValue = false;
    if (!deviceCustomCommandResolveCommandValue(command, valueText, &commandValue, &hasValue)) {
        return false;
    }
    uint8_t usableEndpoint = endpoint;
    if (usableEndpoint > 240) {
        usableEndpoint = command->endpoint <= 240 ? command->endpoint : 1;
    }
    if (hasValue) {
        snprintf(
            out,
            outLen,
            "cl=0x%04X,cmd=0x%02X,val=%lu,ep=%u",
            (unsigned)command->cluster,
            (unsigned)command->commandId,
            (unsigned long)commandValue,
            (unsigned)usableEndpoint
        );
    } else {
        snprintf(
            out,
            outLen,
            "cl=0x%04X,cmd=0x%02X,ep=%u",
            (unsigned)command->cluster,
            (unsigned)command->commandId,
            (unsigned)usableEndpoint
        );
    }
    return true;
}

inline bool deviceCustomCommandBuildPayloadForTransport(
    uint8_t transport,
    bool zigbeeMqttProtocol,
    const DeviceCustomCommandDef *command,
    const char *valueText,
    char *out,
    size_t outLen,
    uint8_t endpoint = 0
) {
    if (command == nullptr) {
        return false;
    }
    const bool hasParam = command->hasParam != 0;
    const DeviceCustomCommandParamType paramType =
        (DeviceCustomCommandParamType)command->paramType;
    if (clampDeviceTransport(transport) == DeviceTransportMqtt && !zigbeeMqttProtocol) {
        return deviceCustomCommandBuildMqttPayload(
            command->name,
            hasParam,
            paramType,
            valueText,
            out,
            outLen
        );
    }
    return deviceCustomCommandBuildZclCommandBody(
        command,
        valueText,
        endpoint,
        out,
        outLen
    );
}

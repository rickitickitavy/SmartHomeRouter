#pragma once

#include <stdio.h>
#include <string.h>

// VFS mount point for the "spiffs"-labeled LittleFS partition (host + slave IDF).
#ifndef HOST_FS_MOUNT_POINT
#define HOST_FS_MOUNT_POINT "/littlefs"
#endif
#ifndef HOST_FS_PARTITION_LABEL
#define HOST_FS_PARTITION_LABEL "spiffs"
#endif

// Map Arduino-style "/foo.json" to HOST_FS_MOUNT_POINT "/foo.json".
inline bool fsResolveMountPath(const char *path, char *out, size_t outLen) {
    if (path == nullptr || out == nullptr || outLen == 0) {
        return false;
    }
    const size_t mountLen = strlen(HOST_FS_MOUNT_POINT);
    if (strncmp(path, HOST_FS_MOUNT_POINT, mountLen) == 0
        && (path[mountLen] == '\0' || path[mountLen] == '/')) {
        if (strlen(path) + 1 > outLen) {
            return false;
        }
        memcpy(out, path, strlen(path) + 1);
        return true;
    }
    if (path[0] == '/') {
        if (mountLen + strlen(path) + 1 > outLen) {
            return false;
        }
        snprintf(out, outLen, "%s%s", HOST_FS_MOUNT_POINT, path);
        return true;
    }
    if (mountLen + 1 + strlen(path) + 1 > outLen) {
        return false;
    }
    snprintf(out, outLen, "%s/%s", HOST_FS_MOUNT_POINT, path);
    return true;
}

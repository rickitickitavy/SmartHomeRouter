#pragma once

#if defined(BOARD_ROLE_HOST)

#include "idf_compat/FsMount.h"

#include <stdbool.h>

// Mount the data partition (label "spiffs") as LittleFS at HOST_FS_MOUNT_POINT.
// Returns true when mount succeeds (format-on-fail once, same as Arduino begin(true)).
bool hostFsMount(void);

// Write then read back a small probe file under the store root.
bool hostFsProbeRoundTrip(void);

// Alias used by host call sites (same as fsResolveMountPath).
inline bool hostFsResolvePath(const char *path, char *out, size_t outLen) {
    return fsResolveMountPath(path, out, outLen);
}

#endif

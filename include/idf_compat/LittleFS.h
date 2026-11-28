#pragma once

#include "FS.h"
#include "FsMount.h"

#include "esp_littlefs.h"

#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

class LittleFSFS : public FS {
public:
    using FS::remove;

    bool begin(bool /*formatOnFail*/ = false) {
        return true;
    }

    void end() {}

    File open(const char *path, const char *mode = "r") override {
        char resolved[192];
        if (path == nullptr || mode == nullptr
            || !fsResolveMountPath(path, resolved, sizeof(resolved))) {
            return File();
        }
        struct stat info = {};
        if (stat(resolved, &info) == 0 && S_ISDIR(info.st_mode)) {
            DIR *directory = opendir(resolved);
            if (directory == nullptr) {
                return File();
            }
            return File(directory, path, resolved);
        }
        FILE *handle = fopen(resolved, mode);
        return File(handle, path, false);
    }

    bool exists(const char *path) override {
        char resolved[192];
        if (path == nullptr || !fsResolveMountPath(path, resolved, sizeof(resolved))) {
            return false;
        }
        struct stat info = {};
        return stat(resolved, &info) == 0;
    }

    bool remove(const char *path) override {
        char resolved[192];
        if (path == nullptr || !fsResolveMountPath(path, resolved, sizeof(resolved))) {
            return false;
        }
        return unlink(resolved) == 0 || errno == ENOENT;
    }

    bool mkdir(const char *path) override {
        char resolved[192];
        if (path == nullptr || !fsResolveMountPath(path, resolved, sizeof(resolved))) {
            return false;
        }
        if (::mkdir(resolved, 0777) == 0) {
            return true;
        }
        return errno == EEXIST;
    }

    bool rename(const char *pathFrom, const char *pathTo) override {
        char resolvedFrom[192];
        char resolvedTo[192];
        if (pathFrom == nullptr || pathTo == nullptr
            || !fsResolveMountPath(pathFrom, resolvedFrom, sizeof(resolvedFrom))
            || !fsResolveMountPath(pathTo, resolvedTo, sizeof(resolvedTo))) {
            return false;
        }
        return ::rename(resolvedFrom, resolvedTo) == 0;
    }

    size_t totalBytes() {
        size_t total = 0;
        size_t used = 0;
        if (esp_littlefs_info(HOST_FS_PARTITION_LABEL, &total, &used) != ESP_OK) {
            return 0;
        }
        return total;
    }

    size_t usedBytes() {
        size_t total = 0;
        size_t used = 0;
        if (esp_littlefs_info(HOST_FS_PARTITION_LABEL, &total, &used) != ESP_OK) {
            return 0;
        }
        return used;
    }
};

static LittleFSFS LittleFS;

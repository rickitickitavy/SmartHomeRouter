#include "HostFs.h"

#if defined(BOARD_ROLE_HOST)

#include "esp_log.h"
#include "esp_littlefs.h"
#include "esp_partition.h"

#include <stdio.h>
#include <string.h>

static const char *kLogTag = "host_fs";
static const char *kPartitionLabel = "spiffs";
static const char *kProbeRelPath = "/idf_fs_probe.txt";
static const char *kProbePayload = "idf-fs-ok";

bool hostFsMount(void) {
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA,
        ESP_PARTITION_SUBTYPE_DATA_SPIFFS,
        kPartitionLabel
    );
    if (part == nullptr) {
        ESP_LOGE(
            kLogTag,
            "No data partition label=%s (flash custom host_* CSV + partition table)",
            kPartitionLabel
        );
        return false;
    }
    ESP_LOGI(
        kLogTag,
        "Found FS partition label=%s offset=0x%lx size=0x%lx",
        part->label,
        (unsigned long)part->address,
        (unsigned long)part->size
    );

    esp_vfs_littlefs_conf_t conf = {};
    conf.base_path = HOST_FS_MOUNT_POINT;
    conf.partition_label = kPartitionLabel;
    conf.format_if_mount_failed = true;
    conf.dont_mount = false;

    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(
            kLogTag,
            "LittleFS mount at %s failed: %s",
            HOST_FS_MOUNT_POINT,
            esp_err_to_name(err)
        );
        return false;
    }

    size_t totalBytes = 0;
    size_t usedBytes = 0;
    err = esp_littlefs_info(kPartitionLabel, &totalBytes, &usedBytes);
    if (err == ESP_OK) {
        ESP_LOGI(
            kLogTag,
            "LittleFS mounted path=%s label=%s used=%u total=%u",
            HOST_FS_MOUNT_POINT,
            kPartitionLabel,
            (unsigned)usedBytes,
            (unsigned)totalBytes
        );
    } else {
        ESP_LOGI(
            kLogTag,
            "LittleFS mounted path=%s label=%s",
            HOST_FS_MOUNT_POINT,
            kPartitionLabel
        );
    }
    return true;
}

bool hostFsProbeRoundTrip(void) {
    char probePath[96];
    if (!hostFsResolvePath(kProbeRelPath, probePath, sizeof(probePath))) {
        ESP_LOGE(kLogTag, "Probe path resolve failed");
        return false;
    }

    FILE *outFile = fopen(probePath, "w");
    if (outFile == nullptr) {
        ESP_LOGE(kLogTag, "Probe write open failed for %s", probePath);
        return false;
    }
    const int written = fputs(kProbePayload, outFile);
    fclose(outFile);
    if (written < 0) {
        ESP_LOGE(kLogTag, "Probe write failed for %s", probePath);
        return false;
    }

    FILE *inFile = fopen(probePath, "r");
    if (inFile == nullptr) {
        ESP_LOGE(kLogTag, "Probe read open failed for %s", probePath);
        return false;
    }
    char buffer[32];
    const char *line = fgets(buffer, sizeof(buffer), inFile);
    fclose(inFile);
    if (line == nullptr || strcmp(buffer, kProbePayload) != 0) {
        ESP_LOGE(kLogTag, "Probe round-trip mismatch for %s", probePath);
        return false;
    }

    ESP_LOGI(kLogTag, "Store-root probe round-trip ok (%s)", probePath);
    return true;
}

#endif

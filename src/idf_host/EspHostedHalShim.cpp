#include "esp32-hal-hosted.h"

#if defined(BOARD_ROLE_HOST) && defined(BOARD_HOST_P4)

#include "esp_hosted.h"
#include "esp_hosted_ota.h"
#include "esp_log.h"

static const char *kLogTag = "hosted_hal";
static bool s_hostedReady = false;

void hostEspHostedMarkInitialized(bool ready) {
    s_hostedReady = ready;
}

bool hostedIsInitialized(void) {
    return s_hostedReady;
}

bool hostedHasUpdate(void) {
    if (!s_hostedReady) {
        return false;
    }
    // Refresh cached version via RPC; FirmwareOta only uses this as a side-effect probe.
    esp_hosted_coprocessor_fwver_t ver = {};
    return esp_hosted_get_coprocessor_fwversion(&ver) == 0;
}

void hostedGetSlaveVersion(uint32_t *major, uint32_t *minor, uint32_t *patch) {
    if (major != nullptr) {
        *major = 0;
    }
    if (minor != nullptr) {
        *minor = 0;
    }
    if (patch != nullptr) {
        *patch = 0;
    }
    if (!s_hostedReady) {
        return;
    }
    esp_hosted_coprocessor_fwver_t ver = {};
    if (esp_hosted_get_coprocessor_fwversion(&ver) != 0) {
        return;
    }
    if (major != nullptr) {
        *major = ver.major1;
    }
    if (minor != nullptr) {
        *minor = ver.minor1;
    }
    if (patch != nullptr) {
        *patch = ver.patch1;
    }
}

bool hostedBeginUpdate(void) {
    if (!s_hostedReady) {
        ESP_LOGE(kLogTag, "ESP-Hosted is not initialized");
        return false;
    }
    const esp_err_t err = esp_hosted_slave_ota_begin();
    if (err != ESP_OK) {
        ESP_LOGE(kLogTag, "hostedBeginUpdate: %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

bool hostedWriteUpdate(uint8_t *buf, uint32_t len) {
    if (!s_hostedReady) {
        return false;
    }
    const esp_err_t err = esp_hosted_slave_ota_write(buf, len);
    if (err != ESP_OK) {
        ESP_LOGE(kLogTag, "hostedWriteUpdate: %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

bool hostedEndUpdate(void) {
    if (!s_hostedReady) {
        return false;
    }
    const esp_err_t err = esp_hosted_slave_ota_end();
    if (err != ESP_OK) {
        ESP_LOGE(kLogTag, "hostedEndUpdate: %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

bool hostedActivateUpdate(void) {
    if (!s_hostedReady) {
        return false;
    }
    const esp_err_t err = esp_hosted_slave_ota_activate();
    if (err != ESP_OK) {
        ESP_LOGW(kLogTag, "hostedActivateUpdate: %s", esp_err_to_name(err));
    }
    // Arduino HAL treats activate failure as non-fatal on older C6 images.
    return true;
}

#else

void hostEspHostedMarkInitialized(bool /*ready*/) {}
bool hostedIsInitialized(void) {
    return false;
}
bool hostedHasUpdate(void) {
    return false;
}
void hostedGetSlaveVersion(uint32_t *major, uint32_t *minor, uint32_t *patch) {
    if (major) {
        *major = 0;
    }
    if (minor) {
        *minor = 0;
    }
    if (patch) {
        *patch = 0;
    }
}
bool hostedBeginUpdate(void) {
    return false;
}
bool hostedWriteUpdate(uint8_t * /*buf*/, uint32_t /*len*/) {
    return false;
}
bool hostedEndUpdate(void) {
    return false;
}
bool hostedActivateUpdate(void) {
    return false;
}

#endif

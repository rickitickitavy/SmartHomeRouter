#pragma once

#include "Arduino.h"
#include "WiFiClient.h"

#include "esp_crt_bundle.h"
#include "esp_http_client.h"

#include <stdlib.h>
#include <string.h>

enum followRedirects_t {
    HTTPC_DISABLE_FOLLOW_REDIRECTS = 0,
    HTTPC_STRICT_FOLLOW_REDIRECTS = 1,
    HTTPC_FORCE_FOLLOW_REDIRECTS = 2
};

#ifndef HTTP_CODE_OK
#define HTTP_CODE_OK 200
#endif

// Minimal Arduino-HTTPClient surface used by OnvifClient / CameraStore.
class HTTPClient {
public:
    HTTPClient() = default;
    ~HTTPClient() {
        end();
    }

    void setReuse(bool) {}
    void setTimeout(uint32_t ms) {
        timeoutMs = ms;
    }
    void setFollowRedirects(followRedirects_t follow) {
        followRedirects = follow;
    }

    void setAuthorization(const char *user, const char *pass) {
        authUser = user != nullptr ? user : "";
        authPass = pass != nullptr ? pass : "";
    }

    void collectHeaders(const char *keys[], size_t count) {
        collectCount = 0;
        if (keys == nullptr) {
            return;
        }
        for (size_t i = 0; i < count && collectCount < kCollectMax; i++) {
            if (keys[i] == nullptr) {
                continue;
            }
            collectNames[collectCount] = keys[i];
            collectValues[collectCount] = "";
            collectCount++;
        }
    }

    String header(const char *name) {
        if (name == nullptr) {
            return String();
        }
        for (size_t i = 0; i < collectCount; i++) {
            if (strcasecmp(collectNames[i], name) == 0) {
                return collectValues[i];
            }
        }
        return String();
    }

    void addHeader(const char *name, const String &value) {
        addHeader(name, value.c_str());
    }

    void addHeader(const char *name, const char *value) {
        if (name == nullptr || value == nullptr || headerCount >= kHeaderMax) {
            return;
        }
        headers[headerCount].name = name;
        headers[headerCount].value = value;
        headerCount++;
    }

    bool begin(const String &url) {
        return begin(url.c_str());
    }

    bool begin(const char *url) {
        endClientOnly();
        if (url == nullptr || url[0] == '\0') {
            return false;
        }
        requestUrl = url;
        headerCount = 0;
        bodyStore = "";
        responseSize = -1;
        lastStatus = 0;
        for (size_t i = 0; i < collectCount; i++) {
            collectValues[i] = "";
        }
        return true;
    }

    int GET() {
        return perform(HTTP_METHOD_GET, nullptr);
    }

    int POST(const String &body) {
        return POST(body.c_str());
    }

    int POST(const char *body) {
        return perform(HTTP_METHOD_POST, body);
    }

    int getSize() {
        return responseSize;
    }

    bool connected() {
        // After perform(), body is buffered; stay "connected" until the stream is drained.
        return streamOpen && streamPos < bodyStore.length();
    }

    String getString() {
        return bodyStore;
    }

    WiFiClient *getStreamPtr() {
        if (!streamOpen) {
            return nullptr;
        }
        return &bodyStream;
    }

    void end() {
        endClientOnly();
        streamOpen = false;
        streamPos = 0;
        bodyStream.bind(nullptr, nullptr);
        headerCount = 0;
        collectCount = 0;
    }

private:
    // In-memory stream over the completed response body (CameraStore snapshot path).
    class BodyStream : public WiFiClient {
    public:
        void bind(HTTPClient *ownerIn, const String *bodyIn) {
            owner = ownerIn;
            body = bodyIn;
        }

        int available() override {
            if (owner == nullptr || body == nullptr) {
                return 0;
            }
            const size_t len = body->length();
            if (owner->streamPos >= len) {
                return 0;
            }
            return (int)(len - owner->streamPos);
        }

        int read() override {
            if (available() <= 0) {
                return -1;
            }
            const char ch = body->charAt((unsigned int)owner->streamPos);
            owner->streamPos++;
            return (int)(uint8_t)ch;
        }

        size_t readBytes(char *buffer, size_t length) override {
            if (buffer == nullptr || length == 0 || available() <= 0) {
                return 0;
            }
            const size_t have = (size_t)available();
            const size_t take = length < have ? length : have;
            memcpy(buffer, body->c_str() + owner->streamPos, take);
            owner->streamPos += take;
            return take;
        }

        bool connected() override {
            return owner != nullptr && owner->connected();
        }

        int peek() override {
            if (available() <= 0) {
                return -1;
            }
            return (int)(uint8_t)body->charAt((unsigned int)owner->streamPos);
        }

        void flush() override {}
        size_t write(uint8_t) override { return 0; }
        size_t write(const uint8_t *, size_t) override { return 0; }

    private:
        HTTPClient *owner = nullptr;
        const String *body = nullptr;
    };
    static constexpr int kHeaderMax = 8;
    static constexpr size_t kCollectMax = 4;
    static constexpr size_t kBodyMax = 96 * 1024;

    struct OutHeader {
        const char *name;
        String value;
    };

    struct CollectCtx {
        HTTPClient *self;
    };

    static esp_err_t httpEvent(esp_http_client_event_t *event) {
        if (event == nullptr || event->user_data == nullptr) {
            return ESP_OK;
        }
        auto *ctx = static_cast<CollectCtx *>(event->user_data);
        HTTPClient *self = ctx->self;
        if (self == nullptr) {
            return ESP_OK;
        }
        if (event->event_id == HTTP_EVENT_ON_HEADER && event->header_key != nullptr) {
            for (size_t i = 0; i < self->collectCount; i++) {
                if (strcasecmp(self->collectNames[i], event->header_key) == 0) {
                    self->collectValues[i] = event->header_value != nullptr ? event->header_value : "";
                }
            }
        }
        if (event->event_id == HTTP_EVENT_ON_DATA && event->data != nullptr && event->data_len > 0) {
            if (self->bodyStore.length() + (size_t)event->data_len <= kBodyMax) {
                self->bodyStore.concat((const char *)event->data, (unsigned int)event->data_len);
            }
        }
        return ESP_OK;
    }

    int perform(esp_http_client_method_t method, const char *body) {
        if (requestUrl.length() == 0) {
            return -1;
        }
        bodyStore = "";
        CollectCtx ctx;
        ctx.self = this;

        esp_http_client_config_t config = {};
        config.url = requestUrl.c_str();
        config.timeout_ms = (int)timeoutMs;
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.event_handler = &HTTPClient::httpEvent;
        config.user_data = &ctx;
        if (followRedirects == HTTPC_DISABLE_FOLLOW_REDIRECTS) {
            config.disable_auto_redirect = true;
            config.max_redirection_count = 0;
        } else {
            config.disable_auto_redirect = false;
            config.max_redirection_count = 10;
        }
        client = esp_http_client_init(&config);
        if (client == nullptr) {
            return -1;
        }
        esp_http_client_set_method(client, method);
        if (authUser.length() > 0) {
            esp_http_client_set_username(client, authUser.c_str());
            esp_http_client_set_password(client, authPass.c_str());
            esp_http_client_set_authtype(client, HTTP_AUTH_TYPE_BASIC);
        }
        for (int i = 0; i < headerCount; i++) {
            esp_http_client_set_header(client, headers[i].name, headers[i].value.c_str());
        }
        if (method == HTTP_METHOD_POST) {
            const char *payload = body != nullptr ? body : "";
            esp_http_client_set_post_field(client, payload, (int)strlen(payload));
        }
        const esp_err_t err = esp_http_client_perform(client);
        if (err != ESP_OK) {
            lastStatus = -1;
            return -1;
        }
        lastStatus = esp_http_client_get_status_code(client);
        responseSize = (int)bodyStore.length();
        streamPos = 0;
        streamOpen = lastStatus > 0;
        bodyStream.bind(this, &bodyStore);
        return lastStatus;
    }

    void endClientOnly() {
        if (client != nullptr) {
            esp_http_client_cleanup(client);
            client = nullptr;
        }
    }

    esp_http_client_handle_t client = nullptr;
    String requestUrl;
    String authUser;
    String authPass;
    String bodyStore;
    BodyStream bodyStream;
    size_t streamPos = 0;
    bool streamOpen = false;
    OutHeader headers[kHeaderMax];
    int headerCount = 0;
    const char *collectNames[kCollectMax] = {};
    String collectValues[kCollectMax];
    size_t collectCount = 0;
    uint32_t timeoutMs = 10000;
    followRedirects_t followRedirects = HTTPC_DISABLE_FOLLOW_REDIRECTS;
    int responseSize = -1;
    int lastStatus = 0;
};

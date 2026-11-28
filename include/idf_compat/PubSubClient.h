#pragma once

// IDF transport shim for the existing MqttClient.cpp algorithm (PubSubClient API).
// Do not change MqttClient call patterns — only the socket/MQTT stack underneath.

#include "Arduino.h"
#include "WiFiClient.h"

#include "mqtt_client.h"

#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

class PubSubClient {
public:
    using Callback = void (*)(char *topic, byte *payload, unsigned int length);

    explicit PubSubClient(WiFiClient & /*wifiClient*/) {}
    PubSubClient() = default;

    ~PubSubClient() {
        disconnect();
        if (handle != nullptr) {
            esp_mqtt_client_destroy(handle);
            handle = nullptr;
        }
    }

    void setServer(const char *host, uint16_t port) {
        if (host == nullptr) {
            host = "127.0.0.1";
        }
        strncpy(serverHost, host, sizeof(serverHost) - 1);
        serverHost[sizeof(serverHost) - 1] = '\0';
        serverPort = port != 0 ? port : 1883;
    }

    void setCallback(Callback cb) {
        callback = cb;
    }

    void setBufferSize(uint16_t size) {
        bufferSize = size > 0 ? size : 256;
    }

    void setSocketTimeout(uint16_t seconds) {
        socketTimeoutSec = seconds > 0 ? seconds : 1;
    }

    bool connect(const char *id, const char *user, const char *pass) {
        disconnect();
        char uri[160];
        snprintf(uri, sizeof(uri), "mqtt://%s:%u", serverHost, (unsigned)serverPort);
        esp_mqtt_client_config_t config = {};
        config.broker.address.uri = uri;
        config.network.disable_auto_reconnect = true;
        config.session.keepalive = 30;
        if (id != nullptr && id[0] != '\0') {
            config.credentials.client_id = id;
        }
        if (user != nullptr && user[0] != '\0') {
            config.credentials.username = user;
            config.credentials.authentication.password = pass != nullptr ? pass : "";
        }
        handle = esp_mqtt_client_init(&config);
        if (handle == nullptr) {
            lastState = -1;
            return false;
        }
        esp_mqtt_client_register_event(handle, MQTT_EVENT_ANY, &PubSubClient::eventThunk, this);
        if (esp_mqtt_client_start(handle) != ESP_OK) {
            esp_mqtt_client_destroy(handle);
            handle = nullptr;
            lastState = -2;
            return false;
        }
        // Wait briefly for CONNECTED (MqttClient connect runs on its own task).
        const uint32_t deadline = millis() + (uint32_t)socketTimeoutSec * 1000u + 2000u;
        while (!isConnectedFlag && millis() < deadline) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (!isConnectedFlag) {
            disconnect();
            lastState = -4;
            return false;
        }
        lastState = 0;
        return true;
    }

    bool connected() {
        return isConnectedFlag && handle != nullptr;
    }

    void disconnect() {
        if (handle != nullptr) {
            esp_mqtt_client_stop(handle);
            esp_mqtt_client_destroy(handle);
            handle = nullptr;
        }
        isConnectedFlag = false;
    }

    int state() {
        return lastState;
    }

    bool subscribe(const char *topic) {
        if (!connected() || topic == nullptr || topic[0] == '\0') {
            return false;
        }
        return esp_mqtt_client_subscribe(handle, topic, 0) >= 0;
    }

    bool unsubscribe(const char *topic) {
        if (!connected() || topic == nullptr || topic[0] == '\0') {
            return false;
        }
        return esp_mqtt_client_unsubscribe(handle, topic) >= 0;
    }

    bool publish(const char *topic, const char *payload, bool retained) {
        if (!connected() || topic == nullptr || topic[0] == '\0') {
            return false;
        }
        const char *data = payload != nullptr ? payload : "";
        return esp_mqtt_client_publish(handle, topic, data, 0, 0, retained ? 1 : 0) >= 0;
    }

    bool publish(const char *topic, const char *payload) {
        return publish(topic, payload, false);
    }

    void loop() {
        // esp_mqtt_client delivers via events; nothing to pump here.
    }

private:
    static void eventThunk(void *handlerArgs, esp_event_base_t, int32_t eventId, void *eventData) {
        auto *self = static_cast<PubSubClient *>(handlerArgs);
        if (self == nullptr) {
            return;
        }
        self->onEvent(eventId, eventData);
    }

    void onEvent(int32_t eventId, void *eventData) {
        esp_mqtt_event_handle_t event = static_cast<esp_mqtt_event_handle_t>(eventData);
        switch (eventId) {
        case MQTT_EVENT_CONNECTED:
            isConnectedFlag = true;
            lastState = 0;
            break;
        case MQTT_EVENT_DISCONNECTED:
            isConnectedFlag = false;
            lastState = -3;
            break;
        case MQTT_EVENT_DATA:
            if (callback != nullptr && event != nullptr && event->topic != nullptr && event->topic_len > 0) {
                const size_t tlen = (size_t)event->topic_len;
                const size_t plen = event->data_len > 0 ? (size_t)event->data_len : 0;
                char *topicCopy = (char *)malloc(tlen + 1);
                byte *payloadCopy = (byte *)malloc(plen + 1);
                if (topicCopy != nullptr && payloadCopy != nullptr) {
                    memcpy(topicCopy, event->topic, tlen);
                    topicCopy[tlen] = '\0';
                    if (plen > 0 && event->data != nullptr) {
                        memcpy(payloadCopy, event->data, plen);
                    }
                    payloadCopy[plen] = '\0';
                    callback(topicCopy, payloadCopy, (unsigned int)plen);
                }
                free(topicCopy);
                free(payloadCopy);
            }
            break;
        default:
            break;
        }
    }

    esp_mqtt_client_handle_t handle = nullptr;
    Callback callback = nullptr;
    char serverHost[96] = "127.0.0.1";
    uint16_t serverPort = 1883;
    uint16_t bufferSize = 1024;
    uint16_t socketTimeoutSec = 15;
    volatile bool isConnectedFlag = false;
    int lastState = -1;
};

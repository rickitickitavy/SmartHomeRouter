# Role selected by ESP-IDF target: C6 = slave, S3/P4 = host.
# Use IDF_TARGET here. REQUIRES is expanded before sdkconfig, so CONFIG_IDF_TARGET_*
# is not available and would wrongly take the host branch (mqtt) on C6.
if(IDF_TARGET STREQUAL "esp32c6")
    set(ROLE_SRCS
        "idf_slave/app_main.cpp"
        "idf_slave/SlaveRuntime.cpp"
        "idf_slave/InterChipHostStub.cpp"
        "SpiProtocol.cpp"
        "Logger.cpp"
        "SettingsManager.cpp"
        "DeviceStore.cpp"
        "DeviceTopicMap.cpp"
        "UserStore.cpp"
        "FoundDeviceList.cpp"
        "InterChipSlave.cpp"
        "ZigbeeCoordinator.cpp"
        "FirmwareOta.cpp"
        "JoinedFirmwareZip.cpp"
        "StatusRgb.cpp"
        "LedcArduinoShim.cpp"
    )
    set(ROLE_REQUIRES
        driver
        joltwallet__littlefs
        nvs_flash
        app_update
        spi_flash
        esp_timer
        mbedtls
        arduino_zigbee
        espressif__esp-zboss-lib
        espressif__esp-zigbee-lib
    )
    idf_component_register(
        SRCS ${ROLE_SRCS}
        INCLUDE_DIRS "../include/idf_compat" "." "../include"
        REQUIRES ${ROLE_REQUIRES}
    )
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        BOARD_ROLE_SLAVE=1
        ZIGBEE_MODE_ZCZR=1
    )
else()
    set(HOST_IDF_SRCS
        "idf_host/app_main.cpp"
        "idf_host/HostCrashForensics.cpp"
        "idf_host/HostSlaveReset.cpp"
        "idf_host/HostFs.cpp"
        "idf_host/HostAuth.cpp"
        "idf_host/HostHttpServer.cpp"
        "idf_host/HostServices.cpp"
        "idf_host/HostProductApi.cpp"
        "idf_host/HostProductCrud.cpp"
        "idf_host/HostDeviceSearch.cpp"
        "idf_host/HostDeviceCommand.cpp"
        "idf_host/SdMmcArduino.cpp"
        "idf_host/HostInterconnectMain.cpp"
        "idf_host/HostMqttProduct.cpp"
        "idf_host/HostSmtp.cpp"
        "idf_host/EmailSenderIdf.cpp"
        "idf_host/HostFullRestore.cpp"
        "idf_host/HostFirmwareUpload.cpp"
        "idf_host/HostWallClock.cpp"
        "idf_host/EspHostedHalShim.cpp"
        "idf_host/InterChipSlaveHostStub.cpp"
        "FirmwareOta.cpp"
        "JoinedFirmwareZip.cpp"
        "SpiProtocol.cpp"
        "InterChipHost.cpp"
        "Logger.cpp"
        "SettingsManager.cpp"
        "DeviceStore.cpp"
        "DeviceTopicMap.cpp"
        "FoundDeviceList.cpp"
        "UserStore.cpp"
        "ConsoleStore.cpp"
        "AutomationStore.cpp"
        "AutomationEngine.cpp"
        "ActionCommandQueue.cpp"
        "SceneStore.cpp"
        "CameraStore.cpp"
        "InterconnectStore.cpp"
        "HistoryStore.cpp"
        "ZigbeeSpiProxy.cpp"
        "MqttClient.cpp"
        "MqttBroker.cpp"
        "RouterInterconnect.cpp"
        "OnvifClient.cpp"
        "StoreZip.cpp"
        "FullBackup.cpp"
        "BackupSecretCrypto.cpp"
        "SdCardStorage.cpp"
        "CpuUsageSampler.cpp"
        "StatusRgb.cpp"
        "LedcArduinoShim.cpp"
    )

    set(HOST_IDF_REQUIRES
        driver
        joltwallet__littlefs
        nvs_flash
        esp_netif
        esp_event
        esp_http_server
        esp_http_client
        mqtt
        app_update
        spi_flash
        esp_partition
        espcoredump
        esp_hw_support
        esp_timer
        mbedtls
        fatfs
        sdmmc
    )

    if(IDF_TARGET STREQUAL "esp32s3")
        list(APPEND HOST_IDF_SRCS "idf_host/HostWifiS3.cpp")
        list(APPEND HOST_IDF_REQUIRES esp_wifi)
    elseif(IDF_TARGET STREQUAL "esp32p4")
        list(APPEND HOST_IDF_SRCS "idf_host/HostWifiP4.cpp")
        list(APPEND HOST_IDF_REQUIRES espressif__esp_wifi_remote espressif__esp_hosted)
    endif()

    idf_component_register(
        SRCS ${HOST_IDF_SRCS}
        INCLUDE_DIRS "../include/idf_compat" "." "../include"
        REQUIRES ${HOST_IDF_REQUIRES}
    )
endif()

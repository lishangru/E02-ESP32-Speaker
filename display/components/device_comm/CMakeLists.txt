idf_component_register(SRCS "device_comm.cpp" "device_state.cpp" "device_protocol.c" "device_mailbox.c"
    INCLUDE_DIRS "include" "../../../shared" REQUIRES esp_driver_uart nvs_flash esp_timer esp_hw_support esp_wifi esp_event esp_netif lwip json esp_http_client)



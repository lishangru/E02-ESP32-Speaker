#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "lvgl_port_bsp.h"
#include "user_app.h"
#include "user_config.h"
#include "device_comm.h"
#include "nvs_flash.h"
#include <stdio.h>

#include "lv_demos.h"
#include "lvgl.h"

static const char *TAG = "board2";

extern "C" void app_main(void) {
    esp_err_t nvs_result = nvs_flash_init();
    if (nvs_result != ESP_OK) ESP_LOGE(TAG, "NVS unavailable; presets cannot be saved: %s", esp_err_to_name(nvs_result));
    user_app_init();
    esp_err_t comm_result = device_comm_init();
    if (comm_result != ESP_OK) ESP_LOGE(TAG, "WiFi link unavailable: %s", esp_err_to_name(comm_result));

    Lvgl_PortInit();

    if (lvgl_lock(0)) {
        user_ui_init();
        lvgl_unlock();
    }
}

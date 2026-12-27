#include "board_i2c.h"
#include "speaker_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static i2c_master_bus_handle_t s_bus;
static StaticSemaphore_t s_mutex_storage;
static SemaphoreHandle_t s_mutex;

esp_err_t board_i2c_init(void)
{
    /* Startup calls are serialized by app_main; the bus outlives its devices. */
    if (s_bus) return ESP_OK;
    if (!s_mutex) s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_storage);
    const i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = SPEAKER_RESERVED_I2C_SDA,
        .scl_io_num = SPEAKER_RESERVED_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&config, &s_bus);
}

i2c_master_bus_handle_t board_i2c_bus(void) { return s_bus; }
bool board_i2c_lock(unsigned timeout_ms)
{
    return s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}
void board_i2c_unlock(void) { xSemaphoreGive(s_mutex); }
void board_i2c_yield(unsigned milliseconds)
{
    xSemaphoreGive(s_mutex);
    vTaskDelay(pdMS_TO_TICKS(milliseconds));
    xSemaphoreTake(s_mutex, portMAX_DELAY);
}

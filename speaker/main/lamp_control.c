#include "lamp_control.h"
#include "driver/rmt_tx.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

#define LED_GPIO 13
/* The connected chain has twelve LEDs. One whole frame fits in the
 * hardware memory, avoiding timing-sensitive refills during Wi-Fi/BT use. */
#define LED_CHAIN_MAX 12U
static rmt_channel_handle_t channel;
static rmt_encoder_handle_t encoder;
static uint8_t pixels[LED_CHAIN_MAX * 3U];
static uint8_t current_level;
static bool ready;

static esp_err_t send_color(uint8_t r, uint8_t g, uint8_t b) {
    for (unsigned i=0;i<LED_CHAIN_MAX;i++) { pixels[i*3]=g; pixels[i*3+1]=r; pixels[i*3+2]=b; }
    rmt_transmit_config_t tx={.loop_count=0};
    esp_err_t e=rmt_transmit(channel,encoder,pixels,sizeof(pixels),&tx);
    if (e==ESP_OK) e=rmt_tx_wait_all_done(channel,200);
    /* Hold low well beyond the WS2812 reset interval between commands. */
    if (e==ESP_OK) vTaskDelay(pdMS_TO_TICKS(2));
    return e;
}
esp_err_t lamp_set_level(uint8_t level) {
    if (!ready) return ESP_ERR_INVALID_STATE;
    if (level>3) return ESP_ERR_INVALID_ARG;
    static const uint8_t pct[] = {0,30,60,100};
    uint8_t r=(uint8_t)(255U*pct[level]/100U);
    uint8_t g=r;
    uint8_t b=r;
    esp_err_t e=send_color(r,g,b);
    if (e==ESP_OK) current_level=level;
    ESP_LOGI("lamp", "level=%u brightness=%u%% result=%s", level, pct[level], esp_err_to_name(e));
    return e;
}
bool lamp_get_level(uint8_t *level) { if (!ready || !level) return false; *level=current_level; return true; }
esp_err_t lamp_init(void) {
    rmt_tx_channel_config_t tx={.gpio_num=LED_GPIO,.clk_src=RMT_CLK_SRC_DEFAULT,.resolution_hz=20000000,
        .mem_block_symbols=512,.trans_queue_depth=1};
    esp_err_t e=rmt_new_tx_channel(&tx,&channel);
    if (e!=ESP_OK) return e;
    rmt_bytes_encoder_config_t cfg={
        /* 1.25 us per bit; T0H=0.35 us, T1H=0.85 us. */
        .bit0={.level0=1,.duration0=7,.level1=0,.duration1=18},
        .bit1={.level0=1,.duration0=17,.level1=0,.duration1=8},
        .flags.msb_first=1};
    e=rmt_new_bytes_encoder(&cfg,&encoder);
    if (e!=ESP_OK) { rmt_del_channel(channel); channel=NULL; return e; }
    e=rmt_enable(channel);
    if (e!=ESP_OK) { rmt_del_encoder(encoder); rmt_del_channel(channel); channel=NULL; encoder=NULL; return e; }
    ready=true;
    e=lamp_set_level(0);
    if (e!=ESP_OK) ready=false;
    return e;
}

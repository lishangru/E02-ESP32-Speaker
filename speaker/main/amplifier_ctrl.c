#include "amplifier_ctrl.h"
#include "speaker_config.h"
#include "driver/gpio.h"
#include "esp_log.h"

esp_err_t amplifier_ctrl_init(void)
{
    if (SPEAKER_AMP_EN < 0) {
        ESP_LOGW("amplifier", "SD GPIO unassigned: hardware shutdown/channel selection NOT verified");
        return ESP_OK;
    }
    /* Set the output latch BEFORE enabling its driver to avoid an enable glitch. */
    esp_err_t err = gpio_set_level(SPEAKER_AMP_EN, !SPEAKER_AMP_ACTIVE_LEVEL);
    if (err != ESP_OK) return err;
    err = gpio_set_direction(SPEAKER_AMP_EN, GPIO_MODE_OUTPUT);
    if (err == ESP_OK) ESP_LOGI("amplifier", "SD GPIO=%d, disabled at boot", SPEAKER_AMP_EN);
    return err;
}

void amplifier_ctrl_set_enabled(bool enabled)
{
    if (SPEAKER_AMP_EN >= 0)
        gpio_set_level(SPEAKER_AMP_EN, enabled ? SPEAKER_AMP_ACTIVE_LEVEL : !SPEAKER_AMP_ACTIVE_LEVEL);
}

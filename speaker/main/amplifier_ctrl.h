#pragma once
#include <stdbool.h>
#include "esp_err.h"

/* Initialize before NVS/BT; GPIO remains disabled until real PCM is written.
 * SPEAKER_AMP_EN=-1 means hardware SD behavior is unverified/uncontrolled. */
esp_err_t amplifier_ctrl_init(void);
void amplifier_ctrl_set_enabled(bool enabled);

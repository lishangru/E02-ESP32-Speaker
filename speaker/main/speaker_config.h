#pragma once

/* Board1 MAX98357A direct, 12 MHz TEF6686. */
#define SPEAKER_BT_NAME          "E02"
#define SPEAKER_I2S_BCLK          26
#define SPEAKER_I2S_WS            25
#define SPEAKER_I2S_DOUT          32
/* SD_MODE is tied to 5V_MAIN.
 * Set -1 only when SD is intentionally not under MCU control. */
#define SPEAKER_AMP_EN            (-1)
#define SPEAKER_AMP_ACTIVE_LEVEL  1
#define SPEAKER_DEFAULT_VOLUME    32 /* 25 percent on startup. */
#define SPEAKER_MAX_GAIN_Q15      32768 /* Unity maximum: no extra digital gain */
#define SPEAKER_DEFAULT_RATE      44100
#define SPEAKER_RESERVED_I2C_SDA  21
#define SPEAKER_RESERVED_I2C_SCL  22
#define SPEAKER_FM_RST            23
#define SPEAKER_FM_ADC_GPIO       34
#define SPEAKER_FM_SAMPLE_RATE    48000U
#define SPEAKER_FM_DEFAULT_FREQ   937U /* 93.7 MHz; saved station takes precedence. */
#define SPEAKER_FM_HEADPHONE_BASELINE 0 /* FM uses the speaker output. */
/* PCB U8/R19: INA219 across 50 mΩ Qi output shunt. */
#define SPEAKER_INA_SHUNT_MILLIOHM 50
#define SPEAKER_INA_CURRENT_ROLE   3 /* Qi output, positive from source to load. */
#define SPEAKER_LINK_TEST_ONLY    0 /* 1仅计数器回环；0真实业务。 */
#define SPEAKER_FM_TUNER_VOLUME   6U /* Tested FM/PCM1808 input level. */
#define SPEAKER_FM_OUTPUT_VOLUME 32U
#define SPEAKER_FM_ADC_GAIN       32U /* Gain after the FM-only 4kHz low-pass. */

#define SPEAKER_PCM_BLOCK_BYTES  1024
#define SPEAKER_PCM_BLOCK_COUNT  14
#define SPEAKER_PREFILL_BLOCKS   10
#define SPEAKER_I2S_DMA_COUNT    4
#define SPEAKER_I2S_DMA_FRAMES   128
#define SPEAKER_AUDIO_STACK      4096
#define SPEAKER_AUDIO_PRIORITY   5
#define SPEAKER_MONITOR_STACK    4096
#define SPEAKER_MONITOR_MS       5000
#define SPEAKER_I2S_TIMEOUT_MS   30



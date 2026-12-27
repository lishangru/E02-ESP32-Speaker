#include "esp_timer.h"
#include "system_monitor.h"
#include <string.h>
extern void remote_probe(char test);
#include <inttypes.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "audio_buffer.h"
#include "audio_output.h"
#include "speaker_config.h"
#include "clock_probe.h"
#include "bluetooth_audio.h"
#include "rtc_clock.h"
#include "fm_radio.h"
#include "fm_audio.h"
#include "screen_link.h"

static bool s_clock_command_active;
static char s_clock_command[24];
static size_t s_clock_command_length;
static bool s_frequency_active;
static char s_frequency[8];
static size_t s_frequency_length;

static void handle_frequency(void)
{
    unsigned mhz, tenth;
    char extra;
    if (sscanf(s_frequency, "%3u.%1u%c", &mhz, &tenth, &extra) != 2 ||
        mhz * 10U + tenth < 875 || mhz * 10U + tenth > 1080) {
        ESP_LOGW("fm", "Frequency syntax: Q100.0 (87.5..108.0 MHz)");
        return;
    }
    esp_err_t err = fm_radio_set_frequency(mhz * 10U + tenth);
    if (err != ESP_OK) ESP_LOGW("fm", "Tune request: %s", esp_err_to_name(err));
}

static void log_bt_command_result(esp_err_t err, const char *name)
{
    if (err != ESP_OK) ESP_LOGW("bluetooth", "%s failed: %s", name, esp_err_to_name(err));
}

static void log_media_snapshot(void)
{
    bluetooth_media_info_t info;
    bluetooth_audio_get_media_info(&info);
    ESP_LOGI("media", "AVRCP=%d state=%d title=\"%s\" artist=\"%s\" album=\"%s\" position=%lu/%lu ms rev=%lu",
             info.avrcp_connected, info.state, info.title, info.artist, info.album,
             (unsigned long)info.position_ms, (unsigned long)info.duration_ms,
             (unsigned long)info.revision);
}

static void handle_clock_command(void)
{
    int year, month, day, hour, minute, second;
    char extra;
    if (sscanf(s_clock_command, "%4d-%2d-%2d %2d:%2d:%2d%c",
               &year, &month, &day, &hour, &minute, &second, &extra) != 6) {
        ESP_LOGW("monitor", "Clock set format: SYYYY-MM-DD HH:MM:SS");
        return;
    }
    struct tm value = {
        .tm_year = year - 1900,
        .tm_mon = month - 1,
        .tm_mday = day,
        .tm_hour = hour,
        .tm_min = minute,
        .tm_sec = second,
    };
    esp_err_t err = rtc_clock_set_time(&value);
    if (err != ESP_OK) ESP_LOGW("monitor", "RTC set failed: %s", esp_err_to_name(err));
    else rtc_clock_log_time();
}

static void monitor_task(void *arg)
{
    TickType_t last = xTaskGetTickCount();
    uint64_t previous_pcm = 0, previous_i2s = 0;
    int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    bool console = flags >= 0 && fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK) == 0;
    ESP_LOGI("monitor", "Console enabled=%d (prefix each command with SP!): i=RTC time, S...=set RTC, M=refresh media, P=play/pause, N/B=next/previous; p/r/q/c/z/n/d/b/l/v/t/f/j/k/2/3/+/-=audio diagnostics",
             console);
    ESP_LOGI("monitor", "Bluetooth enable state is remotely switchable; Wi-Fi control stays active");
    TickType_t report=last;
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(80));
        if (console) {
            char command;
            for (unsigned n = 0; n < 64 && read(STDIN_FILENO, &command, 1) == 1; ++n) {
                // UART0 is also exposed to the programmer. Ignore unframed input.
                static unsigned prefix;
                static int64_t expiry;
                if (!s_frequency_active && !s_clock_command_active) {
                    int64_t arrival=esp_timer_get_time();
                    if (arrival>expiry)prefix=0;
                    expiry=arrival+500000;
                    if (prefix<3) {
                        prefix=command=="SP!"[prefix]?prefix+1:(command=='S'?1:0);
                        continue;
                    }
                    prefix=0;
                }
                if (!s_frequency_active && !s_clock_command_active && command && strchr("?!@#$%",command)) {remote_probe(command);continue;}
                if (s_frequency_active) {
                    if (command == '\r') continue;
                    if (command == '\n') {
                        s_frequency[s_frequency_length] = '\0';
                        handle_frequency();
                        s_frequency_active = false;
                        s_frequency_length = 0;
                    } else if (s_frequency_length < sizeof(s_frequency) - 1) {
                        s_frequency[s_frequency_length++] = command;
                    } else {
                        s_frequency_active = false;
                        s_frequency_length = 0;
                        ESP_LOGW("fm", "Frequency command too long");
                    }
                    continue;
                }
                if (s_clock_command_active) {
                    if (command == '\r') continue;
                    if (command == '\n') {
                        s_clock_command[s_clock_command_length] = '\0';
                        handle_clock_command();
                        s_clock_command_active = false;
                        s_clock_command_length = 0;
                    } else if (s_clock_command_length < sizeof(s_clock_command) - 1) {
                        s_clock_command[s_clock_command_length++] = command;
                    } else {
                        s_clock_command_active = false;
                        s_clock_command_length = 0;
                        ESP_LOGW("monitor", "Clock set command too long");
                    }
                    continue;
                }
                if (command == 'S') {
                    s_clock_command_active = true;
                    s_clock_command_length = 0;
                    continue;
                }
                if (command == 'Q') { s_frequency_active = true; s_frequency_length = 0; continue; }
                if (command == 'i') rtc_clock_log_time();
                if (command == 'Y') { screen_link_pause_for_touch_test(); ESP_LOGI("monitor", "Screen/power polling paused for 60 seconds for touch isolation"); }
                if (command == 'F' || command == 'G' || command == '>' || command == '<' ||
                    command == 'A' || command == 'L' || command == 'U' || command == 'V' ||
                    command == 'T' || command == 'D' || command == 'X' || command == 'Z' || command == 'H' || command == '{' || command == '}') {
                    esp_err_t fm_err = fm_radio_command(command);
                    if (fm_err != ESP_OK) ESP_LOGW("fm", "Command %c rejected: %s", command, esp_err_to_name(fm_err));
                }
                if (command == 'M') {
                    log_bt_command_result(bluetooth_audio_request_media_info(), "request media info");
                    log_media_snapshot();
                }
                if (command == 'P') log_bt_command_result(bluetooth_audio_media_control(BLUETOOTH_MEDIA_CMD_TOGGLE), "play/pause");
                if (command == 'N') log_bt_command_result(bluetooth_audio_media_control(BLUETOOTH_MEDIA_CMD_NEXT), "next track");
                if (command == 'B') log_bt_command_result(bluetooth_audio_media_control(BLUETOOTH_MEDIA_CMD_PREVIOUS), "previous track");
                if (command == 'r') audio_output_set_receive_only(true);
                if (command == 'p') audio_output_set_receive_only(false);
                if (command == 'q') audio_output_set_diagnostic(AUDIO_DIAG_BUFFER_ONLY);
                if (command == 'c') audio_output_set_diagnostic(AUDIO_DIAG_CLOCK_ONLY);
                if (command == 'z') audio_output_set_diagnostic(AUDIO_DIAG_BUFFERED_ZERO);
                if (command == 'n') audio_output_set_diagnostic(AUDIO_DIAG_DATA_PIN_OFF);
                if (command == 'd') audio_output_set_drive(true);
                if (command == 'b') audio_output_set_drive(false);
                if (command == 'l') audio_output_set_bt_warning_logs(false);
                if (command == 'v') audio_output_set_bt_warning_logs(true);
                if (command == 't') audio_output_start_test_tone();
                if (command == 'a') audio_output_set_diagnostic(AUDIO_DIAG_AMP_OFF);
                if (command == 'f') clock_probe_measure();
                if (command == 'j' || command == 'k' || command == '2' || command == '3')
                    bluetooth_audio_set_link_trial(command);
                if (command == '+' || command == '-') {
                    uint8_t volume = audio_output_get_volume();
                    volume = command == '+' ? (volume > 119 ? 127 : volume + 8)
                                            : (volume < 8 ? 0 : volume - 8);
                    audio_output_set_volume(volume);
                }
            }
        }
        if(xTaskGetTickCount()-report<pdMS_TO_TICKS(SPEAKER_MONITOR_MS))continue;
        report=xTaskGetTickCount();
        speaker_status_t s;
        audio_output_get_status(&s);
        static const char *const states[] = {"BOOT", "BT_READY", "BT_CONNECTED", "AUDIO_PLAYING", "AUDIO_PAUSED", "BT_DISCONNECTED", "ERROR"};
        ESP_LOGI("monitor", "system_state=%s source=%d", states[s.system_state], s.source);
        ESP_LOGI("monitor", "ACL=%d A2DP=%d play=%d fmt=%d rate=%lu ch=%lu I2S=%d queue=%u/%u rx_only=%d mode=%d drive=%lu bt_warn=%d cb_max_us=%lu",
                 s.acl_connected, s.a2dp_connected, s.playing, s.format_valid,
                 (unsigned long)s.sample_rate, (unsigned long)s.channels, s.i2s_running,
                 (unsigned)audio_buffer_ready_blocks(), SPEAKER_PCM_BLOCK_COUNT, s.receive_only, s.diagnostic_mode,
                 (unsigned long)s.gpio_drive_cap, s.bt_warning_logs, (unsigned long)s.pcm_callback_max_us);
        ESP_LOGI("monitor", "PCM callbacks=%" PRIu64 " frames=%" PRIu64 " decoded=%" PRIu64 " B (+%" PRIu64
                 ") queued=%" PRIu64 " I2S_written=%" PRIu64 " B (+%" PRIu64 ") DMA_done=%" PRIu64 " gap_silence=%" PRIu64 " diagnostic=%" PRIu64,
                 s.pcm_callbacks, s.pcm_frames, s.pcm_bytes, s.pcm_bytes - previous_pcm, s.queued_bytes,
                 s.i2s_bytes, s.i2s_bytes - previous_i2s, s.dma_bytes, s.gap_silence_bytes, s.diagnostic_bytes);
        if (s.diagnostic_mode != AUDIO_DIAG_NORMAL) {
            ESP_LOGI("monitor", "buffer_test=%" PRIu64 " clock_test=%" PRIu64 " zero_test=%" PRIu64 " amp_off_test=%" PRIu64,
                     s.buffer_test_bytes, s.clock_test_bytes, s.zero_test_bytes, s.amp_off_test_bytes);
        }
        ESP_LOGI("monitor", "volume=%u/127 input_peak=%lu output_peak=%lu tone_bytes=%" PRIu64
                 " prompt=%d/%d prompt_bytes=%" PRIu64,
                 s.volume, (unsigned long)s.input_peak, (unsigned long)s.output_peak, s.tone_bytes,
                 s.prompt_active, s.prompt, s.prompt_bytes);
        ESP_LOGI("monitor", "drop=%" PRIu64 " stale=%" PRIu64 " overflow=%lu underflow=%lu invalid=%lu I2S_errors=%lu tx_dma_queue_ovf=%lu"
                 " heap=%lu min_heap=%lu stack_free(audio/monitor)=%lu/%u B",
                 s.dropped_bytes, s.stale_bytes, (unsigned long)s.overflow,
                 (unsigned long)s.underflow, (unsigned long)s.invalid_pcm, (unsigned long)s.i2s_errors, (unsigned long)s.i2s_tx_queue_overflows,
                 (unsigned long)esp_get_free_heap_size(), (unsigned long)esp_get_minimum_free_heap_size(),
                 (unsigned long)s.audio_stack_free, (unsigned)uxTaskGetStackHighWaterMark(NULL));
        ESP_LOGI("monitor", "FM clock reconfigs=%lu mclk_starts=%lu mclk_stops=%lu",
                 (unsigned long)s.fm_clock_reconfigs, (unsigned long)s.fm_mclk_starts,
                 (unsigned long)s.fm_mclk_stops);
        previous_pcm = s.pcm_bytes;
        previous_i2s = s.i2s_bytes;
        fm_audio_status_t fm;
        fm_audio_get_status(&fm);
        if (fm.ready) ESP_LOGI("tef_i2s", "enabled=%d rate=%lu gain=%u peak=%lu frames=%" PRIu64
                              " read_err=%lu rx_dma_queue_ovf=%lu timeout=%lu zero=%" PRIu64 " max_zero=%lu first=%08lx changed=%08lx",
                fm.enabled, (unsigned long)fm.sample_rate, fm.gain,
                (unsigned long)fm.peak, fm.pcm_frames, (unsigned long)fm.read_errors, (unsigned long)fm.overruns,
                (unsigned long)fm.read_timeouts, fm.near_zero_frames, (unsigned long)fm.longest_zero_run,
                (unsigned long)fm.first_word, (unsigned long)fm.changed_bits);
        static unsigned rtc_poll;
        if (rtc_clock_is_present() && ++rtc_poll % 12 == 0) rtc_clock_log_time();
        static unsigned link_poll;
        if (++link_poll % 2 == 0) bluetooth_audio_monitor_link();
    }
}

esp_err_t system_monitor_start(void)
{
    return xTaskCreate(monitor_task, "SystemMonitorTask", SPEAKER_MONITOR_STACK,
                       NULL, 1, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}



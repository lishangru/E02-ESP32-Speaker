#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define BLUETOOTH_MEDIA_TEXT_MAX 128U

typedef enum {
    BLUETOOTH_MEDIA_UNKNOWN = 0,
    BLUETOOTH_MEDIA_STOPPED,
    BLUETOOTH_MEDIA_PLAYING,
    BLUETOOTH_MEDIA_PAUSED,
    BLUETOOTH_MEDIA_FORWARD_SEEK,
    BLUETOOTH_MEDIA_REVERSE_SEEK,
    BLUETOOTH_MEDIA_ERROR,
} bluetooth_media_state_t;

typedef enum {
    BLUETOOTH_MEDIA_CMD_PLAY = 0,
    BLUETOOTH_MEDIA_CMD_PAUSE,
    BLUETOOTH_MEDIA_CMD_TOGGLE,
    BLUETOOTH_MEDIA_CMD_NEXT,
    BLUETOOTH_MEDIA_CMD_PREVIOUS,
} bluetooth_media_command_t;

typedef struct {
    bool avrcp_connected;
    bluetooth_media_state_t state;
    char title[BLUETOOTH_MEDIA_TEXT_MAX];
    char artist[BLUETOOTH_MEDIA_TEXT_MAX];
    char album[BLUETOOTH_MEDIA_TEXT_MAX];
    uint32_t duration_ms;
    uint32_t position_ms;
    uint32_t revision,track_rev;
    bool pending;
} bluetooth_media_info_t;

void bluetooth_media_service(void);
esp_err_t bluetooth_audio_init(void);
esp_err_t bluetooth_audio_set_enabled(bool enabled);
bool bluetooth_audio_is_enabled(void);
/* Monitor-only diagnostics; parameters are not saved to NVS. */
void bluetooth_audio_monitor_link(void);
void bluetooth_audio_set_link_trial(char command);

/* Screen-facing API: query a snapshot, request fresh AVRCP metadata, or control
 * the currently connected AVRCP peer. No display transport is assumed here.
 * Media snapshots refresh on connection or an explicit request. */
void bluetooth_audio_get_media_info(bluetooth_media_info_t *info);
esp_err_t bluetooth_audio_request_media_info(void);
esp_err_t bluetooth_audio_media_control(bluetooth_media_command_t command);

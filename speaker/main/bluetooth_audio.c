#include "bluetooth_audio.h"
#include "esp_timer.h"
#include <string.h>
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_bt_api.h"
#include "esp_a2dp_api.h"
#include "esp_avrc_api.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_idf_version.h"
#include "audio_output.h"
#include "speaker_config.h"
#include "freertos/FreeRTOS.h"

/* This project deliberately uses the official 5.5 internal SBC decoder path. */
#if ESP_IDF_VERSION_MAJOR != 5 || ESP_IDF_VERSION_MINOR != 5
#error "Use ESP-IDF 5.5.x; review A2DP PCM API before migrating to another series"
#endif
#ifdef CONFIG_BT_A2DP_USE_EXTERNAL_CODEC
#error "Internal SBC decoder must be enabled for this PCM callback"
#endif

static const char *TAG = "bluetooth";
static portMUX_TYPE s_peer_lock = portMUX_INITIALIZER_UNLOCKED;
static esp_bd_addr_t s_peer;
static bool s_peer_connected;
static bool s_a2dp_connected_once;
static bool s_bt_enabled;
static bool s_ble_memory_released;
static portMUX_TYPE s_media_lock = portMUX_INITIALIZER_UNLOCKED;
static bluetooth_media_info_t s_media_info;
static uint8_t s_avrc_transaction_label;

static void check_async(esp_err_t err, const char *operation);

static bool get_peer(esp_bd_addr_t peer)
{
    taskENTER_CRITICAL(&s_peer_lock);
    bool connected = s_peer_connected;
    memcpy(peer, s_peer, sizeof(s_peer));
    taskEXIT_CRITICAL(&s_peer_lock);
    return connected;
}

static uint8_t next_avrc_transaction_label(void)
{
    taskENTER_CRITICAL(&s_media_lock);
    uint8_t label = s_avrc_transaction_label;
    s_avrc_transaction_label = (s_avrc_transaction_label + 1U) & ESP_AVRC_TRANS_LABEL_MAX;
    taskEXIT_CRITICAL(&s_media_lock);
    return label;
}

static bool media_info_is_connected(void)
{
    taskENTER_CRITICAL(&s_media_lock);
    bool connected = s_media_info.avrcp_connected;
    taskEXIT_CRITICAL(&s_media_lock);
    return connected;
}

void bluetooth_audio_get_media_info(bluetooth_media_info_t *info)
{
    if (!info) return;
    taskENTER_CRITICAL(&s_media_lock);
    *info = s_media_info;
    taskEXIT_CRITICAL(&s_media_lock);
}

esp_err_t bluetooth_audio_request_media_info(void)
{
    if (!media_info_is_connected()) return ESP_ERR_INVALID_STATE;
    esp_err_t metadata_err = esp_avrc_ct_send_metadata_cmd(next_avrc_transaction_label(),
        ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST | ESP_AVRC_MD_ATTR_ALBUM |
        ESP_AVRC_MD_ATTR_PLAYING_TIME);
    esp_err_t status_err = esp_avrc_ct_send_get_play_status_cmd(next_avrc_transaction_label());
    if (metadata_err != ESP_OK) return metadata_err;
    return status_err;
}

static int64_t refresh_at;
static int64_t changed_at;
static unsigned retry_index;
static bool track_notify;
static void refresh_media(bool track,int delay)
{
    taskENTER_CRITICAL(&s_media_lock);
    changed_at=esp_timer_get_time()/1000;
    refresh_at=changed_at+delay;
    retry_index=0;
    if(track){
        s_media_info.title[0]=s_media_info.artist[0]=s_media_info.album[0]=0;
        s_media_info.position_ms=s_media_info.duration_ms=0;
        s_media_info.pending=true;
        ++s_media_info.track_rev;
        ++s_media_info.revision;
    }
    taskEXIT_CRITICAL(&s_media_lock);
}
void bluetooth_media_service(void)
{
    static const int times[]={150,400,900};
    int64_t now=esp_timer_get_time()/1000;
    taskENTER_CRITICAL(&s_media_lock);
    bool due=s_media_info.avrcp_connected && now>=refresh_at;
    bool metadata=false;
    if(due){
        metadata=retry_index<4 || !track_notify || !s_media_info.title[0] || now-changed_at>=30000;
        if(retry_index<3 && (!s_media_info.title[0] || !s_media_info.artist[0] || retry_index==0))
            refresh_at=changed_at+times[retry_index++];
        else {
            if(s_media_info.pending){s_media_info.pending=false;++s_media_info.revision;}
            retry_index=4;
            refresh_at=now+(s_media_info.state==BLUETOOTH_MEDIA_PLAYING?1000:5000);
            if(now-changed_at>=30000)changed_at=now;
        }
    }
    taskEXIT_CRITICAL(&s_media_lock);
    if(due){
        if(metadata)(void)bluetooth_audio_request_media_info();
        else (void)esp_avrc_ct_send_get_play_status_cmd(next_avrc_transaction_label());
    }
}
esp_err_t bluetooth_audio_media_control(bluetooth_media_command_t command)
{
    if (!media_info_is_connected()) return ESP_ERR_INVALID_STATE;
    uint8_t key_code;
    switch (command) {
    case BLUETOOTH_MEDIA_CMD_PLAY:
        key_code = ESP_AVRC_PT_CMD_PLAY;
        break;
    case BLUETOOTH_MEDIA_CMD_PAUSE:
        key_code = ESP_AVRC_PT_CMD_PAUSE;
        break;
    case BLUETOOTH_MEDIA_CMD_TOGGLE: {
        bluetooth_media_info_t info;
        bluetooth_audio_get_media_info(&info);
        key_code = info.state == BLUETOOTH_MEDIA_PLAYING ? ESP_AVRC_PT_CMD_PAUSE : ESP_AVRC_PT_CMD_PLAY;
        break;
    }
    case BLUETOOTH_MEDIA_CMD_NEXT:
        key_code = ESP_AVRC_PT_CMD_FORWARD;
        break;
    case BLUETOOTH_MEDIA_CMD_PREVIOUS:
        key_code = ESP_AVRC_PT_CMD_BACKWARD;
        break;
    default:
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = esp_avrc_ct_send_passthrough_cmd(next_avrc_transaction_label(), key_code,
                    ESP_AVRC_PT_CMD_STATE_PRESSED);
    if (err != ESP_OK) return err;
    if(command==BLUETOOTH_MEDIA_CMD_NEXT||command==BLUETOOTH_MEDIA_CMD_PREVIOUS)refresh_media(false,100);
    return esp_avrc_ct_send_passthrough_cmd(next_avrc_transaction_label(), key_code,
                    ESP_AVRC_PT_CMD_STATE_RELEASED);
}

static void check_async(esp_err_t err, const char *operation)
{
    if (err != ESP_OK) ESP_LOGE(TAG, "%s: %s (0x%x)", operation, esp_err_to_name(err), err);
}

void bluetooth_audio_monitor_link(void)
{
    esp_bd_addr_t peer;
    if (get_peer(peer)) check_async(esp_bt_gap_read_rssi_delta(peer), "read RSSI delta");
}

void bluetooth_audio_set_link_trial(char command)
{
    esp_bd_addr_t peer;
    if (!get_peer(peer)) {
        ESP_LOGW(TAG, "Link trial %c ignored: no ACL connection", command);
        return;
    }
    if (command == 'j' || command == 'k') {
        uint32_t slots = command == 'j' ? 6 : 40;
        ESP_LOGI(TAG, "Link trial request: QoS t_poll=%lu slots (0.625 ms/slot); await completion",
                 (unsigned long)slots);
        check_async(esp_bt_gap_set_qos(peer, slots), "QoS request");
    } else if (command == '2' || command == '3') {
        esp_bt_acl_pkt_type_t types = ESP_BT_ACL_PKT_TYPES_MASK_DM1 | ESP_BT_ACL_PKT_TYPES_MASK_DH1 |
            ESP_BT_ACL_PKT_TYPES_MASK_DM3 | ESP_BT_ACL_PKT_TYPES_MASK_DH3 |
            ESP_BT_ACL_PKT_TYPES_MASK_DM5 | ESP_BT_ACL_PKT_TYPES_MASK_DH5;
        /* EDR exclusion bits are inverted: 1 prohibits that packet type.
         * Keep BR fallback in both trials. The completion is not proof of
         * which packet types the remote phone actually uses to transmit. */
        if (command == '2') types |= ESP_BT_ACL_PKT_TYPES_MASK_NO_3_DH1 |
            ESP_BT_ACL_PKT_TYPES_MASK_NO_3_DH3 | ESP_BT_ACL_PKT_TYPES_MASK_NO_3_DH5;
        ESP_LOGI(TAG, "Link trial request: ACL mask=0x%04x (3Mbps %s); await completion",
                 types, command == '2' ? "excluded" : "allowed");
        check_async(esp_bt_gap_set_acl_pkt_types(peer, types), "ACL packet types request");
    }
}

static void gap_callback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *p)
{
    switch (event) {
    case ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT:
        taskENTER_CRITICAL(&s_peer_lock);
        memcpy(s_peer, p->acl_conn_cmpl_stat.bda, sizeof(s_peer));
        s_peer_connected = p->acl_conn_cmpl_stat.stat == ESP_BT_STATUS_SUCCESS;
        taskEXIT_CRITICAL(&s_peer_lock);
        audio_output_set_acl(p->acl_conn_cmpl_stat.stat == ESP_BT_STATUS_SUCCESS);
        ESP_LOGI(TAG, "ACL link status=%d, handle=%u", p->acl_conn_cmpl_stat.stat,
                 p->acl_conn_cmpl_stat.handle);
        break;
    case ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT:
        taskENTER_CRITICAL(&s_peer_lock);
        s_peer_connected = false;
        taskEXIT_CRITICAL(&s_peer_lock);
        audio_output_set_acl(false);
        ESP_LOGI(TAG, "ACL disconnected, reason=0x%x", p->acl_disconn_cmpl_stat.reason);
        check_async(esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE), "discoverable");
        break;
    case ESP_BT_GAP_AUTH_CMPL_EVT:
        ESP_LOGI(TAG, "Pairing/authentication status=%d", p->auth_cmpl.stat);
        break;
    case ESP_BT_GAP_PIN_REQ_EVT: {
        esp_bt_pin_code_t pin = {0};
        if (!p->pin_req.min_16_digit) memcpy(pin, "1234", 4);
        check_async(esp_bt_gap_pin_reply(p->pin_req.bda, true,
                    p->pin_req.min_16_digit ? 16 : 4, pin), "legacy PIN reply");
        break;
    }
    case ESP_BT_GAP_CFM_REQ_EVT:
        check_async(esp_bt_gap_ssp_confirm_reply(p->cfm_req.bda, true), "SSP confirm");
        break;
    case ESP_BT_GAP_MODE_CHG_EVT:
        ESP_LOGI(TAG, "Bluetooth link mode=%d interval_slots=%u", p->mode_chg.mode, p->mode_chg.interval);
        break;
    case ESP_BT_GAP_READ_RSSI_DELTA_EVT:
        ESP_LOGI(TAG, "RSSI delta status=%d value=%d (0=golden receive range; not absolute dBm)",
                 p->read_rssi_delta.stat, p->read_rssi_delta.rssi_delta);
        break;
    case ESP_BT_GAP_QOS_CMPL_EVT:
        ESP_LOGI(TAG, "QoS complete status=%d t_poll=%lu slots",
                 p->qos_cmpl.stat, (unsigned long)p->qos_cmpl.t_poll);
        break;
    case ESP_BT_GAP_ACL_PKT_TYPE_CHANGED_EVT:
        ESP_LOGI(TAG, "ACL packet types complete status=%d mask=0x%04x",
                 p->set_acl_pkt_types.status, p->set_acl_pkt_types.pkt_types);
        break;
    default:
        break;
    }
}

static void a2dp_callback(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *p)
{
    switch (event) {
    case ESP_A2D_PROF_STATE_EVT:
        ESP_LOGI(TAG, "A2DP profile init state=%d", p->a2d_prof_stat.init_state);
        if (p->a2d_prof_stat.init_state == ESP_A2D_INIT_SUCCESS) {
            audio_output_set_bt_ready();
            check_async(esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE), "discoverable");
            ESP_LOGI(TAG, "Ready for pairing: %s", SPEAKER_BT_NAME);

        }
        break;
    case ESP_A2D_CONNECTION_STATE_EVT:
        ESP_LOGI(TAG, "A2DP state=%d (0=disconnected,1=connecting,2=connected,3=disconnecting)",
                 p->conn_stat.state);
        if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
            audio_output_set_connection(true);
            s_a2dp_connected_once = true;
            audio_output_play_prompt(SPEAKER_PROMPT_BT_CONNECTED);
            check_async(esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE), "hide while connected");
        } else if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
            audio_output_set_connection(false);
            if (s_a2dp_connected_once) audio_output_play_prompt(SPEAKER_PROMPT_BT_DISCONNECTED);
            check_async(esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE), "discoverable");
        } else if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTING) {
            audio_output_set_playing(false);
        }
        break;
    case ESP_A2D_AUDIO_STATE_EVT:
        audio_output_set_playing(p->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED);
        ESP_LOGI(TAG, "A2DP stream %s", p->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED ? "STARTED" : "SUSPENDED");
        break;
    case ESP_A2D_AUDIO_CFG_EVT: {
        const esp_a2d_mcc_t *mcc = &p->audio_cfg.mcc;
        uint32_t rate = 0;
        unsigned channels = 0;
        if (mcc->type == ESP_A2D_MCT_SBC) {
            ESP_LOGI(TAG, "SBC negotiated bitpool range=%u..%u", mcc->cie.sbc_info.min_bitpool,
                     mcc->cie.sbc_info.max_bitpool);
            switch (mcc->cie.sbc_info.samp_freq) {
            case ESP_A2D_SBC_CIE_SF_16K: rate = 16000; break;
            case ESP_A2D_SBC_CIE_SF_32K: rate = 32000; break;
            case ESP_A2D_SBC_CIE_SF_44K: rate = 44100; break;
            case ESP_A2D_SBC_CIE_SF_48K: rate = 48000; break;
            default: break;
            }
            switch (mcc->cie.sbc_info.ch_mode) {
            case ESP_A2D_SBC_CIE_CH_MODE_MONO: channels = 1; break;
            case ESP_A2D_SBC_CIE_CH_MODE_DUAL_CHANNEL:
            case ESP_A2D_SBC_CIE_CH_MODE_STEREO:
            case ESP_A2D_SBC_CIE_CH_MODE_JOINT_STEREO: channels = 2; break;
            default: break;
            }
        }
        if (!rate || !channels) ESP_LOGE(TAG, "Unsupported/invalid codec config, codec=%u", mcc->type);
        audio_output_set_format(rate, channels);
        break;
    }
    default:
        break;
    }
}

static void avrc_target_callback(esp_avrc_tg_cb_event_t event, esp_avrc_tg_cb_param_t *p)
{
    switch (event) {
    case ESP_AVRC_TG_CONNECTION_STATE_EVT:
        ESP_LOGI(TAG, "AVRCP target connected=%d", p->conn_stat.connected);
        break;
    case ESP_AVRC_TG_SET_ABSOLUTE_VOLUME_CMD_EVT:
        audio_output_set_bt_volume(p->set_abs_vol.volume);
        break;
    case ESP_AVRC_TG_REGISTER_NOTIFICATION_EVT:
        if (p->reg_ntf.event_id == ESP_AVRC_RN_VOLUME_CHANGE) {
            esp_avrc_rn_param_t volume = {.volume = audio_output_get_bt_volume()};
            check_async(esp_avrc_tg_send_rn_rsp(ESP_AVRC_RN_VOLUME_CHANGE,
                        ESP_AVRC_RN_RSP_INTERIM, &volume), "volume notification interim");
        }
        break;
    default:
        break;
    }
}

static bluetooth_media_state_t convert_playback_state(esp_avrc_playback_stat_t state)
{
    switch (state) {
    case ESP_AVRC_PLAYBACK_STOPPED: return BLUETOOTH_MEDIA_STOPPED;
    case ESP_AVRC_PLAYBACK_PLAYING: return BLUETOOTH_MEDIA_PLAYING;
    case ESP_AVRC_PLAYBACK_PAUSED: return BLUETOOTH_MEDIA_PAUSED;
    case ESP_AVRC_PLAYBACK_FWD_SEEK: return BLUETOOTH_MEDIA_FORWARD_SEEK;
    case ESP_AVRC_PLAYBACK_REV_SEEK: return BLUETOOTH_MEDIA_REVERSE_SEEK;
    default: return BLUETOOTH_MEDIA_ERROR;
    }
}

static void store_metadata(uint8_t attr_id, const uint8_t *text, int length)
{
    if (!text || length < 0) return;
    taskENTER_CRITICAL(&s_media_lock);
    char *destination = NULL;
    switch (attr_id) {
    case ESP_AVRC_MD_ATTR_TITLE: destination = s_media_info.title; break;
    case ESP_AVRC_MD_ATTR_ARTIST: destination = s_media_info.artist; break;
    case ESP_AVRC_MD_ATTR_ALBUM: destination = s_media_info.album; break;
    default: break;
    }
    if (destination) {
        size_t copy_length = (size_t)length;
        if (copy_length >= BLUETOOTH_MEDIA_TEXT_MAX) {
            copy_length=BLUETOOTH_MEDIA_TEXT_MAX-1U;
            while(copy_length && (text[copy_length]&0xc0)==0x80)--copy_length;
        }
        memcpy(destination, text, copy_length);
        if(destination==s_media_info.title && copy_length)s_media_info.pending=false;
        destination[copy_length] = '\0';
        ++s_media_info.revision;
    }
    taskEXIT_CRITICAL(&s_media_lock);

}

static void avrc_callback(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t *p)
{
    switch (event) {
    case ESP_AVRC_CT_CONNECTION_STATE_EVT:
        ESP_LOGI(TAG, "AVRCP controller connected=%d peer=%02x:%02x:%02x:%02x:%02x:%02x",
                 p->conn_stat.connected, p->conn_stat.remote_bda[0], p->conn_stat.remote_bda[1],
                 p->conn_stat.remote_bda[2], p->conn_stat.remote_bda[3],
                 p->conn_stat.remote_bda[4], p->conn_stat.remote_bda[5]);
        taskENTER_CRITICAL(&s_media_lock);
        s_media_info.avrcp_connected = p->conn_stat.connected;
        track_notify=false;
        s_media_info.state = BLUETOOTH_MEDIA_UNKNOWN;
        if (!p->conn_stat.connected) {
            memset(s_media_info.title, 0, sizeof(s_media_info.title));
            memset(s_media_info.artist, 0, sizeof(s_media_info.artist));
            memset(s_media_info.album, 0, sizeof(s_media_info.album));
            s_media_info.duration_ms = 0;
            s_media_info.position_ms = 0;
        }
        ++s_media_info.revision;
        taskEXIT_CRITICAL(&s_media_lock);
        if (p->conn_stat.connected) {
            refresh_media(true,0);
            (void)esp_avrc_ct_send_get_rn_capabilities_cmd(next_avrc_transaction_label());
        }
        break;
    case ESP_AVRC_CT_GET_RN_CAPABILITIES_RSP_EVT: {
        esp_avrc_rn_evt_cap_mask_t mask=p->get_rn_caps_rsp.evt_set;
        uint8_t ids[]={ESP_AVRC_RN_TRACK_CHANGE,ESP_AVRC_RN_PLAY_STATUS_CHANGE,ESP_AVRC_RN_PLAY_POS_CHANGED};
        for(int i=0;i<3;i++){
            if(!esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_TEST,&mask,ids[i]))continue;
            esp_err_t e=esp_avrc_ct_send_register_notification_cmd(next_avrc_transaction_label(),ids[i],1);
            if(!i){taskENTER_CRITICAL(&s_media_lock);track_notify=(e==ESP_OK);taskEXIT_CRITICAL(&s_media_lock);}
        }
        break;
    }
    case ESP_AVRC_CT_CHANGE_NOTIFY_EVT: {
        uint8_t id=p->change_ntf.event_id;
        if(id==ESP_AVRC_RN_TRACK_CHANGE)refresh_media(true,0);
        if(id==ESP_AVRC_RN_PLAY_STATUS_CHANGE||id==ESP_AVRC_RN_PLAY_POS_CHANGED)
            (void)esp_avrc_ct_send_get_play_status_cmd(next_avrc_transaction_label());
        if(id==ESP_AVRC_RN_TRACK_CHANGE||id==ESP_AVRC_RN_PLAY_STATUS_CHANGE||id==ESP_AVRC_RN_PLAY_POS_CHANGED)
            (void)esp_avrc_ct_send_register_notification_cmd(next_avrc_transaction_label(),id,1);
        break;
    }
    case ESP_AVRC_CT_METADATA_RSP_EVT:
        store_metadata(p->meta_rsp.attr_id, p->meta_rsp.attr_text, p->meta_rsp.attr_length);
        /* IDF 5.5.3 passes a pointer into the AVRCP response buffer here; it
         * is owned by the Bluetooth stack and must not be freed by the app. */
        break;
    case ESP_AVRC_CT_PLAY_STATUS_RSP_EVT:
        taskENTER_CRITICAL(&s_media_lock);
        s_media_info.duration_ms = p->play_status_rsp.song_length;
        s_media_info.position_ms = p->play_status_rsp.song_position;
        s_media_info.state = convert_playback_state(p->play_status_rsp.play_status);
        ++s_media_info.revision;
        taskEXIT_CRITICAL(&s_media_lock);
        ESP_LOGD(TAG, "Media status=%d position=%lu/%lu ms",
                 p->play_status_rsp.play_status, (unsigned long)p->play_status_rsp.song_position,
                 (unsigned long)p->play_status_rsp.song_length);
        break;
    case ESP_AVRC_CT_PASSTHROUGH_RSP_EVT:
        ESP_LOGD(TAG, "Media control response key=0x%x state=%u response=%d",
                 p->psth_rsp.key_code, p->psth_rsp.key_state, p->psth_rsp.rsp_code);
        break;
    case ESP_AVRC_CT_REMOTE_FEATURES_EVT:
        ESP_LOGI(TAG, "AVRCP remote feature mask=0x%08lx", (unsigned long)p->rmt_feats.feat_mask);
        break;
    default:
        break;
    }
}

esp_err_t bluetooth_audio_init(void)
{
    if (s_bt_enabled) return ESP_OK;
    if (!s_ble_memory_released) {
        esp_err_t release = esp_bt_controller_mem_release(ESP_BT_MODE_BLE);
        if (release != ESP_OK && release != ESP_ERR_INVALID_STATE) return release;
        s_ble_memory_released = true;
    }
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_bt_controller_init(&cfg), TAG, "controller init");
    ESP_RETURN_ON_ERROR(esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT), TAG, "Classic BT enable");
    ESP_RETURN_ON_ERROR(esp_bluedroid_init(), TAG, "Bluedroid init");
    ESP_RETURN_ON_ERROR(esp_bluedroid_enable(), TAG, "Bluedroid enable");
    ESP_RETURN_ON_ERROR(esp_bt_gap_register_callback(gap_callback), TAG, "GAP callback");
    ESP_RETURN_ON_ERROR(esp_bt_gap_set_device_name(SPEAKER_BT_NAME), TAG, "device name");
    esp_bt_cod_t cod = {.major = ESP_BT_COD_MAJOR_DEV_AV, .minor = 5,
                       .service = ESP_BT_COD_SRVC_RENDERING | ESP_BT_COD_SRVC_AUDIO};
    ESP_RETURN_ON_ERROR(esp_bt_gap_set_cod(cod, ESP_BT_SET_COD_ALL), TAG, "speaker device class");
    esp_bt_io_cap_t io_cap = ESP_BT_IO_CAP_NONE;
    ESP_RETURN_ON_ERROR(esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &io_cap, sizeof(io_cap)), TAG, "SSP");
    esp_bt_pin_code_t pin = {0};
    ESP_RETURN_ON_ERROR(esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_VARIABLE, 0, pin), TAG, "legacy PIN");
    ESP_RETURN_ON_ERROR(esp_avrc_tg_init(), TAG, "AVRCP target init");
    ESP_RETURN_ON_ERROR(esp_avrc_tg_register_callback(avrc_target_callback), TAG, "AVRCP target callback");
    esp_avrc_rn_evt_cap_mask_t notifications = {0};
    if (!esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_SET, &notifications,
                                         ESP_AVRC_RN_VOLUME_CHANGE)) return ESP_ERR_INVALID_ARG;
    ESP_RETURN_ON_ERROR(esp_avrc_tg_set_rn_evt_cap(&notifications), TAG, "volume notification capability");
    ESP_RETURN_ON_ERROR(esp_avrc_ct_init(), TAG, "AVRCP init");
    ESP_RETURN_ON_ERROR(esp_avrc_ct_register_callback(avrc_callback), TAG, "AVRCP callback");
    ESP_RETURN_ON_ERROR(esp_a2d_register_callback(a2dp_callback), TAG, "A2DP callback");
    ESP_RETURN_ON_ERROR(esp_a2d_sink_register_data_callback(audio_output_pcm_callback), TAG, "decoded PCM callback");
    ESP_RETURN_ON_ERROR(esp_a2d_sink_init(), TAG, "A2DP Sink init request");
    s_bt_enabled = true;
    ESP_LOGI(TAG, "Classic BT enabled; SBC decoded internally by ESP-IDF 5.5.x");
    return ESP_OK;
}

bool bluetooth_audio_is_enabled(void)
{
    return s_bt_enabled;
}

esp_err_t bluetooth_audio_set_enabled(bool enabled)
{
    if (enabled) {
        if (s_bt_enabled) return ESP_OK;
        esp_err_t err = bluetooth_audio_init();
        if (err == ESP_OK) ESP_LOGI(TAG, "Bluetooth enabled by remote control");
        return err;
    }
    if (!s_bt_enabled) return ESP_OK;

    /* Tear down only Classic Bluetooth. The Wi-Fi AP/server are independent
     * and remain running so the phone can turn Bluetooth back on. */
    s_a2dp_connected_once = false;
    audio_output_set_playing(false);
    audio_output_set_connection(false);
    audio_output_set_acl(false);
    taskENTER_CRITICAL(&s_media_lock);
    s_media_info.avrcp_connected = false;
    s_media_info.state = BLUETOOTH_MEDIA_STOPPED;
    s_media_info.title[0] = '\0';
    s_media_info.artist[0] = '\0';
    s_media_info.album[0] = '\0';
    s_media_info.duration_ms = 0;
    s_media_info.position_ms = 0;
    ++s_media_info.revision;
    taskEXIT_CRITICAL(&s_media_lock);
    s_peer_connected = false;

    esp_err_t err = esp_a2d_sink_deinit();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_avrc_ct_deinit();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_avrc_tg_deinit();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_bluedroid_disable();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_bluedroid_deinit();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_bt_controller_disable();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_bt_controller_deinit();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    s_bt_enabled = false;
    ESP_LOGI(TAG, "Bluetooth disabled by remote control; Wi-Fi remains enabled");
    return ESP_OK;
}

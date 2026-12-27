#include "screen_link.h"
#include "audio_output.h"
#include "bluetooth_audio.h"
#include "board_i2c.h"
#include "device_protocol.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "fm_radio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "power_monitor.h"
#include "screen_prompt_buffer.h"
#include "lamp_control.h"
#include "rtc_clock.h"
#include "speaker_config.h"
#include <inttypes.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include "wifi_link_config.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "lwip/tcp.h"
static int link_socket = -1;
static volatile bool wifi_ready;
static uint32_t boot_session, tx_sequence;
static dc_dedup_t dedup;
static uint32_t good, bad, timeout_count, busy_count;
static screen_prompt_buffer_t screen_prompt;
static int64_t media_refresh_due;
static portMUX_TYPE test_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t test_pause_until;
void screen_link_pause_for_touch_test(void)
{
    int64_t until = esp_timer_get_time() + 60000000LL;
    taskENTER_CRITICAL(&test_lock);
    test_pause_until = until;
    taskEXIT_CRITICAL(&test_lock);
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) wifi_ready=false;
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) wifi_ready=true;
}
static bool transfer_all(int fd, uint8_t *p, size_t n, bool sending)
{
    while (n) {
        int r = sending ? send(fd, p, n, 0) : recv(fd, p, n, 0);
        if (r <= 0) return false;
        p += r; n -= r;
    }
    return true;
}
static esp_err_t write_message(dc_message_t *m)
{
    uint8_t bytes[64]; m->session=boot_session;
    return dc_encode(m,bytes) && transfer_all(link_socket,bytes,sizeof(bytes),true) ? ESP_OK : ESP_FAIL;
}
static esp_err_t read_message(dc_message_t *m)
{
    uint8_t bytes[64];
    return transfer_all(link_socket,bytes,sizeof(bytes),false) && dc_decode(bytes,sizeof(bytes),m) ? ESP_OK : ESP_FAIL;
}
static bool connect_peer(void)
{
    if (!wifi_ready) return false;
    int fd=socket(AF_INET,SOCK_STREAM,IPPROTO_IP); if(fd<0) return false;
    struct timeval timeout={.tv_sec=2,.tv_usec=0};
    setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
    setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
    int one=1; setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof(one));
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(LINK_TCP_PORT)};
    addr.sin_addr.s_addr=inet_addr("192.168.4.1");
    if(connect(fd,(struct sockaddr*)&addr,sizeof(addr))!=0) { close(fd); return false; }
    link_socket=fd; ESP_LOGI("screen_link","TCP connected"); return true;
}
static void disconnect_peer(void)
{
    if(link_socket>=0) { shutdown(link_socket,SHUT_RDWR); close(link_socket); link_socket=-1; }
}
uint8_t screen_link_execute(const dc_message_t *m)
{
#if SPEAKER_LINK_TEST_ONLY
    (void)m;
    return DC_UNSUPPORTED;
#else
    if (!m->length)
        return DC_INVALID;
    uint8_t op = m->payload[0];
    if (op == DC_PROMPT_CHUNK) {
        if (m->length < 4) return DC_INVALID;
        return screen_prompt_write(&screen_prompt, dc_get16(m->payload + 1),
            m->payload + 3, m->length - 3, esp_timer_get_time()) ? DC_OK : DC_INVALID;
    }
    if (m->length != 5) return DC_INVALID;
    uint32_t arg = dc_get32(m->payload + 1);
    esp_err_t e = ESP_ERR_NOT_SUPPORTED;
    speaker_status_t st;
    audio_output_get_status(&st);
    switch (op)
    {
    case DC_PROMPT_BEGIN:
        if (st.prompt_active && st.prompt == SPEAKER_PROMPT_SCREEN_PCM) return DC_BUSY;
        if (!arg || (arg & 1U) || arg > SCREEN_PROMPT_MAX_BYTES) return DC_INVALID;
        if (!screen_prompt.data) screen_prompt.data = malloc(SCREEN_PROMPT_MAX_BYTES);
        if (!screen_prompt.data) return DC_NOT_READY;
        return screen_prompt_begin(&screen_prompt, arg, esp_timer_get_time()) ? DC_OK : DC_INVALID;
    case DC_PROMPT_COMMIT:
        return screen_prompt_commit(&screen_prompt, arg, esp_timer_get_time()) ? DC_OK : DC_INVALID;
    case DC_ALARM_PLAY:
        if (arg != 30000U) return DC_INVALID;
        if (!screen_prompt.ready) return DC_NOT_READY;
        e = audio_output_play_priority_pcm_loop(screen_prompt.data, screen_prompt.expected, arg);
        if (e == ESP_ERR_INVALID_STATE) return DC_BUSY;
        return e == ESP_OK ? DC_ACCEPTED : DC_NOT_READY;
    case DC_ALARM_STOP:
        if (arg) return DC_INVALID;
        audio_output_stop_priority_pcm();
        return DC_OK;
    case DC_LAMP_LEVEL:
        if (arg > 3U) return DC_INVALID;
        e=lamp_set_level((uint8_t)arg);
        return e == ESP_OK ? DC_OK : e == ESP_ERR_INVALID_STATE ? DC_NOT_READY : DC_FAILED;
    case DC_PLAY:
    case DC_PAUSE:
    case DC_NEXT:
    case DC_PREVIOUS:
        if (!bluetooth_audio_is_enabled())
            return DC_NOT_READY;
        e = bluetooth_audio_media_control(op == DC_PLAY    ? BLUETOOTH_MEDIA_CMD_PLAY
                                          : op == DC_PAUSE ? BLUETOOTH_MEDIA_CMD_PAUSE
                                          : op == DC_NEXT  ? BLUETOOTH_MEDIA_CMD_NEXT
                                                           : BLUETOOTH_MEDIA_CMD_PREVIOUS);
        if (e == ESP_OK) media_refresh_due = esp_timer_get_time() + 1000000;
        break;
    case DC_VOLUME:
        if (arg > 127)
            return DC_INVALID;
        audio_output_set_volume((uint8_t)arg);
        return audio_output_get_volume() == arg ? DC_OK : DC_FAILED;
    case DC_VOLUME_STEP: {
        int32_t delta = (int32_t)arg;
        if (delta < -8 || delta > 8)
            return DC_INVALID;
        int target = (int)audio_output_get_volume() + delta;
        if (target < 0)
            target = 0;
        if (target > 127)
            target = 127;
        audio_output_set_volume((uint8_t)target);
        return DC_OK;
    }
    case DC_SOURCE:
        if (arg > 1)
            return DC_INVALID;
        e = bluetooth_audio_set_enabled(arg != 0);
        break;
    case DC_FREQUENCY:
        if (arg < 875 || arg > 1080)
            return DC_INVALID;
        e = fm_radio_set_frequency((uint16_t)arg);
        break;
    case DC_SEEK:
        if (arg > 1)
            return DC_INVALID;
        e = fm_radio_command(arg ? '>' : '<');
        break;
    case DC_SCAN:
        e = fm_radio_command('A');
        break;
    case DC_SCAN_CANCEL:
        return DC_UNSUPPORTED; // 原驱动没有安全取消接口，绝不伪造成功。
    case DC_RTC_SET: {
        if (arg >= 1440)
            return DC_INVALID;
        struct tm t;
        bool valid = false;
        e = rtc_clock_get_time(&t, &valid);
        if (e != ESP_OK || !valid)
            return DC_NOT_READY;
        t.tm_hour = arg / 60;
        t.tm_min = arg % 60;
        t.tm_sec = 0;
        e = rtc_clock_set_time(&t);
        break;
    }
    default:
        return DC_UNSUPPORTED;
    }
    if (e == ESP_OK)
        return (op == DC_RTC_SET) ? DC_OK : DC_ACCEPTED;
    return e == ESP_ERR_INVALID_STATE ? DC_NOT_READY : e == ESP_ERR_TIMEOUT ? DC_BUSY : DC_FAILED;
#endif
}
void screen_link_collect_state(dc_state_t *s)
{
    memset(s, 0, sizeof(*s));
    speaker_status_t a;
    audio_output_get_status(&a);
    bluetooth_media_info_t b;
    bluetooth_audio_get_media_info(&b);
    s->valid = DC_V_BT | DC_V_VOLUME;
    s->uptime_s = esp_timer_get_time() / 1000000;
    s->connected = a.a2dp_connected;
    s->playing = b.state != BLUETOOTH_MEDIA_UNKNOWN ? b.state == BLUETOOTH_MEDIA_PLAYING :
                 (a.source == AUDIO_SOURCE_BLUETOOTH && a.playing);
    s->volume = a.volume;
    s->source = bluetooth_audio_is_enabled();
    if (lamp_get_level(&s->lamp_level)) s->valid |= DC_V_LAMP;
    fm_radio_status_t f;
    fm_radio_get_status(&f);
    s->fm_busy = f.busy;
    s->fm_count = f.preset_count;
    s->fm_result = f.last_result;
    if (f.valid)
    {
        s->valid |= DC_V_FM;
        s->fm_frequency = f.frequency;
    }
    // RTC有自己的短超时共享锁；搜台静默阶段跳过传感器，避免无意义等待。
    if (!f.busy)
    {
        struct tm t;
        bool valid = false;
        if (rtc_clock_get_time(&t, &valid) == ESP_OK && valid)
        {
            s->valid |= DC_V_RTC;
            s->year = t.tm_year + 1900;
            s->month = t.tm_mon + 1;
            s->day = t.tm_mday;
            s->hour = t.tm_hour;
            s->minute = t.tm_min;
            s->second = t.tm_sec;
        }
    }
    power_monitor_sample(s);
}
static void worker(void *unused)
{
    (void)unused;
    bool identified = false;
    int64_t hello_at = 0, meta_at = 0, log_at = 0, media_check_at = 0, wifi_retry_at = 0;
    unsigned meta_chunk = 0;
    uint32_t counter = 0;
    for (;;)
    {
        int64_t now = esp_timer_get_time();
        if (!wifi_ready && now >= wifi_retry_at) {
            wifi_retry_at=now+5000000;
            (void)esp_wifi_connect();
        }
        taskENTER_CRITICAL(&test_lock);
        bool test_paused = now < test_pause_until;
        taskEXIT_CRITICAL(&test_lock);
        if (test_paused) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
        screen_prompt_expire(&screen_prompt, now);
        if (media_refresh_due && now >= media_refresh_due) {
            media_refresh_due = 0;
            (void)bluetooth_audio_request_media_info();
            media_check_at = now;
        } else if (!screen_prompt.receiving && now - media_check_at >= 30000000) {
            bluetooth_media_info_t info;
            bluetooth_audio_get_media_info(&info);
            if (info.avrcp_connected) (void)bluetooth_audio_request_media_info();
            media_check_at = now;
        }
        uint32_t busy_before = busy_count;
        if (now - log_at > 10000000)
        {
            log_at = now;
            uint32_t attempts = good + timeout_count;
            ESP_LOGI("screen_link", "ok=%lu failure=%lu success_x10000=%lu bad=%lu bus_busy=%lu heap=%lu min_heap=%lu stack=%u",
                     (unsigned long)good, (unsigned long)timeout_count,
                     (unsigned long)(attempts ? (uint64_t)good * 10000 / attempts : 0),
                     (unsigned long)bad, (unsigned long)busy_count,
                     (unsigned long)esp_get_free_heap_size(), (unsigned long)esp_get_minimum_free_heap_size(),
                     (unsigned)uxTaskGetStackHighWaterMark(NULL));
        }
        dc_message_t m = {0}, reply = {0};
        if (!identified) {
            if (!connect_peer()) {
                dc_state_t power={0}; power_monitor_sample(&power);
                vTaskDelay(pdMS_TO_TICKS(1000)); continue;
            }
            identified=true; hello_at=0;
        }
        if (!hello_at || now - hello_at > 1000000)
        {
            m.type = DC_HELLO;
            m.sequence = ++tx_sequence;
            if (write_message(&m) != ESP_OK)
                goto failed;
            hello_at = now;
        }
        m = (dc_message_t){0};
        m.sequence = ++tx_sequence;
#if SPEAKER_LINK_TEST_ONLY
        m.type = DC_TEST;
        m.length = 4;
        dc_put32(m.payload, ++counter);
#else
        dc_state_t s;
        screen_link_collect_state(&s);
        dc_pack_state(&s, &m);
#endif
        if (write_message(&m) != ESP_OK)
            goto failed;
        m = (dc_message_t){.type = DC_POLL, .sequence = ++tx_sequence};
        if (write_message(&m) != ESP_OK)
            goto failed;
        // STOP后留处理窗口；等待期间释放总线，禁止依赖任意重复起始事务。
        vTaskDelay(pdMS_TO_TICKS(10));
        if (read_message(&reply) != ESP_OK)
            goto failed;
        ++good;
        if (reply.type == DC_ERROR)
        {
            identified = false;
            continue;
        }
        if (reply.type == DC_COMMAND)
        {
            uint8_t result;
            if (dc_is_duplicate(&dedup, &reply))
                result = dedup.result;
            else
            {
                result = screen_link_execute(&reply);
                dc_remember(&dedup, &reply, result);
            }
            m = (dc_message_t){.type = DC_ACK, .sequence = reply.sequence, .length = 5};
            dc_put32(m.payload, reply.session);
            m.payload[4] = result;
            if (write_message(&m) != ESP_OK)
                goto failed;
        }
        if (reply.type == DC_TEST && reply.length == 4)
            ESP_LOGI("screen_link", "counter echo=%" PRIu32, dc_get32(reply.payload));
        if (now - meta_at > 1000000)
        {
            bluetooth_media_info_t info;
            bluetooth_audio_get_media_info(&info);
            unsigned offset = (meta_chunk % 2) * 40;
            const char *text = meta_chunk < 2 ? info.title : info.artist;
            size_t length = strnlen(text, 64), n = length > offset ? length - offset : 0;
            if (n > 40)
                n = 40;
            m = (dc_message_t){.type = DC_METADATA, .length = (uint8_t)(2 + n), .sequence = ++tx_sequence};
            m.payload[0] = meta_chunk / 2;
            m.payload[1] = offset;
            memcpy(m.payload + 2, text + offset, n);
            if (write_message(&m) != ESP_OK)
                goto failed;
            meta_chunk = (meta_chunk + 1) % 4;
            meta_at = now;
        }
        (void)counter;
        vTaskDelay(pdMS_TO_TICKS(SPEAKER_LINK_TEST_ONLY ? 1000 : screen_prompt.receiving ? 25 : 200));
        continue;
    failed:
        if (busy_before == busy_count) ++timeout_count;
        fm_radio_status_t fm;
        fm_radio_get_status(&fm);
        disconnect_peer(); identified = false;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
esp_err_t screen_link_init(void)
{
    if (!board_i2c_bus()) return ESP_ERR_INVALID_STATE;
    boot_session=esp_random(); if (!boot_session) boot_session=1;
    esp_err_t e=power_monitor_init(); if(e!=ESP_OK) return e;
    e=esp_netif_init(); if(e!=ESP_OK) return e;
    e=esp_event_loop_create_default(); if(e!=ESP_OK && e!=ESP_ERR_INVALID_STATE) return e;
    if (!esp_netif_create_default_wifi_sta()) return ESP_ERR_NO_MEM;
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();
    e=esp_wifi_init(&init); if(e!=ESP_OK) return e;
    e=esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,wifi_event,NULL); if(e!=ESP_OK) return e;
    e=esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,wifi_event,NULL); if(e!=ESP_OK) return e;
    wifi_config_t cfg={0};
    strlcpy((char*)cfg.sta.ssid,LINK_WIFI_SSID,sizeof(cfg.sta.ssid));
    strlcpy((char*)cfg.sta.password,LINK_WIFI_PASSWORD,sizeof(cfg.sta.password));
    cfg.sta.threshold.authmode=WIFI_AUTH_WPA2_PSK;
    e=esp_wifi_set_storage(WIFI_STORAGE_RAM); if(e!=ESP_OK) return e;
    e=esp_wifi_set_mode(WIFI_MODE_STA); if(e!=ESP_OK) return e;
    e=esp_wifi_set_config(WIFI_IF_STA,&cfg); if(e!=ESP_OK) return e;
    e=esp_wifi_start(); if(e!=ESP_OK) return e;
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    return xTaskCreate(worker,"ScreenLink",6144,NULL,1,NULL)==pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

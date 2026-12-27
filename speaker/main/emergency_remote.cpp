#include "emergency_remote.h"
#include "esp_attr.h"
#include "emergency_power_display.h"
extern "C" {
#include "audio_output.h"
#include "fm_audio.h"
#include "driver/gpio.h"
#include "bluetooth_audio.h"
#include "board_i2c.h"
#include "device_protocol.h"
#include "fm_radio.h"
#include "power_monitor.h"
#include "lamp_control.h"
#include "rtc_clock.h"
#include "screen_link.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "cJSON.h"
}
#include <cstdio>
#include "driver/gpio.h"
#include <cstdlib>
#include <cstring>
#include <cmath>

#include "control_page.h"
#include "port.hpp"
#include "backup.hpp"
#include <initializer_list>
namespace {
constexpr char SSID[]="NUAA-Speaker-Direct";
constexpr char PASSWORD[]="E02-demo-2026";
constexpr char TAG[]="emergency_remote";
constexpr int64_t SECOND=1000000LL;
SemaphoreHandle_t lock;
httpd_handle_t server;
dc_state_t state{};
PowerDisplay battery;
int percent=-1, clock_minute=-1, alarm_minute=420, last_alarm_day=-1;
bool alarm_enabled=false, alarm_ringing=false;
int64_t ring_until=0, snooze_until=0;
uint16_t presets[3]={972,953,1047};
/* 200 ms, 16 kHz signed mono: repeat for a short audible alarm. */
// Refilled at boot. Keep background alarm data out of the Bluetooth heap.
RTC_SLOW_ATTR int16_t alarm_pcm[3200];

bool take() { return lock && xSemaphoreTake(lock,pdMS_TO_TICKS(300))==pdTRUE; }
void give() { xSemaphoreGive(lock); }
void load_settings() {
    nvs_handle_t h; if(nvs_open("emergency",NVS_READONLY,&h)!=ESP_OK)return;
    uint16_t saved[3];size_t size=sizeof(saved);
    if(nvs_get_blob(h,"ly_presets",saved,&size)==ESP_OK && size==sizeof(saved))memcpy(presets,saved,size);
    uint16_t minutes=420; uint8_t enabled=0;
    (void)nvs_get_u16(h,"alarm_min",&minutes); (void)nvs_get_u8(h,"alarm_on",&enabled);
    alarm_minute=minutes<1440?minutes:420; alarm_enabled=enabled==1;
    nvs_close(h);
}
bool save_settings(const uint16_t *p,int minute,bool enabled) {
    nvs_handle_t h; esp_err_t e=nvs_open("emergency",NVS_READWRITE,&h); if(e!=ESP_OK)return false;
    e=nvs_set_blob(h,"ly_presets",p,sizeof(presets));
    if(e==ESP_OK)e=nvs_set_u16(h,"alarm_min",minute);
    if(e==ESP_OK)e=nvs_set_u8(h,"alarm_on",enabled?1:0);
    if(e==ESP_OK)e=nvs_commit(h);
    nvs_close(h); return e==ESP_OK;
}
void stop_ring(bool snooze,int64_t now) {
    audio_output_stop_priority_pcm(); alarm_ringing=false; ring_until=0;
    snooze_until=snooze?now+300*SECOND:0;
}
namespace wired {static void worker(void*);}
void task(void *) {

    int64_t last_rtc_us=0;
    time_t last_rtc_epoch=0;
    for(;;) {
        dc_state_t sample{}; screen_link_collect_state(&sample);
        const int64_t now=esp_timer_get_time();
        struct tm tm{}; bool rtc_ok=false;
        if(sample.valid&DC_V_RTC) {
            tm.tm_year=sample.year-1900;tm.tm_mon=sample.month-1;tm.tm_mday=sample.day;
            tm.tm_hour=sample.hour;tm.tm_min=sample.minute;tm.tm_sec=sample.second;tm.tm_isdst=-1;
            last_rtc_epoch=mktime(&tm);last_rtc_us=now;rtc_ok=last_rtc_epoch!=(time_t)-1;
        } else if(last_rtc_us && now>=last_rtc_us && now-last_rtc_us<300*SECOND) {
            time_t predicted=last_rtc_epoch+(now-last_rtc_us)/SECOND;
            rtc_ok=localtime_r(&predicted,&tm)!=nullptr;
        }
        if(take()) {
            state=sample;
            if(sample.valid&DC_V_BATTERY){
                bool plugged=(sample.valid&DC_V_INPUT)&&sample.input_present;
                bool active=plugged&&(sample.valid&DC_V_CHARGE)&&(sample.charge==1||sample.charge==2);
                bool done=plugged&&(sample.valid&DC_V_CHARGE)&&sample.charge==3;
                bool load=sample.playing||sample.qi_active||((sample.valid&DC_V_FM)!=0);
                battery.sample(sample.battery_mv,power_battery_timestamp(),load,active,done);
                percent=battery.shown;
            }else percent=-1;
            static int64_t report=0;
            if(now>=report){
                report=now+SECOND;
                ESP_LOGI(TAG,"PWR mv=%u soc=%d in=%u phase=%u qi=%u ma=%d bus=%u flags=%x",
                    sample.battery_mv,percent,sample.input_present,sample.charge,sample.qi_active,
                    int(sample.current_ma),sample.bus_mv,unsigned(sample.valid));
            }
            clock_minute=rtc_ok?tm.tm_hour*60+tm.tm_min:-1;
            if(alarm_ringing && now>=ring_until) stop_ring(true,now);
            const int day=rtc_ok?((tm.tm_year+1900)*400+tm.tm_mon*32+tm.tm_mday):-1;
            const bool scheduled=alarm_enabled && rtc_ok && clock_minute==alarm_minute && day!=last_alarm_day && !snooze_until;
            const bool snoozed=alarm_enabled && snooze_until && now>=snooze_until;
            if(!alarm_ringing && (scheduled||snoozed)) {
                esp_err_t e=audio_output_play_priority_pcm_loop(reinterpret_cast<const uint8_t *>(alarm_pcm),sizeof(alarm_pcm),30000);
                if(e==ESP_OK) { alarm_ringing=true;ring_until=now+30*SECOND;snooze_until=0;if(scheduled)last_alarm_day=day; }
            }
            give();
        }

        wired::worker(nullptr);
    }
}
bool auth(httpd_req_t *r) {
    char key[64]{};if(httpd_req_get_hdr_value_str(r,"X-Speaker-Key",key,sizeof(key))!=ESP_OK)return false;
    return strlen(key)==strlen(PASSWORD) && strcmp(key,PASSWORD)==0;
}
esp_err_t reject(httpd_req_t *r,const char *status,const char *msg) { httpd_resp_set_status(r,status);httpd_resp_set_hdr(r,"Cache-Control","no-store");return httpd_resp_sendstr(r,msg); }
esp_err_t json(httpd_req_t *r,cJSON *o) {
    if(!o)return reject(r,"500 Internal Server Error","out of memory");
    char *s=cJSON_PrintUnformatted(o);cJSON_Delete(o);if(!s)return reject(r,"500 Internal Server Error","out of memory");
    httpd_resp_set_hdr(r,"Cache-Control","no-store");httpd_resp_set_type(r,"application/json; charset=utf-8");
    esp_err_t e=httpd_resp_sendstr(r,s);free(s);return e;
}
esp_err_t device(httpd_req_t *r) {
    ESP_LOGI(TAG,"Phone discovery request");
    uint8_t mac[6]{};esp_read_mac(mac,ESP_MAC_WIFI_SOFTAP);char id[16];
    snprintf(id,sizeof(id),"%02x%02x%02x%02x%02x%02x",mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
    cJSON *o=cJSON_CreateObject();if(!o)return ESP_FAIL;
    cJSON_AddStringToObject(o,"id",id);cJSON_AddStringToObject(o,"name","E02");cJSON_AddNumberToObject(o,"protocol",1);cJSON_AddStringToObject(o,"transport","http-tcp");return json(r,o);
}
cJSON *snapshot() {
    if(!lock||xSemaphoreTake(lock,pdMS_TO_TICKS(6))!=pdTRUE)return nullptr;
    dc_state_t s=state;int pct=percent,clock=clock_minute,alarm=alarm_minute;bool enabled=alarm_enabled,ringing=alarm_ringing,snoozed=snooze_until!=0;
    uint16_t stations[3];memcpy(stations,presets,sizeof(stations));give();
    bluetooth_media_info_t m{};bluetooth_audio_get_media_info(&m);
    cJSON *o=cJSON_CreateObject();if(!o)return nullptr;
    fm_radio_status_t f{};fm_radio_get_status(&f);
    fm_audio_status_t rx{};fm_audio_get_status(&rx);

    cJSON_AddStringToObject(o,"source",f.valid?"fm":bluetooth_audio_is_enabled()?"bt":"standby");
    if(f.valid)s.valid|=DC_V_FM;else s.valid&=~DC_V_FM;
    lamp_get_level(&s.lamp_level);
    cJSON_AddNumberToObject(o,"fm_dbuv",f.level/10.0);cJSON_AddNumberToObject(o,"fm_noise",f.noise/10.0);
    cJSON_AddNumberToObject(o,"fm_result",f.last_result);cJSON_AddNumberToObject(o,"fm_rate",rx.enabled?rx.sample_rate:0);
    cJSON_AddNumberToObject(o,"fm_peak",rx.enabled?rx.peak:0);
    cJSON_AddNumberToObject(o,"uptime_s",s.uptime_s);
    cJSON_AddNumberToObject(o,"charge_ma",s.charge_ma);cJSON_AddNumberToObject(o,"qi_mv",s.bus_mv);
    cJSON_AddNumberToObject(o,"clock_second",s.second);
    cJSON_AddNumberToObject(o,"date",s.year*10000+s.month*100+s.day);
    cJSON_AddBoolToObject(o,"online",true);cJSON_AddNumberToObject(o,"valid",s.valid);cJSON_AddNumberToObject(o,"last_result",0);
    cJSON_AddBoolToObject(o,"connected",s.connected);cJSON_AddBoolToObject(o,"playing",s.playing);cJSON_AddNumberToObject(o,"volume",s.volume);cJSON_AddBoolToObject(o,"bluetooth_enabled",s.source);
    speaker_status_t audio{};audio_output_get_status(&audio);
    cJSON_SetBoolValue(cJSON_GetObjectItem(o,"connected"),audio.a2dp_connected);
    cJSON_SetBoolValue(cJSON_GetObjectItem(o,"playing"),m.state==BLUETOOTH_MEDIA_UNKNOWN?audio.playing:m.state==BLUETOOTH_MEDIA_PLAYING);
    cJSON_SetBoolValue(cJSON_GetObjectItem(o,"bluetooth_enabled"),bluetooth_audio_is_enabled());
    cJSON_SetNumberValue(cJSON_GetObjectItem(o,"volume"),audio.volume);
    cJSON_AddNumberToObject(o,"track_rev",m.track_rev);
    cJSON_AddNumberToObject(o,"duration_ms",m.duration_ms);
    cJSON_AddNumberToObject(o,"position_ms",m.position_ms);
    cJSON_AddBoolToObject(o,"meta_pending",m.avrcp_connected&&!m.title[0]&&m.pending);
    cJSON_AddStringToObject(o,"title",m.title);cJSON_AddStringToObject(o,"artist",m.artist);
    cJSON_AddNumberToObject(o,"battery_percent",pct);cJSON_AddNumberToObject(o,"battery_mv",s.battery_mv);cJSON_AddNumberToObject(o,"charge",s.charge);
    cJSON_AddBoolToObject(o,"input_present",s.input_present);cJSON_AddNumberToObject(o,"input_type",s.input_type);cJSON_AddBoolToObject(o,"qi_active",s.qi_active);
    cJSON_AddNumberToObject(o,"qi_current_ma",s.current_ma);cJSON_AddNumberToObject(o,"lamp",s.lamp_level);cJSON_AddNumberToObject(o,"fm_frequency",f.frequency);cJSON_AddBoolToObject(o,"fm_busy",f.busy);
    cJSON_AddBoolToObject(o,"scanning",f.scanning);
    cJSON_AddNumberToObject(o,"scan_id",f.scan_id);
    char bits[53]={};const char hex[]="0123456789abcdef";
    for(int i=0;i<52;i++)bits[i]=hex[(f.scan_bits[i/2]>>(4*(i%2)))&15];
    cJSON_AddStringToObject(o,"scan_bits",bits);
    cJSON *a=cJSON_AddArrayToObject(o,"presets");if(a)for(auto f:stations)cJSON_AddItemToArray(a,cJSON_CreateNumber(f));
    cJSON_AddNumberToObject(o,"clock_minute",clock);cJSON_AddNumberToObject(o,"alarm_minute",alarm);cJSON_AddBoolToObject(o,"alarm_enabled",enabled);cJSON_AddBoolToObject(o,"alarm_ringing",ringing);cJSON_AddBoolToObject(o,"alarm_snoozed",snoozed);
    return o;
}
esp_err_t get_state(httpd_req_t *r){
    if(!auth(r))return reject(r,"401 Unauthorized","invalid key");
    static unsigned requests=0,errors=0;
    static int64_t previous=0;
    static unsigned maxUs=0;
    int64_t t=esp_timer_get_time();
    auto result=json(r,snapshot());
    unsigned elapsed=unsigned(esp_timer_get_time()-t);
    if(elapsed>maxUs)maxUs=elapsed;
    if(result!=ESP_OK)++errors;
    if(++requests==1||requests%20==0){
        ESP_LOGI(TAG,"WiFi state requests=%u errors=%u gap_ms=%u max_handler_us=%u",requests,errors,previous?unsigned((t-previous)/1000):0,maxUs);
        maxUs=0;
    }
    previous=t;
    return result;
}
int execute(const char *op,int value,const char *datetime) {
    if(!strcmp(op,"source_fm")||!strcmp(op,"source_bt")||(!strcmp(op,"bluetooth")&&value==1)){
        fm_radio_status_t f{};fm_radio_get_status(&f);
        if(f.busy)return DC_BUSY;
        if(!strcmp(op,"source_fm")){
            if(f.valid)return DC_OK;
            return fm_radio_command('F')==ESP_OK?DC_ACCEPTED:DC_BUSY;
        }
        if(!f.valid&&bluetooth_audio_is_enabled())return DC_OK;
        if(!bluetooth_audio_is_enabled() && bluetooth_audio_set_enabled(true)!=ESP_OK)return DC_NOT_READY;
        return fm_radio_command('T')==ESP_OK?DC_ACCEPTED:DC_BUSY;
    }
    if(!strcmp(op,"clock_sync")) {
        int y,mo,d,h,mi,s;char extra;
        if(!datetime || sscanf(datetime,"%d-%d-%d %d:%d:%d%c",&y,&mo,&d,&h,&mi,&s,&extra)!=6)return DC_INVALID;
        struct tm t{};t.tm_year=y-1900;t.tm_mon=mo-1;t.tm_mday=d;t.tm_hour=h;t.tm_min=mi;t.tm_sec=s;
        return rtc_clock_set_time(&t)==ESP_OK?DC_OK:DC_NOT_READY;
    }
    if(!strcmp(op,"preset_save") || !strcmp(op,"preset_select") || !strcmp(op,"alarm_set") || !strcmp(op,"alarm_enable") || !strcmp(op,"alarm_stop") || !strcmp(op,"alarm_snooze")) {
        if(!take())return DC_BUSY;
        int ret=DC_INVALID;
        if(!strcmp(op,"preset_select") && value>=0 && value<3) {
            uint16_t f=presets[value];give();return f && fm_radio_set_frequency(f)==ESP_OK?DC_ACCEPTED:DC_NOT_READY;
        }
        fm_radio_status_t now_fm{};fm_radio_get_status(&now_fm);
        if(!strcmp(op,"preset_save") && value>=0 && value<3 && now_fm.valid && !now_fm.busy) {
            uint16_t next[3];memcpy(next,presets,sizeof(next));next[value]=now_fm.frequency;
            if(save_settings(next,alarm_minute,alarm_enabled)){memcpy(presets,next,sizeof(next));ret=DC_OK;}else ret=DC_FAILED;
        } else if(!strcmp(op,"alarm_set") && value>=0 && value<1440 && !alarm_ringing) {
            if(save_settings(presets,value,alarm_enabled)){alarm_minute=value;snooze_until=0;ret=DC_OK;}else ret=DC_FAILED;
        } else if(!strcmp(op,"alarm_enable") && (value==0||value==1) && !alarm_ringing) {
            if(value && clock_minute<0)ret=DC_NOT_READY;
            else if(save_settings(presets,alarm_minute,value!=0)){alarm_enabled=value!=0;if(!value)snooze_until=0;ret=DC_OK;}else ret=DC_FAILED;
        } else if(!strcmp(op,"alarm_stop") && (alarm_ringing || snooze_until)) {stop_ring(false,esp_timer_get_time());ret=DC_OK;
        } else if(!strcmp(op,"alarm_snooze") && alarm_ringing){stop_ring(true,esp_timer_get_time());ret=DC_OK;}
        give();return ret;
    }
    struct Mapping { const char *name;uint8_t op;int min,max;bool value; };
    static constexpr Mapping map[]={ {"play",DC_PLAY,0,0,false},{"pause",DC_PAUSE,0,0,false},{"next",DC_NEXT,0,0,false},{"previous",DC_PREVIOUS,0,0,false},{"volume",DC_VOLUME,0,127,true},{"bluetooth",DC_SOURCE,0,1,true},{"lamp",DC_LAMP_LEVEL,0,3,true},{"fm_tune",DC_FREQUENCY,875,1080,true},{"fm_seek",DC_SEEK,0,1,true},{"fm_scan",DC_SCAN,0,0,false},{"clock_set",DC_RTC_SET,0,1439,true} };
    for(const auto &m:map)if(!strcmp(m.name,op)) {
        if(m.value && (value<m.min||value>m.max))return DC_INVALID;
        dc_message_t msg{};msg.length=5;msg.payload[0]=m.op;dc_put32(msg.payload+1,value);return screen_link_execute(&msg);
    }
    return DC_UNSUPPORTED;
}
#include "serial_service.hpp"
esp_err_t command(httpd_req_t *r) {
    if(!auth(r))return reject(r,"401 Unauthorized","invalid key");
    if(r->content_len<=0||r->content_len>256)return reject(r,"400 Bad Request","invalid length");
    char body[257]{};int used=0;while(used<r->content_len){int n=httpd_req_recv(r,body+used,r->content_len-used);if(n<=0)return ESP_FAIL;used+=n;}
    cJSON *root=cJSON_ParseWithLength(body,used);if(!root)return reject(r,"400 Bad Request","invalid JSON");
    cJSON *op=cJSON_GetObjectItemCaseSensitive(root,"op"),*v=cJSON_GetObjectItemCaseSensitive(root,"value"),*dt=cJSON_GetObjectItemCaseSensitive(root,"datetime");
    bool valid=cJSON_IsString(op)&&op->valuestring&&strlen(op->valuestring)<=32;
    bool needs_value=valid && (!strcmp(op->valuestring,"volume")||!strcmp(op->valuestring,"bluetooth")||!strcmp(op->valuestring,"lamp")||!strcmp(op->valuestring,"fm_tune")||!strcmp(op->valuestring,"fm_seek")||!strcmp(op->valuestring,"clock_set")||!strcmp(op->valuestring,"preset_save")||!strcmp(op->valuestring,"preset_select")||!strcmp(op->valuestring,"alarm_set")||!strcmp(op->valuestring,"alarm_enable"));
    if(needs_value && !v)valid=false;
    int val=0;
    if(v){valid=valid && cJSON_IsNumber(v) && v->valuedouble>=-2147483647.0 && v->valuedouble<=2147483647.0;if(valid){val=v->valueint;valid=(double)val==v->valuedouble;}}
    const char *date=cJSON_IsString(dt)?dt->valuestring:nullptr;
    auto t0=esp_timer_get_time();
    int ret=valid?wired::http(op->valuestring,val,date):DC_INVALID;cJSON_Delete(root);
    ESP_LOGI(TAG,"WiFi cmd result=%d handler_us=%u",ret,unsigned(esp_timer_get_time()-t0));
    if(ret!=DC_OK && ret!=DC_ACCEPTED)return reject(r,"409 Conflict",ret==DC_NOT_READY?"not ready":ret==DC_BUSY?"busy":"invalid or failed");
    cJSON *o=cJSON_CreateObject();if(!o)return ESP_FAIL;cJSON_AddBoolToObject(o,"accepted",true);cJSON_AddNumberToObject(o,"result",ret);return json(r,o);
}
}
extern "C" esp_err_t emergency_remote_init(void) {
    if(!board_i2c_bus())return ESP_ERR_INVALID_STATE;
    esp_err_t e=power_monitor_init();if(e!=ESP_OK)ESP_LOGW(TAG,"Power monitoring unavailable: %s",esp_err_to_name(e));
    lock=xSemaphoreCreateMutex();if(!lock)return ESP_ERR_NO_MEM;

    load_settings();
    wired::start();
    for(unsigned i=0;i<3200;i++) { float envelope=i<160?i/160.f:(i>=2720?(3200-i)/480.f:1.f);alarm_pcm[i]=(i<2880)?static_cast<int16_t>(sinf(2.f*3.14159265f*880.f*i/16000.f)*5000.f*envelope):0; }
    /* Alarm and monitoring must keep running even if Wi-Fi or HTTP fails. */
    if(xTaskCreate(task,"emergency",4608,nullptr,2,nullptr)!=pdPASS)return ESP_ERR_NO_MEM;
    e=esp_netif_init();if(e!=ESP_OK)return e;
    e=esp_event_loop_create_default();if(e!=ESP_OK && e!=ESP_ERR_INVALID_STATE)return e;
    if(!esp_netif_create_default_wifi_ap())return ESP_ERR_NO_MEM;
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();init.static_rx_buf_num=4;init.dynamic_rx_buf_num=10;init.dynamic_tx_buf_num=10;init.rx_ba_win=4;e=esp_wifi_init(&init);if(e!=ESP_OK)return e;
    wifi_config_t cfg{};strlcpy(reinterpret_cast<char *>(cfg.ap.ssid),SSID,sizeof(cfg.ap.ssid));strlcpy(reinterpret_cast<char *>(cfg.ap.password),PASSWORD,sizeof(cfg.ap.password));
    cfg.ap.ssid_len=strlen(SSID);cfg.ap.channel=1;cfg.ap.authmode=WIFI_AUTH_WPA2_PSK;cfg.ap.max_connection=2;
    e=esp_wifi_set_storage(WIFI_STORAGE_RAM);if(e==ESP_OK)e=esp_wifi_set_mode(WIFI_MODE_AP);if(e==ESP_OK)e=esp_wifi_set_config(WIFI_IF_AP,&cfg);if(e!=ESP_OK)return e;
    httpd_config_t hc=HTTPD_DEFAULT_CONFIG();hc.server_port=80;hc.max_open_sockets=3;hc.stack_size=5120;
    /* A phone may leave old HTTP sessions behind when switching networks.
     * Reclaim idle sessions and permit reconnecting without restarting. */
    hc.lru_purge_enable=true;
    hc.keep_alive_enable=true;hc.keep_alive_idle=10;hc.keep_alive_interval=3;hc.keep_alive_count=2;
    hc.recv_wait_timeout=1;hc.send_wait_timeout=1;
    hc.open_fn=[](httpd_handle_t,int fd)->esp_err_t{
        int yes=1;setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof yes);return ESP_OK;
    };
    e=httpd_start(&server,&hc);if(e!=ESP_OK)return e;
    httpd_uri_t d{};d.uri="/api/device";d.method=HTTP_GET;d.handler=device;
    httpd_uri_t s{};s.uri="/api/state";s.method=HTTP_GET;s.handler=get_state;
    httpd_uri_t c{};c.uri="/api/command";c.method=HTTP_POST;c.handler=command;
    httpd_uri_t page{};page.uri="/";page.method=HTTP_GET;
    page.handler=[](httpd_req_t *req)->esp_err_t{httpd_resp_set_type(req,"text/html; charset=utf-8");return httpd_resp_sendstr(req,CONTROL_PAGE);};
    e=httpd_register_uri_handler(server,&page);if(e==ESP_OK)e=httpd_register_uri_handler(server,&d);if(e==ESP_OK)e=httpd_register_uri_handler(server,&s);if(e==ESP_OK)e=httpd_register_uri_handler(server,&c);
    if(e!=ESP_OK){httpd_stop(server);return e;}
    wired::backup.enabled.store(true);
    ESP_LOGI(TAG,"WiFi control: screen and phone");return ESP_OK;
}
#include "probe.h"


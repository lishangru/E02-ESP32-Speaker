#include "device_comm.h"
#include "device_state.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "lwip/sockets.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "port.hpp"
#include "nvs.h"
#include "freertos/semphr.h"
#include <atomic>
#include <cstring>
#include <cstdio>
#include <algorithm>
static const char *TAG="BoardLink";
static std::atomic<bool> connected{false};
struct Cmd {uint8_t op;uint32_t value;unsigned epoch;int64_t created;char date[24];};
static QueueHandle_t events;
static void link_event(void*,esp_event_base_t base,int32_t id,void*){
 if(base==IP_EVENT){connected=true;ESP_LOGI(TAG,"WiFi joined");}
 else if(id==WIFI_EVENT_STA_DISCONNECTED){connected=false;}
}
static char reply[4096];
// Only wifiTask owns the socket. Never replay an uncertain command.
static int fd=-1;
static void hangup(){if(fd>=0){close(fd);fd=-1;}}
static cJSON *exchange(const char *body,bool identify=false){
 auto fail=[]()->cJSON*{hangup();return nullptr;};
 int64_t start=sp::ms();
 if(fd<0){
  fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return nullptr;
  timeval to={0,400000};
  setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&to,sizeof to);
  setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&to,sizeof to);
  int yes=1;setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof yes);
  sockaddr_in ip{};ip.sin_family=AF_INET;ip.sin_port=htons(80);ip.sin_addr.s_addr=inet_addr("192.168.4.1");
  if(connect(fd,(sockaddr*)&ip,sizeof ip)!=0)return fail();
 }
 char hdr[512];
 int len=snprintf(hdr,sizeof hdr,"%s /api/%s HTTP/1.1\r\nHost: 192.168.4.1\r\nX-Speaker-Key: E02-demo-2026\r\nContent-Type: application/json\r\nContent-Length: %u\r\nConnection: keep-alive\r\n\r\n%s",body?"POST":"GET",body?"command":identify?"device":"state",body?(unsigned)strlen(body):0,body?body:"");
 if(len<=0||len>=int(sizeof hdr)||send(fd,hdr,len,0)!=len)return fail();
 int n=0;
 while(n<4095&&sp::ms()-start<700){
  int k=recv(fd,reply+n,4095-n,0);if(k<=0)return fail();
  n+=k;reply[n]=0;auto b=strstr(reply,"\r\n\r\n");if(!b)continue;
  auto p=strstr(reply,"Content-Length:");if(!p||p>b)return fail();
  int bytes=atoi(p+15);
  if(bytes<2||bytes>4095)return fail();
  if(n-(b+4-reply)<bytes)continue;
  if(strncmp(reply,"HTTP/1.1 200",12)&&strncmp(reply,"HTTP/1.0 200",12))return fail();
  auto o=cJSON_ParseWithLength(b+4,bytes);
  if(!o)return fail();
  static unsigned samples=0,peak=0,sum=0;
  unsigned elapsed=unsigned(sp::ms()-start);
  if(body)ESP_LOGI(TAG,"command RTT=%u ms",elapsed);
  else{
   sum+=elapsed;if(elapsed>peak)peak=elapsed;
   if(++samples==20){ESP_LOGI(TAG,"WiFi RTT avg=%u max=%u ms",sum/samples,peak);samples=sum=peak=0;}
  }
  return o;
 }
 return fail();
}
static int volume=32;
static void apply(cJSON*o){
 auto field=[&](const char *k){return cJSON_GetObjectItemCaseSensitive(o,k);};
 auto val=[&](const char *k){auto p=field(k);return p?p->valueint:0;};
 auto str=[&](const char *k){char *p=cJSON_GetStringValue(field(k));return p?p:"";};
 DeviceState s{};auto &h=s.hardware;
 h.valid=val("valid");h.source=!strcmp(str("source"),"fm")?1:!strcmp(str("source"),"standby")?2:0;h.connected=val("connected");h.playing=val("playing");h.volume=volume=val("volume");h.fm_busy=val("fm_busy");h.fm_frequency=val("fm_frequency");h.fm_result=val("fm_result");
 s.scanId=val("scan_id");s.scanning=val("scanning");
 strlcpy(s.scanBits,str("scan_bits"),sizeof s.scanBits);
 h.uptime_s=val("uptime_s");
h.lamp_level=val("lamp");h.charge=val("charge");h.input_present=val("input_present");h.input_type=val("input_type");h.qi_active=val("qi_active");h.battery_mv=val("battery_mv");h.charge_ma=val("charge_ma");h.bus_mv=val("qi_mv");h.current_ma=val("qi_current_ma");h.current_role=3;h.power_mw=h.current_ma*h.bus_mv/1000;
 int d=val("date"),m=val("clock_minute");h.year=d/10000;h.month=d/100%100;h.day=d%100;h.hour=m<0?0:m/60;h.minute=m<0?0:m%60;h.second=val("clock_second");
 s.alarm_enabled=val("alarm_enabled");s.alarm_minute=val("alarm_minute");s.ringing=val("alarm_ringing");s.snoozed=val("alarm_snoozed");s.percent=val("battery_percent");s.bt_enabled=val("bluetooth_enabled");
 for(int i=0;i<3;i++){auto p=cJSON_GetArrayItem(field("presets"),i);if(p)s.presets[i]=p->valueint;}
 auto copy=[](char *dest,const char *src){
  size_t n=strlen(src);
  if(n>127){n=127;while(n&&((unsigned char)src[n]&0xc0)==0x80)--n;}
  memcpy(dest,src,n);dest[n]=0;
 };
 copy(s.title,str("title"));copy(s.artist,str("artist"));
 s.duration=val("duration_ms");s.position=val("position_ms");s.pending=val("meta_pending");s.track=val("track_rev");
 s.received_us=esp_timer_get_time();s.online=true;s.peer_session=1;wifi_update(s);
 static int ticks=0;
 if(ticks++%10==0)ESP_LOGI(TAG,"STATE source=%d freq=%d vol=%d battery=%d validity=%lu time=%02d:%02d",h.source,h.fm_frequency,h.volume,h.battery_mv,(unsigned long)h.valid,h.hour,h.minute);

}
static void formatCmd(Cmd c,char *buf,size_t size){
 const char*op=nullptr;int v=(int)c.value;
 switch(c.op){
 case DC_PLAY:op="play";break;case DC_PAUSE:op="pause";break;
 case DC_NEXT:op="next";break;case DC_PREVIOUS:op="previous";break;
 case DC_SOURCE:op=v?"source_fm":"source_bt";break;
 case DC_FREQUENCY:op="fm_tune";break;case DC_SEEK:op="fm_seek";break;case DC_SCAN:op="fm_scan";break;
 case DC_VOLUME_STEP:v=std::clamp(volume+v,0,127);op="volume";break;
 case DC_VOLUME:op="volume";break;case DC_LAMP_LEVEL:op="lamp";break;
 case DC_RTC_SET:op="clock_set";break;case DC_ALARM_STOP:op="alarm_stop";break;
 case 40:op="alarm_set";break;case 41:op="alarm_enable";break;case 42:op="alarm_snooze";break;
 case 43:op="preset_save";break;case 44:op="preset_select";break;
 case 45:op="bluetooth";break;case 46:op="clock_sync";break;default:return;
 }
 snprintf(buf,size,"{\"op\":\"%s\",\"value\":%d}",op,v);
 if(c.op==46){snprintf(buf,size,"{\"op\":\"clock_sync\",\"datetime\":\"%s\"}",c.date);}
}
#include "links.hpp"
bool device_comm_alarm_ready(){return false;}
esp_err_t device_comm_init(){
 events=xQueueCreate(12,sizeof(Cmd));if(!events)return ESP_ERR_NO_MEM;
 ESP_ERROR_CHECK(esp_netif_init());ESP_ERROR_CHECK(esp_event_loop_create_default());
 esp_netif_create_default_wifi_sta();
 wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();ESP_ERROR_CHECK(esp_wifi_init(&cfg));
 esp_event_handler_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,link_event,nullptr);
 esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,link_event,nullptr);
 wifi_config_t sta{};strcpy((char*)sta.sta.ssid,"NUAA-Speaker-Direct");strcpy((char*)sta.sta.password,"E02-demo-2026");sta.sta.threshold.authmode=WIFI_AUTH_WPA2_PSK;
 esp_wifi_set_storage(WIFI_STORAGE_RAM);esp_wifi_set_mode(WIFI_MODE_STA);esp_wifi_set_config(WIFI_IF_STA,&sta);
 // Radio lifecycle is owned by wifiTask, after UART discovery.
 gate=xSemaphoreCreateMutex();if(!gate)return ESP_ERR_NO_MEM;
 forced=true;
 if(xTaskCreate(wifiTask,"speaker_wifi",7168,nullptr,3,nullptr)!=pdPASS)return ESP_ERR_NO_MEM;
 return ESP_OK;
}

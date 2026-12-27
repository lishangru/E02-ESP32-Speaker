// Only the UART task owns serial state. Route changes and WiFi commits
// share a gate; a queued operation is never transferred between links.
static std::atomic<bool> forced{false};
static std::atomic<int> route{0}; // 0 offline, 1 WiFi, 2 serial
static SemaphoreHandle_t gate;
static std::atomic<unsigned> epoch{1};

static void changeRoute(int r){
 if(route==r)return;
 ++epoch;route=r;xQueueReset(events);
 if(!r){DeviceState offline{};wifi_update(offline);}
}
bool wifi_only(){return forced.load();}
int link_route(){return route.load();}
bool set_wifi_only(bool yes){
 nvs_handle_t h;
 if(nvs_open("speaker_link",NVS_READWRITE,&h)!=ESP_OK)return false;
 bool saved=nvs_set_u8(h,"wifi",yes)==ESP_OK&&nvs_commit(h)==ESP_OK;nvs_close(h);
 if(saved)forced=yes;
 return saved;
}
static bool enqueue(uint8_t op,uint32_t v,const char*date){
 if(!events||!route)return false;
 Cmd c{};c.op=op;c.value=v;c.epoch=epoch;c.created=sp::ms();
 if(date)strlcpy(c.date,date,sizeof c.date);
 return xQueueSend(events,&c,0)==pdTRUE;
}
bool setClock(int y,int m,int d,int hour,int min,int sec){
 char date[24];snprintf(date,sizeof date,"%04d-%02d-%02d %02d:%02d:%02d",y,m,d,hour,min,sec);
 return enqueue(46,0,date);
}
bool device_comm_command(uint8_t op,uint32_t v){return enqueue(op,v,nullptr);}
static bool takeCmd(Cmd&c){
 while(xQueueReceive(events,&c,0)==pdTRUE){
  if(c.epoch!=epoch||sp::ms()-c.created>2000)continue;
  if(c.op==DC_VOLUME||c.op==DC_FREQUENCY||c.op==DC_LAMP_LEVEL){
   Cmd n;
   while(xQueuePeek(events,&n,0)&&n.op==c.op&&n.epoch==c.epoch)xQueueReceive(events,&c,0);
  }
  return true;
 }
 return false;
}
static bool stateOK(cJSON*o){
 auto s=sp::str(o,"source");
 return (!strcmp(s,"fm")||!strcmp(s,"bt")||!strcmp(s,"standby"))&&sp::num(o,"volume",999)<=127&&sp::item(o,"valid");
}
static void wifiTask(void*){
 int64_t next=0,join=0;bool verified=false;unsigned misses=0;
 while(esp_wifi_start()!=ESP_OK)vTaskDelay(pdMS_TO_TICKS(900));
 esp_wifi_set_ps(WIFI_PS_NONE);
 while(true){
  vTaskDelay(pdMS_TO_TICKS(8));
  auto now=sp::ms();
  if(!connected){
   hangup();verified=false;next=0;misses=0;
   if(route==1)changeRoute(0);
   if(now>=join){esp_wifi_connect();join=now+1600;}
   vTaskDelay(pdMS_TO_TICKS(70));continue;
  }
  join=0;
  if(!verified){
   if(now<next)continue;
   auto o=exchange(nullptr,true);
   verified=o&&sp::num(o,"protocol")==1&&!strcmp(sp::str(o,"id"),sp::speaker);
   cJSON_Delete(o);
   if(!verified){hangup();next=now+450;continue;}
  }
  Cmd c{};
  if(route==1&&takeCmd(c)){
   char body[128];formatCmd(c,body,sizeof body);
   auto ans=exchange(body);
   device_state_ack(ans&&cJSON_IsTrue(sp::item(ans,"accepted"))?DC_ACCEPTED:DC_UNCERTAIN);
   cJSON_Delete(ans);next=sp::ms()+45;continue;
  }
  if(now<next)continue;
  auto o=exchange(nullptr);
  if(o&&stateOK(o)){
   misses=0;changeRoute(1);apply(o);
   next=sp::ms()+(cJSON_IsTrue(sp::item(o,"playing"))?160:245);
  }else{
   hangup();next=sp::ms()+100;
   if(++misses>=3){changeRoute(0);verified=false;misses=0;}
  }
  cJSON_Delete(o);
 }
}


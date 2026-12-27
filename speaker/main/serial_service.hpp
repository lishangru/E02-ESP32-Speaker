// Included once, inside the remote service namespace.
namespace wired {
struct Job{uint32_t session,ref,num,owner;char op[33],date[24];int value;};
struct Ticket{uint32_t session,ref,num,owner;};
struct Complete{Ticket job;int status;};
static QueueHandle_t commands,results,httpResult;
static sp::Port port;
static sp::History history;
static char peer[17],nonce[17],candidateBoot[17],payload[780];
static uint32_t candidate,rev=1,owner;
static int64_t lastSeen,nextSample;
static uint32_t previous[64]{};
static bool full=false;
static sp::BackupAP backup;
static void serviceAP(){
 static bool running=false;
 static int64_t retry=0;
 auto now=sp::ms();
 if(!backup.enabled.load()||now<retry)return;
 const bool want=true; // Phone AP stays available regardless of UART health.
 if(want==running)return;
 esp_err_t e=want?esp_wifi_start():esp_wifi_stop();
 if(e==ESP_OK){
  running=want;
  ESP_LOGI(TAG,"WiFi AP started");
 }else{
  retry=now+1500;ESP_LOGW(TAG,"AP transition failed: %s",esp_err_to_name(e));
 }
}
static void worker(void*){
 // Use the monitor's sampling interval as an interruptible
 // command wait. Periodic monitoring is not postponed by command bursts.
 if(!commands){serviceAP();vTaskDelay(pdMS_TO_TICKS(500));return;}
 Job j;
 TickType_t start=xTaskGetTickCount();
 while(true){
  serviceAP();
  TickType_t elapsed=xTaskGetTickCount()-start;
  if(elapsed>=pdMS_TO_TICKS(125))break;
  TickType_t wait=pdMS_TO_TICKS(125)-elapsed;
  if(!xQueueReceive(commands,&j,wait>pdMS_TO_TICKS(100)?pdMS_TO_TICKS(100):wait))continue;
  int res=execute(j.op,j.value,j.date[0]?j.date:nullptr);
  if(!j.session){xQueueSend(httpResult,&res,portMAX_DELAY);continue;}
  bool tuner=!strncmp(j.op,"fm_",3)||!strncmp(j.op,"source_",7)||!strcmp(j.op,"preset_select")||(!strcmp(j.op,"bluetooth")&&j.value);
  if(!tuner&&res==DC_ACCEPTED)res=DC_OK;
  Complete c{{j.session,j.ref,j.num,j.owner},res};xQueueSend(results,&c,portMAX_DELAY);
 }
}
static int http(const char*op,int v,const char*date){
 if(!commands)return execute(op,v,date);
 Job j{};strlcpy(j.op,op,sizeof j.op);j.value=v;
 if(date)strlcpy(j.date,date,sizeof j.date);
 if(!xQueueSend(commands,&j,0))return DC_BUSY;
 int r=DC_FAILED;xQueueReceive(httpResult,&r,portMAX_DELAY);return r;
}
static void reply(uint32_t ref,uint32_t n,int status,bool done=false){
 snprintf(payload,sizeof payload,"{\"ref\":%u,\"rid\":\"%s-%08x\",\"result\":%d,\"rev\":%u}",unsigned(ref),peer,unsigned(n),status,unsigned(rev));
 port.send(done?sp::Done:sp::Ack,payload);
}
static void request(cJSON*o){
 auto &rx=port.rx;
 auto id=sp::str(o,"rid");
 if(strlen(id)!=25||strncmp(id,peer,16)||id[16]!='-'||strspn(id+17,"0123456789abcdef")!=8)return;
 uint32_t n=strtoul(id+17,nullptr,16);if(!n)return;
 auto old=history.find(n);
 if(rx.type==sp::Query){reply(rx.seq,n,old?int(old->result):DC_UNCERTAIN);return;}
 if(strlen(rx.body())>256){reply(rx.seq,n,DC_INVALID);return;}
 uint32_t hash=sp::crc((uint8_t*)rx.body(),strlen(rx.body()));
 if(old){reply(rx.seq,n,old->hash==hash?int(old->result):DC_INVALID);return;}
 if(n<=history.high){reply(rx.seq,n,DC_UNCERTAIN);return;}
 auto op=sp::str(o,"op");auto date=sp::str(o,"datetime");
 bool optional=false;
 for(auto k:{"play","pause","previous","next","source_fm","source_bt","fm_scan","alarm_stop","alarm_snooze","clock_sync"})
  if(!strcmp(op,k))optional=true;
 uint32_t val=sp::num(o,"value",optional&&!sp::item(o,"value")?0:UINT32_MAX);
 if(!*op||strlen(op)>32||strlen(date)>19||val>1439||(!strcmp(op,"clock_sync")&&strlen(date)!=19)){
  reply(rx.seq,n,DC_INVALID);return;
 }
 int slot=!strcmp(op,"volume")?0:!strcmp(op,"lamp")?1:!strcmp(op,"fm_tune")?2:-1;
 auto rec=history.reserve(n,hash,sp::ms(),slot);
 if(!rec){reply(rx.seq,n,DC_BUSY);return;}
 Job j{};j.session=port.sid;j.owner=owner;j.ref=rx.seq;j.num=n;j.value=val;strcpy(j.op,op);strcpy(j.date,date);
 if(!xQueueSend(commands,&j,0))rec->result=DC_BUSY;
 reply(rx.seq,n,rec->result);
}
static unsigned greetings,welcomes,syncs,pings,snaps;
static void receive(cJSON*o){
 auto &rx=port.rx;
 if(rx.type==sp::Hello&&!rx.sid){
  ++greetings;auto boot=sp::str(o,"boot"),token=sp::str(o,"nonce");
  if(strcmp(sp::str(o,"want"),sp::speaker)||strcmp(sp::str(o,"screen"),sp::screen)||!sp::hex16(boot)||!sp::hex16(token))return;
  if(strcmp(nonce,token)||strcmp(candidateBoot,boot)||!candidate){
   strcpy(nonce,token);strcpy(candidateBoot,boot);
   do{candidate=esp_random();}while(!candidate||candidate==port.sid);
  }
  snprintf(payload,sizeof payload,"{\"ref\":%u,\"nonce\":\"%s\",\"id\":\"%s\",\"boot\":\"%s\",\"caps\":[\"events\",\"rid\",\"snapshot\"]}",unsigned(rx.seq),nonce,sp::speaker,port.boot);
  auto saved=port.sid;port.sid=candidate;if(port.send(sp::Welcome,payload))++welcomes;port.sid=saved;return;
 }
 if(!rx.sid)return;
 if(rx.type==sp::Sync&&rx.sid==candidate){
  if(strcmp(peer,candidateBoot)){strcpy(peer,candidateBoot);history={};++owner;}
  backup.session();port.sid=candidate;candidate=0;rev=1;full=true;
 }
 if(rx.sid!=port.sid)return;
 lastSeen=sp::ms();
 if(rx.type==sp::Sync){++syncs;full=true;}
 if(rx.type==sp::Ping){
  ++pings;backup.heartbeat(uint32_t(lastSeen),sp::num(o,"rev"),rev);
  snprintf(payload,sizeof payload,"{\"ref\":%u,\"rev\":%u}",unsigned(rx.seq),unsigned(rev));port.send(sp::Pong,payload);
 }
 if(rx.type==sp::Cmd||rx.type==sp::Query)request(o);
}
static bool publish(){
 auto now=snapshot();if(!now)return false;
 // Fixed field order in snapshot(). Cache only fingerprints of encoded
 // values, never retain a second full cJSON tree. A periodic SYNC is full.
 static char chunk[656];
 unsigned total=1;
 bool ok=true;
 for(int pass=0;pass<2&&ok;pass++){
  int used=0;unsigned part=0,field=0;
  auto flush=[&](){
   if(pass){
    if(full)snprintf(payload,sizeof payload,"{\"rev\":%u,\"part\":%u,\"total\":%u,\"data\":{%s}}",unsigned(rev),part,total,chunk);
    else{snprintf(payload,sizeof payload,"{\"base\":%u,\"rev\":%u,\"data\":{%s}}",unsigned(rev),unsigned(rev+1),chunk);++rev;}
    if(!port.send(full?sp::Snap:sp::Event,payload))ok=false;
   }
   ++part;used=0;
  };
  for(auto p=now->child;p&&ok;p=p->next,++field){
   if(field>=64){ok=false;break;}
   auto value=cJSON_PrintUnformatted(p);if(!value){ok=false;break;}
   uint32_t fingerprint=sp::crc((uint8_t*)value,strlen(value))^sp::crc((uint8_t*)p->string,strlen(p->string));
   if(full||previous[field]!=fingerprint){
    int len=strlen(value)+strlen(p->string)+3;
    if(used&&used+len+1>=655)flush();
    if(part>=8||len>=655){cJSON_free(value);ok=false;break;}
    if(pass){
     previous[field]=fingerprint;
     snprintf(chunk+used,656-used,"%s\"%s\":%s",used?",":"",p->string,value);
    }
    used+=len+(used?1:0);
   }
   cJSON_free(value);
  }
  if(ok&&used)flush();
  if(!pass){total=part;if(!part)break;}
 }
 if(full&&ok)++snaps;
 cJSON_Delete(now);full=!ok;return ok;
}
static void run(void*){
 vTaskDelay(pdMS_TO_TICKS(1050));
 constexpr bool wifiOnly=true;
 if(wifiOnly){
  ESP_LOGI(TAG,"WiFi only; UART2 disabled");
  for(;;){bluetooth_media_service();vTaskDelay(pdMS_TO_TICKS(20));}
 }
 gpio_pullup_en(GPIO_NUM_18);
 ESP_LOGI(TAG,"UART2 ready 460800 TX17 RX18, screen UART only");
 uint32_t mediaRev=0;
 for(;;){
  port.pump(receive);
  bluetooth_media_service();
  int64_t now=sp::ms();
  static int64_t reportAt=0;
  if(now>=reportAt){
   reportAt=now+(port.sid?10000:3000);
   ESP_LOGI(TAG,"UARTdiag rx=%u valid=%u tx=%u hello=%u welcome=%u sync=%u snap=%u ping=%u online=%d err=%u line=%u overflow=%u RX18=%d",
     port.bytesIn,port.framesIn,port.framesOut,greetings,welcomes,syncs,snaps,pings,int(port.sid!=0),unsigned(port.rx.errors),port.lineFaults,port.overflow,gpio_get_level(GPIO_NUM_18));
  }
  static uint32_t logged=0;
  static int64_t logAfter=0;
  if(port.rx.errors!=logged && now>=logAfter){
   logged=port.rx.errors;logAfter=now+5000;
   ESP_LOGW(TAG,"UART2 receive errors=%u",unsigned(logged));
  }
  if(port.sid&&now-lastSeen>1500){port.sid=0;full=true;ESP_LOGW(TAG,"UART2 peer timeout");}
  static Complete waiting[8]{};
  for(auto &w:waiting)if(w.job.num){
   fm_radio_status_t f{};fm_radio_get_status(&f);
   if(f.busy)continue;
   w.status=f.last_result?DC_FAILED:DC_OK;
   if(w.job.owner==owner){
    auto rec=history.find(w.job.num);if(rec)rec->result=w.status;
    if(w.job.session==port.sid)reply(w.job.ref,w.job.num,w.status,true);
   }
   w.job.num=0;nextSample=0;
  }
  Complete c;
  while(xQueueReceive(results,&c,0)){
   if(c.job.owner!=owner)continue;
   if(c.status==DC_ACCEPTED){
    for(auto &w:waiting)if(!w.job.num){w=c;break;}
    continue;
   }
   auto rec=history.find(c.job.num);if(rec)rec->result=c.status;
   if(c.job.session==port.sid)reply(c.job.ref,c.job.num,c.status,true);
   nextSample=0;
  }
  bluetooth_media_info_t media{};bluetooth_audio_get_media_info(&media);
  if(port.sid&&(full||mediaRev!=media.revision||now>=nextSample)){
   mediaRev=media.revision;nextSample=now+200;
   publish();
  }
  vTaskDelay(pdMS_TO_TICKS(4));
 }
}
static void start(){
 commands=xQueueCreate(8,sizeof(Job));results=xQueueCreate(8,sizeof(Complete));httpResult=xQueueCreate(1,sizeof(int));
 if(!commands||!results||!httpResult){commands=nullptr;return;}
 if(xTaskCreate(run,"bt_media",5120,nullptr,4,nullptr)!=pdPASS)ESP_LOGW(TAG,"WiFi only");
}
}

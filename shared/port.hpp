#pragma once
#include "wire.hpp"
#include "driver/uart.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstdio>
namespace sp {
constexpr char speaker[]="f0161daaa489",screen[]="44bd8d77c7bc";
inline int64_t ms(){return esp_timer_get_time()/1000;}
inline void randomHex(char*dst){snprintf(dst,17,"%08x%08x",(unsigned)esp_random(),(unsigned)esp_random());}
inline cJSON* item(cJSON*o,const char*k){return cJSON_GetObjectItemCaseSensitive(o,k);}
inline const char* str(cJSON*o,const char*k){auto p=cJSON_GetStringValue(item(o,k));return p?p:"";}
inline uint32_t num(cJSON*o,const char*k,uint32_t def=0){
 auto p=item(o,k);if(!cJSON_IsNumber(p)||!(p->valuedouble>=0&&p->valuedouble<=4294967295.))return def;
 uint32_t v=p->valuedouble;return p->valuedouble==v?v:def;
}
inline bool hex16(const char*p){return strlen(p)==16&&strspn(p,"0123456789abcdef")==16;}
inline bool valid(cJSON*o,int level=0){
 if(level>4)return false;
 for(auto p=o->child;p;p=p->next){
  if(p->string&&item(o,p->string)!=p)return false;
  if(!valid(p,level+1))return false;
 }
 return true;
}
struct Port{
 unsigned bytesIn=0,framesIn=0,framesOut=0,lineFaults=0,overflow=0;
 Packet rx,tx;uart_port_t uart=UART_NUM_0;uint32_t serial=0,sid=0;char boot[17]{};
 QueueHandle_t errors=nullptr;
 bool begin(uart_port_t u,int out,int in){
  uart=u;randomHex(boot);
  uart_config_t c{};c.baud_rate=460800;c.data_bits=UART_DATA_8_BITS;c.stop_bits=UART_STOP_BITS_1;
  c.parity=UART_PARITY_DISABLE;c.flow_ctrl=UART_HW_FLOWCTRL_DISABLE;c.source_clk=UART_SCLK_DEFAULT;
  if(uart_param_config(u,&c)!=ESP_OK||uart_set_pin(u,out,in,-1,-1)!=ESP_OK||
     uart_driver_install(u,4096,0,16,&errors,0)!=ESP_OK)return false;
  return uart_set_rx_full_threshold(u,u==UART_NUM_2?32:64)==ESP_OK &&
         uart_set_rx_timeout(u,2)==ESP_OK;
 }
 uint32_t send(Type t,const char*body,uint32_t q=0){
  if(!q){if(serial==UINT32_MAX){sid=0;serial=0;return 0;}q=++serial;}
  size_t n=tx.make(t,sid,q,body);
  if(!n||uart_write_bytes(uart,tx.encoded,n)!=(int)n)return 0;
  ++framesOut;return q;
 }
 template<class F> void pump(F cb){
  uart_event_t ev;
  while(xQueueReceive(errors,&ev,0)==pdTRUE){
   if(ev.type==UART_FIFO_OVF||ev.type==UART_BUFFER_FULL||ev.type==UART_FRAME_ERR){
    // Keep queued complete packets. COBS delimiters and CRC reject broken frames.
    ++rx.errors;
    if(ev.type==UART_FRAME_ERR)++lineFaults;else ++overflow;
    if(ev.type==UART_FIFO_OVF){rx.drop=true;rx.used=0;}
   }
  }
  uint8_t bytes[256];int n;
  for(int i=0;i<5;i++){
   n=uart_read_bytes(uart,bytes,sizeof bytes,0);if(n<=0)break;
   bytesIn+=n;auto now=ms();
   for(int j=0;j<n;j++)if(rx.feed(bytes[j],now)){
    if(strstr(rx.body(),"\\u0000"))continue;
    ++framesIn;auto o=cJSON_ParseWithOpts(rx.body(),nullptr,true);
    if(cJSON_IsObject(o)&&valid(o))cb(o);
    cJSON_Delete(o);
   }
  }
 }
};
}


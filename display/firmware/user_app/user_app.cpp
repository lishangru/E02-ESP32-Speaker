#include "user_app.h"
#include "ui_bridge.h"
#include "user_config.h"
#include "i2c_bsp.h"
#include "lvgl_port_bsp.h"
#include "lvgl.h"
#include "demo_clock.h"
#include "power_display.h"
#include "rtc_anchor.h"
#include "device_comm.h"
#include "charge_bubbles.h"
#include "charge_waves.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "esp_lcd_panel_ops.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

LV_FONT_DECLARE(ui_text_28);
LV_FONT_DECLARE(ui_text_32);
LV_FONT_DECLARE(ui_text_40);
LV_FONT_DECLARE(ui_text_48);
LV_FONT_DECLARE(ui_text_56);
LV_FONT_DECLARE(ui_clock_140);
LV_FONT_DECLARE(ui_volume_120);
LV_FONT_DECLARE(ui_lamp_132);
LV_FONT_DECLARE(ui_icons_40);
LV_FONT_DECLARE(ui_charge_icons_128);
LV_FONT_DECLARE(ui_phone_160);
LV_FONT_DECLARE(ui_bluetooth_128);
LV_FONT_DECLARE(ui_song_28);

I2cMasterBus i2c_dev(ESP32_SCL_NUM, ESP32_SDA_NUM, 0);
LcdTouchPanel touch_dev(i2c_dev, TOUCH_ADDR,TOUCH_RST_PIN,TOUCH_INT_PIN);

LcdTouchPanel Custom_GetLcdTouchPanel(void) { return touch_dev; }
void user_app_init(void) { touch_dev.ResetTouch(); }
#include "device_state.h"
#include <ctime>
#include <cstdarg>
extern bool setClock(int,int,int,int,int,int);
namespace {
constexpr unsigned BG=0x091113,PANEL=0x142226,KEY=0x203337,INK=0xf5f5e8,MUTED=0xa4bbba,
 AQUA=0x6de5c5,GOLD=0xffc279,RED=0xff9880,DARK=0x0b1b1a,LINE=0x294045;
enum Page { HOME,RADIO,MUSIC,LIGHT,SETTINGS,POWER,DATE,ALARM,PRESETS,RING,RESULTS };
static int scanPage=0;
static DeviceState s;
static Page page=HOME,back=HOME;
static int edit[5],selected,level=175,lastVol=32;
static int64_t noteUntil,refreshAt;
static const char *note="";
static bool dirty=true,dim=false;
static int64_t saveLevelAt=0;
static lv_obj_t *root,*volLabel,*song,*performer,*progress;
static int shownRoute=-1;
static int64_t positionAt;

static int64_t ms(){return esp_timer_get_time()/1000;}
static void hint(const char *msg){note=msg;noteUntil=ms()+1650;dirty=true;}
static void sendOp(int op,int v=0){
 if(!s.online){hint("音箱离线");return;}
 if(!device_comm_command(op,v))hint("请稍后重试");
 else refreshAt=ms()+450;
}
static lv_obj_t *box(int x,int y,int w,int h,unsigned c,int r=19){
 auto *o=lv_obj_create(root);lv_obj_remove_style_all(o);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);
 lv_obj_remove_flag(o,(lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
 lv_obj_set_style_radius(o,r,0);lv_obj_set_style_bg_color(o,lv_color_hex(c),0);
 lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);return o;
}
static lv_obj_t *text(int x,int y,int w,const char*t,unsigned c=INK,const lv_font_t*f=&ui_text_28,lv_text_align_t align=LV_TEXT_ALIGN_CENTER){
 auto *o=lv_label_create(root);lv_obj_set_width(o,w);lv_label_set_long_mode(o,LV_LABEL_LONG_CLIP);
 lv_obj_set_style_text_font(o,f,0);lv_obj_set_style_text_color(o,lv_color_hex(c),0);
 lv_obj_set_style_text_align(o,align,0);lv_obj_set_style_max_height(o,lv_font_get_line_height(f),0);
 lv_obj_set_pos(o,x,y-lv_font_get_line_height(f)/2);lv_label_set_text(o,t);lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);return o;
}
static const char* fmt(const char* f,...){
 static char b[8][140];static int i=0;char *p=b[++i%8];
 va_list a;va_start(a,f);vsnprintf(p,140,f,a);va_end(a);return p;
}
static void small(int x,int y,int w,const char*t,unsigned c=MUTED,lv_text_align_t a=LV_TEXT_ALIGN_CENTER){text(x,y,w,t,c,&ui_text_28,a);}
static int days(){
 int d[]={31,28,31,30,31,30,31,31,30,31,30,31};
 return d[edit[1]-1]+(edit[1]==2&&edit[0]%4==0);
}
static void openPage(Page p){
 page=p;dirty=true;noteUntil=0;
 if(p==DATE||p==ALARM){
  auto &h=s.hardware;
  if(h.valid&DC_V_RTC){edit[0]=h.year;edit[1]=h.month;edit[2]=h.day;edit[3]=h.hour;edit[4]=h.minute;}
  else {edit[0]=2026;edit[1]=1;edit[2]=1;edit[3]=12;edit[4]=0;}
  if(p==ALARM){edit[3]=s.alarm_minute/60;edit[4]=s.alarm_minute%60;}
  selected=3;
 }
}
// Cycle from the latest accepted local intent during a burst of taps.
static int lampTarget=-1;
static int64_t lampUntil=0;
static int nextLamp(int current,int pending,bool recent){
 return ((recent&&pending>=0?pending:current)+1)%4;
}
static void click(lv_event_t *e){
 int id=(int)(intptr_t)lv_event_get_user_data(e);
 if(lv_event_get_code(e)==LV_EVENT_LONG_PRESSED_REPEAT&&id!=90&&id!=91&&id!=20&&id!=21)return;
 auto &h=s.hardware;
 if(id>=875&&id<=1080){
  if(!h.fm_busy&&s.online){sendOp(DC_FREQUENCY,id);openPage(RADIO);}
  return;
 }
 if(id==RADIO||id==MUSIC||id==10||id==11){
  bool fm=id==RADIO||id==10;
  static uint32_t last=0;
  if(s.online&&(h.source!=int(fm)||(!fm&&!s.bt_enabled))&&(!last||lv_tick_elaps(last)>1300)){
   if(h.fm_busy){hint("正在搜台");return;}
   sendOp(DC_SOURCE,fm);last=lv_tick_get();
  }
  openPage(fm?RADIO:MUSIC);return;
 }
 if(id<10){openPage((Page)id);return;}
 if(id>=100&&id<105){selected=id-100;dirty=true;return;}
 if(id==50){
  if(!s.online){hint("音箱离线");return;}
  if(!(h.valid&DC_V_LAMP)||h.lamp_level>3){hint("请稍后重试");return;}
  int target=nextLamp(h.lamp_level,lampTarget,ms()<lampUntil);
  if(!device_comm_command(DC_LAMP_LEVEL,target)){hint("请稍后重试");return;}
  lampTarget=target;lampUntil=ms()+1200;
  return;
 }
 if(id>=60&&id<=62){if(s.presets[id-60]){sendOp(44,id-60);openPage(RADIO);}else hint("此位置尚未收藏");return;}
 if(id>=70&&id<=72){if(h.valid&DC_V_FM){sendOp(43,id-70);hint("正在保存");}else hint("请先开启收音");return;}
 switch(id){
 case 29:if(!set_wifi_only(!wifi_only()))hint("保存失败");dirty=true;break;


 case 12:sendOp(DC_VOLUME,h.volume?0:lastVol);break;
 case 13:sendOp(45,!s.bt_enabled);break;
 case 14:sendOp(DC_PREVIOUS);break;
 case 15:sendOp(h.playing?DC_PAUSE:DC_PLAY);break;
 case 16:sendOp(DC_NEXT);break;
 case 20:case 21:if(!h.fm_busy)sendOp(DC_FREQUENCY,std::clamp(h.fm_frequency+(id==20?-1:1),875,1080));break;
 case 22:case 23:if(!h.fm_busy)sendOp(DC_SEEK,id-22);break;
 case 24:if(!h.fm_busy&&s.online){sendOp(DC_SCAN);scanPage=0;openPage(RESULTS);}break;
 case 30:scanPage=0;openPage(RESULTS);break;
 case 31:if(scanPage>0)--scanPage;dirty=true;break;
 case 32:++scanPage;dirty=true;break;
 case 25:openPage(h.source?RADIO:MUSIC);break;
 case 26:if(h.valid&DC_V_RTC)sendOp(41,!s.alarm_enabled);else hint("请先校准时钟");break;
 case 27:sendOp(42);break;
 case 28:sendOp(DC_ALARM_STOP);break;
 case 90:case 91:{
  int lo[]={2000,1,1,0,0},hi[]={2099,12,days(),23,59};
  int &v=edit[selected];v+=id==90?-1:1;if(v>hi[selected])v=lo[selected];if(v<lo[selected])v=hi[selected];
  edit[2]=std::min(edit[2],days());dirty=true;break;}
 case 92:
  if(!s.online){hint("音箱离线");break;}
  if(page==DATE){if(!setClock(edit[0],edit[1],edit[2],edit[3],edit[4],0)){hint("请稍后重试");break;}}
  else sendOp(40,edit[3]*60+edit[4]);
  openPage(SETTINGS);hint("正在同步");break;
 }
}
static lv_obj_t *key(int x,int y,int w,int h,const char*t,int id,unsigned bg=KEY,unsigned fg=INK,const lv_font_t*f=&ui_text_28){
 auto*o=box(x,y,w,h,bg,16);lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
 lv_obj_set_style_bg_color(o,lv_color_hex(0x47776e),LV_STATE_PRESSED);
 lv_obj_add_event_cb(o,click,LV_EVENT_CLICKED,(void*)(intptr_t)id);
 if(id==90||id==91||id==20||id==21)lv_obj_add_event_cb(o,click,LV_EVENT_LONG_PRESSED_REPEAT,(void*)(intptr_t)id);
 text(x,y+h/2,w,t,fg,f);return o;
}
static void hit(int x,int y,int w,int h,int id){
 auto *o=key(x,y,w,h,"",id);lv_obj_set_style_bg_opa(o,0,0);
}
static void volume(){
 int v=s.online?s.hardware.volume:0;
 if(v)lastVol=v;
 key(20,337,87,56,v?"静音":"恢复",12,KEY,v?INK:GOLD);
 auto *o=lv_slider_create(root);lv_obj_set_pos(o,133,359);lv_obj_set_size(o,238,12);
 lv_slider_set_range(o,0,127);lv_slider_set_value(o,v,LV_ANIM_OFF);
 lv_obj_set_style_bg_color(o,lv_color_hex(LINE),0);lv_obj_set_style_bg_color(o,lv_color_hex(AQUA),LV_PART_INDICATOR);
 lv_obj_set_style_bg_color(o,lv_color_hex(INK),LV_PART_KNOB);lv_obj_set_style_pad_all(o,9,LV_PART_KNOB);
 lv_obj_set_ext_click_area(o,18);
 volLabel=text(383,365,84,s.online?fmt("%d%%",(v*100+63)/127):"--",INK,&lv_font_montserrat_24);
 lv_obj_add_event_cb(o,[](lv_event_t*e){
  int v=lv_slider_get_value((lv_obj_t*)lv_event_get_target(e));lv_label_set_text(volLabel,fmt("%d%%",(v*100+63)/127));
  static int64_t last=0;if(link_route()!=0&&ms()-last>=85){last=ms();sendOp(DC_VOLUME,v);}
 },LV_EVENT_VALUE_CHANGED,nullptr);
 lv_obj_add_event_cb(o,[](lv_event_t*e){sendOp(DC_VOLUME,lv_slider_get_value((lv_obj_t*)lv_event_get_target(e)));},LV_EVENT_RELEASED,nullptr);
}
static void nav(){
 const char*t[]={"首页","收音","蓝牙","灯光","设置"};
 int p=(page==PRESETS||page==RESULTS)?1:page>=POWER?4:page;
 box(15,407,450,2,LINE,0);
 for(int i=0;i<5;i++)key(17+i*90,416,86,54,t[i],i,p==i?AQUA:BG,p==i?DARK:MUTED);
}
static void heading(const char*t){
 auto &h=s.hardware;
 box(22,23,11,11,s.online?AQUA:RED,6);
 small(44,28,238,t,INK,LV_TEXT_ALIGN_LEFT);
 if(!s.online){small(238,28,219,"音箱离线",RED,LV_TEXT_ALIGN_RIGHT);return;}
 const bool plugged=(h.valid&DC_V_INPUT)&&h.input_present;
 const bool wireless=(h.valid&DC_V_QI)&&h.qi_active;
 int end=456;
 if(plugged){
  text(end-25,28,25,LV_SYMBOL_CHARGE,GOLD,&lv_font_montserrat_24);
  end-=28;
 }
 if(wireless){
  int x=end-16;
  box(x-3,25,6,6,AQUA,3);
  for(int r:{8,14})for(int side:{0,180}){
   auto *arc=lv_arc_create(root);lv_obj_remove_style_all(arc);
   lv_obj_remove_flag(arc,(lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));
   lv_obj_set_pos(arc,x-r,28-r);lv_obj_set_size(arc,r*2,r*2);
   lv_obj_set_style_arc_width(arc,3,LV_PART_MAIN);
   lv_obj_set_style_arc_color(arc,lv_color_hex(AQUA),LV_PART_MAIN);
   lv_obj_set_style_arc_opa(arc,LV_OPA_COVER,LV_PART_MAIN);
   lv_obj_set_style_arc_opa(arc,LV_OPA_TRANSP,LV_PART_INDICATOR);
   lv_arc_set_bg_angles(arc,(side+312)%360,side+48);
  }
  end-=36;
 }
 text(222,28,end-222,s.percent>=0?fmt("%s  %d%%",link_route()==2?"UART":"WiFi",s.percent):(link_route()==2?"UART":"WiFi"),MUTED,&lv_font_montserrat_24,LV_TEXT_ALIGN_RIGHT);
}
static void home(){
 auto &h=s.hardware;bool clock=s.online&&(h.valid&DC_V_RTC);
 heading(clock?fmt("%d月%d日",h.month,h.day):"随听");
 text(0,134,480,clock?fmt("%02d:%02d",h.hour,h.minute):"--:--",INK,&ui_clock_140);
 small(0,218,480,!s.online?"正在连接音箱":!clock?"轻触校准时间":s.alarm_enabled?fmt("闹钟   %02d:%02d",s.alarm_minute/60,s.alarm_minute%60):"轻触设置时钟",GOLD);
 hit(30,53,420,184,DATE);
 if(!s.online||h.source==2){
  small(0,269,480,s.online?"待机":"等待音箱连接",MUTED);
  key(20,302,214,83,"FM 收音",RADIO,GOLD,DARK);
  key(246,302,214,83,"蓝牙",MUSIC,AQUA,DARK);
  return;
 }
 box(19,250,442,73,PANEL);
 small(39,287,113,h.source?"FM 收音":"蓝牙",AQUA,LV_TEXT_ALIGN_LEFT);
 auto*t=text(154,287,251,!s.online?"--":h.source?fmt("%.1f MHz",h.fm_frequency/10.):h.connected?(*s.title?s.title:"已连接"):"等待连接",INK,h.source?&ui_text_40:&ui_song_28);
 lv_label_set_long_mode(t,LV_LABEL_LONG_SCROLL_CIRCULAR);
 text(408,287,44,LV_SYMBOL_RIGHT,AQUA,&lv_font_montserrat_24);hit(19,250,442,73,25);volume();
}
static void radio(){
 auto &h=s.hardware;heading("FM 收音");
 if(!s.online||(h.source!=1&&!h.fm_busy)){
  text(0,152,480,"FM",INK,&ui_text_56);key(96,222,288,70,s.online?"切换到收音":"等待音箱连接",10,GOLD,DARK);volume();return;}
 key(20,65,76,75,"-",20,KEY,INK,&ui_text_40);key(384,65,76,75,"+",21,KEY,INK,&ui_text_40);
 text(95,93,290,fmt("%.1f",h.fm_frequency/10.),GOLD,&ui_text_56);
 small(92,143,296,h.fm_busy?"正在搜台":"MHz");
 for(int i=0;i<43;i++){
  int k=(int)h.fm_frequency-21+i;
  int height=i==21?26:k%5==0?17:8;
  box(29+i*10,184-height,i==21?4:2,height,i==21?GOLD:LINE,0);
 }
 key(20,199,134,55,"向下搜",22);key(164,199,152,55,h.fm_busy?"搜台中":"自动搜台",24,GOLD,DARK);key(326,199,134,55,"向上搜",23);
 for(int i=0;i<3;i++)key(20+i*109,266,99,53,s.presets[i]?fmt("%.1f",s.presets[i]/10.):fmt("P%d",i+1),s.presets[i]?60+i:8,PANEL,s.presets[i]?INK:MUTED);
 key(347,266,113,53,"收藏",PRESETS);volume();
}
static void music(){
 auto &h=s.hardware;heading("蓝牙音频");
 box(19,58,442,129,PANEL);
 auto*t=song=text(36,98,408,!s.online?"音箱离线":!s.bt_enabled?"蓝牙已关闭":!h.connected?"等待配对":*s.title?s.title:"蓝牙已连接",INK,&ui_song_28);
 lv_label_set_long_mode(t,LV_LABEL_LONG_SCROLL_CIRCULAR);
 auto*a=performer=text(38,144,404,*s.artist&&h.connected?s.artist:"NUAA_E_SPEAKER",MUTED,*s.artist&&h.connected?&ui_song_28:&lv_font_montserrat_24);
 lv_label_set_long_mode(a,LV_LABEL_LONG_SCROLL_CIRCULAR);
 box(39,174,402,4,LINE,2);
 progress=box(39,174,1,4,AQUA,2);
 key(20,199,187,55,s.bt_enabled?"关闭蓝牙":"开启蓝牙",13);
 key(217,199,243,55,h.source||!s.bt_enabled?"切换到蓝牙":"蓝牙模式",11,AQUA,DARK);
 key(20,266,130,55,LV_SYMBOL_PREV,14,KEY,INK,&lv_font_montserrat_24);
 key(160,266,160,55,h.playing?LV_SYMBOL_PAUSE:LV_SYMBOL_PLAY,15,KEY,AQUA,&lv_font_montserrat_28);
 key(330,266,130,55,LV_SYMBOL_NEXT,16,KEY,INK,&lv_font_montserrat_24);volume();
}
static void light(){
 heading("灯光");int l=s.hardware.lamp_level;
 const bool valid=s.online&&(s.hardware.valid&DC_V_LAMP)&&l<4;
 const char *names[]={"关","弱","中","强"};
 auto *cycle=key(20,64,228,178,"",50,valid?GOLD:KEY,DARK);
 lv_obj_set_style_bg_color(cycle,lv_color_hex(0xc98d38),LV_STATE_PRESSED);
 text(20,119,228,LV_SYMBOL_REFRESH,valid?DARK:MUTED,&lv_font_montserrat_28);
 text(20,178,228,"音箱夜灯",valid?DARK:MUTED,&ui_text_28);
 box(260,64,200,178,PANEL);
 if(valid)text(260,153,200,names[l],l?GOLD:MUTED,&ui_lamp_132);
 else text(260,153,200,"--",MUTED,&ui_text_56);
 small(20,283,270,"屏幕亮度",MUTED,LV_TEXT_ALIGN_LEFT);
 auto *pct=text(320,283,130,fmt("%d%%",(level*100+127)/255),AQUA,&lv_font_montserrat_24,LV_TEXT_ALIGN_RIGHT);
 auto *slider=lv_slider_create(root);
 lv_obj_set_pos(slider,44,341);lv_obj_set_size(slider,392,14);
 lv_slider_set_range(slider,3,255);lv_slider_set_value(slider,level,LV_ANIM_OFF);
 lv_obj_set_style_bg_color(slider,lv_color_hex(LINE),0);
 lv_obj_set_style_bg_color(slider,lv_color_hex(AQUA),LV_PART_INDICATOR);
 lv_obj_set_style_bg_color(slider,lv_color_hex(INK),LV_PART_KNOB);
 lv_obj_set_style_pad_all(slider,10,LV_PART_KNOB);
 lv_obj_set_ext_click_area(slider,23);
 lv_obj_add_event_cb(slider,[](lv_event_t *e){
  level=lv_slider_get_value((lv_obj_t*)lv_event_get_target(e));
  Lcd_SetBacklight(level);
  lv_label_set_text((lv_obj_t*)lv_event_get_user_data(e),fmt("%d%%",(level*100+127)/255));
  saveLevelAt=ms()+950;
 },LV_EVENT_VALUE_CHANGED,pct);
}
static lv_obj_t *settingsClock=nullptr;
static const char *settingsTime(){
 const auto &h=s.hardware;
 if(!s.online||!(h.valid&DC_V_RTC)||h.hour>23||h.minute>59||h.second>59)return "--:--:--";
 return fmt("%02d:%02d:%02d",h.hour,h.minute,h.second);
}
static void settings(){
 heading("设置");
 key(20,63,440,64,"",DATE);
 small(42,95,206,"日期与时间",INK,LV_TEXT_ALIGN_LEFT);
 settingsClock=text(250,95,188,settingsTime(),AQUA,&lv_font_montserrat_28,LV_TEXT_ALIGN_RIGHT);
 key(20,137,269,65,fmt("闹钟  %02d:%02d",s.alarm_minute/60,s.alarm_minute%60),ALARM);
 key(299,137,161,65,s.alarm_enabled?"已开启":"已关闭",26,s.alarm_enabled?GOLD:KEY,s.alarm_enabled?DARK:INK);
 key(20,212,440,65,"电池与无线充电",POWER);
 if(s.snoozed)key(20,295,440,67,"结束本次贪睡",28);
 else{
  small(20,318,440,"WiFi   /   NUAA-Speaker-Direct",AQUA);
  small(20,374,440,link_route()==2?"串口连接正常":link_route()==1?"无线连接正常":"正在连接音箱",MUTED);
 }
}
static void power(){
 heading("电源详情");auto &h=s.hardware;auto v=s.online?h.valid:0;
 const char *states[]={"未充电","预充","充电中","充电完成"};
 const char *names[]={"电池端电压","充电状态","充电电流","无线输出","输出电流","输出功率"};
 const char *values[]={v&16?fmt("%.3f V",h.battery_mv/1000.):"--",v&32?states[h.charge&3]:"--",v&512?fmt("%d mA",h.charge_ma):"--",v&1024?(h.qi_active?"有负载":"空闲"):"--",v&128?fmt("%d mA",(int)h.current_ma):"--",v&256?fmt("%d mW",(int)h.power_mw):"--"};
 for(int i=0;i<6;i++){int y=74+47*i;small(27,y,211,names[i],MUTED,LV_TEXT_ALIGN_LEFT);small(228,y,222,values[i],INK,LV_TEXT_ALIGN_RIGHT);}
 key(20,340,440,53,"返回设置",SETTINGS);
}
static void presets(){
 heading("收音收藏");
 for(int i=0;i<3;i++){
  int y=61+87*i;
  key(20,y,231,73,s.presets[i]?fmt("P%d    %.1f",i+1,s.presets[i]/10.):fmt("P%d    空",i+1),60+i,PANEL,INK);
  key(261,y,199,73,"保存当前",70+i,KEY,AQUA);
 }
 key(20,335,114,55,"93.1",931,PANEL,GOLD);
 key(144,335,150,55,LV_SYMBOL_LIST "  FM",30,KEY,AQUA,&lv_font_montserrat_24);
 key(304,335,156,55,"返回收音",RADIO);
}
static void editor(){
 heading(page==DATE?"日期与时间":"设置闹钟");
 if(page==DATE){
  for(int i=0;i<3;i++)key(20+150*i,62,140,65,fmt("%d%s",edit[i],i==0?"年":i==1?"月":"日"),100+i,i==selected?AQUA:KEY,i==selected?DARK:INK);
 }else small(20,95,440,s.alarm_enabled?"每天响铃":"保存后可在设置中开启");
 for(int i=3;i<=4;i++)key(20+(i-3)*240,144,200,86,fmt("%02d",edit[i]),100+i,i==selected?AQUA:KEY,i==selected?DARK:INK,&ui_text_56);
 text(220,186,40,":",MUTED,&ui_text_40);
 key(20,246,215,65,"-",90,KEY,INK,&ui_text_40);key(245,246,215,65,"+",91,KEY,INK,&ui_text_40);
 key(20,326,150,64,"取消",SETTINGS);key(180,326,280,64,"保存",92,GOLD,DARK);
}
static void results(){
 heading("自动搜台");
 int found=0;
 for(int i=0;i<206;i++){
  char ch=s.scanBits[i/4];
  int v=(ch>='0'&&ch<='9')?ch-'0':(ch>='a'&&ch<='f')?ch-'a'+10:0;
  if(v&(1<<(i%4)))++found;
 }
 int pages=std::max(1,(found+8)/9);
 scanPage=std::clamp(scanPage,0,pages-1);
 if(!s.online||s.scanning||!found){
  text(0,153,480,!s.online?"音箱离线":s.scanning?"正在搜台":s.scanId?"空":"--",s.scanning?GOLD:MUTED);
  small(0,204,480,"87.5 - 108.0 MHz",MUTED);
 }else{
  int n=0;
  for(int i=0;i<206;i++){
   char ch=s.scanBits[i/4];
   int v=(ch>='0'&&ch<='9')?ch-'0':(ch>='a'&&ch<='f')?ch-'a'+10:0;
   if(!(v&(1<<(i%4))))continue;
   int k=n++-9*scanPage;if(k<0||k>=9)continue;
   int f=i+875;bool playing=s.hardware.fm_frequency==f;
   key(20+150*(k%3),62+66*(k/3),140,58,fmt("%.1f",f/10.),f,playing?GOLD:PANEL,playing?DARK:INK);
  }
 }
 if(scanPage>0)key(20,268,90,54,LV_SYMBOL_LEFT,31,KEY,INK,&lv_font_montserrat_24);
 text(115,295,250,s.scanning?"...":fmt("%d FM    %d / %d",found,scanPage+1,pages),AQUA,&lv_font_montserrat_24);
 if(!s.scanning&&scanPage+1<pages)key(370,268,90,54,LV_SYMBOL_RIGHT,32,KEY,INK,&lv_font_montserrat_24);
 key(20,334,210,59,s.scanning?"搜台中":"自动搜台",24,KEY,GOLD);
 key(240,334,220,59,"返回收音",RADIO);
}
static void paint(){
 settingsClock=song=performer=progress=nullptr;lv_obj_clean(root);dirty=false;
 if(page==RING){
  small(0,80,480,"闹钟时间到",GOLD);text(0,200,480,fmt("%02d:%02d",s.alarm_minute/60,s.alarm_minute%60),INK,&ui_clock_140);
  key(24,323,208,82,"贪睡五分钟",27);key(248,323,208,82,"停止",28,GOLD,DARK);return;}
 switch(page){
 case HOME:home();break;case MUSIC:music();break;case RADIO:radio();break;
 case LIGHT:light();break;case SETTINGS:settings();break;case POWER:power();break;
 case RESULTS:results();break;case PRESETS:presets();break;default:editor();break;
 }
 nav();
 if(ms()<noteUntil){box(45,2,390,52,GOLD);text(45,28,390,note,DARK);}
}
static void tick(lv_timer_t*){
 DeviceState next;device_state_get(&next);
 if(shownRoute!=link_route()){shownRoute=link_route();dirty=true;}
 if(next.online!=s.online||next.revision!=s.revision){
  auto &a=next.hardware;auto &b=s.hardware;
  if(next.online!=s.online||next.percent!=s.percent||a.volume!=b.volume||a.source!=b.source||
     a.connected!=b.connected||a.playing!=b.playing||a.fm_frequency!=b.fm_frequency||
     a.fm_busy!=b.fm_busy||a.lamp_level!=b.lamp_level||a.minute!=b.minute||a.hour!=b.hour||
     a.input_present!=b.input_present||a.qi_active!=b.qi_active||a.charge!=b.charge||a.valid!=b.valid||a.day!=b.day||s.alarm_enabled!=next.alarm_enabled||
     s.alarm_minute!=next.alarm_minute||s.snoozed!=next.snoozed||s.bt_enabled!=next.bt_enabled||
     memcmp(s.presets,next.presets,sizeof s.presets)||page==POWER)dirty=true;
  if(next.last_result==DC_FAILED&&s.last_result!=DC_FAILED)hint("音箱未接受操作");
  if(next.position!=s.position||next.track!=s.track||a.playing!=b.playing)positionAt=ms();
  if(next.last_result==DC_UNCERTAIN&&s.last_result!=DC_UNCERTAIN)hint("结果未知，请核对");
  if(strcmp(s.title,next.title)||strcmp(s.artist,next.artist)||s.pending!=next.pending){
   if(page==MUSIC&&song&&performer&&a.connected){
    lv_label_set_text(song,next.title[0]?next.title:next.pending?"...":"蓝牙已连接");
    lv_obj_set_style_text_font(performer,next.artist[0]?&ui_song_28:&lv_font_montserrat_24,0);
    lv_label_set_text(performer,next.artist[0]?next.artist:"NUAA_E_SPEAKER");
   }else if(page==HOME||page==MUSIC)dirty=true;
  }
  if(s.scanId!=next.scanId||s.scanning!=next.scanning){
   scanPage=0;dirty=true;
   if(page==RADIO&&next.scanId&&s.online&&s.scanId!=next.scanId)page=RESULTS;
  }
  if(!next.online||((a.valid&DC_V_LAMP)&&a.lamp_level==lampTarget))lampTarget=-1;
  bool timeChanged=a.second!=b.second||a.minute!=b.minute||a.hour!=b.hour;
  s=next;
  if(page==SETTINGS&&settingsClock&&timeChanged&&!dim&&!dirty)
   lv_label_set_text(settingsClock,settingsTime());
 }
 if(progress&&page==MUSIC){
  int64_t at=s.position+(s.hardware.playing?ms()-positionAt:0);
  int width=s.duration&&s.hardware.connected?int(std::clamp<int64_t>(402*at/s.duration,1,402)):1;
  if(lv_obj_get_width(progress)!=width)lv_obj_set_width(progress,width);
 }
 if(s.online&&s.ringing&&page!=RING){back=page;page=RING;dirty=true;lv_display_trigger_activity(nullptr);}
 if(s.online&&!s.ringing&&page==RING){page=back;dirty=true;}
 if(noteUntil&&ms()>=noteUntil){noteUntil=0;dirty=true;}
 if(refreshAt&&ms()>refreshAt){refreshAt=0;dirty=true;}
 auto *dev=lv_indev_get_next(nullptr);
 bool pressed=dev&&lv_indev_get_state(dev)==LV_INDEV_STATE_PRESSED;
 bool idle=lv_display_get_inactive_time(nullptr)>60000&&page!=RING;
 if(saveLevelAt && ms()>=saveLevelAt && !pressed){
  saveLevelAt=0;
  nvs_handle_t store;
  if(nvs_open("screen",NVS_READWRITE,&store)==ESP_OK){
   if(nvs_set_u8(store,"brightness",level)==ESP_OK)nvs_commit(store);
   nvs_close(store);
  }
 }
 if(idle!=dim){
  if(idle)Lcd_SetBacklight(0);
  if(Lcd_DisplayPower(!idle)){
   dim=idle;
   if(!dim){Lcd_SetBacklight(level);dirty=true;lv_obj_invalidate(root);}
  }else if(!dim)Lcd_SetBacklight(level);
 }
 if(dim)return;
 if(dirty&&(!pressed||page==ALARM||page==DATE))paint();
}
void snapshot() {
    const uint32_t stride = lv_draw_buf_width_to_stride(LCD_H_RES, LV_COLOR_FORMAT_RGB565);
    const uint32_t bytes = stride * LCD_V_RES;
    uint8_t *pixels = static_cast<uint8_t *>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!pixels) {
        ESP_LOGE("speaker_ui", "snapshot allocation failed");
        return;
    }
    lv_draw_buf_t draw_buf;
    ESP_ERROR_CHECK(lv_draw_buf_init(&draw_buf, LCD_H_RES, LCD_V_RES, LV_COLOR_FORMAT_RGB565,
                                    stride, pixels, bytes) == LV_RESULT_OK ? ESP_OK : ESP_FAIL);
    lvgl_lock(0);
    const auto result = lv_snapshot_take_to_draw_buf(lv_screen_active(), LV_COLOR_FORMAT_RGB565, &draw_buf);
    bool sent = false;
    if (result == LV_RESULT_OK) {
        lv_mem_monitor_t memory;
        lv_mem_monitor(&memory);
        char header[384];
        const int size=snprintf(header,sizeof header,"UI_STATE %d %d %d %d\nUI_FRAME %d %d %lu %lu\n",page,s.online,s.hardware.fm_frequency,s.hardware.volume,LCD_H_RES,LCD_V_RES,(unsigned long)stride,(unsigned long)bytes);
        sent = usb_serial_jtag_write_bytes(header, size, pdMS_TO_TICKS(5000)) == size;
        for (uint32_t offset = 0; sent && offset < bytes; offset += stride)
            sent = usb_serial_jtag_write_bytes(pixels + offset, stride, pdMS_TO_TICKS(5000)) == static_cast<int>(stride);
        if (sent) sent = usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(5000)) == ESP_OK;
    }
    lvgl_unlock();
    free(pixels);
    if (!sent) ESP_LOGE("speaker_ui", "snapshot failed: render=%d", result);
}

void capture_task(void *) {
    usb_serial_jtag_driver_config_t config = {};
    config.tx_buffer_size = 4096;
    config.rx_buffer_size = 256;
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
    for (;;) {
        uint8_t command;
        const int count = usb_serial_jtag_read_bytes(&command, 1, pdMS_TO_TICKS(100));
        if(count!=1)continue;
        if(command=='?' && lvgl_lock(300)){
          char line[96];
          int size=snprintf(line,sizeof line,"PANEL %s brightness=%d idle=%lu page=%d\n",dim?"OFF":"ON",level,(unsigned long)lv_display_get_inactive_time(nullptr),int(page));
          lvgl_unlock();
          usb_serial_jtag_write_bytes(line,size,pdMS_TO_TICKS(100));
        }
        if(command=='S')snapshot();
        if(command>='0'&&command<='8'&&lvgl_lock(500)){
          if(page!=RING)openPage((Page)(command-'0'));
          lv_display_trigger_activity(nullptr);lvgl_unlock();
        }
        if(command=='Z'){
          char buffer[15]={};int got=0;
          while(got<14){int n=usb_serial_jtag_read_bytes(buffer+got,14-got,pdMS_TO_TICKS(600));if(n<=0)break;got+=n;}
          int y,m,d,h,mi,ss;if(got==14&&sscanf(buffer,"%4d%2d%2d%2d%2d%2d",&y,&m,&d,&h,&mi,&ss)==6)setClock(y,m,d,h,mi,ss);
        }
    }
}
}  // namespace

void user_ui_init(void) {
    // Keep UI allocations in a dedicated PSRAM pool alongside the vendor pool.
    constexpr size_t UI_POOL_BYTES = 512 * 1024;
    static_assert(LV_MEM_POOL_EXPAND_SIZE >= UI_POOL_BYTES);
    void *ui_memory = heap_caps_malloc(UI_POOL_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    assert(ui_memory);
    const lv_mem_pool_t ui_pool = lv_mem_add_pool(ui_memory, UI_POOL_BYTES);
    assert(ui_pool);
    root=lv_screen_active();lv_obj_remove_style_all(root);lv_obj_set_size(root,480,480);
    lv_obj_set_style_bg_color(root,lv_color_hex(BG),0);lv_obj_set_style_bg_opa(root,LV_OPA_COVER,0);
    lv_obj_remove_flag(root,LV_OBJ_FLAG_SCROLLABLE);
    nvs_handle_t store;
    if(nvs_open("screen",NVS_READONLY,&store)==ESP_OK){
        uint8_t v;
        if(nvs_get_u8(store,"brightness",&v)==ESP_OK && v>=3)level=v;
        nvs_close(store);
    }
    Lcd_SetBacklight(level);paint();lv_timer_create(tick,15,nullptr);
    xTaskCreate(capture_task,"ui_capture",8192,nullptr,2,nullptr);
    ESP_LOGI("Board2","480x480 WiFi controller ready");
}



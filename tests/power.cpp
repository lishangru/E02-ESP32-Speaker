#include "../speaker/main/emergency_power_display.h"
#include "../speaker/main/charge_status_filter.h"
#include <cassert>
#include <cstdio>
int main(){
 power_filter_t pg{},q{},phase{};uint8_t v=0;
 assert(!power_filter(&pg,true,0,0,100000,&v));
 assert(power_filter(&pg,true,0,125000,100000,&v)&&!v);
 assert(power_filter(&pg,true,1,250000,100000,&v)&&!v);
 assert(power_filter(&pg,true,1,375000,100000,&v)&&v);
 assert(power_filter(&pg,false,0,500000,100000,&v)&&v);
 assert(power_filter(&pg,true,0,625000,100000,&v)&&v);
 assert(power_filter(&pg,true,0,750000,100000,&v)&&!v);
 assert(!power_filter(&pg,false,0,1600000,100000,&v));
 for(int i=0;i<25;i++)assert(power_filter(&phase,true,3,i*125000,3000000,&v)==(i==24));
 for(int i=0;i<10;i++)qi_filter(&q,5000,8,i*125000,&v);
 assert(q.known&&!v);
 for(int i=10;i<30;i++){qi_filter(&q,5050,i%4==0?280:8,i*125000,&v);assert(!v);}
 for(int i=30;i<34;i++)qi_filter(&q,5000,750,i*125000,&v);
 assert(v);
 for(int i=34;i<44;i++){qi_filter(&q,5000,60,i*125000,&v);assert(v);}
 for(int i=44;i<49;i++)qi_filter(&q,5000,8,i*125000,&v);
 assert(!v);
 PowerDisplay b;
 for(int i=1;i<=12;i++)b.sample(4004,i*1000000LL,false,false,false);
 int before=b.shown;
 for(int i=13;i<=36;i++){b.sample(3904,i*1000000LL,true,false,false);assert(b.shown==before);}
 assert(b.sag_mv==100);
 for(int i=37;i<=60;i++){b.sample(i%3?4024:3984,i*1000000LL,false,false,false);assert(b.shown==before);}
 printf("PASS stable 4004->3904->4024/3984 %d%%\n",before);
 b.sample(3104,61000000,true,false,false);
 b.sample(3104,61000000,true,false,false);assert(b.shown==before);
 for(int i=62;i<=92;i++)b.sample(3324,i*1000000LL,true,false,false);
 assert(b.shown<=5);
 PowerDisplay f;
 for(int i=1;i<=12;i++)f.sample(4204,i*1000000LL,false,true,false);
 assert(f.shown==99);
 for(int i=13;i<=18;i++)f.sample(4184,i*1000000LL,false,false,true);
 assert(f.shown==100);
 PowerDisplay z;
 for(int i=1;i<=180;i++){
  bool load=(i>=12 && i<62)||(i>=92&&i<136);
  int mv=load?3904+20*((i%3)-1):4004;
  int prev=z.shown;
  z.sample(mv,i*1000000LL,load,false,false);
  if(i>1){assert(z.shown<=prev); assert(prev-z.shown<=1);}
 }
 assert(z.shown>=73);
 printf("180s playback/Qi cycles: 76 -> %d%%\n",z.shown);
 PowerDisplay g;
 for(int i=1;i<=30;i++)g.sample(3804,i*1000000LL,false,false,false);
 for(int i=31;i<=160;i++)g.sample(4104,i*1000000LL,false,true,false);
 assert(g.shown>36&&g.shown<60);
 puts("PASS PG, dropout, Qi, low battery, cached ADC, full confirmation");
}

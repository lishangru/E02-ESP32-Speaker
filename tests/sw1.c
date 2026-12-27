#include "../speaker/main/sw1.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 sw1_state_t s={0};
 for(int i=0;i<5000;i+=10)assert(!sw1_sample(&s,true,i));
 assert(!sw1_sample(&s,false,5000));assert(!sw1_sample(&s,false,5100));
 for(int n=0;n<4;n++){
  int t=6000+n*7000, d=(int[]){20,2990,3000,5000}[n];
  for(int i=0;i<d;i+=10)assert(!sw1_sample(&s,true,t+i));
  for(int i=0;i<100;i+=10)assert(!sw1_sample(&s,false,t+d+i));
  assert(sw1_sample(&s,false,t+d+100)==(d>=3000));
  assert(!sw1_sample(&s,false,t+d+200));
 }
 puts("PASS boot-held, bounce, short press, 3s boundary, long hold, release, single shot");
}

#include "../speaker/main/fm_filter.h"
#include <cassert>
#include <cstdio>
int main(){
 assert(fm_candidate(200,179,149));
 assert(fm_candidate(201,0,-149));
 assert(!fm_candidate(199,0,0));
 assert(!fm_candidate(200,180,0));
 assert(!fm_candidate(200,0,-150));
 assert(!fm_candidate(267,305,0));
 for(int f=875;f<=1080;f++)for(int d=0;d<2;d++){
  bool seen[206]={};
  for(int i=1;i<=206;i++){
   int q=fm_step(f,i,d);
   assert(q>=875&&q<=1080&&!seen[q-875]&&(q==f)==(i==206));seen[q-875]=true;
  }
 }
 puts("FM PASS");
}

#include "../shared/wire.hpp"
#include <cstdio>
#include <cassert>
#include <string>
using namespace sp;
struct V {unsigned t,s,q;const char *json,*hex;} cases[]={
#include "cases.inc"
};
int main(){
 Packet tx,rx;
 unsigned count=0;
 for(auto &v:cases){
  unsigned n=tx.make(v.t,v.s,v.q,v.json);
  assert(n*2==strlen(v.hex));
  for(unsigned i=0;i<n;i++){
   unsigned b;assert(sscanf(v.hex+2*i,"%2x",&b)==1&&b==tx.encoded[i]);
   if(rx.feed(b,1)){count++;assert(rx.sid==v.s&&rx.type==v.t&&rx.seq==v.q&&!strcmp(rx.body(),v.json));}
  }
  for(unsigned i=0;i<n;i++)assert(!rx.feed(tx.encoded[i]^(i==9?4:0),2));
 }
 assert(count==13);
 for(int n=2;n<=768;n++){
  std::string p(n,'A');unsigned len=tx.make(Event,123,42,p.c_str());
  assert(len<=792&&len>0);
  for(unsigned i=0;i<len;i++)assert(rx.feed(tx.encoded[i],3)==(i+1==len));
  assert(p==rx.body());
 }
 assert(!tx.make(Event,1,1,std::string(769,'a').c_str()));
 for(int i=0;i<999;i++)assert(!rx.feed(1,4));
 assert(!rx.feed(0,4));assert(!rx.feed(1,4));assert(!rx.feed(0,66));
 Health h;h.start(100);h.pending=42;assert(!h.accept(41,400));assert(h.failed(850));
 h.lost(850);h.start(1000);
 for(int i=1000;i<=11000;i+=250){h.pending=i;assert(h.accept(i,i));assert(h.ready(i)==(i>=10850));}
 History r;for(unsigned i=1;i<=64;i++){auto p=r.reserve(i,i*7,0,-1);assert(p);p->result=0;assert(r.find(i)==p);}
 assert(!r.reserve(65,1,1,-1));assert(r.reserve(65,1,120001,-1));assert(!r.reserve(1,7,120002,-1));
 for(unsigned i=66;i<=1000;i++){auto x=r.reserve(i,12,120003,0);assert(x);x->result=0;}
 puts("PASS native codec: 13 golden frames, CRC rejects, 767 lengths, oversize, timeout, failover hold, dedup");
}

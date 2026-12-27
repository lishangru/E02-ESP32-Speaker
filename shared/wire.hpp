#pragma once
#include <stdint.h>
#include <string.h>
namespace sp {
enum Type:uint8_t {Hello=1,Welcome,Ping,Pong,Sync,Snap,Event,Cmd,Ack,Done,Query};
inline uint32_t crc(const uint8_t *p,size_t n){
 uint32_t c=~0u;
 while(n--){c^=*p++;for(int i=0;i<8;i++)c=(c>>1)^(0xedb88320u & -(c&1u));}
 return ~c;
}
inline void put(uint8_t*p,uint32_t v,int n=4){for(int i=0;i<n;i++){p[i]=v&255;v>>=8;}}
inline uint32_t get(const uint8_t*p,int n=4){uint32_t v=0;while(n)v=v*256+p[--n];return v;}
struct Packet {
 uint8_t raw[786],encoded[792];size_t used=0;bool drop=false;
 uint32_t last=0,errors=0,sid=0,seq=0;unsigned type=0;
 char* body(){return (char*)raw+14;}
 size_t make(unsigned t,uint32_t s,uint32_t q,const char* json){
  size_t n=strlen(json);if(n<2||n>768||!q)return 0;
  memcpy(raw,"SP\1",3);raw[3]=t;put(raw+4,s);put(raw+8,q);put(raw+12,n,2);
  memcpy(raw+14,json,n);put(raw+14+n,crc(raw,14+n));
  size_t k=1,j=2;encoded[0]=0;
  for(size_t i=0;i<n+18;i++){
   if(raw[i]){encoded[j++]=raw[i];if(j-k<255)continue;}
   encoded[k]=j-k;k=j++;
  }
  encoded[k]=j-k;encoded[j++]=0;return j;
 }
 bool decode(size_t n){
  size_t j=0,i=0;
  while(i<n){
   unsigned a=encoded[i++]; if(!a||i+a-1>n||j+a-1>sizeof raw)return false;
   memcpy(raw+j,encoded+i,a-1);i+=a-1;j+=a-1;
   if(a<255&&i<n){if(j>=sizeof raw)return false;raw[j++]=0;}
  }
  if(j<20||memcmp(raw,"SP\1",3)||get(raw+12,2)!=j-18||get(raw+j-4)!=crc(raw,j-4))return false;
  type=raw[3];sid=get(raw+4);seq=get(raw+8);
  if(!seq||type<1||type>11||memchr(raw+14,0,j-18))return false;
  raw[j-4]=0;return true;
 }
 bool feed(uint8_t b,uint32_t now){
  if(used&&now-last>50){drop=true;used=0;++errors;}
  last=now;
  if(!b){
   size_t n=used;used=0;
   if(drop||!n){drop=false;return false;}
   if(decode(n))return true;
   ++errors;return false;
  }
  if(!drop){if(used<790)encoded[used++]=b;else{drop=true;++errors;}}
  return false;
 }
};
struct Health {
 int64_t since=0,pong=0,hold=0;uint32_t pending=0;
 void start(int64_t now){since=pong=now;pending=0;}
 bool accept(uint32_t ref,int64_t now){if(!ref||ref!=pending)return false;pending=0;pong=now;return true;}
 bool failed(int64_t now)const{return now-pong>=750;}
 bool ready(int64_t now)const{return !failed(now)&&now-since>=5000&&now>=hold;}
 void lost(int64_t now){hold=now+10000;}
};
struct History {
 struct Record {uint32_t n,hash,expires;uint8_t result;};
 Record r[67]{};uint32_t high=0;
 Record* find(uint32_t n){for(auto &v:r)if(n&&v.n==n)return &v;return nullptr;}
 Record* reserve(uint32_t n,uint32_t hash,uint32_t now,int slot){
  if(!n||n<=high)return nullptr;
  for(int i=slot<0?0:64+slot;i<(slot<0?64:65+slot);i++){
   auto &v=r[i];
   if(!v.n||(v.result!=1&&(slot>=0||int32_t(now-v.expires)>=0))){
    high=n;v={n,hash,now+120000,1};return &v;
   }
  }
  return nullptr;
 }
};
}

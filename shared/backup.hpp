#pragma once
#include <stdint.h>
#include <atomic>
namespace sp {
struct BackupAP {
 std::atomic<uint32_t> confirmed{0};
 std::atomic<bool> enabled{false};
 uint32_t stable=0;
 bool usedSerial=false;
 void session(){confirmed.store(0);}
 void heartbeat(uint32_t now,uint32_t seen,uint32_t current){
  if(seen&&seen<=current)confirmed.store(now);
 }
 bool wanted(uint32_t now,bool running){
  auto t=confirmed.load();
  bool good=t&&int32_t(now-t)<750;
  if(!good){stable=0;return running||usedSerial||now>=4800;}
  usedSerial=true;
  if(!stable)stable=now;
  // An old screen waits up to ten seconds before switching back.
  return running&&uint32_t(now-stable)<10500;
 }
};
}

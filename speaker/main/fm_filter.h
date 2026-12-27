#pragma once
#include <stdlib.h>
static inline int fm_candidate(int level,int noise,int offset){
 return level>=200 && noise<180 && abs(offset)<150;
}
static inline int fm_step(int start,int i,int reverse){
 return 875+(start-875+206+(reverse?-i:i))%206;
}

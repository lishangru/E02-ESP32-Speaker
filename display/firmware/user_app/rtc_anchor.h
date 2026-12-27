#pragma once
#include <stdint.h>
/* RTC samples anchor wall time to monotonic uptime; retained when I2C drops. */
struct RtcAnchor {
    int64_t wall = 0, monotonic = 0, last_received = 0;
    bool valid = false;
    static int64_t day_number(int y, unsigned m, unsigned d) {
        y -= m<=2; const int era=(y>=0?y:y-399)/400;
        const unsigned yoe=(unsigned)(y-era*400);
        const unsigned doy=(153*(m+(m>2?-3:9))+2)/5+d-1;
        return (int64_t)era*146097 + yoe*365 + yoe/4 - yoe/100 + doy;
    }
    void set(int y,unsigned m,unsigned d,unsigned hh,unsigned mm,unsigned ss,int64_t received) {
        if (valid && received==last_received) return;
        wall=day_number(y,m,d)*86400+hh*3600+mm*60+ss;
        monotonic=last_received=received;valid=true;
    }
    int64_t seconds(int64_t now) const { return wall+(now-monotonic)/1000000; }
};

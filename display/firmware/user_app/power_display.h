#pragma once
#include <stdint.h>
#include <algorithm>

/* Voltage-only estimate for one 4.20 V Li-ion cell; not a fuel gauge.
 * BQ25895 BATV steps are 20 mV. The upper quartile rejects single spikes
 * while retaining the user's preference for recent higher voltage. */
struct PowerDisplay {
    struct Sample { int64_t second; uint16_t mv; } samples[30]{};
    unsigned next = 0;
    int shown = -1;
    int64_t last_step = 0, last_sample = -1;
    static int estimate(uint16_t mv) {
        static constexpr int v[] = {3300,3500,3600,3700,3800,3900,4000,4100,4200};
        static constexpr int p[] = {0,5,10,20,35,55,75,90,100};
        if (mv <= v[0]) return 0;
        for (unsigned i=1;i<9;++i)
            if (mv <= v[i]) return p[i-1]+(mv-v[i-1])*(p[i]-p[i-1])/(v[i]-v[i-1]);
        return 100;
    }
    void sample(uint16_t mv, int64_t now) {
        if (now==last_sample) return;
        last_sample=now;
        samples[next] = {now,mv}; next=(next+1)%30;
        uint16_t sorted[30]; unsigned count=0;
        for (const auto &s:samples)
            if (s.mv && now>=s.second && now-s.second<30) sorted[count++]=s.mv;
        if (!count) return;
        std::sort(sorted,sorted+count);
        /* For short startup history use the median; then prefer high readings
         * without allowing a single outlier to dominate the entire window. */
        unsigned index = count<5 ? (count-1)/2 : (3*(count-1))/4;
        const int target=estimate(sorted[index]);
        if (shown<0) { shown=target; last_step=now; return; }
        const int64_t interval = (sorted[index] <= 3400 && target<shown) ? 1 : 5;
        if (now<last_step || now-last_step<interval) return;
        if (shown<target) ++shown;
        else if (shown>target) --shown;
        last_step=now;
    }
};

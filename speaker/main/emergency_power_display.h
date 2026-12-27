#pragma once
#include <stdint.h>
#include <algorithm>

// Single-cell voltage estimate. No pack-current sensor is fitted.
struct PowerDisplay {
    uint16_t samples[5]{};
    unsigned next=0,count=0;
    int shown=-1;
    int64_t last=0,step=0,load_change=0,full_since=0;
    bool loaded=false,charging=false;
    int resting_mv=0, sag_mv=0, baseline=0;
    int64_t idle_since=0;
    static int estimate(int mv) {
        static constexpr int v[]={3300,3500,3600,3700,3800,3900,4000,4100,4200};
        static constexpr int p[]={0,5,10,20,35,55,75,90,100};
        if(mv<=v[0])return 0;
        for(int i=1;i<9;i++)if(mv<=v[i])
            return p[i-1]+((mv-v[i-1])*(p[i]-p[i-1])+(v[i]-v[i-1])/2)/(v[i]-v[i-1]);
        return 100;
    }
    void sample(uint16_t mv,int64_t us,bool load,bool charge,bool done) {
        if(!us || us<=last || mv<2500 || mv>4500)return;
        if(last && us-last>6000000){count=next=0;full_since=0;resting_mv=baseline=sag_mv=0;}
        last=us;
        if(!load || charge || done){sag_mv=0;baseline=0;}
        if(load!=loaded || charge!=charging){
            if(load && !loaded && !charge && !charging && resting_mv && us-idle_since>=5000000)
                baseline=resting_mv;
            idle_since=us;
            loaded=load;charging=charge;load_change=us;
        }
        samples[next]=mv;next=(next+1)%5;
        if(count<5)++count;
        uint16_t sorted[5];
        std::copy(samples,samples+count,sorted);
        std::sort(sorted,sorted+count);
        int mid=sorted[count/2];
        if(!load&&!charge&&!done&&us-idle_since>=4000000)resting_mv=mid;
        if(baseline && us-load_change>=2500000){
            sag_mv=std::clamp(baseline-mid,0,100);
            baseline=0;
        }
        // Only compensate an observed step, and never mask a low cell.
        int correction=load&&!charge?std::min(sag_mv,std::max(0,(mid-3400)/2)):0;
        int target=std::min(99,estimate(mid+correction));
        if(shown<0){shown=target;step=us;}
        if(done && mid>=4100 && mv>=4100){
            if(!full_since)full_since=us;
            if(us-full_since>=4000000){shown=100;step=us;return;}
        }else full_since=0;
        if(count<3)return;
        if(mid<=3400 && mv<=3400 && target<shown){
            // Bypass normal smoothing only after repeated low readings.
            shown=std::max(target,shown-3);step=us;return;
        }
        if(us-load_change<6000000 && (us-load_change<3000000 || us-step<30000000))return;
        int gap=target-shown;
        if(gap>0 && !charge){
            // Slowly recover a low startup estimate only after sustained rest.
            if(!load && !done && gap>=5 && us-idle_since>=60000000 && us-step>=60000000){
                ++shown;step=us;
            }
            return;
        }
        if(gap<0 && charge && mid>3550)return;
        if(!gap)return;
        int64_t interval=charge?8000000LL:(load?18000000LL:12000000LL);
        if(mid<3550 && gap<0)interval=3000000LL;
        if(us-step>=interval){
            shown+=gap>0?1:-1;step=us;
        }
    }
};

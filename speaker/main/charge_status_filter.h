#pragma once
#include <stdbool.h>
#include <stdint.h>

// Timestamps in microseconds. Debounce PG independently from charger mode.
typedef struct {
    int64_t since, last;
    uint8_t stable, candidate;
    bool known, pending;
} power_filter_t;

static inline bool power_filter(power_filter_t *f, bool ok, uint8_t value,
                                int64_t now, int64_t delay, uint8_t *out)
{
    if (now-f->last > 800000 || now<f->last) f->known=false;
    if (!ok || now-f->last>350000 || now<f->last) f->pending=false;
    if (ok) {
        f->last=now;
        if (f->known && value==f->stable) f->pending=false;
        else if (!f->pending || f->candidate!=value) {
            f->candidate=value; f->since=now; f->pending=true;
        } else if (now-f->since>=delay) {
            f->known=true; f->stable=value; f->pending=false;
        }
    }
    *out=f->stable;
    return f->known;
}

static inline bool qi_filter(power_filter_t *f,int mv,int ma,int64_t now,uint8_t *out)
{
    const bool valid=mv>=4500 && mv<=5800;
    // Avoid treating brief transmitter discovery pulses as sustained load.
    const bool active=valid && ma>=(f->known && f->stable ? 45 : 100);
    return power_filter(f,true,active,now,active?330000:450000,out);
}

#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    bool raw, pressed, ready;
    int64_t edge_ms;
    int64_t down_ms;
} sw1_state_t;

// Active low. Ignore an already held BOOT pin until a stable release.
static inline bool sw1_sample(sw1_state_t *s, bool down, int64_t now_ms)
{
    if (down != s->raw) {
        s->raw = down;
        s->edge_ms = now_ms;
    }
    if (now_ms - s->edge_ms < (down ? 40 : 100)) return false;
    if (!s->ready) {
        if (!down) s->ready = true;
        return false;
    }
    if (s->pressed == down) return false;
    s->pressed = down;
    if (down) {
        s->down_ms = s->edge_ms;
        return false;
    }
    return s->edge_ms - s->down_ms >= 3000;
}

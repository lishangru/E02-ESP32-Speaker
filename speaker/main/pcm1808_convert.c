#include "pcm1808_convert.h"
#include <string.h>

size_t pcm1808_slots_to_pcm16(const uint32_t *slots, size_t frames,
                              int16_t *pcm, size_t capacity_frames)
{
    if (!slots || !pcm) return 0;
    if (frames > capacity_frames) frames = capacity_frames;
    for (size_t i = 0; i < frames * 2; ++i) {
        uint16_t upper = (uint16_t)(slots[i] >> 16);
        memcpy(&pcm[i], &upper, sizeof(upper));
    }
    return frames;
}

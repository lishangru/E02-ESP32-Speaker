#include "screen_prompt_buffer.h"
#include "device_protocol.h"
#include <string.h>
void screen_prompt_expire(screen_prompt_buffer_t *p, int64_t now) {
    if (p->receiving && (now < p->touched_us || now-p->touched_us > SCREEN_PROMPT_TIMEOUT_US)) {
        p->receiving=false; p->ready=false; p->received=0;
    }
}
bool screen_prompt_begin(screen_prompt_buffer_t *p, size_t length, int64_t now) {
    if (!p || !p->data || !length || (length&1U) || length>SCREEN_PROMPT_MAX_BYTES) return false;
    p->expected=length; p->received=0; p->touched_us=now; p->receiving=true; p->ready=false; return true;
}
bool screen_prompt_write(screen_prompt_buffer_t *p, size_t offset, const uint8_t *data, size_t length, int64_t now) {
    if (!p || !data) return false;
    screen_prompt_expire(p,now);
    if (!p->receiving || offset!=p->received || !length || length>44 || length>p->expected-p->received) return false;
    memcpy(p->data+offset,data,length); p->received+=length; p->touched_us=now; return true;
}
bool screen_prompt_commit(screen_prompt_buffer_t *p, uint32_t crc, int64_t now) {
    if (!p) return false;
    screen_prompt_expire(p,now);
    if (!p->receiving || p->received!=p->expected || dc_crc32(p->data,p->expected)!=crc) return false;
    p->receiving=false; p->ready=true; return true;
}

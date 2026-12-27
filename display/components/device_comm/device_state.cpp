#include "device_state.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <cstring>
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static DeviceState state;
static char metadata_staging[2][65];
static bool metadata_pending[2];
void device_state_get(DeviceState *out)
{
    taskENTER_CRITICAL(&lock);
    *out = state;
    taskEXIT_CRITICAL(&lock);
    // 搜台保留原驱动晶振静默窗口；其它情况3秒失联即清除有效位。
    int64_t limit = out->hardware.fm_busy ? 15000000 : 3000000;
    out->online = out->received_us && esp_timer_get_time() - out->received_us < limit;
    if (!out->online)
        out->hardware.valid = 0;
}
void device_state_peer_reset(uint32_t s)
{
    taskENTER_CRITICAL(&lock);
    if (state.peer_session != s)
    {
        state = DeviceState{};
        memset(metadata_staging,0,sizeof(metadata_staging));
        memset(metadata_pending,0,sizeof(metadata_pending));
        state.peer_session = s;
        ++state.revision;
    }
    taskEXIT_CRITICAL(&lock);
}
void device_state_apply(const dc_message_t &m)
{
    dc_state_t next{};
    if (m.type == DC_STATE && dc_unpack_state(&m, &next))
    {
        taskENTER_CRITICAL(&lock);
        state.hardware = next;
        state.test_mode = false;
        state.received_us = esp_timer_get_time();
        ++state.revision;
        taskEXIT_CRITICAL(&lock);
    }
    else if (m.type == DC_TEST && m.length == 4)
    {
        taskENTER_CRITICAL(&lock);
        state.hardware.valid = 0;
        state.test_mode = true;
        state.test_counter = dc_get32(m.payload);
        state.received_us = esp_timer_get_time();
        ++state.revision;
        taskEXIT_CRITICAL(&lock);
    }
    else if (m.type == DC_METADATA && m.length >= 2)
    {
        uint8_t field = m.payload[0], offset = m.payload[1];
        size_t n = m.length - 2;
        if (field > 1 || offset > 63 || offset + n > 64)
            return;
        taskENTER_CRITICAL(&lock);
        char *staged=metadata_staging[field];
        if (!offset) { memset(staged,0,65); metadata_pending[field]=true; }
        if (metadata_pending[field] && (offset==0 || offset==40)) {
            memcpy(staged + offset, m.payload + 2, n);
            staged[offset + n] = 0;
            if (offset==40 || n<40) {
                char *p = field ? state.artist : state.title;
                if (strcmp(p,staged)!=0) { memcpy(p,staged,65); ++state.revision; }
                metadata_pending[field]=false;
            }
        }
        taskEXIT_CRITICAL(&lock);
    }
}
void device_state_ack(uint8_t r)
{
    taskENTER_CRITICAL(&lock);
    state.last_result = r;
    ++state.revision;
    taskEXIT_CRITICAL(&lock);
}
void wifi_update(const DeviceState &s){
 taskENTER_CRITICAL(&lock);
 auto rev=state.revision+1;
 auto result=state.last_result;
 state=s;state.last_result=result;state.revision=rev;
 taskEXIT_CRITICAL(&lock);
}

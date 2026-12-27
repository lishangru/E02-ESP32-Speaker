#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C"
{
#endif
/* 固定64字节，显式小端；禁止直接发送C结构体内存。 */
#define DC_ADDRESS 0x42
#define DC_FRAME_SIZE 64
#define DC_PAYLOAD_MAX 47
#define DC_VERSION 1
    enum
    {
        DC_HELLO = 1,
        DC_STATE = 2,
        DC_METADATA = 3,
        DC_POLL = 4,
        DC_COMMAND = 5,
        DC_ACK = 6,
        DC_IDLE = 7,
        DC_ERROR = 8,
        DC_TEST = 9
    };
    enum
    {
        DC_PLAY = 1,
        DC_PAUSE,
        DC_NEXT,
        DC_PREVIOUS,
        DC_VOLUME,
        DC_SOURCE,
        DC_FREQUENCY,
        DC_SEEK,
        DC_SCAN,
        DC_RTC_SET,
        DC_SCAN_CANCEL,
        DC_VOLUME_STEP,
        DC_PROMPT_BEGIN,
        DC_PROMPT_CHUNK,
        DC_PROMPT_COMMIT,
        DC_ALARM_PLAY,
        DC_ALARM_STOP,
        DC_LAMP_LEVEL
    };
    enum
    {
        DC_OK = 0,
        DC_ACCEPTED = 1,
        DC_UNSUPPORTED = 2,
        DC_INVALID = 3,
        DC_NOT_READY = 4,
        DC_BUSY = 5,
        DC_FAILED = 6,
        DC_UNCERTAIN = 7
    };
    enum
    {
        DC_V_BT = 1U << 0,
        DC_V_VOLUME = 1U << 1,
        DC_V_FM = 1U << 2,
        DC_V_RTC = 1U << 3,
        DC_V_BATTERY = 1U << 4,
        DC_V_CHARGE = 1U << 5,
        DC_V_BUS = 1U << 6,
        DC_V_CURRENT = 1U << 7,
        DC_V_POWER = 1U << 8,
        DC_V_CHARGE_CURRENT = 1U << 9,
        DC_V_QI = 1U << 10,
        DC_V_INPUT = 1U << 11,
        DC_V_LAMP = 1U << 12
    };
    typedef struct
    {
        uint8_t type, length, flags;
        uint32_t session, sequence;
        uint8_t payload[DC_PAYLOAD_MAX];
    } dc_message_t;
    typedef struct
    {
        uint32_t valid, uptime_s;
        uint8_t connected, playing, volume, source, fm_busy, fm_count;
        uint16_t fm_frequency, year, battery_mv, bus_mv;
        uint8_t month, day, hour, minute, second, charge, current_role, qi_active, input_present, input_type, lamp_level;
        int32_t current_ma, power_mw;
        uint16_t charge_ma;
        int32_t fm_result;
    } dc_state_t;
    uint8_t dc_crc8(const uint8_t *data, size_t length);
    uint32_t dc_crc32(const uint8_t *data, size_t length);
    bool dc_encode(const dc_message_t *message, uint8_t *out);
    bool dc_decode(const uint8_t *frame, size_t length, dc_message_t *out);
    void dc_put16(uint8_t *p, uint16_t x);
    void dc_put32(uint8_t *p, uint32_t x);
    uint16_t dc_get16(const uint8_t *p);
    uint32_t dc_get32(const uint8_t *p);
    void dc_pack_state(const dc_state_t *s, dc_message_t *message);
    bool dc_unpack_state(const dc_message_t *message, dc_state_t *out);
    /* stop-and-wait去重：同一屏幕会话严格递增，重试只重发ACK。 */
    typedef struct
    {
        uint32_t session, sequence;
        uint8_t result;
        bool valid;
    } dc_dedup_t;
    bool dc_is_duplicate(const dc_dedup_t *d, const dc_message_t *m);
    void dc_remember(dc_dedup_t *d, const dc_message_t *m, uint8_t result);
    typedef struct
    {
        uint8_t bytes[128];
        size_t used;
    } dc_stream_t;
    /* 处理超时短读留下的FIFO尾部；连续流中重新寻找CRC正确的固定帧。 */
    bool dc_stream_feed(dc_stream_t *stream, const uint8_t *bytes, size_t length, dc_message_t *out);
#ifdef __cplusplus
}
#endif

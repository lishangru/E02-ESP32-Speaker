#include "device_protocol.h"
#include <string.h>
void dc_put16(uint8_t *p, uint16_t x)
{
    p[0] = (uint8_t)x;
    p[1] = (uint8_t)(x >> 8);
}
void dc_put32(uint8_t *p, uint32_t x)
{
    for (unsigned i = 0; i < 4; i++)
        p[i] = (uint8_t)(x >> (i * 8));
}
uint16_t dc_get16(const uint8_t *p)
{
    return p[0] | ((uint16_t)p[1] << 8);
}
uint32_t dc_get32(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
uint8_t dc_crc8(const uint8_t *p, size_t n)
{
    uint8_t c = 0;
    while (n--)
    {
        c ^= *p++;
        for (int i = 0; i < 8; i++)
            c = (uint8_t)((c << 1) ^ ((c & 128) ? 7 : 0));
    }
    return c;
}
uint32_t dc_crc32(const uint8_t *p, size_t n)
{
    uint32_t crc = 0xffffffffU;
    while (n--) {
        crc ^= *p++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}
bool dc_encode(const dc_message_t *m, uint8_t *out)
{
    if (!m || !out || m->length > DC_PAYLOAD_MAX || m->type < DC_HELLO || m->type > DC_TEST)
        return false;
    memset(out, 0, 64);
    out[0] = 0xa5;
    out[1] = 0x5a;
    out[2] = DC_VERSION;
    out[3] = m->type;
    dc_put32(out + 4, m->session);
    dc_put32(out + 8, m->sequence);
    out[12] = m->length;
    out[13] = m->flags;
    memcpy(out + 16, m->payload, m->length);
    out[63] = dc_crc8(out, 63);
    return true;
}
bool dc_decode(const uint8_t *p, size_t n, dc_message_t *m)
{
    if (!p || !m || n != 64 || p[0] != 0xa5 || p[1] != 0x5a || p[2] != DC_VERSION || p[3] < DC_HELLO ||
        p[3] > DC_TEST || p[12] > 47 || p[14] || p[15] || dc_crc8(p, 63) != p[63])
        return false;
    for (unsigned i = 16 + p[12]; i < 63; i++)
        if (p[i])
            return false;
    memset(m, 0, sizeof(*m));
    m->type = p[3];
    m->length = p[12];
    m->flags = p[13];
    m->session = dc_get32(p + 4);
    m->sequence = dc_get32(p + 8);
    memcpy(m->payload, p + 16, m->length);
    return true;
}
void dc_pack_state(const dc_state_t *s, dc_message_t *m)
{
    m->type = DC_STATE;
    m->length = 47;
    uint8_t *p = m->payload;
    memset(p, 0, 47);
    dc_put32(p, s->valid);
    dc_put32(p + 4, s->uptime_s);
    p[8] = s->connected;
    p[9] = s->playing;
    p[10] = s->volume;
    p[11] = s->source;
    p[12] = s->fm_busy;
    p[13] = s->fm_count;
    dc_put16(p + 14, s->fm_frequency);
    dc_put16(p + 16, s->year);
    p[18] = s->month;
    p[19] = s->day;
    p[20] = s->hour;
    p[21] = s->minute;
    p[22] = s->second;
    p[23] = s->charge;
    dc_put16(p + 24, s->battery_mv);
    dc_put16(p + 26, s->bus_mv);
    dc_put32(p + 28, (uint32_t)s->current_ma);
    dc_put32(p + 32, (uint32_t)s->power_mw);
    dc_put16(p + 36, s->charge_ma);
    p[38] = s->current_role;
    dc_put32(p + 39, (uint32_t)s->fm_result);
    p[44] = s->qi_active;
    p[45] = (s->input_present & 1U) | ((s->lamp_level & 3U) << 1);
    p[46] = s->input_type;
}
bool dc_unpack_state(const dc_message_t *m, dc_state_t *s)
{
    if (!m || !s || m->type != DC_STATE || m->length != 47)
        return false;
    const uint8_t *p = m->payload;
    if (p[8] > 1 || p[9] > 1 || p[10] > 127 || p[11] > 1 || p[12] > 1 || p[23] > 3 || p[44] > 1 || p[45] > 7 || p[46] > 7)
        return false;
    if ((dc_get32(p) & DC_V_FM) && (dc_get16(p + 14) < 875 || dc_get16(p + 14) > 1080))
        return false;
    if ((dc_get32(p) & DC_V_RTC) && (dc_get16(p + 16) < 2000 || p[18] < 1 || p[18] > 12 || p[19] < 1 || p[19] > 31 ||
                                     p[20] > 23 || p[21] > 59 || p[22] > 59))
        return false;
    memset(s, 0, sizeof(*s));
    s->valid = dc_get32(p);
    s->uptime_s = dc_get32(p + 4);
    s->connected = p[8];
    s->playing = p[9];
    s->volume = p[10];
    s->source = p[11];
    s->fm_busy = p[12];
    s->fm_count = p[13];
    s->fm_frequency = dc_get16(p + 14);
    s->year = dc_get16(p + 16);
    s->month = p[18];
    s->day = p[19];
    s->hour = p[20];
    s->minute = p[21];
    s->second = p[22];
    s->charge = p[23];
    s->battery_mv = dc_get16(p + 24);
    s->bus_mv = dc_get16(p + 26);
    s->current_ma = (int32_t)dc_get32(p + 28);
    s->power_mw = (int32_t)dc_get32(p + 32);
    s->charge_ma = dc_get16(p + 36);
    s->current_role = p[38];
    s->fm_result = (int32_t)dc_get32(p + 39);
    s->qi_active = p[44];
    s->input_present = p[45] & 1U;
    s->lamp_level = (p[45] >> 1) & 3U;
    s->input_type = p[46];
    return true;
}
bool dc_is_duplicate(const dc_dedup_t *d, const dc_message_t *m)
{
    return d->valid && d->session == m->session && m->sequence <= d->sequence;
}
void dc_remember(dc_dedup_t *d, const dc_message_t *m, uint8_t r)
{
    d->session = m->session;
    d->sequence = m->sequence;
    d->result = r;
    d->valid = true;
}
bool dc_stream_feed(dc_stream_t *s, const uint8_t *p, size_t n, dc_message_t *out)
{
    if (!s || !p || !out || n > 64 || s->used > 63)
        return false;
    memcpy(s->bytes + s->used, p, n);
    s->used += n;
    for (size_t offset = 0; offset + 64 <= s->used; offset++)
    {
        if (dc_decode(s->bytes + offset, 64, out))
        {
            size_t remain = s->used - offset - 64;
            memmove(s->bytes, s->bytes + offset + 64, remain);
            s->used = remain;
            return true;
        }
    }
    if (s->used > 63)
    {
        memmove(s->bytes, s->bytes + s->used - 63, 63);
        s->used = 63;
    }
    return false;
}

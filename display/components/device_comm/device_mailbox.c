#include "device_mailbox.h"
#include <string.h>
void dc_mailbox_init(dc_mailbox_t *b, uint32_t session)
{
    memset(b, 0, sizeof(*b));
    b->session = session;
}
bool dc_mailbox_peer(dc_mailbox_t *b, uint32_t peer)
{
    if (!peer || peer == b->peer)
        return false;
    b->reset_dropped += b->count + (b->pending ? 1 : 0);
    b->head = b->count = 0;
    b->pending = false;
    b->peer = peer;
    return true;
}
bool dc_mailbox_push(dc_mailbox_t *b, uint8_t op, uint32_t arg, int64_t now)
{
    uint8_t payload[5] = {op};
    dc_put32(payload+1, arg);
    return dc_mailbox_push_payload(b, payload, sizeof(payload), now);
}
bool dc_mailbox_push_payload(dc_mailbox_t *b, const uint8_t *payload, uint8_t length, int64_t now)
{
    if (!payload || !length || length > DC_PAYLOAD_MAX) return false;
    if (!b->peer || b->count == DC_QUEUE_CAPACITY)
        return false;
    dc_action_t *a = &b->queue[(b->head + b->count) % DC_QUEUE_CAPACITY];
    a->length = length;
    memcpy(a->payload, payload, length);
    a->queued_us = now;
    ++b->count;
    return true;
}
bool dc_mailbox_poll(dc_mailbox_t *b, int64_t now, dc_message_t *m)
{
    if (b->pending && now - b->pending_since >= 15000000)
    {
        b->pending = false;
        ++b->expired;
    }
    while (!b->pending && b->count)
    {
        dc_action_t a = b->queue[b->head];
        b->head = (b->head + 1) % DC_QUEUE_CAPACITY;
        --b->count;
        if (now - a.queued_us >= 15000000)
        {
            ++b->expired;
            continue;
        }
        // 序号回绕必须新会话；拒绝继续分配，不能把新命令当旧命令。
        if (b->sequence == UINT32_MAX)
        {
            ++b->expired;
            continue;
        }
        b->message = (dc_message_t){.type = DC_COMMAND, .session = b->session, .sequence = ++b->sequence, .length = a.length};
        memcpy(b->message.payload, a.payload, a.length);
        b->pending = true;
        b->pending_since = now;
    }
    if (!b->pending)
        return false;
    *m = b->message;
    return true;
}
bool dc_mailbox_ack(dc_mailbox_t *b, const dc_message_t *m, uint8_t *r)
{
    if (!b->pending || m->type != DC_ACK || m->length != 5 || m->session != b->peer ||
        m->sequence != b->message.sequence || dc_get32(m->payload) != b->session)
        return false;
    b->pending = false;
    *r = m->payload[4];
    return true;
}

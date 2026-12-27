#pragma once
#include "device_protocol.h"
#ifdef __cplusplus
extern "C"
{
#endif
#define DC_QUEUE_CAPACITY 8
    typedef struct
    {
        uint8_t length;
        uint8_t payload[DC_PAYLOAD_MAX];
        int64_t queued_us;
    } dc_action_t;
    typedef struct
    {
        dc_action_t queue[DC_QUEUE_CAPACITY];
        unsigned head, count;
        uint32_t session, peer, sequence;
        bool pending;
        dc_message_t message;
        int64_t pending_since;
        uint32_t expired, reset_dropped;
    } dc_mailbox_t;
    /* 调用者负责短临界区互斥；无分配，无RTOS依赖，可主机测试真实实现。 */
    void dc_mailbox_init(dc_mailbox_t *b, uint32_t session);
    bool dc_mailbox_peer(dc_mailbox_t *b, uint32_t peer);
    bool dc_mailbox_push(dc_mailbox_t *b, uint8_t operation, uint32_t argument, int64_t now);
    bool dc_mailbox_push_payload(dc_mailbox_t *b, const uint8_t *payload, uint8_t length, int64_t now);
    bool dc_mailbox_poll(dc_mailbox_t *b, int64_t now, dc_message_t *message);
    bool dc_mailbox_ack(dc_mailbox_t *b, const dc_message_t *ack, uint8_t *result);
#ifdef __cplusplus
}
#endif

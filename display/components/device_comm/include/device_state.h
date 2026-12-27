#pragma once
#include "device_protocol.h"
struct DeviceState
{
    dc_state_t hardware{};
    bool online = false;
    bool alarm_enabled=false, ringing=false, snoozed=false;
    int alarm_minute=420,percent=-1;
    uint16_t presets[3]{};
    uint32_t scanId=0;
    bool scanning=false;
    char scanBits[53]{};
    bool bt_enabled=false;
    uint32_t revision = 0, peer_session = 0;
    int64_t received_us = 0;
    uint8_t last_result = DC_NOT_READY;
    bool test_mode = false;
    uint32_t test_counter = 0;
    char title[128]{}, artist[128]{};
    uint32_t duration=0,position=0,track=0;bool pending=false;
};
void device_state_get(DeviceState *out);
void device_state_apply(const dc_message_t &message);
void device_state_ack(uint8_t result);
void device_state_peer_reset(uint32_t session);
void wifi_update(const DeviceState &s);

bool wifi_only();
bool set_wifi_only(bool yes);
int link_route();

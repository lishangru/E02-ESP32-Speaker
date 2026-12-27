#pragma once
#include "device_state.h"
bool ui_bridge_demo();
DeviceState ui_bridge_state();
bool ui_bridge_send(uint8_t operation, uint32_t argument = 0);

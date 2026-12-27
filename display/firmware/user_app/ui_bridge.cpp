#include "ui_bridge.h"
#include "device_comm.h"
#include "esp_log.h"
#include "sdkconfig.h"
bool ui_bridge_demo()
{
#if CONFIG_SPEAKER_UI_DEMO
    return true;
#else
    return false;
#endif
}
DeviceState ui_bridge_state()
{
    DeviceState s;
    device_state_get(&s);
    return s;
}
bool ui_bridge_send(uint8_t op, uint32_t arg)
{
    bool ok = device_comm_command(op, arg);
    if (!ok)
        ESP_LOGW("ui_bridge", "command not queued op=%u (offline or queue full)", op);
    return ok;
}

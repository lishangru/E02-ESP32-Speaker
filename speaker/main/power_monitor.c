#include "power_monitor.h"
#include "board_i2c.h"
#include "esp_timer.h"
#include "speaker_config.h"
#include "esp_log.h"
#include "charge_status_filter.h"
#include <stddef.h>
static i2c_master_dev_handle_t bq, ina;
static bool conversion_pending, continuous_seen;
static int64_t conversion_started, continuous_started, battery_at;
static uint16_t cached_battery_mv;
static power_filter_t pg_filter, charge_filter, wireless;
static uint16_t cached_ma;
static int64_t current_at,ina_at;
static uint8_t input_type;
static dc_state_t last_ina;
int64_t power_battery_timestamp(void){return battery_at;}
static int64_t diagnostic_at;

static esp_err_t read_bytes(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *p, size_t n)
{
    return i2c_master_transmit_receive(d, &reg, 1, p, n, 15);
}
esp_err_t power_monitor_init(void)
{
    i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .scl_speed_hz = 100000};
    cfg.device_address = 0x6a;
    esp_err_t e = i2c_master_bus_add_device(board_i2c_bus(), &cfg, &bq);
    if (e != ESP_OK)
        return e;
    cfg.device_address = 0x40;
    return i2c_master_bus_add_device(board_i2c_bus(), &cfg, &ina);
}
void power_monitor_sample(dc_state_t *s)
{
    bool locked=board_i2c_lock(3);
    uint8_t r[2], adc = 0, status_raw = 0;
    int64_t now = esp_timer_get_time();
    uint8_t identity=0;
    esp_err_t identity_err=locked && bq ? read_bytes(bq, 0x14, &identity, 1) : ESP_FAIL;
    bool bq_ok = identity_err == ESP_OK && (identity & 0x38) == 0x38;
    if (!bq_ok && now-diagnostic_at >= 10000000) {
        ESP_LOGW("power_monitor", "BQ unavailable id=%02x read=%d", identity, (int)identity_err);
        diagnostic_at=now;
    }
    bool status_read=bq_ok && read_bytes(bq, 0x0b, r, 1) == ESP_OK;
    if (status_read) status_raw=r[0];
    if(status_read)input_type=status_raw>>5;
    if(power_filter(&pg_filter,status_read,(status_raw>>2)&1,now,100000,&s->input_present)){
        s->input_type=input_type;
        s->valid |= DC_V_INPUT;
    }else s->input_present=0;
    uint8_t phase=(status_raw>>3)&3;
    if(power_filter(&charge_filter,status_read,phase,now,phase==3?3000000:225000,&s->charge))
        s->valid |= DC_V_CHARGE;
    else s->charge=0;
    if((s->valid&DC_V_INPUT)&&!s->input_present){
        s->charge=0;
        s->valid|=DC_V_CHARGE;
        charge_filter.known=false;
        charge_filter.pending=false;
    }
    if(!s->input_present || (s->charge!=1 && s->charge!=2))current_at=0;
    if (bq_ok && read_bytes(bq, 0x02, &adc, 1) == ESP_OK)
    {
        if (now - diagnostic_at >= 10000000) {
            uint8_t sample = 0, current = 0, input = 0;
            esp_err_t sample_err = read_bytes(bq, 0x0e, &sample, 1);
            esp_err_t current_err = read_bytes(bq, 0x12, &current, 1);
            esp_err_t input_err = read_bytes(bq, 0x11, &input, 1);
            ESP_LOGI("power_monitor", "BQ id=%02x status=%02x raw_ok=%u status_valid=%u charge=%u pg=%u type=%u adc=%02x pending=%d bat=%02x/%d current=%02x/%d vbus=%02x/%d", identity,
                     status_raw, status_read, !!(s->valid & DC_V_CHARGE), s->charge, s->input_present, s->input_type, adc, conversion_pending,
                     sample, (int)sample_err, current, (int)current_err, input, (int)input_err);
            diagnostic_at = now;
        }
        bool continuous = (adc & 0x40) != 0;
        if (continuous && !continuous_seen) { continuous_seen = true; continuous_started = now; }
        if (!continuous) continuous_seen = false; else conversion_pending=false;
        bool fresh = continuous ? now - continuous_started >= 1000000 && now-battery_at>=1000000 :
            conversion_pending && !(adc & 0x80) && now - conversion_started >= 1000000;
        if (fresh && read_bytes(bq, 0x0e, r, 1) == ESP_OK)
        {
            uint16_t mv=2304+20*(r[0]&127);
            if(mv>=2500 && mv<=4500){cached_battery_mv=mv;battery_at=now;}
            if (!continuous) conversion_pending = false;
        }
        if (fresh && (s->valid & DC_V_CHARGE) && (s->charge == 1 || s->charge == 2) && read_bytes(bq, 0x12, r, 1) == ESP_OK)
        {
            cached_ma=50*(r[0]&127);current_at=now;
        }
        if (conversion_pending && now - conversion_started > 5000000) conversion_pending = false;
        if (!continuous && !(adc & 0x80) && !conversion_pending) {
            uint8_t command[] = {0x02, (uint8_t)(adc | 0x80)};
            if (i2c_master_transmit(bq, command, sizeof(command), 15) == ESP_OK) {
                conversion_pending = true; conversion_started = now;
            }
        }
    } else if (locked && conversion_pending && now-conversion_started>5000000) {
        conversion_pending=false;
    }
    /* Retain only a recently completed conversion across brief I2C failures. */
    if (battery_at && now >= battery_at && now-battery_at < 5000000 && cached_battery_mv >= 2500 && cached_battery_mv <= 4500) {
        s->battery_mv = cached_battery_mv; s->valid |= DC_V_BATTERY;
    }
    if(current_at && now-current_at<2200000 && s->input_present && (s->charge==1 || s->charge==2)){
        s->charge_ma=cached_ma;s->valid|=DC_V_CHARGE_CURRENT;
    }
    uint8_t cfg[2];
    if (locked && ina && read_bytes(ina, 0x00, cfg, 2) == ESP_OK &&
        ((cfg[1] & 7) == 7) &&
        read_bytes(ina, 0x02, r, 2) == ESP_OK)
    {
        uint16_t bus = ((uint16_t)r[0] << 8) | r[1];
        if ((bus & 2) && !(bus & 1))
        {
            s->bus_mv = (bus >> 3) * 4;
            s->valid |= DC_V_BUS;
#if SPEAKER_INA_SHUNT_MILLIOHM > 0 && SPEAKER_INA_CURRENT_ROLE > 0
            if (read_bytes(ina, 0x01, r, 2) == ESP_OK)
            {
                int16_t raw = (int16_t)(((uint16_t)r[0] << 8) | r[1]);
                s->current_ma = (int32_t)raw * 10 / SPEAKER_INA_SHUNT_MILLIOHM;
                s->power_mw = (int32_t)((int64_t)s->current_ma * s->bus_mv / 1000);
                s->current_role = SPEAKER_INA_CURRENT_ROLE;
                s->valid |= DC_V_CURRENT | DC_V_POWER;
                if(qi_filter(&wireless,s->bus_mv,s->current_ma,now,&s->qi_active))s->valid|=DC_V_QI;
                else s->qi_active=0;
                ina_at=now;last_ina=*s;
#endif
            }
        }
    }
    if(locked)board_i2c_unlock();
    if(!(s->valid&DC_V_CURRENT) && ina_at && now-ina_at<650000){
        s->bus_mv=last_ina.bus_mv;s->current_ma=last_ina.current_ma;
        s->power_mw=last_ina.power_mw;s->current_role=last_ina.current_role;
        s->qi_active=last_ina.qi_active;
        s->valid|=last_ina.valid&(DC_V_BUS|DC_V_CURRENT|DC_V_POWER|DC_V_QI);
    }
}

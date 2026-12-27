#include "rtc_clock.h"

#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "speaker_config.h"
#include "board_i2c.h"

#define RTC_I2C_ADDRESS 0x68
#define RTC_I2C_TIMEOUT_MS 100

static const char *TAG = "rtc";
static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_device;
static bool s_present;

static uint8_t bcd_to_bin(uint8_t value)
{
    return (uint8_t)((value >> 4) * 10U + (value & 0x0fU));
}

static uint8_t bin_to_bcd(unsigned value)
{
    return (uint8_t)(((value / 10U) << 4) | (value % 10U));
}

static bool valid_date_time(const struct tm *value)
{
    if (!value) return false;
    int year = value->tm_year + 1900;
    int month = value->tm_mon + 1;
    if (year < 2000 || year > 2199 || month < 1 || month > 12 ||
        value->tm_hour < 0 || value->tm_hour > 23 || value->tm_min < 0 || value->tm_min > 59 ||
        value->tm_sec < 0 || value->tm_sec > 59) return false;
    static const uint8_t days_in_month[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    unsigned days = days_in_month[month - 1];
    bool leap_year = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (month == 2 && leap_year) ++days;
    return value->tm_mday >= 1 && (unsigned)value->tm_mday <= days;
}

esp_err_t rtc_clock_init(void)
{
    esp_err_t err = board_i2c_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(err));
        return err;
    }
    s_bus = board_i2c_bus();

    const i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = RTC_I2C_ADDRESS,
        .scl_speed_hz = 100000,
    };
    err = i2c_master_bus_add_device(s_bus, &device_config, &s_device);
    if (err == ESP_OK) err = i2c_master_probe(s_bus, RTC_I2C_ADDRESS, RTC_I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "DS3231 not detected at 0x68 on SDA=%d SCL=%d: %s",
                 SPEAKER_RESERVED_I2C_SDA, SPEAKER_RESERVED_I2C_SCL, esp_err_to_name(err));
        if (s_device) {
            i2c_master_bus_rm_device(s_device);
            s_device = NULL;
        }
        s_bus = NULL;
        return err;
    }

    s_present = true;
    ESP_LOGI(TAG, "DS3231 detected at 0x68 (SDA=%d SCL=%d)",
             SPEAKER_RESERVED_I2C_SDA, SPEAKER_RESERVED_I2C_SCL);
    rtc_clock_log_time();
    return ESP_OK;
}

bool rtc_clock_is_present(void)
{
    return s_present;
}

static esp_err_t get_time_unlocked(struct tm *out, bool *valid)
{
    if (!s_present || !out) return ESP_ERR_INVALID_STATE;
    uint8_t reg = 0x00;
    uint8_t data[7];
    esp_err_t err = i2c_master_transmit_receive(s_device, &reg, 1, data, sizeof(data), RTC_I2C_TIMEOUT_MS);
    if (err != ESP_OK) return err;

    uint8_t status_reg = 0x0f;
    uint8_t status = 0;
    err = i2c_master_transmit_receive(s_device, &status_reg, 1, &status, 1, RTC_I2C_TIMEOUT_MS);
    if (err != ESP_OK) return err;

    uint8_t seconds = bcd_to_bin(data[0] & 0x7fU);
    uint8_t minutes = bcd_to_bin(data[1] & 0x7fU);
    uint8_t hours;
    if (data[2] & 0x40U) {
        hours = bcd_to_bin(data[2] & 0x1fU);
        if (hours == 12) hours = 0;
        if (data[2] & 0x20U) hours += 12;
    } else {
        hours = bcd_to_bin(data[2] & 0x3fU);
    }
    uint8_t day = bcd_to_bin(data[4] & 0x3fU);
    uint8_t month = bcd_to_bin(data[5] & 0x1fU);
    int year = 2000 + bcd_to_bin(data[6]);
    if (data[5] & 0x80U) year += 100;

    struct tm result = {0};
    result.tm_sec = seconds;
    result.tm_min = minutes;
    result.tm_hour = hours;
    result.tm_mday = day;
    result.tm_mon = (int)month - 1;
    result.tm_year = year - 1900;
    result.tm_wday = (int)bcd_to_bin(data[3] & 0x07U) % 7;
    if (!valid_date_time(&result)) return ESP_ERR_INVALID_RESPONSE;
    *out = result;
    if (valid) *valid = (status & 0x80U) == 0;
    return ESP_OK;
}

static esp_err_t set_time_unlocked(const struct tm *value)
{
    if (!s_present) return ESP_ERR_INVALID_STATE;
    if (!valid_date_time(value)) return ESP_ERR_INVALID_ARG;

    int year = value->tm_year + 1900;
    uint8_t data[8] = {
        0x00,
        bin_to_bcd((unsigned)value->tm_sec),
        bin_to_bcd((unsigned)value->tm_min),
        bin_to_bcd((unsigned)value->tm_hour),
        1,
        bin_to_bcd((unsigned)value->tm_mday),
        (uint8_t)(bin_to_bcd((unsigned)(value->tm_mon + 1)) | (year >= 2100 ? 0x80U : 0U)),
        bin_to_bcd((unsigned)(year % 100)),
    };
    esp_err_t err = i2c_master_transmit(s_device, data, sizeof(data), RTC_I2C_TIMEOUT_MS);
    if (err != ESP_OK) return err;

    uint8_t status_reg = 0x0f;
    uint8_t status = 0;
    err = i2c_master_transmit_receive(s_device, &status_reg, 1, &status, 1, RTC_I2C_TIMEOUT_MS);
    if (err != ESP_OK) return err;
    uint8_t clear_osf[] = {0x0f, (uint8_t)(status & ~0x80U)};
    return i2c_master_transmit(s_device, clear_osf, sizeof(clear_osf), RTC_I2C_TIMEOUT_MS);
}

esp_err_t rtc_clock_get_time(struct tm *out, bool *valid)
{
    if (!board_i2c_lock(100)) return ESP_ERR_TIMEOUT;
    esp_err_t err = get_time_unlocked(out, valid);
    board_i2c_unlock();
    return err;
}

esp_err_t rtc_clock_set_time(const struct tm *value)
{
    if (!board_i2c_lock(100)) return ESP_ERR_TIMEOUT;
    esp_err_t err = set_time_unlocked(value);
    board_i2c_unlock();
    return err;
}

void rtc_clock_log_time(void)
{
    struct tm now;
    bool valid = false;
    esp_err_t err = rtc_clock_get_time(&now, &valid);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "RTC read failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "%04d-%02d-%02d %02d:%02d:%02d%s",
             now.tm_year + 1900, now.tm_mon + 1, now.tm_mday,
             now.tm_hour, now.tm_min, now.tm_sec,
             valid ? "" : " (time invalid: oscillator-stop flag set; send SYYYY-MM-DD HH:MM:SS)");
}

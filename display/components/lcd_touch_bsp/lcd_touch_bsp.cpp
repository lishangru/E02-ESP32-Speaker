#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "lcd_touch_bsp.h"
#include "esp_log.h"
#include "i2c_bsp.h"

LcdTouchPanel::LcdTouchPanel(I2cMasterBus& i2cbus,int dev_addr,int touch_rst_pin,int touch_int_pin) : i2cbus_(i2cbus) {
    i2c_master_bus_handle_t BusHandle = i2cbus_.Get_I2cBusHandle();
    i2c_device_config_t     dev_cfg   = {};
    dev_cfg.dev_addr_length           = I2C_ADDR_BIT_LEN_7;
    dev_cfg.scl_speed_hz              = 300000;
    dev_cfg.device_address            = dev_addr;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(BusHandle, &dev_cfg, &touch_dev_handle));

    if(touch_rst_pin != GPIO_NUM_NC) {
        gpio_config_t gpio_conf = {};
        gpio_conf.intr_type     = GPIO_INTR_DISABLE;
        gpio_conf.mode          = GPIO_MODE_OUTPUT;
        gpio_conf.pin_bit_mask  = (0x1ULL<<touch_rst_pin);
        gpio_conf.pull_down_en  = GPIO_PULLDOWN_DISABLE;
        gpio_conf.pull_up_en    = GPIO_PULLUP_ENABLE;

        ESP_ERROR_CHECK_WITHOUT_ABORT(gpio_config(&gpio_conf));
        touch_rst_pin_ = touch_rst_pin;
        touch_int_pin_=touch_int_pin;
        gpio_set_direction((gpio_num_t)touch_int_pin,GPIO_MODE_INPUT);
        gpio_set_pull_mode((gpio_num_t)touch_int_pin,GPIO_PULLUP_ONLY);
    }
}

LcdTouchPanel::~LcdTouchPanel() {
}

static volatile bool pending;
static void irq(void*){pending=true;}
void LcdTouchPanel::ResetTouch() {
    if(touch_rst_pin_ != GPIO_NUM_NC) {
        gpio_set_level((gpio_num_t)touch_rst_pin_,1);
        vTaskDelay(pdMS_TO_TICKS(200));
        gpio_set_level((gpio_num_t)touch_rst_pin_,0);
        vTaskDelay(pdMS_TO_TICKS(200));
        gpio_set_level((gpio_num_t)touch_rst_pin_,1);
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    auto pin=(gpio_num_t)touch_int_pin_;
    gpio_install_isr_service(0);
    gpio_set_intr_type(pin,GPIO_INTR_NEGEDGE);
    gpio_isr_handler_add(pin,irq,nullptr);
    esp_err_t ok=i2c_master_probe(i2cbus_.Get_I2cBusHandle(),0x5a,80);
    ESP_LOGI("CST9220","probe=%s",esp_err_to_name(ok));
    pending=true;
}
uint8_t LcdTouchPanel::GetCoords(uint16_t *x,uint16_t *y){
 static uint16_t px=0,py=0;
 static TickType_t until=0;
 TickType_t now=xTaskGetTickCount();
 if(pending||gpio_get_level((gpio_num_t)touch_int_pin_)==0){
  pending=false;
  uint8_t q[]={0xd0,0,0xab},d[15]={};
  esp_err_t e=i2c_master_transmit_receive(touch_dev_handle,q,2,d,sizeof d,30);
  if(!e)i2c_master_transmit(touch_dev_handle,q,3,30);
  if(!e&&d[6]==0xab){
   if((d[5]&127)&&(d[0]&15)==6){
    int rawX=d[1]*16+(d[3]>>4),rawY=d[2]*16+(d[3]&15);
    if(rawX<480&&rawY<480){
     // Native touch axes match the upright display.
     px=rawX;py=rawY;
     if(!until)ESP_LOGI("touch","%d,%d",px,py);
     until=now+pdMS_TO_TICKS(130);
    }
   }else until=0;
  }
 }
 *x=px;*y=py;
 if((int32_t)(until-now)>0&&until)return 1;
 until=0;return 0;
}



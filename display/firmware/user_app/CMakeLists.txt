idf_component_register(
  SRCS "user_app.cpp" "ui_bridge.cpp" "demo_clock_tests.cpp" "fonts/ui_text_28.c" "fonts/ui_text_32.c" "fonts/ui_text_40.c"
       "fonts/ui_text_48.c" "fonts/ui_text_56.c" "fonts/ui_song_28.c"
       "fonts/ui_clock_140.c" "fonts/ui_volume_120.c" "fonts/ui_lamp_132.c" "fonts/ui_icons_40.c"
       "fonts/ui_charge_icons_128.c" "fonts/ui_phone_160.c" "fonts/ui_bluetooth_128.c"
       "assets/ui_charge_bubbles.c" "assets/ui_charge_waves.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES main lvgl__lvgl lvgl_port_bsp i2c_bsp driver esp_driver_usb_serial_jtag esp_timer esp_lcd nvs_flash
  REQUIRES lcd_touch_bsp device_comm)

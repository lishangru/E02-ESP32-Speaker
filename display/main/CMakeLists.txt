idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "." "../../shared" REQUIRES device_comm user_app lvgl_port_bsp lvgl__lvgl i2c_bsp esp_driver_gpio nvs_flash espressif__esp_lcd_sh8601)




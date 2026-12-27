idf_component_register(SRCS "app_main.c" "bluetooth_audio.c" "audio_output.c" "rtc_clock.c" "board_i2c.c" "fm_radio.c" "fm_pcm_audio.c"
                            "audio_buffer.c" "audio_dsp.c" "fm_adc_dsp.c" "pcm1808_convert.c" "pcm1808_capture.c" "amplifier_ctrl.c" "system_monitor.c" "clock_probe.c"
                            "screen_link.c" "screen_prompt_buffer.c" "lamp_control.c" "power_monitor.c" "device_protocol.c" "emergency_remote.cpp"
                       EMBED_FILES "tef_v205_p512_lut.bin" "tef_v205_p512_patch.bin" "bt_mode_prompt.pcm" "bt_connected_prompt.pcm" "bt_disconnected_prompt.pcm"
                                   "radio_mode_prompt.pcm"
                       INCLUDE_DIRS "." "../../shared"
                       PRIV_REQUIRES bt nvs_flash esp_driver_i2s esp_driver_gpio esp_driver_pcnt
                                     esp_timer esp_system esp_app_format esp_driver_i2c esp_driver_uart esp_driver_rmt esp_adc esp_wifi esp_event esp_netif lwip esp_http_server json)



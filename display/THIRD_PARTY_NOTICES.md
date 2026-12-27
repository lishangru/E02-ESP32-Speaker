# 屏幕材料说明

当前硬件为 Waveshare ESP32-S3-Touch-AMOLED-2.16。以下为早期工程的出处记录，部分驱动和界面已修改，字体许可见 firmware/user_app/fonts/licenses。

# 第三方资料与资源

- `main/`、`components/i2c_bsp/`、`components/lcd_touch_bsp/`、`components/lvgl_port_bsp/` 及 `firmware/user_app/user_app.h` 来自微雪 **ESP32-S3-Touch-AMOLED-1.32** 厂家包的 `02 ESP-IDF/07_LVGL_V9_Test`。这些文件按本项目已验证的构建副本原样提供。厂家资料入口：https://docs.waveshare.net/ESP32-S3-Touch-AMOLED-1.32/Resources-And-Documents/
- LVGL 9.3.0、`espressif/esp_lcd_sh8601` 和 `espressif/cmake_utilities` 由 ESP-IDF Component Manager 获取，版本及组件哈希见 `dependencies.lock`；许可证随各下载组件提供。
- UI 使用 Montserrat、Source Han Sans SC 和 Font Awesome 的字形子集；随附许可证位于 `firmware/user_app/fonts/licenses/`。粗体原始字体及其许可证位于 `design/fonts/`。
- `design/references/` 的厂商产品图片仅作为设计参考，来源记录见 `design/设计依据与接口.md`。不将参考产品的界面或硬件资料认作本项目原创。

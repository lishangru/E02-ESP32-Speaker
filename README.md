# E02 桌面音箱

ESP32 蓝牙音箱与 FM 收音机，配有 2.16 英寸 AMOLED 触摸屏、夜灯、闹钟和可调无线充电支架。

![E02 外壳](enclosure/render1.png)

- [电路](hardware) · 嘉立创 EDA 专业版工程、主板 STEP
- [固件](speaker) · [触屏](display) · [通信](shared) · [手机端](mobile)
- [外壳 V4](enclosure) · STEP 装配、STL 打印件、参数化模型

使用 ESP-IDF 5.5.3，在 speaker 和 display 目录分别执行 `idf.py build`。编译前将两端及手机端的 `E02-demo-2026` 统一替换为自己的热点密码。

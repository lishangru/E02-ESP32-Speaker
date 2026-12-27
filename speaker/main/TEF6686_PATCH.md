# TEF6686 V205 p5.12 启动数据

ESP32 通过 I²C 把补丁和查找表发送给 TEF6686。数据由收音芯片执行和使用。ESP32 的启动代码位于 `fm_radio.c`。

数据从 PE5PVB/TEF6686_ESP32 的 `PatchByteValues205` 和 `LutByteValues205` 两个数组按原顺序提取。上游仓库声明 GPL‑3.0-or-later。原始数组和许可证在下列固定版本中可查。[原始数组](https://github.com/PE5PVB/TEF6686_ESP32/blob/7637c3e69690c3a897a4f1d1f352564641290ecd/src/Tuner_Patch_Lithio_V205_p512.h) · [上游许可证](https://github.com/PE5PVB/TEF6686_ESP32/blob/7637c3e69690c3a897a4f1d1f352564641290ecd/LICENSE)

| 文件 | 字节数 | SHA-256 |
| --- | ---: | --- |
| `tef_v205_p512_patch.bin` | 5754 | `63015f61875b8c0dbc0cb8475d8f0af56d1b1d5e10d0a7566bf7631f4a55536c` |
| `tef_v205_p512_lut.bin` | 128 | `cea118a509dc51a712f01f4915635b6e2ea6573c81419fa4eb763bcd01e7cd15` |

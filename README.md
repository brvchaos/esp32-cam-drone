# 无人机视觉模块 - ESP32-CAM 固件

基于 AI-Thinker ESP32-CAM + OV3660 摄像头的无人机视觉识别验证平台。

## 硬件

- **主板**: AI-Thinker ESP32-CAM
- **摄像头**: OV3660 (3MP, PID=0x3660 或 0x77)
- **存储**: microSD 卡 (FAT32 格式, 8~32GB)
- **供电**: 5V 充电器 (电脑 USB 口供电不足)

> 硬件注意: GPIO0 BOOT 电容会导致 OV3660 花屏，需焊掉。

## 功能

- WiFi AP 热点 (SSID: `Drone-Cam`, 密码: `12345678`, IP: `192.168.4.1`)
- 中文管理界面 (实时画面 / 拍照 / 录屏)
- MJPEG 实时视频流
- 拍照 (JPEG, 带时间戳水印, SD 卡存储)
- 录屏 (AVI/MJPG, 10fps, SD 卡存储)
- 时间同步 (前端浏览器自动同步时间到 ESP32)
- 时间戳文件名 (`20260705_013000.jpg` 格式)

## 版本历史

| 版本 | 说明 |
|------|------|
| v2.3 | 中文化 + 拍照卡顿修复 (stream 阻塞问题) |
| v2.4 | 时间同步 + 时间戳文件名 |
| v2.5 | SD 卡写入可靠性增强 (flush) |
| v2.6 | SD 卡写入验证 (已废弃, 会损坏 FAT 表) |
| v2.7 | SD 初始化简化修复 |
| v2.8 | 实时视频流修复 + 照片时间戳水印 |

## 编译

```bash
# 必须用项目级 PlatformIO (espressif32 v7.0.1, Arduino 2.x)
# 不要用 v55.x (Arduino 3.x), SD_MMC 有兼容问题

# 设置环境变量, 避免触发 100MB+ 包下载
export PLATFORMIO_CORE_DIR="$(pwd)/.platformio"

# 编译
pio run

# 烧录 (esptool v5.3.0, 支持 CP210x 自动复位)
python esptool.py --chip esp32 --port COM6 --baud 115200 \
  --before default_reset --after hard_reset \
  write-flash -z --flash-mode dio --flash-size detect \
  0x1000 .pio/build/ai-thinker-esp32-cam/bootloader.bin \
  0x8000 .pio/build/ai-thinker-esp32-cam/partitions.bin \
  0xe000 .platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin \
  0x10000 .pio/build/ai-thinker-esp32-cam/firmware.bin
```

## 关键经验

- **平台版本**: 必须用 espressif32 v7.0.1 (Arduino 2.x), 不要用 v55.x (Arduino 3.x)
  - Arduino 3.x 的 SD_MMC 需要 `setPins()`, 否则 `begin()` 返回 true 但写入静默失败
  - 编译时设 `PLATFORMIO_CORE_DIR` 指向项目级 `.platformio` 避免下载 100MB+ 包
- **烧录**: 用 esptool v5.3.0 直接烧 4 分区, CP210x 支持 DTR/RTS 自动复位
- **供电**: 电脑 USB 口不够, 需充电器独立 5V 供电
- **SD 卡**: FAT32 格式, 1-bit 模式 `SD_MMC.begin("/sdcard", true)`
- **SD 初始化**: 不要加写入测试, 在损坏的卡上会卡死导致看门狗复位

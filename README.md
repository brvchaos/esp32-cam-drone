# esp32-cam-drone

ESP32-CAM 无人机视觉识别验证项目

## 项目目标

- 验证 AI-Thinker ESP32-CAM + OV3660 摄像头在无人机场景下的表现
- 实现视频流、拍照、本地存储功能
- 为后续接入边缘计算板（如 RPi / Jetson Nano）做 AI 视觉识别做准备

## 硬件

- **主控**：AI-Thinker ESP32-CAM
- **摄像头**：OV3660（300 万像素）
- **供电**：独立 5V 供电（USB 口不够，需充电器）

## 固件功能

- WiFi AP 模式（SSID: `Drone-Cam`，密码: `12345678`）
- 实时视频流（`/stream`）
- 拍照（`/capture`）
- 录屏分段保存（`.avi`，防止断电丢失）
- 实时流自动抓拍（可配置间隔）
- SD 卡存储（FAT32，1-bit 模式）
- Basic Auth 认证（账号: `admin`，密码: `1316511l`）

## 使用方法

### 1. 烧录固件

```bash
# 进入 esp32-cam-firmware 目录
cd esp32-cam-firmware

# 用 esptool.py 烧录（需先进入下载模式：GPIO0 接 GND + 按 RST）
python -X utf-8 esptool.py --port COM6 write_flash \
  0x1000 bootloader.bin \
  0x8000 partitions.bin \
  0xe000 boot_app0.bin \
  0x10000 firmware.bin
```

### 2. 连接 WiFi

- 手机/电脑连接热点：`Drone-Cam`
- 密码：`12345678`

### 3. 访问管理页面

- 浏览器访问：`http://192.168.4.1:9880`
- 输入账号密码：`admin` / `1316511l`

### 4. Android App（可选）

- 安装 `DroneCamApp/DroneCam.apk`
- 功能：WebView 封装 + 后台 WiFi 锁保活 + 视频下载到 `Downloads/DroneCam/`

## 目录结构

```
esp32-cam-drone/
├── esp32-cam-firmware/   # 固件源码（PlatformIO）
├── DroneCamApp/          # Android App 源码
└── README.md              # 本文件
```

## 注意事项

- **GPIO0 BOOT 电容**：会导致 OV3660 花屏，需焊掉
- **SD 卡**：FAT32 格式，1-bit 模式（`SD_MMC.begin("/sdcard", true)`）
- **供电**：ESP32-CAM + OV3660 + SD 写入瞬间电流大，需用充电器独立供电

## 固件版本

- **v2.13**：添加 `last_save` 字段到 `/status` 端点
- **v2.12**：录屏分段即时保存 + 实时流自动抓拍 + 实时流时间戳 + 分辨率动态切换 + Basic Auth + 端口 9880

## License

MIT

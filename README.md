# 无人机视觉模块 - ESP32-CAM 固件 + Android App

基于 AI-Thinker ESP32-CAM 的无人机视觉识别验证平台，包含固件与配套 Android App 两部分。

## 仓库结构

| 目录 | 说明 |
|------|------|
| `esp32-cam-firmware/` | ESP32-CAM 固件源码（build12，支持 SD 卡录制） |
| `DroneCamApp/` | Android 配套 App（中文界面，支持预览 / 录制 / 相册 / 通知） |

## 固件功能（esp32-cam-firmware）

- WiFi AP 热点模式 + 摄像头配置
- MJPEG 实时视频流（WebServer）
- WebSocket 双向命令通道
- SD 卡录制（build12 新增，`USE_SD_CARD` 编译标志）
- 运动检测通知

构建环境：PlatformIO + Arduino-ESP32，配置见 `esp32-cam-firmware/platformio.ini`。

## Android App 功能（DroneCamApp）

- 网络扫描发现 ESP32-CAM 并添加
- 实时画面预览（WebView + WebSocket 控制）
- 拍照 / 录像（保存至手机 DCIM/EspCamera）
- 相册页浏览与管理
- 运动检测通知（图片存至 Documents/EspCamera）
- 摄像头参数设置（分辨率、画质、白平衡、特效等）

## 快速开始

1. 用 PlatformIO 编译并烧录 `esp32-cam-firmware/` 固件
2. 手机连接 ESP32-CAM 热点，浏览器打开 `http://192.168.4.1/` 配置 WiFi
3. 安装 `DroneCamApp` APK，App 会自动发现同网段的摄像头

## 致谢

本项目在原作者 [jensbeh/esp32-cam](https://github.com/jensbeh/esp32-cam) 基础上二改完成，感谢原作者的优秀工作。

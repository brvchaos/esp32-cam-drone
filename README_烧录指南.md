# ESP32-CAM + OV3660 固件烧录指南

## 一、你需要准备什么

| 硬件 | 说明 |
|------|------|
| AI-Thinker ESP32-CAM | 带 OV3660 摄像头 |
| USB-TTL 烧录器 | CP2102 / CH340 都行 |
| 杜邦线 5 根 | 烧录用 |
| MicroSD 卡 | 存照片用 |

## 二、接线（烧录模式）

```
USB-TTL          ESP32-CAM
-------          ----------
5V        →      5V
GND       →      GND
TX        →      U0R (GPIO3)
RX        →      U0T (GPIO1)
GND       →      GPIO0  ← 必须接地才能进烧录模式
```

> ⚠️ GPIO0 接地 = 烧录模式；烧完断开 GPIO0 的地线 = 正常运行模式

## 三、编译固件（三选一）

### 方法 A：ESPHome Web 烧录器（最简单，推荐）

1. 打开浏览器访问 **https://web.esphome.io/**
2. 点击 "Connect" 选择你的 USB-TTL 串口
3. 点击 "Prepare for first use"
4. 把 `drone-cam.yaml` 内容粘贴进去
5. 点击 "Install" → 等待编译烧录（约 5-10 分钟）

### 方法 B：命令行编译

```bash
# 1. 安装 ESPHome
pip install esphome

# 2. 编译
esphome compile drone-cam.yaml

# 3. 烧录（先接好线，GPIO0 接地）
esphome upload drone-cam.yaml --device COM3
# COM3 换成你的实际串口号

# 4. 看日志
esphome logs drone-cam.yaml --device COM3
```

### 方法 C：ESPHome Dashboard（图形界面）

```bash
# 1. 安装并启动 Dashboard
pip install esphome
esphome dashboard ./esp32-cam-firmware

# 2. 浏览器打开 http://localhost:6052
# 3. 点击 drone-cam → Install → 接好线烧录
```

## 四、烧录后使用（纯 AP 模式，无需路由器）

固件不需要连任何 WiFi，设备自身就是热点：

1. **断开 GPIO0 地线**，重新上电
2. 串口监视器应该显示：
   ```
   AP 启动: Drone-Cam
   AP IP: 192.168.4.1
   SD 卡就绪: 31268MB
   摄像头初始化完成
   ```
3. 手机或电脑搜索 WiFi 热点 **"Drone-Cam"**，密码 **12345678**
4. 连上后浏览器打开 **http://192.168.4.1**
5. 应该能看到：
   - 实时视频流
   - "手动拍照" 按钮
   - WiFi 信号、拍照计数器

## 五、拍照文件查看

照片存在 SD 卡里，文件名格式：
- `photo_0001.jpg` — 手动拍照
- `auto_0001.jpg` — 定时自动拍照

拔出 SD 卡插电脑就能看。

## 六、常见问题

| 问题 | 原因 | 解决 |
|------|------|------|
| 花屏 | GPIO0 防抖电容 | 焊掉 GPIO0 旁的电容 |
| 编译失败 | PlatformIO 版本 | `pip install -U esphome platformio` |
| 烧录失败 | 串口没选对/接线错 | 检查 TX-RX 交叉接，GPIO0 接地 |
| 连不上 AP | 密码错/距离远 | 确认密码 12345678，靠近设备 |
| SD 卡报错 | 卡没插好/不兼容 | 换张卡试试，FAT32 格式 |
| 画面太暗 | 曝光不够 | yaml 里加 `aec_value: 400` |

## 七、后续接入边缘 AI 板

等需要接 AI 板时，把 yaml 里注释掉的 MQTT 段取消注释，配置 broker 地址即可。

边缘板拉取当前帧：
```python
import requests
resp = requests.get("http://192.168.4.1/capture")
with open("frame.jpg", "wb") as f:
    f.write(resp.content)
# 然后送 AI 模型推理
```

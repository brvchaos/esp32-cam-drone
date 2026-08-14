#pragma once

#include <Arduino.h>
#include <FS.h>
#include <SD_MMC.h>
#include "esp_camera.h"
#include <vector>

// MJPEG-in-AVI 录制到 SD 卡。
// 由 WebSocket 指令 sdCard/recordStart / sdCard/recordStop 触发（见 main.cpp handle_WS）。
// 录制在独立 FreeRTOS 任务中连续抓帧并写入 AVI 容器（含结尾 idx1 索引）。

bool startSdRecording();
void stopSdRecording();
bool isSdRecording();
String getLastRecordingFile();
String getSdRecFailReason();

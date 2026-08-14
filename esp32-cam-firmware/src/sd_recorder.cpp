// MJPEG-in-AVI 录制模块：把摄像头连续帧写入 SD 卡上的 .avi 文件。
// 仅当编译时定义了 USE_SD_CARD 时才会被 main.cpp 调用。
#include "sd_recorder.h"
#include "cam/OV2640.h"

#ifdef USE_SD_CARD

#include "constants.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// ---- 录制状态 ----
static File recFile;
static bool recording = false;
static TaskHandle_t recTaskHandle = nullptr;
static uint32_t moviStart = 0;        // 'movi' 列表内首帧数据的文件偏移基准
static uint32_t riffSizePos = 0;      // RIFF 大小字段的文件位置（结尾回填）
static uint32_t moviSizePos = 0;      // 'movi' 列表大小字段位置（结尾回填）
static uint32_t avihTotalFramesPos = 0; // avih.dwTotalFrames 位置（结尾回填）
static uint32_t strhLengthPos = 0;    // strh.dwLength 位置（结尾回填）
static uint32_t avihFlagsPos = 0;     // avih.dwFlags 位置（超长录制无索引时清掉 HASINDEX）
static uint32_t frameCount = 0;
static uint32_t recWidth = 0;
static uint32_t recHeight = 0;
static int recFps = 10;               // 录制帧率（受 SD 写入带宽与 WiFi 推流共享限制，保守取 10）
static const uint32_t MAX_IDX = 20000; // 超出此帧数则不再写 idx1（约 33 分钟 @10fps）
static String lastRecordingFile = "";

// 帧索引（相对 moviStart 的数据偏移 + 补齐后长度）
static std::vector<uint32_t> frameOffsets;
static std::vector<uint32_t> frameSizes;

// sdMounted / sdWriteTestOk 在 main.cpp 中声明，这里复用
extern bool sdMounted;
extern bool sdWriteTestOk;
// cam 是 main.cpp 的全局相机对象；录制复用其当前帧，避免与推流成为两个独立消费者争用 fb 缓冲
extern OV2640 cam;

// 录制失败原因（透传给 App，便于定位 noframe / openfail / nomount 等）
static String sdRecFailReason = "unknown";

// 小端写入助手（AVI 是 little-endian）
static void writeLE(uint32_t v) {
  uint8_t b[4] = { (uint8_t)(v & 0xff), (uint8_t)((v >> 8) & 0xff),
                   (uint8_t)((v >> 16) & 0xff), (uint8_t)((v >> 24) & 0xff) };
  recFile.write(b, 4);
}
static void writeLE(uint16_t v) {
  uint8_t b[2] = { (uint8_t)(v & 0xff), (uint8_t)((v >> 8) & 0xff) };
  recFile.write(b, 2);
}
static void writeFCC(const char* s) {
  recFile.write((const uint8_t*)s, 4);
}

// 录制任务：独立任务连续抓帧写入 AVI 视频流。
// 使用独立的 esp_camera_fb_get/return 取帧，与实时推流（cam 缓存帧）互不干扰，
// 避免两个任务争用同一帧缓冲导致的竞态/空指针崩溃（设备重启、白屏、WS 掉线的根因）。
static void recordingTask(void* pv) {
  (void)pv;
  while (recording) {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    uint8_t* buf = fb->buf;
    size_t sz = fb->len;
    uint32_t chunkPos = recFile.position();
    writeFCC("00dc");          // 视频帧 chunk 标识
    writeLE((uint32_t)sz);
    recFile.write(buf, sz);
    if (sz & 1) recFile.write((uint8_t)0); // AVI chunk 必须偶数字节，补 0
    if (frameCount < MAX_IDX) {
      frameOffsets.push_back(chunkPos - moviStart + 8); // 数据相对 movi 列表起始的偏移
      frameSizes.push_back((uint32_t)(sz + (sz & 1 ? 1 : 0)));
    }
    frameCount++;
    esp_camera_fb_return(fb);
    vTaskDelay(pdMS_TO_TICKS(1000 / recFps));
  }
  recTaskHandle = nullptr;
  vTaskDelete(NULL);
}

// 写 AVI 头部（RIFF/hdrl/movi 列表头，大小字段先占位，结尾回填）。
static void writeAviHeader() {
  // RIFF <size> "AVI "
  writeFCC("RIFF");
  riffSizePos = recFile.position();
  writeLE((uint32_t)0);        // 占位：总大小
  writeFCC("AVI ");

  // LIST "hdrl" { avih, LIST "strl" { strh, strf } }
  writeFCC("LIST");
  uint32_t hdrlSize = 4 + 64 + (8 + 4 + 64 + 48); // "hdrl" + avih(64) + [LIST(8)+"strl"(4)+strh(64)+strf(48)] = 192
  writeLE(hdrlSize);
  writeFCC("hdrl");

  // avih（AVIMAINHEADER，56 字节）
  writeFCC("avih");
  writeLE((uint32_t)56);
  writeLE((uint32_t)(1000000 / recFps)); // dwMicroSecPerFrame
  writeLE((uint32_t)0);                  // dwMaxBytesPerSec
  writeLE((uint32_t)0);                  // dwPaddingGranularity
  avihFlagsPos = recFile.position();
  writeLE((uint32_t)0x10);               // dwFlags = AVIF_HASINDEX
  avihTotalFramesPos = recFile.position();
  writeLE((uint32_t)0);                  // dwTotalFrames（结尾回填）
  writeLE((uint32_t)0);                  // dwInitialFrames
  writeLE((uint32_t)1);                  // dwStreams
  writeLE((uint32_t)0);                  // dwSuggestedBufferSize
  writeLE(recWidth);                     // dwWidth
  writeLE(recHeight);                    // dwHeight
  for (int i = 0; i < 4; i++) writeLE((uint32_t)0); // dwReserved[4]

  // strl LIST
  writeFCC("LIST");
  uint32_t strlSize = 4 + 64 + 48;       // "strl" + strh(64) + strf(48)
  writeLE(strlSize);
  writeFCC("strl");

  // strh（AVISTREAMHEADER，56 字节）
  writeFCC("strh");
  writeLE((uint32_t)56);
  writeFCC("vids");                      // fccType
  writeFCC("MJPG");                      // fccHandler
  writeLE((uint32_t)0);                  // dwFlags
  writeLE((uint16_t)0);                  // wPriority
  writeLE((uint16_t)0);                  // wLanguage
  writeLE((uint32_t)0);                  // dwInitialFrames
  writeLE((uint32_t)1);                  // dwScale
  writeLE((uint32_t)recFps);             // dwRate
  writeLE((uint32_t)0);                  // dwStart
  strhLengthPos = recFile.position();
  writeLE((uint32_t)0);                  // dwLength（结尾回填 = 帧数）
  writeLE((uint32_t)0);                  // dwSuggestedBufferSize
  writeLE((uint32_t)0xFFFFFFFF);         // dwQuality
  writeLE((uint32_t)0);                  // dwSampleSize
  writeLE((uint16_t)0); writeLE((uint16_t)0);     // rcFrame left, top
  writeLE((uint16_t)recWidth); writeLE((uint16_t)recHeight); // rcFrame right, bottom

  // strf（BITMAPINFOHEADER，40 字节）
  writeFCC("strf");
  writeLE((uint32_t)40);
  writeLE((uint32_t)40);                 // biSize
  writeLE(recWidth);                     // biWidth
  writeLE(recHeight);                    // biHeight
  writeLE((uint16_t)1);                  // biPlanes
  writeLE((uint16_t)24);                 // biBitCount
  writeLE((uint32_t)0x47504A4D);         // biCompression = "MJPG"
  writeLE((uint32_t)0);                  // biSizeImage
  writeLE((uint32_t)0);                  // biXPelsPerMeter
  writeLE((uint32_t)0);                  // biYPelsPerMeter
  writeLE((uint32_t)0);                  // biClrUsed
  writeLE((uint32_t)0);                  // biClrImportant

  // 'movi' LIST 头（大小占位，结尾回填）
  writeFCC("LIST");
  moviSizePos = recFile.position();
  writeLE((uint32_t)0);
  writeFCC("movi");
}

bool startSdRecording() {
  if (!sdMounted) {
    sdRecFailReason = "nomount";
    Serial.println("startSdRecording: SD not mounted");
    return false;
  }
  if (recording) return false;

  // 复用 cam 当前帧拿分辨率（不裸 esp_camera_fb_get，避免与推流争用缓冲导致 no frame）
  recWidth = cam.getWidth();
  recHeight = cam.getHeight();
  // 兜底：若 cam 尚未取到帧（极少见），主动让它取几帧
  for (int i = 0; i < 10 && (recWidth == 0 || recHeight == 0); i++) {
    cam.makeFrameBuffer();
    recWidth = cam.getWidth();
    recHeight = cam.getHeight();
    delay(20);
  }
  if (recWidth == 0 || recHeight == 0) {
    sdRecFailReason = "noframe";
    Serial.println("startSdRecording: no frame");
    return false;
  }

  String fname = "/sd/rec_" + String(millis()) + ".avi";
  recFile = SD_MMC.open(fname, FILE_WRITE);
  if (!recFile) {
    // 挂载阶段写测试就失败 -> 卡只读/供电不足/文件系统错误；否则录制时瞬时写失败(多为供电掉压)
    sdRecFailReason = sdWriteTestOk ? "openfail:fs" : "openfail:readonly";
    Serial.println("startSdRecording: open failed (writeTestOk=" + String(sdWriteTestOk) + ")");
    return false;
  }

  frameCount = 0;
  frameOffsets.clear();
  frameSizes.clear();
  writeAviHeader();
  moviStart = recFile.position();
  recording = true;
  lastRecordingFile = fname;
  xTaskCreatePinnedToCore(recordingTask, "sd_rec", 8192, NULL, 1, &recTaskHandle, 1);
  Serial.println("startSdRecording: started " + fname);
  return true;
}

void stopSdRecording() {
  if (!recording) return;
  recording = false;
  // 给任务时间退出循环并释放句柄
  vTaskDelay(pdMS_TO_TICKS(300));

  uint32_t endPos = recFile.position();
  uint32_t moviSize = endPos - moviStart;

  recFile.seek(moviSizePos);
  writeLE(moviSize);
  recFile.seek(avihTotalFramesPos);
  writeLE((uint32_t)frameCount);
  recFile.seek(strhLengthPos);
  writeLE((uint32_t)frameCount);

  bool wroteIndex = (frameCount > 0 && frameOffsets.size() == frameCount);
  if (wroteIndex) {
    recFile.seek(endPos);
    uint32_t idxSize = frameCount * 16;
    writeFCC("idx1");
    writeLE(idxSize);
    for (uint32_t i = 0; i < frameCount; i++) {
      writeFCC("00dc");
      writeLE((uint32_t)0x10);     // AVIIF_KEYFRAME
      writeLE(frameOffsets[i]);
      writeLE(frameSizes[i]);
    }
  } else {
    // 超长录制未写索引：清掉 HASINDEX 标志，避免播放器困惑
    recFile.seek(avihFlagsPos);
    writeLE((uint32_t)0);
    recFile.seek(endPos);
  }

  uint32_t finalPos = recFile.position();
  recFile.seek(riffSizePos);
  writeLE(finalPos - 8);
  recFile.close();
  Serial.printf("stopSdRecording: saved %s (%u frames)\n", lastRecordingFile.c_str(), frameCount);
}

bool isSdRecording() { return recording; }
String getLastRecordingFile() { return lastRecordingFile; }
String getSdRecFailReason() { return sdRecFailReason; }

#endif // USE_SD_CARD

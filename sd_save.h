#pragma once

#include "esphome.h"
#include "FS.h"
#include "SD_MMC.h"
#include "esp_camera.h"

using namespace esphome;

// SD 卡拍照存储类
class SDSave {
public:
    bool sd_ok = false;
    int count = 0;

    void init() {
        if (!SD_MMC.begin("/sdcard", true)) {
            ESP_LOGE("sd", "SD 卡初始化失败");
            sd_ok = false;
            return;
        }
        uint8_t cardType = SD_MMC.cardType();
        if (cardType == CARD_NONE) {
            ESP_LOGE("sd", "未检测到 SD 卡");
            sd_ok = false;
            return;
        }
        uint64_t cardSize = SD_MMC.cardSize() / (1024 * 1024);
        ESP_LOGI("sd", "SD 卡就绪: %llu MB", cardSize);
        sd_ok = true;
    }

    void save_frame(const char *prefix) {
        if (!sd_ok) {
            ESP_LOGW("sd", "SD 卡未就绪");
            return;
        }
        camera_fb_t *fb = esp_camera_fb_get();
        if (!fb) {
            ESP_LOGE("cam", "取帧失败");
            return;
        }
        char path[64];
        snprintf(path, sizeof(path), "/sdcard/%s_%04d.jpg", prefix, count++);
        File file = SD_MMC.open(path, FILE_WRITE);
        if (!file) {
            ESP_LOGE("sd", "写文件失败: %s", path);
            esp_camera_fb_return(fb);
            return;
        }
        size_t frame_len = fb->len;
        file.write(fb->buf, fb->len);
        file.close();
        esp_camera_fb_return(fb);
        ESP_LOGI("sd", "已保存: %s (%u bytes)", path, frame_len);
    }
};

// 全局单例
static SDSave *sd_save = nullptr;

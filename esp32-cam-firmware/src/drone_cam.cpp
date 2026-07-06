/*
 * ============================================================================
 * Drone Vision Module - ESP32-CAM + OV3660
 * ============================================================================
 *
 * v2.12: Auto-snapshot (30s) + continuous recording with 2min backup segments + final merge on stop
 *
 * Features:
 *   1. AP hotspot (Drone-Cam / 12345678)
 *   2. Web management page (192.168.4.1) - Chinese UI
 *   3. MJPEG real-time video stream
 *   4. Photo capture + save to SD card (with stream conflict fix)
 *   5. Video recording to SD card (AVI/MJPEG format)
 *   6. File listing + download
 *   7. Debug status endpoint
 *
 * Hardware: AI-Thinker ESP32-CAM + OV3660
 * ============================================================================
 */

#include <Arduino.h>
#include "esp_camera.h"
#include "img_converters.h"
#include <WiFi.h>
#include <WebServer.h>
#include <FS.h>
#include <SD_MMC.h>
#include <esp_timer.h>
#include <esp_heap_caps.h>
#include "soc/rtc_cntl_reg.h"   // For Brownout detector disable
#include <time.h>
#include <sys/time.h>

// ============================================================================
// 8x8 bitmap font for timestamp watermark (only chars needed: 0-9 / : space)
// ============================================================================
static const uint8_t font8x8[13][8] = {
    {0x3C,0x42,0x42,0x42,0x42,0x42,0x3C,0x00}, // 0
    {0x08,0x18,0x28,0x08,0x08,0x08,0x3E,0x00}, // 1
    {0x3C,0x42,0x02,0x0C,0x30,0x40,0x7E,0x00}, // 2
    {0x7E,0x02,0x04,0x0C,0x02,0x42,0x3C,0x00}, // 3
    {0x04,0x0C,0x14,0x24,0x7E,0x04,0x04,0x00}, // 4
    {0x7E,0x40,0x7C,0x02,0x02,0x42,0x3C,0x00}, // 5
    {0x0C,0x10,0x20,0x7C,0x42,0x42,0x3C,0x00}, // 6
    {0x7E,0x02,0x04,0x08,0x10,0x10,0x10,0x00}, // 7
    {0x3C,0x42,0x42,0x3C,0x42,0x42,0x3C,0x00}, // 8
    {0x3C,0x42,0x42,0x3E,0x02,0x04,0x18,0x00}, // 9
    {0x02,0x04,0x04,0x08,0x10,0x10,0x20,0x00}, // /
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, // :
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // space
};

static int getFontIndex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c == '/') return 10;
    if (c == ':') return 11;
    return 12; // space for anything else
}

// Draw text on RGB565 buffer (8x8 font, white text on black bg)
static void drawTextRGB565(uint8_t *buf, int imgW, int imgH,
                           const char *text, int startX, int startY) {
    int x = startX;
    for (int i = 0; text[i]; i++) {
        int idx = getFontIndex(text[i]);
        for (int row = 0; row < 8; row++) {
            uint8_t bits = font8x8[idx][row];
            for (int col = 0; col < 8; col++) {
                int px = x + col, py = startY + row;
                if (px < 0 || px >= imgW || py < 0 || py >= imgH) continue;
                int off = (py * imgW + px) * 2;
                if (bits & (0x80 >> col)) {
                    buf[off] = 0xFF; buf[off+1] = 0xFF; // white
                } else {
                    buf[off] = 0x00; buf[off+1] = 0x00; // black
                }
            }
        }
        x += 8;
    }
}

// ============================================================================
// Pin definitions - AI-Thinker ESP32-CAM
// ============================================================================
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

// ============================================================================
// AP config
// ============================================================================
const char* AP_SSID     = "Drone-Cam";
const char* AP_PASSWORD = "12345678";

// ============================================================================
// Globals
// ============================================================================
WebServer server(9880);
camera_config_t config;
bool camera_ok = false;
bool sd_card_ok = false;
bool psram_ok = false;
int photo_count = 0;
int video_count = 0;
String camera_model = "Unknown";
int cam_width = 0;
int cam_height = 0;

// Stream lock - prevent stream and recording conflict
bool stream_active = false;

// Auth credentials
const char* AUTH_USER = "admin";
const char* AUTH_PASS = "1316511l";

bool checkAuth() {
    if (!server.authenticate(AUTH_USER, AUTH_PASS)) {
        server.requestAuthentication(BASIC_AUTH, "Drone-Cam");
        return false;
    }
    return true;
}

// ============================================================================
// Resolution options - OV3660 supports up to QXGA (2048x1536)
// ============================================================================
typedef struct {
    const char* name;
    framesize_t framesize;
    int width;
    int height;
    const char* desc;
} resolution_t;

// Available resolutions for OV3660 (with PSRAM)
resolution_t resolutions[] = {
    {"QVGA",    FRAMESIZE_QVGA,    320,  240,  "极流畅"},
    {"HVGA",    FRAMESIZE_HVGA,    480,  320,  "流畅"},
    {"VGA",     FRAMESIZE_VGA,     640,  480,  "推荐(流畅)"},
    {"SVGA",    FRAMESIZE_SVGA,    800,  600,  "均衡"},
    {"XGA",     FRAMESIZE_XGA,    1024,  768,  "清晰"},
    {"HD",      FRAMESIZE_HD,     1280,  720,  "高清"},
    {"SXGA",    FRAMESIZE_SXGA,   1280,  960,  "高画质"},
    {"UXGA",    FRAMESIZE_UXGA,   1600, 1200,  "高画质"},
    {"QXGA",    FRAMESIZE_QXGA,   2048, 1536,  "最高(OV3660)"},
};
const int resolution_count = sizeof(resolutions) / sizeof(resolutions[0]);

// Find current resolution name from cam_width/cam_height
String getCurrentResolutionName() {
    for (int i = 0; i < resolution_count; i++) {
        if (cam_width == resolutions[i].width && cam_height == resolutions[i].height) {
            return String(resolutions[i].name);
        }
    }
    return "VGA";
}

// ============================================================================
// Recording state
// ============================================================================
bool is_recording = false;
File avi_file;
uint32_t rec_frame_count = 0;
uint32_t rec_start_ms = 0;
String rec_filename = "";
String last_save_file = "";

#define MAX_REC_FRAMES 600  // 60s at 10fps
uint32_t rec_frame_offsets[MAX_REC_FRAMES];
uint32_t rec_frame_sizes[MAX_REC_FRAMES];

// AVI header offsets for seeking back
#define AVI_RIFF_SIZE_OFFSET    4
#define AVI_AVIH_FRAMES_OFFSET  48   // dwTotalFrames in avih
#define AVI_MOVI_SIZE_OFFSET    216  // movi LIST size
#define AVI_STRH_LENGTH_OFFSET  140  // dwLength in strh
#define AVI_HEADER_SIZE         224  // total header before frame data

// ============================================================================
// Time sync from WiFi client (for timestamp-based file naming)
// ============================================================================
time_t base_utc_time = 0;
unsigned long base_millis = 0;
bool time_synced = false;

// Get current China local time (UTC+8) as struct tm
// Returns true if time has been synced
bool getChinaLocalTime(struct tm* timeinfo) {
    if (!time_synced) return false;
    time_t utc_now = base_utc_time + (millis() - base_millis) / 1000;
    time_t china_now = utc_now + 8 * 3600; // UTC+8 for China
    gmtime_r(&china_now, timeinfo);
    return true;
}

// ============================================================================
// Write helpers for AVI (little-endian)
// ============================================================================
void aviWriteU16(File &f, uint16_t v) {
    uint8_t b[2] = {(uint8_t)(v & 0xFF), (uint8_t)(v >> 8)};
    f.write(b, 2);
}

void aviWriteU32(File &f, uint32_t v) {
    uint8_t b[4] = {(uint8_t)(v & 0xFF), (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    f.write(b, 4);
}

void aviWriteStr(File &f, const char *s) {
    f.write((const uint8_t*)s, 4);
}

// Forward declarations
void stopRecording();
void recordFrame();

// ============================================================================
// Camera init - with PSRAM detection
// ============================================================================
bool initCamera() {
    // Check PSRAM
    psram_ok = psramFound();
    Serial.printf("PSRAM: %s", psram_ok ? "YES" : "NO");
    if (psram_ok) {
        Serial.printf(" (%d bytes)\n", ESP.getPsramSize());
    } else {
        Serial.println(" - will use DRAM mode");
    }

    // Base config
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer   = LEDC_TIMER_0;
    config.pin_d0       = Y2_GPIO_NUM;
    config.pin_d1       = Y3_GPIO_NUM;
    config.pin_d2       = Y4_GPIO_NUM;
    config.pin_d3       = Y5_GPIO_NUM;
    config.pin_d4       = Y6_GPIO_NUM;
    config.pin_d5       = Y7_GPIO_NUM;
    config.pin_d6       = Y8_GPIO_NUM;
    config.pin_d7       = Y9_GPIO_NUM;
    config.pin_xclk     = XCLK_GPIO_NUM;
    config.pin_pclk     = PCLK_GPIO_NUM;
    config.pin_vsync    = VSYNC_GPIO_NUM;
    config.pin_href     = HREF_GPIO_NUM;
    config.pin_sccb_sda = SIOD_GPIO_NUM;
    config.pin_sccb_scl = SIOC_GPIO_NUM;
    config.pin_pwdn     = PWDN_GPIO_NUM;
    config.pin_reset    = RESET_GPIO_NUM;
    // Reduced from 20MHz to 10MHz to lower power consumption (Brownout fix)
    config.xclk_freq_hz = 10000000;
    config.pixel_format = PIXFORMAT_JPEG;
    config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
    config.jpeg_quality = 12;

    if (psram_ok) {
        // Use VGA + single buffer to reduce power draw (was SVGA + double buffer)
        // This prevents Brownout reset when WiFi AP starts
        config.frame_size   = FRAMESIZE_VGA;      // 640x480
        config.fb_location  = CAMERA_FB_IN_PSRAM;
        config.fb_count     = 1;
        cam_width  = 640;
        cam_height = 480;
    } else {
        // No PSRAM - use lower resolution and single buffer
        config.frame_size   = FRAMESIZE_VGA;      // 640x480
        config.fb_location  = CAMERA_FB_IN_DRAM;
        config.fb_count     = 1;
        cam_width  = 640;
        cam_height = 480;
    }

    // Init camera
    esp_err_t err = esp_camera_init(&config);
    if (err != ESP_OK) {
        Serial.printf("Camera init FAILED: 0x%x\n", err);

        // Retry with lower settings
        if (psram_ok) {
            Serial.println("Retrying with VGA + single buffer...");
            config.frame_size  = FRAMESIZE_VGA;
            config.fb_count    = 1;
            cam_width  = 640;
            cam_height = 480;
            err = esp_camera_init(&config);
        }

        if (err != ESP_OK) {
            Serial.printf("Camera init failed again: 0x%x\n", err);
            return false;
        }
    }

    // Get sensor info
    sensor_t *s = esp_camera_sensor_get();
    if (s == NULL) {
        Serial.println("Cannot get sensor handle");
        return false;
    }

    // Identify sensor
    // OV2640 PID=0x26/0x2642, OV3660 PID=0x3660/0x77, OV5640 PID=0x5640/0x56
    int pid = s->id.PID;
    switch (pid) {
        case 0x26:
        case 0x2642: camera_model = "OV2640"; break;
        case 0x77:
        case 0x3660: camera_model = "OV3660"; break;
        case 0x56:
        case 0x5640: camera_model = "OV5640"; break;
        default:   camera_model = "Unknown(0x" + String(pid, HEX) + ")"; break;
    }
    Serial.printf("Sensor: %s (PID=0x%x)\n", camera_model.c_str(), pid);

    // OV3660 needs flip + mirror (check both possible PID values)
    if (pid == 0x77 || pid == 0x3660) {
        s->set_vflip(s, 1);
        s->set_hmirror(s, 1);
        Serial.println("Applied OV3660 flip+mirror");
    }

    // Auto exposure/gain/white balance
    s->set_brightness(s, 1);
    s->set_saturation(s, 0);
    s->set_contrast(s, 0);
    if (s->set_exposure_ctrl) s->set_exposure_ctrl(s, 1);
    if (s->set_gain_ctrl)     s->set_gain_ctrl(s, 1);
    if (s->set_whitebal)      s->set_whitebal(s, 1);

    Serial.printf("Camera OK: %s %dx%d\n", camera_model.c_str(), cam_width, cam_height);
    return true;
}

// ============================================================================
// SD card init
// v2.7: Simplified - no setPins (2.x has correct defaults), no write test
//        (write test can hang on corrupted cards → watchdog reset → all dead)
// ============================================================================
bool initSDCard() {
    // 1-bit mode: true. format_if_mount_failed: true (auto-repair damaged FAT)
    // Arduino 2.x defaults: CLK=14, CMD=15, D0=2 — correct for ESP32-CAM
    Serial.println("  Mounting SD_MMC (1-bit mode)...");
    if (!SD_MMC.begin("/sdcard", true, false, true)) {
        Serial.println("  SD_MMC mount failed, retrying once...");
        delay(300);
        if (!SD_MMC.begin("/sdcard", true, false, true)) {
            Serial.println("  SD_MMC mount failed (2nd try)");
            Serial.println("  -> Format card as FAT32 on PC and retry");
            return false;
        }
    }
    uint8_t cardType = SD_MMC.cardType();
    if (cardType == CARD_NONE) {
        Serial.println("  No SD card detected");
        return false;
    }
    const char* typeStr =
        cardType == CARD_MMC  ? "MMC"  :
        cardType == CARD_SD   ? "SDSC" :
        cardType == CARD_SDHC ? "SDHC" : "Unknown";
    Serial.printf("  SD: %s %lluMB\n", typeStr, SD_MMC.cardSize() / (1024 * 1024));

    // Count existing files
    File root = SD_MMC.open("/");
    if (root) {
        File f = root.openNextFile();
        while (f) {
            String name = f.name();
            if (name.endsWith(".jpg")) photo_count++;
            if (name.endsWith(".avi")) video_count++;
            f = root.openNextFile();
        }
        Serial.printf("  Files: %d photos, %d videos\n", photo_count, video_count);
    } else {
        Serial.println("  WARNING: Cannot open SD root directory!");
    }
    return true;
}

// ============================================================================
// Add timestamp watermark to JPEG photo
// Decodes JPEG → RGB565 → draws text → re-encodes JPEG
// Returns new JPEG buffer (must free with free()), or NULL on failure
// ============================================================================
uint8_t* addTimestampToJPEG(camera_fb_t *fb, size_t *out_len) {
    int w = fb->width;
    int h = fb->height;

    // Allocate RGB565 buffer in PSRAM
    uint8_t *rgb565 = (uint8_t*)heap_caps_malloc(w * h * 2, MALLOC_CAP_SPIRAM);
    if (!rgb565) {
        Serial.println("Watermark: PSRAM alloc failed");
        return NULL;
    }

    // JPEG → RGB565
    if (!jpg2rgb565(fb->buf, fb->len, rgb565, JPG_SCALE_NONE)) {
        Serial.println("Watermark: JPEG→RGB565 failed");
        free(rgb565);
        return NULL;
    }

    // Build timestamp string
    char ts[20];
    struct tm timeinfo;
    if (getChinaLocalTime(&timeinfo)) {
        strftime(ts, sizeof(ts), "%Y/%m/%d %H:%M:%S", &timeinfo);
    } else {
        strcpy(ts, "----/--/-- --:--:--");
    }

    // Draw at bottom-right with 6px margin
    int textW = strlen(ts) * 8;
    int startX = w - textW - 6;
    int startY = h - 8 - 6;

    // Draw black background bar (slightly larger than text)
    for (int y = startY - 2; y < startY + 10 && y < h; y++) {
        for (int x = startX - 2; x < startX + textW + 2 && x < w; x++) {
            if (x < 0 || y < 0) continue;
            int off = (y * w + x) * 2;
            rgb565[off] = 0x00;
            rgb565[off+1] = 0x00;
        }
    }

    // Draw white text
    drawTextRGB565(rgb565, w, h, ts, startX, startY);

    // RGB565 → JPEG
    uint8_t *out_jpg = NULL;
    size_t out_jpg_len = 0;
    if (!fmt2jpg(rgb565, (size_t)w * h * 2, (uint16_t)w, (uint16_t)h, PIXFORMAT_RGB565, 12, &out_jpg, &out_jpg_len)) {
        Serial.println("Watermark: RGB565→JPEG failed");
        free(rgb565);
        return NULL;
    }

    free(rgb565);
    *out_len = out_jpg_len;
    Serial.printf("Watermark: added '%s' (%u→%u bytes)\n", ts, (unsigned)fb->len, (unsigned)out_jpg_len);
    return out_jpg;
}

// ============================================================================
// Save photo to SD card
// v2.8: Add timestamp watermark on image
// ============================================================================
String savePhotoToSD() {
    if (!sd_card_ok) {
        Serial.println("Photo: SD card not mounted!");
        return "";
    }

    // Discard 1 frame to flush stale buffer (fixes photo showing old content)
    camera_fb_t *discard = esp_camera_fb_get();
    if (discard) esp_camera_fb_return(discard);
    delay(30); // Brief wait for sensor to capture fresh frame

    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
        Serial.println("Photo: frame capture failed");
        return "";
    }

    char filename[64];
    struct tm timeinfo;
    if (getChinaLocalTime(&timeinfo)) {
        // Timestamp naming: /20260704_142530.jpg (China local time UTC+8)
        strftime(filename, sizeof(filename), "/%Y%m%d_%H%M%S.jpg", &timeinfo);

        // Handle collision: if file exists, append _1, _2, etc.
        if (SD_MMC.exists(filename)) {
            char base[56];
            int name_len = strlen(filename);
            strncpy(base, filename, name_len - 4); // remove .jpg
            base[name_len - 4] = '\0';
            for (int i = 1; i <= 99; i++) {
                char tryname[64];
                snprintf(tryname, sizeof(tryname), "%s_%d.jpg", base, i);
                if (!SD_MMC.exists(tryname)) {
                    strcpy(filename, tryname);
                    break;
                }
            }
        }
    } else {
        // Fallback: incremental naming (time not synced)
        snprintf(filename, sizeof(filename), "/photo_%04d.jpg", photo_count);
    }
    photo_count++; // Increment for status display

    // Add timestamp watermark (JPEG → RGB565 → draw text → JPEG)
    size_t wm_len = 0;
    uint8_t *wm_buf = addTimestampToJPEG(fb, &wm_len);

    // Use watermarked buffer if available, otherwise original
    uint8_t *write_buf = wm_buf ? wm_buf : fb->buf;
    size_t write_len = wm_buf ? wm_len : fb->len;

    File file = SD_MMC.open(filename, FILE_WRITE);
    if (!file) {
        Serial.println("Photo: cannot create file");
        if (wm_buf) free(wm_buf);
        esp_camera_fb_return(fb);
        return "";
    }
    size_t written = file.write(write_buf, write_len);
    file.flush();
    file.close();

    esp_camera_fb_return(fb);
    if (wm_buf) free(wm_buf);

    if (written != write_len) {
        Serial.printf("Photo: WRITE FAILED! wrote %u of %u bytes\n", written, write_len);
        SD_MMC.remove(filename);
        return "";
    }

    Serial.printf("Photo saved: %s (%u bytes)\n", filename, write_len);
    return String(filename);
}

// ============================================================================
// AVI recording - start
// ============================================================================
bool startRecording() {
    if (!sd_card_ok) {
        Serial.println("Record: SD card not mounted!");
        return false;
    }
    if (!camera_ok) return false;
    if (is_recording) return false;
    if (stream_active) return false;

    char filename[64];
    struct tm timeinfo;
    if (getChinaLocalTime(&timeinfo)) {
        // Timestamp naming: /20260704_142530.avi (China local time UTC+8)
        strftime(filename, sizeof(filename), "/%Y%m%d_%H%M%S.avi", &timeinfo);

        // Handle collision: if file exists, append _1, _2, etc.
        if (SD_MMC.exists(filename)) {
            char base[56];
            int name_len = strlen(filename);
            strncpy(base, filename, name_len - 4); // remove .avi
            base[name_len - 4] = '\0';
            for (int i = 1; i <= 99; i++) {
                char tryname[64];
                snprintf(tryname, sizeof(tryname), "%s_%d.avi", base, i);
                if (!SD_MMC.exists(tryname)) {
                    strcpy(filename, tryname);
                    break;
                }
            }
        }
    } else {
        // Fallback: incremental naming (time not synced)
        snprintf(filename, sizeof(filename), "/video_%04d.avi", video_count);
    }
    video_count++; // Increment for status display
    rec_filename = String(filename);

    avi_file = SD_MMC.open(filename, FILE_WRITE);
    if (!avi_file) {
        Serial.println("Record: cannot create file");
        return false;
    }

    Serial.printf("Recording to: %s\n", filename);

    // Write AVI header (224 bytes)
    // RIFF header
    aviWriteStr(avi_file, "RIFF");
    aviWriteU32(avi_file, 0);  // placeholder - file size - 8
    aviWriteStr(avi_file, "AVI ");

    // hdrl LIST
    aviWriteStr(avi_file, "LIST");
    aviWriteU32(avi_file, 192);  // hdrl list size
    aviWriteStr(avi_file, "hdrl");

    // avih chunk
    aviWriteStr(avi_file, "avih");
    aviWriteU32(avi_file, 56);  // avih data size

    // AVIMAINHEADER (56 bytes)
    aviWriteU32(avi_file, 100000);   // dwMicroSecPerFrame (10fps = 100000us)
    aviWriteU32(avi_file, 0);        // dwMaxBytesPerSec
    aviWriteU32(avi_file, 0);        // dwPaddingGranularity
    aviWriteU32(avi_file, 0x10);     // dwFlags = AVIF_HASINDEX
    aviWriteU32(avi_file, 0);        // dwTotalFrames (placeholder)
    aviWriteU32(avi_file, 0);        // dwInitialFrames
    aviWriteU32(avi_file, 1);        // dwStreams
    aviWriteU32(avi_file, 0);        // dwSuggestedBufferSize
    aviWriteU32(avi_file, cam_width);  // dwWidth
    aviWriteU32(avi_file, cam_height); // dwHeight
    aviWriteU32(avi_file, 0);        // dwReserved[0]
    aviWriteU32(avi_file, 0);        // dwReserved[1]
    aviWriteU32(avi_file, 0);        // dwReserved[2]
    aviWriteU32(avi_file, 0);        // dwReserved[3]

    // strl LIST
    aviWriteStr(avi_file, "LIST");
    aviWriteU32(avi_file, 116);  // strl list size
    aviWriteStr(avi_file, "strl");

    // strh chunk
    aviWriteStr(avi_file, "strh");
    aviWriteU32(avi_file, 56);  // strh data size

    // AVISTREAMHEADER (56 bytes)
    aviWriteStr(avi_file, "vids");    // fccType
    aviWriteStr(avi_file, "MJPG");    // fccHandler
    aviWriteU32(avi_file, 0);        // dwFlags
    aviWriteU16(avi_file, 0);        // wPriority
    aviWriteU16(avi_file, 0);        // wLanguage
    aviWriteU32(avi_file, 0);        // dwInitialFrames
    aviWriteU32(avi_file, 1);        // dwScale
    aviWriteU32(avi_file, 10);       // dwRate (10fps)
    aviWriteU32(avi_file, 0);        // dwStart
    aviWriteU32(avi_file, 0);        // dwLength (placeholder)
    aviWriteU32(avi_file, 0);        // dwSuggestedBufferSize
    aviWriteU32(avi_file, 0);        // dwQuality
    aviWriteU32(avi_file, 0);        // dwSampleSize
    aviWriteU16(avi_file, 0);        // rcFrame.left
    aviWriteU16(avi_file, 0);        // rcFrame.top
    aviWriteU16(avi_file, cam_width);  // rcFrame.right
    aviWriteU16(avi_file, cam_height); // rcFrame.bottom

    // strf chunk
    aviWriteStr(avi_file, "strf");
    aviWriteU32(avi_file, 40);  // strf data size

    // BITMAPINFOHEADER (40 bytes)
    aviWriteU32(avi_file, 40);        // biSize
    aviWriteU32(avi_file, cam_width); // biWidth
    aviWriteU32(avi_file, cam_height);// biHeight
    aviWriteU16(avi_file, 1);        // biPlanes
    aviWriteU16(avi_file, 24);       // biBitCount
    aviWriteStr(avi_file, "MJPG");   // biCompression
    aviWriteU32(avi_file, 0);        // biSizeImage
    aviWriteU32(avi_file, 0);        // biXPelsPerMeter
    aviWriteU32(avi_file, 0);        // biYPelsPerMeter
    aviWriteU32(avi_file, 0);        // biClrUsed
    aviWriteU32(avi_file, 0);        // biClrImportant

    // movi LIST header
    aviWriteStr(avi_file, "LIST");
    aviWriteU32(avi_file, 0);  // placeholder - movi size
    aviWriteStr(avi_file, "movi");

    // Flush
    avi_file.flush();

    rec_frame_count = 0;
    rec_start_ms = millis();
    is_recording = true;

    Serial.println("Recording started");
    return true;
}

// ============================================================================
// AVI recording - capture one frame
// ============================================================================
void recordFrame() {
    if (!is_recording || !avi_file) return;
    if (rec_frame_count >= MAX_REC_FRAMES) {
        stopRecording();
        return;
    }

    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) return;

    // Store offset (relative to start of movi data, after "movi" tag)
    rec_frame_offsets[rec_frame_count] = avi_file.position() - 224 + 4;  // +4 to offset from after "movi"
    rec_frame_sizes[rec_frame_count] = fb->len;

    // Write 00dc chunk
    aviWriteStr(avi_file, "00dc");
    aviWriteU32(avi_file, fb->len);
    avi_file.write(fb->buf, fb->len);

    // Pad to even
    if (fb->len % 2 != 0) {
        avi_file.write((uint8_t)0);
    }

    esp_camera_fb_return(fb);
    rec_frame_count++;

    // Periodic flush every 10 frames to prevent data loss on power failure
    if (rec_frame_count % 10 == 0) {
        avi_file.flush();
    }
}

// ============================================================================
// AVI recording - stop and finalize
// ============================================================================
void stopRecording() {
    if (!is_recording) return;
    is_recording = false;

    uint32_t rec_duration = (millis() - rec_start_ms) / 1000;
    Serial.printf("Recording stopped: %d frames, %ds\n", rec_frame_count, rec_duration);

    if (!avi_file || rec_frame_count == 0) {
        if (avi_file) avi_file.close();
        return;
    }

    // Write idx1 index
    uint32_t idx_size = rec_frame_count * 16;
    aviWriteStr(avi_file, "idx1");
    aviWriteU32(avi_file, idx_size);

    for (uint32_t i = 0; i < rec_frame_count; i++) {
        aviWriteStr(avi_file, "00dc");
        aviWriteU32(avi_file, 0x10);  // AVIIF_KEYFRAME
        aviWriteU32(avi_file, rec_frame_offsets[i]);
        aviWriteU32(avi_file, rec_frame_sizes[i]);
    }

    // Calculate sizes
    uint32_t file_size = avi_file.position();
    uint32_t riff_size = file_size - 8;
    uint32_t movi_data_size = 0;
    for (uint32_t i = 0; i < rec_frame_count; i++) {
        movi_data_size += 8 + rec_frame_sizes[i];
        if (rec_frame_sizes[i] % 2 != 0) movi_data_size += 1;  // padding
    }
    uint32_t movi_list_size = 4 + movi_data_size;  // "movi" + data

    // Seek back and update placeholders
    avi_file.seek(AVI_RIFF_SIZE_OFFSET);
    aviWriteU32(avi_file, riff_size);

    avi_file.seek(AVI_AVIH_FRAMES_OFFSET);
    aviWriteU32(avi_file, rec_frame_count);

    avi_file.seek(AVI_STRH_LENGTH_OFFSET);
    aviWriteU32(avi_file, rec_frame_count);

    avi_file.seek(AVI_MOVI_SIZE_OFFSET);
    aviWriteU32(avi_file, movi_list_size);

    avi_file.close();
    Serial.printf("AVI saved: %s (%u bytes, %d frames)\n", rec_filename.c_str(), file_size, rec_frame_count);
    last_save_file = rec_filename;
    video_count++;
}

// ============================================================================
// Web page HTML - Chinese UI
// ============================================================================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>无人机视觉模块</title>
<style>
*{margin:0;padding:0;box-sizing:border-box}
body{font-family:-apple-system,sans-serif;background:#1a1a2e;color:#eee;min-height:100vh;padding:15px}
.header{text-align:center;margin-bottom:20px}
.header h1{font-size:24px;color:#4fc3f7}
.header p{font-size:13px;color:#888;margin-top:4px}
.container{max-width:800px;margin:0 auto}
.video-box{background:#000;border-radius:12px;overflow:hidden;border:2px solid #333;margin-bottom:15px;position:relative;min-height:200px}
.video-box img{width:100%;display:block}
.video-box .placeholder{padding:80px 20px;text-align:center;color:#555;font-size:14px}
.ts-overlay{position:absolute;bottom:8px;right:8px;background:rgba(0,0,0,.6);color:#fff;font-size:12px;font-family:monospace;padding:3px 8px;border-radius:4px;pointer-events:none;z-index:10;display:none;letter-spacing:1px}
.controls{display:grid;grid-template-columns:1fr 1fr 1fr;gap:10px;margin-bottom:15px}
.btn{padding:14px;border:none;border-radius:10px;font-size:14px;font-weight:600;cursor:pointer;transition:all .2s;text-align:center}
.btn-stream{background:#4fc3f7;color:#000}
.btn-stream.active{background:#ff5252;color:#fff}
.btn-photo{background:#66bb6a;color:#fff}
.btn-record{background:#ff9800;color:#000}
.btn-record.active{background:#f44336;color:#fff;animation:pulse 1s infinite}
.btn-phone{background:#9c27b0;color:#fff}
.btn-phone-rec{background:#e91e63;color:#fff}
.btn-phone-rec.active{background:#f44336;color:#fff;animation:pulse 1s infinite}
.btn:active{transform:scale(.97)}
.btn:disabled{opacity:.5;cursor:not-allowed}
.section-label{text-align:center;font-size:12px;color:#666;margin:8px 0 4px}
@keyframes pulse{0%,100%{opacity:1}50%{opacity:.6}}
.info-box{background:#16213e;border-radius:10px;padding:15px;margin-bottom:10px}
.info-box h3{font-size:14px;color:#4fc3f7;margin-bottom:8px}
.info-row{display:flex;justify-content:space-between;font-size:13px;padding:4px 0}
.info-row .label{color:#888}
.info-row .value{color:#4fc3f7}
.status{text-align:center;font-size:13px;padding:8px;border-radius:8px;margin-bottom:10px;display:none}
.status.ok{background:rgba(102,187,106,.15);color:#66bb6a;display:block}
.status.err{background:rgba(255,82,82,.15);color:#ff5252;display:block}
.rec-indicator{display:none;text-align:center;padding:8px;background:rgba(244,67,54,.15);color:#f44336;border-radius:8px;margin-bottom:10px;font-size:14px;font-weight:600}
.rec-indicator.active{display:block}
.file-list{margin-top:10px}
.file-item{display:flex;justify-content:space-between;align-items:center;padding:8px;border-bottom:1px solid #233;margin:0 2px}
.file-item a{color:#4fc3f7;text-decoration:none;font-size:13px}
.file-item .size{color:#666;font-size:12px}
.api-box{background:#0d1117;border-radius:10px;padding:15px;margin-bottom:10px;border:1px solid #233}
.api-box code{color:#7ee787;font-size:12px}
</style>
</head>
<body>
<div class="container">
<div class="header">
<h1>无人机视觉模块</h1>
<p>ESP32-CAM + OV3660 | 热点: Drone-Cam</p>
</div>

<div class="rec-indicator" id="recIndicator">录制中 <span id="recTime">00:00</span> | <span id="recFrames">0</span> 帧</div>

<div class="video-box" id="videoBox">
<div class="placeholder" id="placeholder">点击「实时画面」查看视频</div>
<img id="stream" style="display:none" src="">
<div class="ts-overlay" id="tsOverlay"></div>
</div>

<div class="status" id="status"></div>

<div class="controls">
<button class="btn btn-stream" id="btnStream" onclick="toggleStream()">实时画面</button>
<button class="btn btn-photo" id="btnPhoto" onclick="takePhoto()">拍照</button>
<button class="btn btn-record" id="btnRecord" onclick="toggleRecord()">录屏</button>
</div>

<div class="section-label">— 存到手机（不需SD卡）—</div>
<div class="controls">
<button class="btn btn-phone" id="btnPhonePhoto" onclick="saveToPhone()">保存照片</button>
<button class="btn btn-phone" id="btnAutoSnap" onclick="toggleAutoSnap()">自动抓拍</button>
<button class="btn btn-phone-rec" id="btnPhoneRec" onclick="togglePhoneRecord()">手机录屏</button>
</div>
<div id="recTimer" style="display:none;text-align:center;padding:4px;font-size:12px;color:#f44;background:#1a0a0a;border-radius:4px;margin-top:4px">REC 00:00 | 第1段</div>
<div id="snapStatus" style="display:none;text-align:center;padding:4px;font-size:11px;color:#4fc3f7;background:#0a1a1a;border-radius:4px;margin-top:4px">自动抓拍 每30秒 | 已保存0张</div>

<div class="info-box">
<h3>分辨率设置 <span style="font-size:11px;color:#666;font-weight:normal">（OV3660 最高 2048x1536）</span></h3>
<div style="display:flex;gap:10px;align-items:center;flex-wrap:wrap">
<select id="resSelect" onchange="changeResolution()" style="flex:1;min-width:140px;padding:5px 8px;background:#0d1117;color:#4fc3f7;border:1px solid #233;border-radius:6px;font-size:11px;outline:none">
<option value="">加载中...</option>
</select>
<span id="resLabel" style="font-size:12px;color:#888;min-width:80px"></span>
</div>
<div style="font-size:11px;color:#555;margin-top:6px">提示：高分辨率更清晰但帧率降低，VGA 最流畅</div>
</div>

<div class="info-box">
<h3>设备状态</h3>
<div class="info-row"><span class="label">摄像头</span><span class="value" id="camStatus">--</span></div>
<div class="info-row"><span class="label">PSRAM</span><span class="value" id="psramStatus">--</span></div>
<div class="info-row"><span class="label">SD卡</span><span class="value" id="sdStatus">--</span></div>
<div class="info-row"><span class="label">分辨率</span><span class="value" id="resolution">--</span></div>
<div class="info-row"><span class="label">照片数</span><span class="value" id="photoCount">0</span></div>
<div class="info-row"><span class="label">视频数</span><span class="value" id="videoCount">0</span></div>
<div class="info-row"><span class="label">运行时间</span><span class="value" id="uptime">--</span></div>
</div>

<div class="info-box">
<h3>SD卡文件</h3>
<div class="file-list" id="fileList">加载中...</div>
</div>

<div class="api-box">
<h3 style="color:#4fc3f7;font-size:14px;margin-bottom:8px">API接口（供边缘AI板调用）</h3>
<div class="info-row"><span class="label">抓取帧</span><code>GET /capture</code></div>
<div class="info-row"><span class="label">MJPEG视频流</span><code>GET /stream</code></div>
<div class="info-row"><span class="label">拍照存SD卡</span><code>GET /photo</code></div>
<div class="info-row"><span class="label">开始录屏</span><code>GET /record/start</code></div>
<div class="info-row"><span class="label">停止录屏</span><code>GET /record/stop</code></div>
<div class="info-row"><span class="label">设备状态</span><code>GET /status</code></div>
<div class="info-row"><span class="label">设置分辨率</span><code>GET /resolution?size=VGA</code></div>
<div class="info-row"><span class="label">文件列表</span><code>GET /files</code></div>
</div>
</div>

<script>
let streaming=false;
let recording=false;
let recTimer=null;
let recStart=0;
let tsTimer=null;

// Timestamp overlay for live stream
function startTsOverlay(){
let overlay=document.getElementById('tsOverlay');
overlay.style.display='block';
function update(){overlay.textContent=getTimeStr();}
update();
tsTimer=setInterval(update,1000);
}
function stopTsOverlay(){
let overlay=document.getElementById('tsOverlay');
overlay.style.display='none';
if(tsTimer){clearInterval(tsTimer);tsTimer=null;}
}

function showStatus(msg,type){
let s=document.getElementById('status');
s.textContent=msg;
s.className='status '+type;
setTimeout(function(){s.className='status';s.textContent='';},3000);
}

function toggleStream(){
let img=document.getElementById('stream');
let ph=document.getElementById('placeholder');
let btn=document.getElementById('btnStream');
if(!streaming){
img.src='/stream?t='+Date.now();
img.style.display='block';
ph.style.display='none';
btn.textContent='停止';
btn.classList.add('active');
streaming=true;
startTsOverlay();
}else{
img.src='';
img.style.display='none';
ph.style.display='block';
btn.textContent='实时画面';
btn.classList.remove('active');
streaming=false;
stopTsOverlay();
}
}

// v2.3: Photo fix - auto-stop stream before capture to prevent freeze
// handleStream is a blocking while-loop; if stream is active, /photo request
// queues behind it and the UI appears frozen.
function takePhoto(){
let btn=document.getElementById('btnPhoto');
btn.disabled=true;
btn.textContent='拍摄中...';
// If stream is running, stop it first to unblock the HTTP handler
let wasStreaming=streaming;
if(wasStreaming){
toggleStream();
}
fetch('/photo').then(r=>r.json()).then(d=>{
if(d.success){
showStatus('已保存: '+d.path,'ok');
updateStatus();
updateFiles();
}else{
showStatus('失败: '+d.error,'err');
}
}).catch(e=>{
showStatus('错误: '+e,'err');
}).finally(()=>{
btn.disabled=false;
btn.textContent='拍照';
// Restore stream if it was running before
if(wasStreaming){
setTimeout(toggleStream,500);
}
});
}

function toggleRecord(){
let btn=document.getElementById('btnRecord');
let indicator=document.getElementById('recIndicator');
// If stream is running, stop it first (recording conflicts with stream)
if(!recording && streaming){
toggleStream();
}
if(!recording){
fetch('/record/start').then(r=>r.json()).then(d=>{
if(d.success){
recording=true;
btn.textContent='停止';
btn.classList.add('active');
indicator.classList.add('active');
recStart=Date.now();
recTimer=setInterval(updateRecTime,1000);
showStatus('开始录屏','ok');
}else{
showStatus('录屏失败: '+d.error,'err');
}
}).catch(e=>showStatus('错误: '+e,'err'));
}else{
fetch('/record/stop').then(r=>r.json()).then(d=>{
recording=false;
btn.textContent='录屏';
btn.classList.remove('active');
indicator.classList.remove('active');
clearInterval(recTimer);
showStatus('已保存: '+d.path+' ('+d.frames+'帧)','ok');
updateStatus();
updateFiles();
}).catch(e=>showStatus('错误: '+e,'err'));
}
}

function updateRecTime(){
let s=Math.floor((Date.now()-recStart)/1000);
let m=Math.floor(s/60);
document.getElementById('recTime').textContent=String(m).padStart(2,'0')+':'+String(s%60).padStart(2,'0');
document.getElementById('recFrames').textContent=Math.floor(s*10);
}

function updateStatus(){
fetch('/status').then(r=>r.json()).then(d=>{
document.getElementById('camStatus').textContent=d.camera?d.model:'未初始化';
document.getElementById('psramStatus').textContent=d.psram?'有':'无';
document.getElementById('sdStatus').textContent=d.sdcard?d.sd_size:'未检测到';
document.getElementById('resolution').textContent=d.camera?(d.width+'x'+d.height):'--';
document.getElementById('photoCount').textContent=d.photos;
document.getElementById('videoCount').textContent=d.videos;
let s=Math.floor(d.uptime/1000);
let m=Math.floor(s/60);
let h=Math.floor(m/60);
document.getElementById('uptime').textContent=h+'时'+(m%60)+'分'+(s%60)+'秒';
// Update resolution selector
if(d.camera){
let sel=document.getElementById('resSelect');
let curRes=d.resolution||'VGA';
let resList=[['QVGA',320,240,'极流畅'],['HVGA',480,320,'流畅'],['VGA',640,480,'推荐(流畅)'],['SVGA',800,600,'均衡'],['XGA',1024,768,'清晰'],['HD',1280,720,'高清'],['SXGA',1280,960,'高画质'],['UXGA',1600,1200,'高画质'],['QXGA',2048,1536,'最高(OV3660)']];
sel.innerHTML=resList.map(r=>'<option value="'+r[0]+'"'+(r[0]==curRes?' selected':'')+'>'+r[0]+' ('+r[1]+'x'+r[2]+') '+r[3]+'</option>').join('');
document.getElementById('resLabel').textContent=d.width+'x'+d.height;
}
}).catch(e=>{});
}

function changeResolution(){
let sel=document.getElementById('resSelect');
let size=sel.value;
if(!size)return;
let wasStreaming=streaming;
if(wasStreaming)toggleStream();
fetch('/resolution?size='+size).then(r=>r.json()).then(d=>{
if(d.success){
showStatus('分辨率已改为 '+size+' ('+d.width+'x'+d.height+')','ok');
document.getElementById('resLabel').textContent=d.width+'x'+d.height;
updateStatus();
if(wasStreaming)setTimeout(toggleStream,500);
}else{
showStatus('分辨率设置失败: '+d.error,'err');
}
}).catch(e=>showStatus('错误: '+e,'err'));
}

function updateFiles(){
fetch('/files').then(r=>r.json()).then(d=>{
let el=document.getElementById('fileList');
if(d.files.length===0){
el.innerHTML='<div style="color:#555;font-size:13px;padding:8px">暂无文件</div>';
return;
}
el.innerHTML=d.files.map(f=>
'<div class="file-item"><a href="/download?file='+encodeURIComponent(f.name)+'">'+f.name+'</a><span class="size">'+f.size+'</span></div>'
).join('');
}).catch(e=>{});
}

function syncTime(){
    let t=Math.floor(Date.now()/1000);
    fetch('/settime?t='+t).then(r=>r.json()).then(d=>{
        if(d.success){console.log('时间已同步:',d.time);}
    }).catch(e=>{});
}

// ========== 手机存储功能 ==========
function getTsStr(){
let d=new Date();
let p=n=>String(n).padStart(2,'0');
return d.getFullYear()+p(d.getMonth()+1)+p(d.getDate())+'_'+p(d.getHours())+p(d.getMinutes())+p(d.getSeconds());
}

function getTimeStr(){
let d=new Date();
let p=n=>String(n).padStart(2,'0');
return d.getFullYear()+'/'+p(d.getMonth()+1)+'/'+p(d.getDate())+' '+p(d.getHours())+':'+p(d.getMinutes())+':'+p(d.getSeconds());
}

function drawWatermark(ctx,w,h){
let ts=getTimeStr();
let fontSize=Math.max(14,Math.floor(h/30));
ctx.font='bold '+fontSize+'px monospace';
let tw=ctx.measureText(ts).width;
let x=w-tw-fontSize;
let y=h-fontSize;
ctx.fillStyle='rgba(0,0,0,0.6)';
ctx.fillRect(x-fontSize/2,y-fontSize,tw+fontSize,fontSize*1.5);
ctx.fillStyle='#fff';
ctx.textBaseline='top';
ctx.fillText(ts,x,y+fontSize*0.15);
}

function downloadBlob(blob,filename){
let url=URL.createObjectURL(blob);
let a=document.createElement('a');
a.href=url;
a.download=filename;
document.body.appendChild(a);
a.click();
document.body.removeChild(a);
setTimeout(()=>URL.revokeObjectURL(url),1000);
}

function captureAndSave(silent){
let img=document.getElementById('stream');
let fname='IMG_'+getTsStr()+'.jpg';
if(streaming && img.naturalWidth>0){
let canvas=document.createElement('canvas');
canvas.width=img.naturalWidth;
canvas.height=img.naturalHeight;
let ctx=canvas.getContext('2d');
ctx.drawImage(img,0,0);
drawWatermark(ctx,canvas.width,canvas.height);
canvas.toBlob(blob=>{
downloadBlob(blob,fname);
if(!silent)showStatus('已保存: '+fname,'ok');
},'image/jpeg',0.92);
}else{
fetch('/capture').then(r=>r.blob()).then(blob=>{
let img2=new Image();
img2.onload=()=>{
let canvas=document.createElement('canvas');
canvas.width=img2.naturalWidth;
canvas.height=img2.naturalHeight;
let ctx=canvas.getContext('2d');
ctx.drawImage(img2,0,0);
drawWatermark(ctx,canvas.width,canvas.height);
canvas.toBlob(blob2=>{
downloadBlob(blob2,fname);
if(!silent)showStatus('已保存: '+fname,'ok');
},'image/jpeg',0.92);
};
img2.src=URL.createObjectURL(blob);
}).catch(e=>{
if(!silent)showStatus('保存失败: '+e,'err');
});
}
return fname;
}

function saveToPhone(){
let btn=document.getElementById('btnPhonePhoto');
btn.disabled=true;
btn.textContent='保存中...';
captureAndSave(false);
setTimeout(()=>{btn.disabled=false;btn.textContent='保存照片';},800);
}

// 自动抓拍 - 定时从实时流抓帧保存到手机
let autoSnap=false;
let snapTimer=null;
let snapCount=0;
let snapPeriod=30;

function toggleAutoSnap(){
if(!autoSnap){
if(!streaming){showStatus('请先开启实时画面','err');return;}
autoSnap=true;
snapCount=0;
// 立即抓一张
captureAndSave(true);
snapCount++;
let btn=document.getElementById('btnAutoSnap');
btn.textContent='停止抓拍';
btn.classList.add('active');
let ss=document.getElementById('snapStatus');
ss.style.display='block';
ss.textContent='自动抓拍 每'+snapPeriod+'秒 | 已保存'+snapCount+'张';
showStatus('开始自动抓拍（每'+snapPeriod+'秒一张）','ok');
// 定时抓拍
snapTimer=setInterval(()=>{
captureAndSave(true);
snapCount++;
ss.textContent='自动抓拍 每'+snapPeriod+'秒 | 已保存'+snapCount+'张';
},snapPeriod*1000);
}else{
autoSnap=false;
clearInterval(snapTimer);
let btn=document.getElementById('btnAutoSnap');
btn.textContent='自动抓拍';
btn.classList.remove('active');
document.getElementById('snapStatus').style.display='none';
showStatus('自动抓拍已停止（共'+snapCount+'张）','ok');
}
}

// 手机录屏 - Canvas + MediaRecorder (连续录制 + 2分钟分段备份 + 停止合成完整文件)
let phoneRec=false;
let mediaRecorder=null;
let allChunks=[];
let segStartIdx=0;
let recCanvas=null;
let recCtx=null;
let recInterval=null;
let phoneRecStart=0;
let recSegCount=0;
let recSegTimer=null;
let recDisplayTimer=null;

function togglePhoneRecord(){
if(!phoneRec){
// 开始录屏 - 必须先开实时画面
if(!streaming){showStatus('请先开启实时画面','err');return;}
if(typeof MediaRecorder==='undefined'){showStatus('当前浏览器不支持录屏','err');return;}
let img=document.getElementById('stream');
recCanvas=document.createElement('canvas');
recCanvas.width=img.naturalWidth||800;
recCanvas.height=img.naturalHeight||600;
recCtx=recCanvas.getContext('2d');

// 先画一帧 + 时间戳水印
recCtx.drawImage(img,0,0,recCanvas.width,recCanvas.height);
drawWatermark(recCtx,recCanvas.width,recCanvas.height);

// 每100ms从img抓帧画到canvas (10fps) + 时间戳水印
recInterval=setInterval(()=>{
try{recCtx.drawImage(img,0,0,recCanvas.width,recCanvas.height);drawWatermark(recCtx,recCanvas.width,recCanvas.height);}catch(e){}
},100);

try{
let stream=recCanvas.captureStream(10);
allChunks=[];
segStartIdx=0;
recSegCount=0;
let mime='video/webm;codecs=vp9';
if(!MediaRecorder.isTypeSupported(mime)){mime='video/webm;codecs=vp8';}
if(!MediaRecorder.isTypeSupported(mime)){mime='video/webm';}
mediaRecorder=new MediaRecorder(stream,{mimeType:mime,videoBitsPerSecond:2000000});
// 连续累积所有chunks（用于最终完整文件）
mediaRecorder.ondataavailable=e=>{if(e.data.size>0)allChunks.push(e.data);};
mediaRecorder.onstop=()=>{
clearInterval(recInterval);
clearInterval(recSegTimer);
clearInterval(recDisplayTimer);
// 保存最后一段增量
if(allChunks.length>segStartIdx){
recSegCount++;
let segChunks=allChunks.slice(segStartIdx);
let blob=new Blob(segChunks,{type:'video/webm'});
downloadBlob(blob,'VID_'+getTsStr()+'_p'+recSegCount+'.webm');
}
// 合成完整文件（所有chunks合并为一个可播放的webm）
if(allChunks.length>0){
let fullBlob=new Blob(allChunks,{type:'video/webm'});
downloadBlob(fullBlob,'VID_'+getTsStr()+'_full.webm');
}
let totalSec=Math.floor((Date.now()-phoneRecStart)/1000);
showStatus('录屏完成: 完整视频已保存 ('+totalSec+'秒, '+(recSegCount+1)+'个文件)','ok');
allChunks=[];
segStartIdx=0;
};
// start(2000) 每2秒产生一次dataavailable，连续录制不中断
mediaRecorder.start(2000);
phoneRec=true;
phoneRecStart=Date.now();

// 每2分钟自动保存增量分段备份（防止中断丢失）
recSegTimer=setInterval(()=>{
if(allChunks.length>segStartIdx){
recSegCount++;
let segChunks=allChunks.slice(segStartIdx);
let blob=new Blob(segChunks,{type:'video/webm'});
downloadBlob(blob,'VID_'+getTsStr()+'_p'+recSegCount+'.webm');
segStartIdx=allChunks.length;
}
},120000);

// 录制计时器显示
let rt=document.getElementById('recTimer');
rt.style.display='block';
recDisplayTimer=setInterval(()=>{
let sec=Math.floor((Date.now()-phoneRecStart)/1000);
let m=Math.floor(sec/60);
let s=sec%60;
rt.textContent='REC '+String(m).padStart(2,'0')+':'+String(s).padStart(2,'0')+' | 备份'+recSegCount+'份';
},500);

let btn=document.getElementById('btnPhoneRec');
btn.textContent='停止录屏';
btn.classList.add('active');
showStatus('开始录屏（每2分钟自动备份，停止后合成完整视频）','ok');
}catch(e){
clearInterval(recInterval);
showStatus('录屏启动失败: '+e,'err');
}
}else{
// 停止录屏
if(mediaRecorder&&mediaRecorder.state==='recording'){
mediaRecorder.stop();
}
phoneRec=false;
let btn=document.getElementById('btnPhoneRec');
btn.textContent='手机录屏';
btn.classList.remove('active');
document.getElementById('recTimer').style.display='none';
}
}

syncTime();
updateStatus();
updateFiles();
setInterval(updateStatus,5000);
setInterval(updateFiles,15000);
</script>
</body>
</html>
)rawliteral";

// ============================================================================
// HTTP Handlers
// ============================================================================

// Set system time from WiFi client (Unix timestamp, UTC seconds since epoch)
void handleSetTime() {
    if(!checkAuth()) return;
    if (!server.hasArg("t")) {
        server.send(400, "application/json", "{\"success\":false,\"error\":\"missing_param\"}");
        return;
    }
    base_utc_time = (time_t)server.arg("t").toInt();
    base_millis = millis();
    time_synced = true;

    // Format China local time for response/debug
    time_t china_now = base_utc_time + 8 * 3600;
    struct tm timeinfo;
    gmtime_r(&china_now, &timeinfo);
    char time_str[32];
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &timeinfo);

    String json = "{\"success\":true,\"time\":\"" + String(time_str) + "\"}";
    server.send(200, "application/json", json);
    Serial.printf("Time synced: %s (utc: %ld)\n", time_str, base_utc_time);
}

// ============================================================================
// Change camera resolution on the fly via sensor->set_framesize()
// No need to re-init camera - much faster
// ============================================================================
void handleSetResolution() {
    if(!checkAuth()) return;
    if (!camera_ok) {
        server.send(200, "application/json", "{\"success\":false,\"error\":\"camera_not_init\"}");
        return;
    }
    if (!server.hasArg("size")) {
        // Return available resolutions
        String json = "{\"resolutions\":[";
        for (int i = 0; i < resolution_count; i++) {
            if (i > 0) json += ",";
            json += "{\"name\":\"" + String(resolutions[i].name) + "\",";
            json += "\"width\":" + String(resolutions[i].width) + ",";
            json += "\"height\":" + String(resolutions[i].height) + ",";
            json += "\"desc\":\"" + String(resolutions[i].desc) + "\"}";
        }
        json += "],\"current\":\"" + getCurrentResolutionName() + "\"}";
        server.send(200, "application/json", json);
        return;
    }

    String sizeArg = server.arg("size");
    bool found = false;
    int newW = 0, newH = 0;
    framesize_t newFramesize = FRAMESIZE_VGA;

    for (int i = 0; i < resolution_count; i++) {
        if (sizeArg.equalsIgnoreCase(resolutions[i].name)) {
            newFramesize = resolutions[i].framesize;
            newW = resolutions[i].width;
            newH = resolutions[i].height;
            found = true;
            break;
        }
    }

    if (!found) {
        server.send(200, "application/json", "{\"success\":false,\"error\":\"invalid_resolution\"}");
        return;
    }

    // Stop stream if active (can't change framesize while streaming)
    if (stream_active) {
        stream_active = false;
        delay(100);
    }

    sensor_t *s = esp_camera_sensor_get();
    if (s == NULL) {
        server.send(200, "application/json", "{\"success\":false,\"error\":\"no_sensor\"}");
        return;
    }

    if (s->set_framesize(s, newFramesize) != 0) {
        server.send(200, "application/json", "{\"success\":false,\"error\":\"set_failed\"}");
        return;
    }

    cam_width = newW;
    cam_height = newH;

    // OV3660 needs flip + mirror re-applied after framesize change
    int pid = s->id.PID;
    if (pid == 0x77 || pid == 0x3660) {
        s->set_vflip(s, 1);
        s->set_hmirror(s, 1);
    }

    // Discard first frame (may be wrong size)
    camera_fb_t *discard = esp_camera_fb_get();
    if (discard) esp_camera_fb_return(discard);

    char json[128];
    snprintf(json, sizeof(json),
             "{\"success\":true,\"width\":%d,\"height\":%d,\"name\":\"%s\"}",
             newW, newH, sizeArg.c_str());
    server.send(200, "application/json", json);
    Serial.printf("Resolution changed: %s (%dx%d)\n", sizeArg.c_str(), newW, newH);
}

void handleRoot() {
    if(!checkAuth()) return;
    server.sendHeader("Cache-Control", "no-cache");
    server.send_P(200, "text/html", INDEX_HTML);
}

void handleCapture() {
    // Capture endpoint exempt from auth for tinyCam compatibility
    if (!camera_ok) {
        server.send(503, "text/plain", "Camera not initialized");
        return;
    }
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
        server.send(500, "text/plain", "Frame capture failed");
        return;
    }
    server.sendHeader("Content-Type", "image/jpeg");
    server.sendHeader("Content-Disposition", "inline; filename=capture.jpg");
    server.sendHeader("Cache-Control", "no-cache");
    // send_P with length works on ESP32 (PROGMEM == RAM address space)
    server.send_P(200, "image/jpeg", (const char *)fb->buf, fb->len);
    esp_camera_fb_return(fb);
}

void handlePhoto() {
    if(!checkAuth()) return;
    if (!camera_ok) {
        server.send(200, "application/json", "{\"success\":false,\"error\":\"camera_not_init\"}");
        return;
    }
    if (!sd_card_ok) {
        server.send(200, "application/json", "{\"success\":false,\"error\":\"no_sd_card\"}");
        return;
    }
    // v2.3: If stream is active, reject - frontend should stop stream first
    // (handleStream is blocking, /photo would queue forever)
    if (stream_active) {
        server.send(200, "application/json", "{\"success\":false,\"error\":\"stream_active_stop_first\"}");
        return;
    }
    String path = savePhotoToSD();
    String json;
    if (path.length() > 0) {
        json = "{\"success\":true,\"path\":\"" + path + "\",\"count\":" + String(photo_count) + "}";
    } else {
        json = "{\"success\":false,\"error\":\"capture_failed\"}";
    }
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", json);
}

void handleStatus() {
    if(!checkAuth()) return;
    String json = "{";
    json += "\"camera\":" + String(camera_ok ? "true" : "false");
    json += ",\"model\":\"" + camera_model + "\"";
    json += ",\"psram\":" + String(psram_ok ? "true" : "false");
    json += ",\"sdcard\":" + String(sd_card_ok ? "true" : "false");
    if (sd_card_ok) {
        json += ",\"sd_size\":\"" + String((uint32_t)(SD_MMC.cardSize() / (1024 * 1024))) + "MB\"";
    }
    json += ",\"width\":" + String(cam_width);
    json += ",\"height\":" + String(cam_height);
    json += ",\"resolution\":\"" + getCurrentResolutionName() + "\"";
    json += ",\"photos\":" + String(photo_count);
    json += ",\"videos\":" + String(video_count);
    json += ",\"recording\":" + String(is_recording ? "true" : "false");
    json += ",\"last_save\":\"" + last_save_file + "\"";
    json += ",\"uptime\":" + String((unsigned long)millis());
    json += "}";
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", json);
}

// MJPEG stream handler - manually send HTTP response
void handleStream() {
    // Stream endpoint exempt from auth for tinyCam compatibility
    if (!camera_ok) {
        server.send(503, "text/plain", "Camera not initialized");
        return;
    }

    WiFiClient client = server.client();
    if (!client.connected()) return;

    stream_active = true;

    // Manually send HTTP response headers for MJPEG stream
    // Use print() to send full strings (hardcoded byte counts were wrong → broken headers)
    client.print("HTTP/1.1 200 OK\r\n");
    client.print("Content-Type: multipart/x-mixed-replace; boundary=frameboundary\r\n");
    client.print("Cache-Control: no-cache, private\r\n");
    client.print("Pragma: no-cache\r\n");
    client.print("Connection: keep-alive\r\n");
    client.print("\r\n");

    Serial.println("Stream started");

    const char boundary[] = "--frameboundary\r\n";
    const char ct_line[] = "Content-Type: image/jpeg\r\n";

    while (stream_active && client.connected()) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (!fb) {
            Serial.println("Stream: frame capture failed");
            break;
        }

        // Write boundary
        client.write(boundary, strlen(boundary));
        // Write content type
        client.write(ct_line, strlen(ct_line));
        // Write content length + blank line
        char len_str[40];
        int len = snprintf(len_str, sizeof(len_str), "Content-Length: %u\r\n\r\n", fb->len);
        client.write(len_str, len);
        // Write JPEG data
        client.write(fb->buf, fb->len);
        // Write trailing CRLF before next boundary
        client.write("\r\n", 2);

        esp_camera_fb_return(fb);

        // Control frame rate (~15fps)
        delay(66);
    }

    stream_active = false;
    Serial.println("Stream ended");
}

void handleRecordStart() {
    if(!checkAuth()) return;
    if (!camera_ok) {
        server.send(200, "application/json", "{\"success\":false,\"error\":\"camera_not_init\"}");
        return;
    }
    if (!sd_card_ok) {
        server.send(200, "application/json", "{\"success\":false,\"error\":\"no_sd_card\"}");
        return;
    }
    if (stream_active) {
        server.send(200, "application/json", "{\"success\":false,\"error\":\"stream_active\"}");
        return;
    }
    bool ok = startRecording();
    String json;
    if (ok) {
        json = "{\"success\":true,\"file\":\"" + rec_filename + "\"}";
    } else {
        json = "{\"success\":false,\"error\":\"start_failed\"}";
    }
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", json);
}

void handleRecordStop() {
    if(!checkAuth()) return;
    stopRecording();
    String json = "{\"success\":true,\"path\":\"" + rec_filename + "\",\"frames\":" + String(rec_frame_count) + "}";
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", json);
}

void handleFiles() {
    if(!checkAuth()) return;
    String json = "{\"files\":[";
    if (sd_card_ok) {
        File root = SD_MMC.open("/");
        if (root) {
            File f = root.openNextFile();
            bool first = true;
            while (f) {
                String name = f.name();
                // Only list .jpg and .avi files
                if (name.endsWith(".jpg") || name.endsWith(".avi")) {
                    if (!first) json += ",";
                    first = false;
                    uint32_t size_kb = f.size() / 1024;
                    String size_str;
                    if (size_kb > 1024) {
                        size_str = String(size_kb / 1024.0, 1) + "MB";
                    } else {
                        size_str = String(size_kb) + "KB";
                    }
                    json += "{\"name\":\"" + name + "\",\"size\":\"" + size_str + "\"}";
                }
                f = root.openNextFile();
            }
        }
    }
    json += "]}";
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", json);
}

void handleDownload() {
    if(!checkAuth()) return;
    if (!server.hasArg("file")) {
        server.send(400, "text/plain", "Missing file parameter");
        return;
    }
    String filename = server.arg("file");
    // Security: strip any path prefix, keep only filename
    if (filename.startsWith("/")) filename = filename.substring(1);
    if (filename.startsWith("sdcard/")) filename = filename.substring(6);
    String path = "/" + filename;

    File file = SD_MMC.open(path, FILE_READ);
    if (!file) {
        server.send(404, "text/plain", "File not found: " + path);
        return;
    }

    String contentType = "application/octet-stream";
    if (filename.endsWith(".jpg")) contentType = "image/jpeg";
    else if (filename.endsWith(".avi")) contentType = "video/x-msvideo";

    server.sendHeader("Content-Type", contentType);
    server.sendHeader("Content-Disposition", "attachment; filename=\"" + filename + "\"");
    server.sendHeader("Content-Length", String(file.size()));
    server.streamFile(file, contentType);
    file.close();
}

void handleDebug() {
    if(!checkAuth()) return;
    String json = "{";
    json += "\"camera_ok\":" + String(camera_ok ? "true" : "false");
    json += ",\"camera_model\":\"" + camera_model + "\"";
    json += ",\"psram_ok\":" + String(psram_ok ? "true" : "false");
    if (psram_ok) {
        json += ",\"psram_size\":" + String(ESP.getPsramSize());
        json += ",\"free_psram\":" + String(ESP.getFreePsram());
    }
    json += ",\"free_heap\":" + String(ESP.getFreeHeap());
    json += ",\"min_free_heap\":" + String(ESP.getMinFreeHeap());
    json += ",\"sd_card_ok\":" + String(sd_card_ok ? "true" : "false");
    if (sd_card_ok) {
        json += ",\"sd_size_bytes\":" + String((uint32_t)SD_MMC.cardSize());
        json += ",\"sd_used_bytes\":" + String((uint32_t)(SD_MMC.totalBytes() - SD_MMC.usedBytes()));
        json += ",\"sd_total_bytes\":" + String((uint32_t)SD_MMC.totalBytes());
    }
    json += ",\"is_recording\":" + String(is_recording ? "true" : "false");
    json += ",\"stream_active\":" + String(stream_active ? "true" : "false");
    json += ",\"photo_count\":" + String(photo_count);
    json += ",\"video_count\":" + String(video_count);
    json += ",\"chip_model\":\"" + String(ESP.getChipModel()) + "\"";
    json += ",\"cpu_freq\":" + String(ESP.getCpuFreqMHz());
    json += ",\"flash_size\":" + String(ESP.getFlashChipSize());
    json += ",\"sketch_size\":" + String(ESP.getSketchSize());
    json += ",\"free_sketch\":" + String(ESP.getFreeSketchSpace());
    json += ",\"uptime_ms\":" + String((unsigned long)millis());
    json += "}";
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send(200, "application/json", json);
}

// ============================================================================
// Setup
// ============================================================================
void setup() {
    // Disable Brownout detector - ESP32-CAM USB power is often unstable
    // and triggers false brownout resets when WiFi + camera draw current
    WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);

    Serial.begin(115200);
    Serial.setDebugOutput(true);
    delay(500);
    Serial.println("\n========================================");
    Serial.println("  Drone Vision Module v2.12");
    Serial.println("  ESP32-CAM + OV3660 (Timestamp + Resolution Selector)");
    Serial.println("========================================\n");

    // Lower CPU frequency to reduce power draw (Brownout fix)
    // Default is 240MHz, 160MHz is enough for camera + WiFi
    Serial.println("[0/4] Set CPU 160MHz (power saving)...");
    setCpuFrequencyMhz(160);
    Serial.printf("  CPU: %dMHz, Free heap: %u\n", ESP.getCpuFreqMHz(), ESP.getFreeHeap());

    // --- WiFi AP FIRST (low power, must be stable before camera draws current) ---
    Serial.println("[1/4] Start AP hotspot...");
    WiFi.mode(WIFI_AP);
    // Medium TX power to balance range vs power draw (max=20.5dBm causes spikes)
    WiFi.setTxPower(WIFI_POWER_17dBm);

    // Retry AP startup up to 5 times
    bool ap_ok = false;
    for (int attempt = 1; attempt <= 5; attempt++) {
        Serial.printf("  AP attempt %d/5...\n", attempt);
        if (WiFi.softAP(AP_SSID, AP_PASSWORD, 1, 0, 4)) {
            ap_ok = true;
            break;
        }
        Serial.println("  AP failed, retrying in 500ms...");
        delay(500);
    }
    if (!ap_ok) {
        Serial.println("!! AP startup failed after 5 attempts - rebooting in 2s");
        delay(2000);
        ESP.restart();
    }
    delay(500); // Give AP extra time to stabilize
    IPAddress apIP = WiFi.softAPIP();
    Serial.printf("  SSID: %s (pass: %s)\n", AP_SSID, AP_PASSWORD);
    Serial.printf("  IP:   http://%s\n", apIP.toString().c_str());
    Serial.printf("  AP clients: %d, Free heap: %u\n", WiFi.softAPgetStationNum(), ESP.getFreeHeap());

    // --- Camera SECOND (high power draw, but WiFi is already stable) ---
    Serial.println("[2/4] Init camera...");
    camera_ok = initCamera();
    if (!camera_ok) {
        Serial.println("!! CAMERA INIT FAILED - continuing without camera");
    }
    Serial.printf("  Free heap after camera: %u\n", ESP.getFreeHeap());

    // --- SD card THIRD ---
    Serial.println("[3/4] Init SD card...");
    sd_card_ok = initSDCard();

    // --- Web server LAST ---
    Serial.println("[4/4] Start web server...");
    server.on("/",              HTTP_GET, handleRoot);
    server.on("/capture",       HTTP_GET, handleCapture);
    server.on("/photo",         HTTP_GET, handlePhoto);
    server.on("/status",        HTTP_GET, handleStatus);
    server.on("/stream",        HTTP_GET, handleStream);
    server.on("/record/start",  HTTP_GET, handleRecordStart);
    server.on("/record/stop",   HTTP_GET, handleRecordStop);
    server.on("/files",         HTTP_GET, handleFiles);
    server.on("/download",      HTTP_GET, handleDownload);
    server.on("/debug",         HTTP_GET, handleDebug);
    server.on("/settime",      HTTP_GET, handleSetTime);
    server.on("/resolution",   HTTP_GET, handleSetResolution);
    server.onNotFound([]() {
        server.send(404, "text/plain", "404: Not Found");
    });
    server.begin();

    Serial.println("\n========================================");
    Serial.println("  READY!");
    Serial.printf("  WiFi: %s (pass: %s)\n", AP_SSID, AP_PASSWORD);
    Serial.printf("  URL:  http://%s:9880\n", apIP.toString().c_str());
    Serial.printf("  Auth: %s / %s\n", AUTH_USER, AUTH_PASS);
    Serial.printf("  Cam:  %s %s\n", camera_ok ? "OK" : "FAILED", camera_model.c_str());
    Serial.printf("  SD:   %s\n", sd_card_ok ? "OK" : "NOT detected");
    Serial.println("========================================\n");
}

// ============================================================================
// Loop
// ============================================================================
unsigned long last_rec_frame_ms = 0;
const unsigned long rec_frame_interval = 100; // 100ms = 10fps
unsigned long last_wifi_check = 0;

void loop() {
    server.handleClient();

    // Check WiFi AP health every 10s - restart if AP died
    unsigned long now = millis();
    if (now - last_wifi_check > 10000) {
        last_wifi_check = now;
        if (WiFi.softAPgetStationNum() < 0 || WiFi.getMode() != WIFI_AP) {
            Serial.println("!! WiFi AP anomaly detected - restarting...");
            delay(100);
            ESP.restart();
        }
    }

    // Recording in main loop (at 10fps)
    if (is_recording) {
        if (now - last_rec_frame_ms >= rec_frame_interval) {
            last_rec_frame_ms = now;
            recordFrame();
        }
    }

    delay(1);
}

// WebServer old basics - Copyright 2015-2016 Espressif Systems (Shanghai) PTE LTD -> CameraWebServer Example with Apache License Version 2.0
// WebServer advanced -  https://github.com/arkhipenko/esp32-cam-mjpeg with BSD-3-Clause License
// WebSocketServer example - https://shawnhymel.com/1675/arduino-websocket-server-using-an-esp32/ 
// WebSocketLibrary https://github.com/Links2004/arduinoWebSockets - including LGPL-2.1 License
// Handle html - https://gist.github.com/GeorgeFlorian/7ce3de245e8a39434a5effc92d8f53a8
// Useful ESP wifi functions - https://randomnerdtutorials.com/esp32-useful-wi-fi-functions-arduino/
// reset file on SPIFFS - https://www.reddit.com/r/arduino/comments/idbyus/how_can_i_empty_a_text_file_from_my_sd_card/
// pinout from espCamera - https://randomnerdtutorials.com/esp32-cam-ai-thinker-pinout/

#include "main.h"
#include "cam/OV2640.h"
#include "constants.h"
#include "sd_recorder.h"

#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WebSocketsServer.h>
#include <SPIFFS.h>
#include <SD_MMC.h>
#include <DNSServer.h>

// Captive portal DNS：把 AP 客户端的所有 DNS 查询都解析到 ESP32 自身，
// 配合下方 /generate_204 等探测端点返回 204，让 Android/iOS 以为此热点“有网”，
// 从而不再因“无互联网”自动跳回路由器（解决手机连上 ESP32 热点后被踢回路由器的问题）。
DNSServer dnsServer;

// variables
OV2640 cam;
uint8_t camFlashlightState = 0;
bool currentMotion = false;
std::vector<WiFiClient> wiFiClientsVector;
std::vector<uint8_t> clientIdsVector;

// server
WebServer webServer(80);
WebSocketsServer webSocketServer = WebSocketsServer(81);

// stream header
const char HEADER[] = "HTTP/1.1 200 OK\r\n" \
                      "Access-Control-Allow-Origin: *\r\n" \
                      "Content-Type: multipart/x-mixed-replace; boundary=123456789000000000000987654321\r\n";
const char BOUNDARY[] = "\r\n--123456789000000000000987654321\r\n";
const char CTNTTYPE[] = "Content-Type: image/jpeg\r\nContent-Length: ";
const int hdrLen = strlen(HEADER);
const int bdrLen = strlen(BOUNDARY);
const int cntLen = strlen(CTNTTYPE);

// picture header
const char JHEADER[] = "HTTP/1.1 200 OK\r\n" \
                       "Content-disposition: inline; filename=capture.jpg\r\n" \
                       "Content-type: image/jpeg\r\n\r\n";
const int jhdLen = strlen(JHEADER);

// methods declarations
void sendCameraInitsToWebSocketClient(uint8_t num);
void resetWiFiCredentials();

#ifdef USE_SD_CARD
void setupSD();
void handle_sd();
void captureToSd();
#endif

/*
* method to handle/save new webServerClients to steam video to
*/
void handle_new_streamClient() {
  WiFiClient wifiClient = webServer.client();
  wifiClient.write(HEADER, hdrLen);
  wifiClient.write(BOUNDARY, bdrLen);

  // set new client to vector
  wiFiClientsVector.push_back(wifiClient);

  Serial.print("New WebServer-Client connected -> ");
  Serial.println(wifiClient.remoteIP());
}

/*
* method to handle invalid webServer commands
*/
void handleNotFound() {
  // 兜底：万一 Android/iOS 用了未显式注册的探测路径，仍按探测特征返回 204，
  // 确保“有网”判定稳定，避免被踢回路由器。
  String uri = webServer.uri();
  if (uri.indexOf("generate_204") >= 0 || uri.indexOf("gen_204") >= 0
      || uri.indexOf("hotspot-detect") >= 0) {
    webServer.send(204, "text/plain", "");
    return;
  }

  String message = "Server is running!\n\n";
  message += "URI: ";
  message += webServer.uri();
  message += "\nMethod: ";
  message += (webServer.method() == HTTP_GET) ? "GET" : "POST";
  message += "\nArguments: ";
  message += webServer.args();
  message += "\n";
  webServer.send(200, "text/plain", message);
}

/*
* method to send string message to all webSocketClients
*/
void sendToWebSocketClients(String message) {
  for (uint8_t numId : clientIdsVector) {
    webSocketServer.sendTXT(numId, message);
  }
}

/*
* method to send binary message to all webSocketClients like picture
*/
void sendToWebSocketClientsBin(uint8_t *payload, size_t length) {
  for (uint8_t numId : clientIdsVector) {
    webSocketServer.sendBIN(numId, payload, length);
  }
}

/*
* method to handle incoming webSocket commands
* sends message back to client as confirmation
*/
void handle_WS(uint8_t num, uint8_t * payload) {
  String message = (char *)payload;
  Serial.println(message);

  // camControls/
  if (message.indexOf(CAM_CONTROLS_PATH) != -1) {

    // websocketClient's espCamera needs to be updated
    if (message.indexOf(UPDATE_CAMERA_PATH) != -1) {
        sendCameraInitsToWebSocketClient(num);
    }
    // factory reset of esp
    else if (message.indexOf(FACTORY_RESET_ESP_PATH) != -1) {
        // reset esp camera values
        cam.resetValues();

        // reset esp wifi values
        resetWiFiCredentials();

        // restart esp
        ESP.restart();
    }
    // reset esp camera values to default
    else if (message.indexOf(RESET_CAM_VALUES_PATH) != -1) {
        // reset esp camera values and send all new values to all webSocketClients
        cam.resetValues();
        for (uint8_t numId : clientIdsVector) {
          sendCameraInitsToWebSocketClient(numId);
        }
    }

    //framesize= -> 0,3,4,5,6,7,8,9,10
    else if (message.indexOf(FRAMESIZE_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      int8_t newFramesize = atoi(value.c_str());
      cam.setFrameSize((framesize_t)newFramesize);

      sendToWebSocketClients(message);
    }

    //quality= -> 0 - 63
    else if (message.indexOf(QUALITY_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t newQuality = atoi(value.c_str());
      cam.setQuality(newQuality);

      sendToWebSocketClients(message);
    }

    //brightness= -> -2 to 2
    else if (message.indexOf(BRIGHTNESS_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      int8_t newBrightness = atoi(value.c_str());
      cam.setBrightness(newBrightness);

      sendToWebSocketClients(message);
    }

    //contrast= -> -2 to 2
    else if (message.indexOf(CONTRAST_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      int8_t newContrast = atoi(value.c_str());
      cam.setContrast(newContrast);

      sendToWebSocketClients(message);
    }

    //saturation= -> -2 to 2
    else if (message.indexOf(SATURATION_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      int8_t newSaturation = atoi(value.c_str());
      cam.setSaturation(newSaturation);

      sendToWebSocketClients(message);
    }

    //specialEffect= -> 0 to 6 (0 - No Effect, 1 - Negative, 2 - Grayscale, 3 - Red Tint, 4 - Green Tint, 5 - Blue Tint, 6 - Sepia)
    else if (message.indexOf(SPECIAL_EFFECT_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t newSpecialEffect = atoi(value.c_str());
      cam.setSpecialEffect(newSpecialEffect);

      sendToWebSocketClients(message);
    }

    //whitebal= -> 0 = disable , 1 = enable
    else if (message.indexOf(WHITEBALANCE_STATE_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      int whitebalState = atoi(value.c_str());
      cam.setAutoWhiteBalanceState(whitebalState);

      sendToWebSocketClients(message);
    }

    //awbGain= -> 0 = disable , 1 = enable
    else if (message.indexOf(AUTOWB_GAIN_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t autoWbGainState = atoi(value.c_str());
      cam.setAutoWbGainState(autoWbGainState);

      sendToWebSocketClients(message);
    }

    //wbMode= -> 0 to 4 - if awb_gain enabled (0 - Auto, 1 - Sunny, 2 - Cloudy, 3 - Office, 4 - Home)
    else if (message.indexOf(WB_MODE_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t newWbMode = atoi(value.c_str());
      cam.setWbMode(newWbMode);

      sendToWebSocketClients(message);
    }

    //exposureCtrl= -> 0 = disable , 1 = enable
    else if (message.indexOf(EXPOSURE_CTRL_STATE_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      int exposureCtrlState = atoi(value.c_str());
      cam.setExposureCtrlState(exposureCtrlState);

      sendToWebSocketClients(message);
    }

    //aecValue= -> 0 - 1200
    else if (message.indexOf(AEC_VALUE_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint16_t newAecValue = atoi(value.c_str());
      cam.setAecValue(newAecValue);

      sendToWebSocketClients(message);
    }

    //aec2= -> 0 = disable , 1 = enable
    else if (message.indexOf(AEC2_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t aec2 = atoi(value.c_str());
      cam.setAec2(aec2);

      sendToWebSocketClients(message);
    }
    
    //aeLevel= -> -2 to 2
    else if (message.indexOf(AE_LEVEL_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      int8_t newAeLevel = atoi(value.c_str());
      cam.setAeLevel(newAeLevel);

      sendToWebSocketClients(message);
    }

    //agc= -> 0 = disable , 1 = enable
    else if (message.indexOf(AGC_CTRL_STATE_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      int acgCtrlState = atoi(value.c_str());
      cam.setAgcCtrlState(acgCtrlState);

      sendToWebSocketClients(message);
    }

    //agcGain= -> 0 - 30
    else if (message.indexOf(AGC_GAIN_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t newAgcGain = atoi(value.c_str());
      cam.setAgcGain(newAgcGain);

      sendToWebSocketClients(message);
    }

    //gainceiling= -> 0 to 6
    else if (message.indexOf(GAINCEILING_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t newGainceiling = atoi(value.c_str());
      cam.setGainceiling(newGainceiling);

      sendToWebSocketClients(message);
    }

    //bpc= -> 0 = disable , 1 = enable
    else if (message.indexOf(BPC_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t bpc = atoi(value.c_str());
      cam.setBpc(bpc);

      sendToWebSocketClients(message);
    }

    //wpc= -> 0 = disable , 1 = enable
    else if (message.indexOf(WPC_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t wpc = atoi(value.c_str());
      cam.setWpc(wpc);

      sendToWebSocketClients(message);
    }

    //rawGma= -> 0 = disable , 1 = enable
    else if (message.indexOf(RAW_GMA_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t rawGma = atoi(value.c_str());
      cam.setRawGma(rawGma);

      sendToWebSocketClients(message);
    }

    //lenc= -> 0 = disable , 1 = enable
    else if (message.indexOf(LENC_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t lenc = atoi(value.c_str());
      cam.setLenc(lenc);

      sendToWebSocketClients(message);
    }
    
    //hmirror= -> 0 = disable , 1 = enable
    else if (message.indexOf(HMIRROR_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t hMirrorState = atoi(value.c_str());
      cam.setHmirrorState(hMirrorState);

      sendToWebSocketClients(message);
    }

    //vflip= -> 0 = disable , 1 = enable
    else if (message.indexOf(VFLIP_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t vFlipState = atoi(value.c_str());
      cam.setVflipState(vFlipState);

      sendToWebSocketClients(message);
    }

    //colorbar= -> 0 = disable , 1 = enable
    else if (message.indexOf(COLORBAR_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      uint8_t colorbar = atoi(value.c_str());
      cam.setColorbar(colorbar);

      sendToWebSocketClients(message);
    }
    //flashlight= -> 0 = disable , 1 = enable
    else if (message.indexOf(FLASHLIGHT_PATH) != -1) {
      String value = message.substring(message.indexOf("=") + 1, message.length());
      camFlashlightState = atoi(value.c_str());
      if (camFlashlightState == 1) {
        digitalWrite(FLASHLIGHT_PIN, HIGH);
      } else {
        digitalWrite(FLASHLIGHT_PIN, LOW);
      }

      sendToWebSocketClients(message);
    }
  }

#ifdef USE_SD_CARD
  // sdCard/ -> capture a photo directly to the SD card
  else if (message.indexOf(SD_CARD_PATH) != -1) {
    if (message.indexOf(SD_CAPTURE_PATH) != -1) {
      captureToSd();
      sendToWebSocketClients(SD_CARD_PATH + "captured");
    } else if (message.indexOf(SD_RECORD_START_PATH) != -1) {
      if (startSdRecording()) {
        sendToWebSocketClients(SD_CARD_PATH + "recording");
      } else {
        sendToWebSocketClients(SD_CARD_PATH + "recordFail:" + getSdRecFailReason());
      }
    } else if (message.indexOf(SD_RECORD_STOP_PATH) != -1) {
      if (isSdRecording()) {
        stopSdRecording();
        sendToWebSocketClients(SD_CARD_PATH + "recorded " + getLastRecordingFile());
      } else {
        sendToWebSocketClients(SD_CARD_PATH + "recordFail:notrec");
      }
    } else if (message.indexOf(SD_DELETE_PATH) != -1) {
      // 删除 SD 卡上的文件：sdCard/delete=<filename>
      int eq = message.indexOf("=");
      String fname = (eq != -1) ? message.substring(eq + 1) : "";
      fname.trim();
      // 防目录穿越：文件名不得含路径分隔符与 ".."
      if (fname.length() > 0 && fname.indexOf('/') == -1 && fname.indexOf('\\') == -1
          && fname.indexOf("..") == -1) {
        String path = String("/sd/") + fname;
        if (SD_MMC.exists(path)) {
          SD_MMC.remove(path);
          sendToWebSocketClients(SD_CARD_PATH + "deleted " + fname);
        } else {
          sendToWebSocketClients(SD_CARD_PATH + "deleteFail:nofile");
        }
      } else {
        sendToWebSocketClients(SD_CARD_PATH + "deleteFail:badname");
      }
    }
  }
#endif

  cam.saveCameraSettings();
}

/*
* method to send the motion detected message and picture to all webSocketClients
*/
void sendMotionDetectionToClients() {
  // make picture
  cam.makeFrameBuffer();

  String message = CAM_NOTIFICATION_PATH + MOTION_DETECTED_PATH;
  sendToWebSocketClients(message);

  // send picture
  sendToWebSocketClientsBin(cam.getFrameBuffer(), cam.getSize());
}

/*
* method to handle disconnected webSocketClient and remove from clientIdsVector
*/
void removeWSClient(uint8_t num) {
  int index = 0;
  for (uint8_t numId : clientIdsVector) {
    if (numId == num) {
      break;
    } else {
      index++;
    }
  }

  // remove all clients by id
  clientIdsVector.erase(clientIdsVector.begin() + index);
}

/*
* method to send all current values of the espCamera to the webSocketClient
*/
void sendCameraInitsToWebSocketClient(uint8_t num) {
        // framesize
      String txCmd = CAM_CONTROLS_PATH + FRAMESIZE_PATH + String(cam.getFrameSize());
      webSocketServer.sendTXT(num, txCmd);
      // quality
      txCmd = CAM_CONTROLS_PATH + QUALITY_PATH + String(cam.getQuality());
      webSocketServer.sendTXT(num, txCmd);
      // brightness
      txCmd = CAM_CONTROLS_PATH + BRIGHTNESS_PATH + String(cam.getBrightness());
      webSocketServer.sendTXT(num, txCmd);
      // contrast
      txCmd = CAM_CONTROLS_PATH + CONTRAST_PATH + String(cam.getContrast());
      webSocketServer.sendTXT(num, txCmd);
      // saturation
      txCmd = CAM_CONTROLS_PATH + SATURATION_PATH + String(cam.getSaturation());
      webSocketServer.sendTXT(num, txCmd);
      // special effect
      txCmd = CAM_CONTROLS_PATH + SPECIAL_EFFECT_PATH + String(cam.getSpecialEffect());
      webSocketServer.sendTXT(num, txCmd);
      // whitebalance state
      txCmd = CAM_CONTROLS_PATH + WHITEBALANCE_STATE_PATH + String(cam.getAutoWhiteBalanceState());
      webSocketServer.sendTXT(num, txCmd);
      // autoWbGain
      txCmd = CAM_CONTROLS_PATH + AUTOWB_GAIN_PATH + String(cam.getAwbGainSate());
      webSocketServer.sendTXT(num, txCmd);
      // wbMode
      txCmd = CAM_CONTROLS_PATH + WB_MODE_PATH + String(cam.getWbMode());
      webSocketServer.sendTXT(num, txCmd);
      // exposureCtrlState
      txCmd = CAM_CONTROLS_PATH + EXPOSURE_CTRL_STATE_PATH + String(cam.getExposureCtrlState());
      webSocketServer.sendTXT(num, txCmd);
      // aecValue
      txCmd = CAM_CONTROLS_PATH + AEC_VALUE_PATH + String(cam.getAecValue());
      webSocketServer.sendTXT(num, txCmd);
      // aec2
      txCmd = CAM_CONTROLS_PATH + AEC2_PATH + String(cam.getAec2());
      webSocketServer.sendTXT(num, txCmd);
      // aeLevel
      txCmd = CAM_CONTROLS_PATH + AE_LEVEL_PATH + String(cam.getAeLevel());
      webSocketServer.sendTXT(num, txCmd);
      // agcCtrlState
      txCmd = CAM_CONTROLS_PATH + AGC_CTRL_STATE_PATH + String(cam.getAgcCtrlState());
      webSocketServer.sendTXT(num, txCmd);
      // agcGain
      txCmd = CAM_CONTROLS_PATH + AGC_GAIN_PATH + String(cam.getAgcGain());
      webSocketServer.sendTXT(num, txCmd);
      // gainCeiling
      txCmd = CAM_CONTROLS_PATH + GAINCEILING_PATH + String(cam.getGainceiling());
      webSocketServer.sendTXT(num, txCmd);
      // bpc
      txCmd = CAM_CONTROLS_PATH + BPC_PATH + String(cam.getBpc());
      webSocketServer.sendTXT(num, txCmd);
      // wpc
      txCmd = CAM_CONTROLS_PATH + WPC_PATH + String(cam.getWpc());
      webSocketServer.sendTXT(num, txCmd);
      // wpc
      txCmd = CAM_CONTROLS_PATH + WPC_PATH + String(cam.getWpc());
      webSocketServer.sendTXT(num, txCmd);
      // rawGma
      txCmd = CAM_CONTROLS_PATH + RAW_GMA_PATH + String(cam.getRawGma());
      webSocketServer.sendTXT(num, txCmd);
      // lenc
      txCmd = CAM_CONTROLS_PATH + LENC_PATH + String(cam.getLenc());
      webSocketServer.sendTXT(num, txCmd);
      // hMirror
      txCmd = CAM_CONTROLS_PATH + HMIRROR_PATH + String(cam.getHmirror());
      webSocketServer.sendTXT(num, txCmd);
      // vFlip
      txCmd = CAM_CONTROLS_PATH + VFLIP_PATH + String(cam.getVflip());
      webSocketServer.sendTXT(num, txCmd);
      // colorbar
      txCmd = CAM_CONTROLS_PATH + COLORBAR_PATH + String(cam.getColorbar());
      webSocketServer.sendTXT(num, txCmd);
      // flashlight
      txCmd = CAM_CONTROLS_PATH + FLASHLIGHT_PATH + String(camFlashlightState);
      webSocketServer.sendTXT(num, txCmd);
}

/*
* method is called when receiving a webSocket Event (connected, disconnected, message, ...)
* num = id of cliend
* type = type of the event
* payload = data as raw bytes
* length = how many bytes are in the data
*/
void onWebSocketEvent(uint8_t num, WStype_t type, uint8_t * payload, size_t length) {
  switch(type) {
    // new client has connected
    case WStype_CONNECTED: {
      IPAddress ip = webSocketServer.remoteIP(num);
      Serial.printf("[%u] New WebSocketClient -> ", num);
      Serial.println(ip.toString());

      // add new clientId to clientIdsVector
      clientIdsVector.push_back(num);
      Serial.println("clientIdsVectorSize: " + String(clientIdsVector.size()));

      // send all camera settings here
      sendCameraInitsToWebSocketClient(num);
    }
    break;

    // client has disconnected
    case WStype_DISCONNECTED: {
      // remove clientId from clientIdsVector
      removeWSClient(num);
      Serial.printf("WSClient has disconnected!\n");
      Serial.println("clientIdsVectorSize: " + String(clientIdsVector.size()));
    }
    break;

    // handle incoming message
    case WStype_TEXT: {
      Serial.printf("[%u] Text: %s\n", num, payload);
      handle_WS(num, payload);
    }
    break;

    // for everything else: do nothing
    case WStype_BIN:
    case WStype_ERROR:
    case WStype_FRAGMENT_TEXT_START:
    case WStype_FRAGMENT_BIN_START:
    case WStype_FRAGMENT:
    case WStype_FRAGMENT_FIN:
    default:
      break;
  }
}

/*
* method to handle check if clients disconnected and remove from wiFiClientsVector for webServer-streams
* https://stackoverflow.com/questions/21341220/index-of-vector-iterator - to get the specific clientId from vector
*/
void checkIfClientsDisconnect() {
  std::vector<int> disconnectedClients;
  for (std::vector<WiFiClient>::iterator i = wiFiClientsVector.begin(); i != wiFiClientsVector.end(); ++i) {
    // need the index to erase by the index
    if (!i.base()->connected()) {
      disconnectedClients.push_back(i - wiFiClientsVector.begin());
    }
  }

  for (int id : disconnectedClients) {
    // remove all clients by id
    wiFiClientsVector.erase(wiFiClientsVector.begin() + id);
  }
  disconnectedClients.clear();
}

/*
* method to handle webServer camera stream
* sends frameBuffer to all clients
*/
void handle_streams() {
  char buf[32];
  int s;

  cam.makeFrameBuffer();
  // 空指针保护：取帧失败时跳过本轮，避免解引用空帧缓冲导致设备崩溃重启（白屏/WS 掉线根因）
  if (!cam.getFrameBuffer() || cam.getSize() == 0) {
    return;
  }
  s = cam.getSize();

  for (WiFiClient client : wiFiClientsVector) {
    // when writing and disconnect there is a error in log
    client.write(CTNTTYPE, cntLen);
    sprintf( buf, "%d\r\n\r\n", s );
    client.write(buf, strlen(buf));
    client.write((char *)cam.getFrameBuffer(), s);
    client.write(BOUNDARY, bdrLen);
  }
}

/*
* method to create the main html-page with scanned and reachable wifi-networks
*/
// 转义 SSID 中的特殊字符，避免插入 HTML 属性时破坏结构（含引号/&/</> 的 WiFi 名也能正常显示与回填）
String htmlEscapeSSID(const String& s) {
  String o = s;
  o.replace("&", "&amp;");
  o.replace("<", "&lt;");
  o.replace(">", "&gt;");
  o.replace("\"", "&quot;");
  return o;
}

String createIndexHtml() {
  // get all avaiable wifis nearby
  int n = WiFi.scanNetworks();

  // create newIndex/main html page
  String indexHtmlStr = indexHtml_part1;
  for (int i = 0; i < n; ++i) {
    String BSSIDstr = WiFi.BSSIDstr(i);
    BSSIDstr.replace(":", "");

    String htmlItem = indexHtml_partRawItem;
    htmlItem.replace("WIFI_ID", "xxx"+BSSIDstr+"xxx");
    htmlItem.replace("WIFI_NAME", htmlEscapeSSID(WiFi.SSID(i)));
    // 频段判断：2.4G 信道 1-14，5G 从 36 起
    int ch = WiFi.channel(i);
    String bandHtml;
    if (ch >= 32) {
      bandHtml = "<span style=\"display:inline-block;margin-left:8px;padding:2px 9px;border-radius:11px;font-size:12px;font-weight:bold;background:#3d1f00;color:#ff9f43;border:1px solid #b26a00;\">5G · 不支持</span>";
    } else {
      bandHtml = "<span style=\"display:inline-block;margin-left:8px;padding:2px 9px;border-radius:11px;font-size:12px;font-weight:bold;background:#143d14;color:#5be35b;border:1px solid #2e7d32;\">2.4G</span>";
    }
    htmlItem.replace("WIFI_BAND", bandHtml);
    // 信号强度 RSSI：让用户选信号强的热点（中科星图多 AP 时尤其有用）
    int rssi = WiFi.RSSI(i);
    String rssiColor = (rssi > -67) ? "#5be35b" : (rssi > -80 ? "#ffd24d" : "#ff6b6b");
    String rssiHtml = "<span class=\"rssi\">信号 " + String(rssi) + "dBm</span>";
    htmlItem.replace("WIFI_RSSI", rssiHtml);
    indexHtmlStr += htmlItem;

    if (i + 1 != n) {
      String htmlHrLine = indexHtml_hr_line;
      indexHtmlStr += htmlHrLine;
    }
  }
  indexHtmlStr += indexHtml_part2;
  return indexHtmlStr;
}

/*
* method to request for setup wifi with all avaiable wifi's it could connect to
*/
void handle_wifiSetupHtml() {
  // 直接生成并发送页面，不经过 SPIFFS 中转，保证每次请求都是最新且完整的页面（含脚本）
  String html = createIndexHtml();
  webServer.send(200, "text/html", html);
}

/*
* method to request the style.css file to client 
*/
void handle_wifiSetupCss() {
  // send style.css to client
  File webFile = SPIFFS.open("/style.css", "r");
  webServer.streamFile(webFile, "text/css");
  webFile.close();
}

/*
* method to request the jquery.js file to client 
*/
void handle_wifiSetupJQuery() {
  // send jquery.js to client
  File webFile = SPIFFS.open("/jquery.js", "r");
  webServer.streamFile(webFile, "text/js");
  webFile.close();
}

/*
* method to handle the "connect to wifi" action when user wants connects to wifi on index.html
* checks if the network can be connect -> send success back to client | else -> send error in credentials back to client
*/
// ===== 配网异步状态机全局变量（避免阻塞 HTTP 响应 + 重启竞态）=====
bool gPendingConnect = false;
unsigned long gConnectStart = 0;
bool gConnectFailed = false;
bool gRestartRequested = false;
String gWifiName = "";
String gWifiPw = "";

// 开机携带凭据时后台 STA 连接状态（避免阻塞死等、避免锁死）
bool gStaConnecting = false;
unsigned long gStaConnectStart = 0;
bool gCamInitialized = false;

// 前端轮询连接状态：connected / failed / connecting / idle
void handle_connectStatus() {
  if (gConnectFailed) {
    gConnectFailed = false;
    webServer.send(200, "application/json", "{\"status\":\"failed\"}");
    return;
  }
  if (gPendingConnect) {
    webServer.send(200, "application/json", "{\"status\":\"connecting\"}");
    return;
  }
  if (WiFi.status() == WL_CONNECTED) {
    webServer.send(200, "application/json", "{\"status\":\"connected\"}");
  } else {
    webServer.send(200, "application/json", "{\"status\":\"idle\"}");
  }
}

  void handle_incomingWifiCredentials() {
  if (webServer.hasArg("networkName") && webServer.hasArg("networkPassword")) {
    gWifiName = webServer.arg("networkName");
    gWifiPw   = webServer.arg("networkPassword");
    gConnectFailed = false;
    gPendingConnect = true;
    gConnectStart = millis();
    // 冻结开机 STA 尝试逻辑，确保处于 AP+STA 共存模式，使提交的新 WiFi 能真正发起连接。
    // 注意：绝不能先切纯 AP（WiFi.mode(WIFI_AP)），否则 STA 射频被关，此处 WiFi.begin 会被静默丢弃，
    // 表现为“提交了却既不连新 WiFi 也不重启”——上一版正是因此。
    gStaConnecting = false;
    WiFi.disconnect(true);
    WiFi.mode(WIFI_AP_STA);
    Serial.printf("收到配网提交: SSID=%s, 已确保 AP+STA 共存模式\n", gWifiName.c_str());
    WiFi.begin(gWifiName.c_str(), gWifiPw.c_str());
    // 立即返回，连接结果在 loop() 异步判定，前端轮询 /connectStatus
    webServer.send(200, "text/plain", "connecting");
    return;
  }
  webServer.send(401, "text/plain", "Wrong Args");
}

/*
* method to reset espCameras wifi connection and restart the esp
*/
void resetWiFiCredentials() {
  SPIFFS.remove("/wifiCredentials.txt");

  File writeWifiCredentials = SPIFFS.open("/wifiCredentials.txt", "w");
  writeWifiCredentials.close();

  ESP.restart();
}

#ifdef USE_SD_CARD
bool sdMounted = false;
// 挂载阶段真实写测试结果：true=能写，false=挂载成功但写失败(多为供电不足/卡只读)
bool sdWriteTestOk = false;

/*
* method to mount the SD card (1-bit SD_MMC mode, frees GPIO4/12/13)
*/
void setupSD() {
  // ESP32-CAM(AI-Thinker) 1-bit SD_MMC 引脚：CLK=14, CMD=15, D0=2。
  // 该平台包 begin 的 sdmmc_frequency 参数（单位 kHz）可直接降频；写卡对供电裕量与信号时序敏感，
  // 降到 8MHz 可缓解“挂载成功但写入失败”（多为供电不足/卡槽接触不良的瞬时写失败）。
  SD_MMC.setPins(14, 15, 2);
  // begin(mountpoint, mode1bit=true, format_if_mount_failed=true, sdmmc_frequency=8000kHz)
  sdMounted = SD_MMC.begin("/sd", true, true, 8000);
  if (!sdMounted) {
    Serial.println("SD Card Mount Failed");
    return;
  }
  uint8_t cardType = SD_MMC.cardType();
  if (cardType == CARD_NONE) {
    Serial.println("No SD card attached");
    sdMounted = false;
    return;
  }
  Serial.print("SD Card Type: ");
  if (cardType == CARD_MMC) Serial.println("MMC");
  else if (cardType == CARD_SD) Serial.println("SDSC");
  else if (cardType == CARD_SDHC) Serial.println("SDHC");
  else Serial.println("UNKNOWN");
  uint64_t cardSize = SD_MMC.cardSize() / (1024 * 1024);
  Serial.printf("SD Card Size: %lluMB\n", cardSize);

  // 挂载阶段主动做真实写测试（重试3次，给供电瞬间波动留余地），暴露“只读/供电不足”问题：
  // 结果存入 sdWriteTestOk 供回执细化与 /sdtest 接口使用。
  sdWriteTestOk = false;
  for (int attempt = 1; attempt <= 3 && !sdWriteTestOk; attempt++) {
    File wt = SD_MMC.open("/sd/__wb_wt.txt", FILE_WRITE);
    if (wt) {
      if (wt.print("wb_test")) {
        wt.close();
        SD_MMC.remove("/sd/__wb_wt.txt");
        sdWriteTestOk = true;
        Serial.printf("SD write test OK (attempt %d)\n", attempt);
      } else {
        wt.close();
        Serial.printf("SD write test FAILED attempt %d (print returned false)\n", attempt);
      }
    } else {
      Serial.printf("SD write test FAILED attempt %d (open returned null)\n", attempt);
    }
    if (!sdWriteTestOk) delay(200);
  }
  if (!sdWriteTestOk) {
    Serial.println("WARNING: SD mounted but WRITE TEST FAILED -> check 5V/2A power supply, write-protect, or card health");
  }
}

/*
* method to return the SD card file list as JSON
*   {"files":[{"name":"x.jpg","size":123}]}
*/
void handle_sd_list() {
  String json = "{\"files\":[";
  if (sdMounted) {
    File root = SD_MMC.open("/sd");
    if (root && root.isDirectory()) {
      File file = root.openNextFile();
      bool first = true;
      while (file) {
        if (!file.isDirectory()) {
          String nm = file.name();
          if (nm.startsWith("/sd/")) nm = nm.substring(4);
          else if (nm.startsWith("/")) nm = nm.substring(1);
          if (!first) json += ",";
          json += "{\"name\":\"" + nm + "\",\"size\":" + String(file.size()) + "}";
          first = false;
        }
        file = root.openNextFile();
      }
    }
  }
  json += "]}";
  webServer.send(200, "application/json", json);
}

/*
* method to stream a single SD card file to the client (?file=<name>)
*/
void handle_sd_download() {
  if (!sdMounted) {
    webServer.send(404, "text/plain", "SD not mounted");
    return;
  }
  if (!webServer.hasArg("file")) {
    webServer.send(400, "text/plain", "Missing 'file' parameter");
    return;
  }
  String fname = webServer.arg("file");
  // defend against path traversal
  if (fname.indexOf("..") != -1 || fname.startsWith("/")) {
    webServer.send(400, "text/plain", "Invalid file name");
    return;
  }
  String path = "/sd/" + fname;
  if (!SD_MMC.exists(path)) {
    webServer.send(404, "text/plain", "File not found");
    return;
  }
  File file = SD_MMC.open(path, FILE_READ);
  if (!file) {
    webServer.send(500, "text/plain", "Failed to open file");
    return;
  }
  String lower = fname;
  lower.toLowerCase();
  String ct = "application/octet-stream";
  if (lower.endsWith(".jpg") || lower.endsWith(".jpeg")) ct = "image/jpeg";
  else if (lower.endsWith(".png")) ct = "image/png";
  else if (lower.endsWith(".avi")) ct = "video/x-msvideo";
  else if (lower.endsWith(".mp4")) ct = "video/mp4";
  webServer.streamFile(file, ct);
  file.close();
}

/*
* single HTTP handler for /sdcard -> list or download depending on ?file arg
*/
void handle_sd() {
  if (webServer.hasArg("file")) {
    handle_sd_download();
  } else {
    handle_sd_list();
  }
}

/*
* method to capture a frame and save it to the SD card
*/
void captureToSd() {
  if (!sdMounted) {
    Serial.println("captureToSd: SD not mounted");
    return;
  }
  cam.makeFrameBuffer();
  size_t len = cam.getSize();
  uint8_t* buf = cam.getFrameBuffer();
  if (len == 0 || buf == NULL) {
    Serial.println("captureToSd: empty framebuffer");
    return;
  }
  String fname = "/sd/img_" + String(millis()) + ".jpg";
  File file = SD_MMC.open(fname, FILE_WRITE);
  if (!file) {
    Serial.println("captureToSd: failed to open file for writing");
    return;
  }
  size_t written = file.write(buf, len);
  file.close();
  Serial.printf("captureToSd: saved %s (%u bytes)\n", fname.c_str(), written);
}
#endif

/*
* method to setup the esp on boot with all necessary stuff
*/
void setup() {
  Serial.begin(115200);

  // pins
  pinMode(FLASHLIGHT_PIN, OUTPUT);
  pinMode(MOTION_PIN, INPUT);     // declare sensor as input

  // read SPIFFS
  if (!SPIFFS.begin(true)) {
    Serial.println("An Error has occurred while mounting SPIFFS");
    return;
  }

  // get wifiCredentials if existing
  File readWifiCredentials = SPIFFS.open("/wifiCredentials.txt", "r"); 
  if(!readWifiCredentials){
      Serial.println("Failed to open file for reading");
      return;
  }
  char wifiCredentialsFileContent [512] = {'\0'};
  char wifiCredentialsSsid [512] = {'\0'};
  char wifiCredentialsPw [512] = {'\0'};
  uint16_t i = 0;
  while (readWifiCredentials.available()) {
     wifiCredentialsFileContent[i] = readWifiCredentials.read();
     i++;
  }
  readWifiCredentials.close();

  wifiCredentialsFileContent [i] ='\0';
  bool firstWord = true;
  bool secondWord = false;
  int lenFirstWord;
  for (int j = 0; j < i; j++) {
    if (wifiCredentialsFileContent[j] == '\n' && firstWord) {
      firstWord = false;
      secondWord = true;
      lenFirstWord = j + 1;
      continue;
    }
    else if (wifiCredentialsFileContent[j] == '\n' && secondWord) {
      secondWord = false;
      continue;
    }
    if (firstWord) {
      wifiCredentialsSsid[j] = wifiCredentialsFileContent[j];
    } else if (secondWord) {
      wifiCredentialsPw[j - lenFirstWord] = wifiCredentialsFileContent[j];
    }
  }

  Serial.println(wifiCredentialsSsid);
  Serial.println(wifiCredentialsPw);

  // === 配网架构：AP 配置热点与配网页永远开启，STA 仅在后台尝试连接 ===
  // === 连不上（如原 WiFi 消失）就留在可配网状态，永不锁死，无需重烧即可重新配网 ===
  const char *soft_ap_ssid = "ESP32 Camera";
  WiFi.mode(WIFI_AP_STA);
  // 固定信道6、最多4连接：避免 STA 共存时信道被拉来拉去，提升手机发现稳定性
  WiFi.softAP(soft_ap_ssid, NULL, 6, 0, 4);
  Serial.printf("WiFi-SoftAP IP: -> ");
  Serial.println(WiFi.softAPIP());

  // Captive portal：让 AP 客户端（手机）的 DNS 全部解析到 ESP32 自身，
  // 这样手机对 connectivitycheck.gstatic.com 等的探测会落到我们的 WebServer，
  // 再由下方 /generate_204 处理器返回 204，Android 即判定“此热点有网”，
  // 不再因“无互联网”自动断开并跳回路由器。AsyncUDP 自动处理请求，无需在 loop 轮询。
  if (dnsServer.start(53, "*", WiFi.softAPIP())) {
    Serial.println("Captive-portal DNS started (port 53)");
  } else {
    Serial.println("Captive-portal DNS start FAILED");
  }

  // 摄像头初始化（硬件失败不阻塞启动，单独排查排线/模块）
  cam.init();
  gCamInitialized = true;

  // 无论是否存过凭据，都注册配网页 + 视频流 + 控制路由
  webServer.on("/", handle_wifiSetupHtml);
  webServer.on("/style.css", HTTP_GET, handle_wifiSetupCss);
  webServer.on("/jquery.js", HTTP_GET, handle_wifiSetupJQuery);
  webServer.on("/connectWiFi", handle_incomingWifiCredentials);
  webServer.on("/connectStatus", HTTP_GET, handle_connectStatus);
  webServer.on(STREAM_PATH, HTTP_GET, handle_new_streamClient);
#ifdef USE_SD_CARD
  setupSD();
  webServer.on("/sdcard", HTTP_GET, handle_sd);
  // 诊断接口：浏览器直接查看 SD 挂载与挂载阶段写测试结果，无需串口
  webServer.on("/sdtest", HTTP_GET, []() {
    String json = "{\"mounted\":" + String(sdMounted ? "true" : "false") +
                  ",\"writetest\":" + String(sdWriteTestOk ? "true" : "false") + "}";
    webServer.send(200, "application/json", json);
  });
#endif
  webServer.on(RESET_WIFI_PATH, HTTP_GET, resetWiFiCredentials);

  // === 联网探测端点：让 Android/iOS 判定此 AP 有互联网，避免自动跳回路由器 ===
  // Android 默认探测 http://connectivitycheck.gstatic.com/generate_204（路径即 /generate_204），
  // 返回 204 即视为“已联网”，不再触发“无网自动切换”。Host 头被 DNS 强制指向本机，按路径匹配即可。
  webServer.on("/generate_204", HTTP_GET, []() { webServer.send(204, "text/plain", ""); });
  webServer.on("/gen_204", HTTP_GET, []() { webServer.send(204, "text/plain", ""); });
  // iOS/macOS 探测用的 hotspot-detect.html，返回 200 + "Success\n" 表示已联网
  webServer.on("/hotspot-detect.html", HTTP_GET, []() { webServer.send(200, "text/plain", "Success\n"); });
  // Windows 探测 connecttest.txt
  webServer.on("/connecttest.txt", HTTP_GET, []() { webServer.send(200, "text/plain", "Microsoft Connect Test"); });

  webServer.onNotFound(handleNotFound);
  webServer.begin();

  // 启动 WebSocket 服务（用于 App 分辨率/亮度等控制）
  webSocketServer.begin();
  webSocketServer.onEvent(onWebSocketEvent);

  // 若存过凭据：后台尝试 STA 连接，非阻塞；连不上就留在 AP 配网模式
  if (String(wifiCredentialsSsid) != "") {
    Serial.println("WiFi Credentials NOT EMPTY -> 后台尝试 STA 连接（不阻塞）");
    WiFi.setHostname("ESP-Camera");
    WiFi.begin(wifiCredentialsSsid, wifiCredentialsPw);
    gStaConnecting = true;
    gStaConnectStart = millis();
  } else {
    Serial.println("WiFi Credentials EMPTY -> 纯 AP 配网模式");
  }
}

/*
* method to loop the esp after setup
*/
void loop() {
  // handle webServer data
  webServer.handleClient();

  // 配网异步状态机：前端提交的新 WiFi，连接成功则写 SPIFFS 并延后重启进 STA
  if (gPendingConnect) {
    if (WiFi.status() == WL_CONNECTED) {
      File f = SPIFFS.open("/wifiCredentials.txt", "w");
      if (f) { f.print(gWifiName + "\n" + gWifiPw + "\n"); f.close(); }
      gPendingConnect = false;
      gRestartRequested = true;
      Serial.println("新 WiFi 连接成功，准备重启进 STA 模式");
    } else if (millis() - gConnectStart >= 12000) {
      gPendingConnect = false;
      gConnectFailed = true;
      WiFi.disconnect(false);
      Serial.println("新 WiFi 连接失败，留在 AP 配网模式");
    }
  }

  // 开机携带凭据的后台 STA 连接：超时未连上则放弃旧连接（保留 AP+STA 共存，不切纯 AP，否则会关掉 STA 射频，
  // 导致用户在 AP 下提交新 WiFi 时 WiFi.begin 无法发起连接）。AP 信标稳定性由固定信道6 + 限制连接数保证。
  if (gStaConnecting) {
    if (WiFi.status() == WL_CONNECTED) {
      gStaConnecting = false;
      IPAddress ip = WiFi.localIP();
      Serial.print("WiFi connected - ip: ");
      Serial.println(ip);
      Serial.print("Stream Link: http://");
      Serial.print(ip);
      Serial.println(STREAM_PATH);
    } else if (millis() - gStaConnectStart >= 8000) {
      // 8 秒连不上（多半原 WiFi 已消失）：放弃旧 STA 尝试，但保留 AP+STA 模式，等待用户在配网页提交新 WiFi
      gStaConnecting = false;
      WiFi.disconnect(false);
      Serial.println("开机 STA 后台连接超时（可能原 WiFi 不可用），保留 AP 配网模式等待重新配置");
    }
  }

  if (gRestartRequested) {
    delay(1000);
    ESP.restart();
  }

  // handle stream with all clients
  if (wiFiClientsVector.size() > 0) {
    handle_streams();
    checkIfClientsDisconnect();
  }

  // handle webSocket data
  webSocketServer.loop();

  // motion detection logic
  int state = digitalRead(MOTION_PIN);
  if (state == HIGH && !currentMotion) {
    // motion begins
    currentMotion = true;
    Serial.println("MOTION START");

    // send motion webSocket message
    if (webSocketServer.connectedClients() > 0) {
      Serial.println("MOTION SEND TO CLIENTS");
      sendMotionDetectionToClients();
    }

  } else if (state == LOW && currentMotion) {
    // reset motion
    currentMotion = false;
    Serial.println("MOTION STOP");
  }
}
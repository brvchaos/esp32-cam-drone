package com.esp32camera.util;

import static com.esp32camera.util.Constants.WEBSERVER_HTTP;
import static com.esp32camera.util.Constants.WEBSERVER_PORT;

import com.esp32camera.model.EspCamera;
import com.esp32camera.model.SdFile;
import com.google.gson.JsonArray;
import com.google.gson.JsonObject;
import com.google.gson.JsonParser;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.util.ArrayList;
import java.util.List;

/**
 * 与 ESP32-CAM 固件通信，获取 SD 卡文件列表并下载文件。
 * 协议（HTTP，端口 80）：
 *   GET http://<ip>/sdcard            -> JSON {"files":[{"name":"x.jpg","size":123}]}
 *   GET http://<ip>/sdcard?file=<name> -> 文件二进制流
 */
public class SdCardHelper {

    /**
     * 获取 SD 卡文件列表
     */
    public static List<SdFile> fetchFileList(EspCamera espCamera) throws Exception {
        List<SdFile> result = new ArrayList<>();
        String urlStr = WEBSERVER_HTTP + espCamera.getIpAddress() + WEBSERVER_PORT + "/sdcard";

        HttpURLConnection conn = (HttpURLConnection) new URL(urlStr).openConnection();
        conn.setRequestMethod("GET");
        conn.setConnectTimeout(5000);
        conn.setReadTimeout(10000);
        try {
            int code = conn.getResponseCode();
            if (code != 200) {
                throw new Exception("HTTP " + code);
            }
            InputStream in = new BufferedInputStream(conn.getInputStream());
            java.util.Scanner s = new java.util.Scanner(in, "UTF-8").useDelimiter("\\A");
            String body = s.hasNext() ? s.next() : "";
            in.close();

            JsonObject root = new JsonParser().parse(body).getAsJsonObject();
            if (root.has("files")) {
                JsonArray arr = root.getAsJsonArray("files");
                for (int i = 0; i < arr.size(); i++) {
                    JsonObject o = arr.get(i).getAsJsonObject();
                    String name = o.has("name") ? o.get("name").getAsString() : "";
                    long size = o.has("size") ? o.get("size").getAsLong() : 0;
                    if (!name.isEmpty()) {
                        result.add(new SdFile(name, size));
                    }
                }
            }
        } finally {
            conn.disconnect();
        }
        return result;
    }

    /**
     * 下载单个文件到本地目录，返回保存后的 File
     */
    public static File downloadFile(EspCamera espCamera, SdFile sdFile, File destDir) throws Exception {
        if (!destDir.exists()) {
            destDir.mkdirs();
        }
        // 文件名做 URL 编码，避免中文/空格出错
        String encodedName = URLEncoder.encode(sdFile.getName(), "UTF-8").replace("+", "%20");
        String urlStr = WEBSERVER_HTTP + espCamera.getIpAddress() + WEBSERVER_PORT
                + "/sdcard?file=" + encodedName;

        HttpURLConnection conn = (HttpURLConnection) new URL(urlStr).openConnection();
        conn.setRequestMethod("GET");
        conn.setConnectTimeout(5000);
        conn.setReadTimeout(60000);
        try {
            int code = conn.getResponseCode();
            if (code != 200) {
                throw new Exception("HTTP " + code);
            }
            File out = new File(destDir, sdFile.getName());
            InputStream in = new BufferedInputStream(conn.getInputStream());
            OutputStream os = new FileOutputStream(out);
            byte[] buf = new byte[8192];
            int len;
            while ((len = in.read(buf)) != -1) {
                os.write(buf, 0, len);
            }
            in.close();
            os.flush();
            os.close();
            return out;
        } finally {
            conn.disconnect();
        }
    }
}

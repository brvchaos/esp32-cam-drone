package com.dronecam.app;

import android.os.Environment;
import android.util.Base64;
import android.webkit.JavascriptInterface;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;

/**
 * Top-level JavaScript Interface - handles blob file saving from WebView.
 * Extracted from MainActivity to avoid d8 8.2.2 EnclosingMethod attribute bug.
 *
 * Injected into WebView as "AndroidApp" object. JavaScript calls AndroidApp.saveFile()
 * to save blob data (photos/videos) to the phone's Downloads/DroneCam/ directory.
 *
 * Also handles connection status callbacks (online/offline) for reconnect logic.
 */
public class WebAppInterface {

    private final MainActivity activity;

    public WebAppInterface(MainActivity activity) {
        this.activity = activity;
    }

    @JavascriptInterface
    public void saveFile(String base64Data, String filename, String mimeType) {
        // Compute final filename before lambda (lambda requires effectively final vars)
        final String finalFilename;
        if (filename == null || filename.isEmpty()) {
            finalFilename = "dronecam_" + System.currentTimeMillis();
        } else if (mimeType != null && mimeType.contains("image") && !filename.endsWith(".jpg") && !filename.endsWith(".png")) {
            finalFilename = filename + ".jpg";
        } else if (mimeType != null && mimeType.contains("video") && !filename.endsWith(".webm") && !filename.endsWith(".mp4")) {
            finalFilename = filename + ".webm";
        } else {
            finalFilename = filename;
        }

        // Use lambda (invokedynamic) - does NOT create a separate .class file,
        // avoiding d8 8.2.2 EnclosingMethod bug that affects anonymous inner classes
        activity.runOnUiThread(() -> {
            try {
                byte[] data = Base64.decode(base64Data, Base64.DEFAULT);

                // Save to Downloads/DroneCam/
                File dir = new File(Environment.getExternalStoragePublicDirectory(
                        Environment.DIRECTORY_DOWNLOADS), "DroneCam");
                if (!dir.exists()) dir.mkdirs();

                File file = new File(dir, finalFilename);
                FileOutputStream fos = new FileOutputStream(file);
                fos.write(data);
                fos.close();

                // Notify media scanner so file appears in gallery
                android.media.MediaScannerConnection.scanFile(activity,
                        new String[]{file.getAbsolutePath()},
                        new String[]{mimeType},
                        null);

                Toast.makeText(activity, "已保存: Download/DroneCam/" + finalFilename,
                        Toast.LENGTH_LONG).show();
            } catch (Exception e) {
                Toast.makeText(activity, "保存失败: " + e.getMessage(),
                        Toast.LENGTH_SHORT).show();
            }
        });
    }

    @JavascriptInterface
    public void online() {
        activity.runOnUiThread(() -> activity.onCameraOnline());
    }

    @JavascriptInterface
    public void offline() {
        activity.runOnUiThread(() -> activity.onCameraOffline());
    }
}

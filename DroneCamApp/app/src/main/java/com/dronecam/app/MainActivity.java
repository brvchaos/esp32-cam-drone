package com.dronecam.app;

import android.app.Activity;
import android.app.DownloadManager;
import android.content.Context;
import android.content.SharedPreferences;
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.util.Base64;
import android.view.View;
import android.webkit.URLUtil;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.widget.Button;
import android.widget.EditText;
import android.widget.TextView;
import android.widget.Toast;

/**
 * Main Activity for DroneCam App.
 * Displays ESP32-CAM web interface in a WebView with Basic Auth support
 * and file saving (photos/videos) to phone's Downloads/DroneCam/ directory.
 *
 * NOTE: All helper classes (CamWebViewClient, CamWebChromeClient, CamDownloadListener,
 * WebAppInterface) are top-level classes in the same package to avoid d8 8.2.2
 * EnclosingMethod attribute bug that crashes on inner class .class files.
 *
 * Lambdas (invokedynamic) are safe - they do NOT create separate .class files.
 */
public class MainActivity extends Activity {

    WebView webView;
    View loadingOverlay;
    View settingsPanel;
    private EditText etIp, etPort, etUser, etPass;
    TextView tvStatus;
    private SharedPreferences prefs;
    private Handler reconnectHandler;
    private Runnable reconnectRunnable;
    private WifiManager.WifiLock wifiLock;
    boolean pageLoadFailed = false;  // package-private for CamWebViewClient access

    String camIp = "192.168.4.1";
    String camPort = "9880";
    String camUser = "admin";
    String camPass = "1316511l";

    // JS injected to intercept blob downloads and route through Android
    static final String DOWNLOAD_INTERCEPT_JS =
        "(function(){" +
        "  var origClick=HTMLAnchorElement.prototype.click;" +
        "  HTMLAnchorElement.prototype.click=function(){" +
        "    if(this.download&&this.href&&this.href.indexOf('blob:')===0){" +
        "      var filename=this.download||('dronecam_'+Date.now());" +
        "      var self=this;" +
        "      fetch(this.href).then(function(r){return r.blob();}).then(function(blob){" +
        "        var reader=new FileReader();" +
        "        reader.onloadend=function(){" +
        "          var b64=reader.result.split(',')[1];" +
        "          AndroidApp.saveFile(b64,filename,blob.type);" +
        "        };" +
        "        reader.readAsDataURL(blob);" +
        "      });" +
        "      return;" +
        "    }" +
        "    origClick.call(this);" +
        "  };" +
        "  console.log('DroneCam download interceptor ready');" +
        "})();";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);

        prefs = getSharedPreferences("DroneCam", MODE_PRIVATE);
        camIp = prefs.getString("ip", "192.168.4.1");
        camPort = prefs.getString("port", "9880");
        camUser = prefs.getString("user", "admin");
        camPass = prefs.getString("pass", "1316511l");

        webView = findViewById(R.id.webView);
        loadingOverlay = findViewById(R.id.loadingOverlay);
        settingsPanel = findViewById(R.id.settingsPanel);
        etIp = findViewById(R.id.etIp);
        etPort = findViewById(R.id.etPort);
        etUser = findViewById(R.id.etUser);
        etPass = findViewById(R.id.etPass);
        tvStatus = findViewById(R.id.tvStatus);
        Button btnSettings = findViewById(R.id.btnSettings);
        Button btnRefresh = findViewById(R.id.btnRefresh);
        Button btnSaveSettings = findViewById(R.id.btnSaveSettings);

        setupWebView();

        btnSettings.setOnClickListener(v -> {
            if (settingsPanel.getVisibility() == View.GONE) {
                etIp.setText(camIp);
                etPort.setText(camPort);
                etUser.setText(camUser);
                etPass.setText(camPass);
                settingsPanel.setVisibility(View.VISIBLE);
            } else {
                settingsPanel.setVisibility(View.GONE);
            }
        });

        btnRefresh.setOnClickListener(v -> webView.reload());

        btnSaveSettings.setOnClickListener(v -> {
            camIp = etIp.getText().toString().trim();
            camPort = etPort.getText().toString().trim();
            camUser = etUser.getText().toString().trim();
            camPass = etPass.getText().toString().trim();

            prefs.edit()
                    .putString("ip", camIp)
                    .putString("port", camPort)
                    .putString("user", camUser)
                    .putString("pass", camPass)
                    .apply();

            settingsPanel.setVisibility(View.GONE);
            loadCameraPage();
        });

        loadCameraPage();

        // Acquire WiFi lock to prevent system from disconnecting WiFi in background
        WifiManager wifiManager = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
        if (wifiManager != null) {
            wifiLock = wifiManager.createWifiLock(WifiManager.WIFI_MODE_FULL_HIGH_PERF, "DroneCam::WifiLock");
        }

        reconnectHandler = new Handler(Looper.getMainLooper());
        // Reconnect check disabled - was too aggressive, caused recording to be
        // interrupted by page reloads when ESP32 was busy and AJAX timed out.
        // Connection is now only checked on onResume() when returning from background.
    }

    private void setupWebView() {
        WebSettings settings = webView.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setMediaPlaybackRequiresUserGesture(false);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_ALWAYS_ALLOW);
        settings.setCacheMode(WebSettings.LOAD_NO_CACHE);
        settings.setAllowFileAccess(true);
        settings.setSupportZoom(false);
        settings.setLoadWithOverviewMode(true);
        settings.setUseWideViewPort(true);

        // Add JavaScript interface for file saving (top-level class, no inner class)
        webView.addJavascriptInterface(new WebAppInterface(this), "AndroidApp");

        // Use top-level classes (avoids d8 8.2.2 EnclosingMethod bug)
        webView.setWebViewClient(new CamWebViewClient(this));
        webView.setWebChromeClient(new CamWebChromeClient(this));
        webView.setDownloadListener(new CamDownloadListener(this));
    }

    void loadCameraPage() {  // package-private for CamWebViewClient access
        String url = "http://" + camIp + ":" + camPort + "/";
        loadingOverlay.setVisibility(View.VISIBLE);
        tvStatus.setText("连接 " + camIp + ":" + camPort + "...");
        webView.loadUrl(url);
    }

    // Download HTTP URL file (for non-blob downloads) - package-private for CamDownloadListener
    void downloadHttpFile(String url, String contentDisposition, String mimetype) {
        try {
            DownloadManager.Request request = new DownloadManager.Request(Uri.parse(url));

            String auth = Base64.encodeToString(
                    (camUser + ":" + camPass).getBytes(), Base64.NO_WRAP);
            request.addRequestHeader("Authorization", "Basic " + auth);

            String fileName = URLUtil.guessFileName(url, contentDisposition, mimetype);
            if (fileName == null || fileName.isEmpty()) {
                fileName = "dronecam_" + System.currentTimeMillis();
                if (mimetype != null && mimetype.contains("image")) fileName += ".jpg";
                else if (mimetype != null && mimetype.contains("video")) fileName += ".webm";
            }

            request.setTitle(fileName);
            request.setDescription("DroneCam");
            request.allowScanningByMediaScanner();
            request.setNotificationVisibility(
                    DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED);
            request.setDestinationInExternalPublicDir(
                    Environment.DIRECTORY_DOWNLOADS, "DroneCam/" + fileName);

            DownloadManager dm = (DownloadManager) getSystemService(Context.DOWNLOAD_SERVICE);
            dm.enqueue(request);

            Toast.makeText(this, "保存到: Download/DroneCam/" + fileName, Toast.LENGTH_LONG).show();
        } catch (Exception e) {
            Toast.makeText(this, "下载失败: " + e.getMessage(), Toast.LENGTH_SHORT).show();
        }
    }

    // Called from WebAppInterface.online() - camera is reachable
    void onCameraOnline() {
        tvStatus.setText(camIp + ":" + camPort);
        pageLoadFailed = false;
    }

    // Called from WebAppInterface.offline() - camera is not reachable
    // NOTE: Do NOT reload the page here - this would kill any active recording.
    // Page reload only happens on onResume() when returning from background.
    void onCameraOffline() {
        tvStatus.setText("连接断开");
        pageLoadFailed = true;
    }

    @Override
    protected void onResume() {
        super.onResume();
        // Acquire WiFi lock to keep WiFi alive
        if (wifiLock != null && !wifiLock.isHeld()) {
            wifiLock.acquire();
        }
        if (webView != null) {
            webView.onResume();
            // If previous page load failed, force reload the camera page
            if (pageLoadFailed) {
                pageLoadFailed = false;
                loadCameraPage();
                return;
            }
            // Resume streaming if it was active
            webView.evaluateJavascript(
                "if(typeof streaming!=='undefined'&&streaming){" +
                "  document.getElementById('stream').src='/stream?t='+Date.now();" +
                "}", null);
        }
    }

    @Override
    protected void onPause() {
        // Keep WiFi lock - don't release (released in onDestroy)
        super.onPause();
    }

    @Override
    public void onBackPressed() {
        if (settingsPanel.getVisibility() == View.VISIBLE) {
            settingsPanel.setVisibility(View.GONE);
        } else if (webView.canGoBack()) {
            webView.goBack();
        } else {
            super.onBackPressed();
        }
    }

    @Override
    protected void onDestroy() {
        // Release WiFi lock
        if (wifiLock != null && wifiLock.isHeld()) {
            wifiLock.release();
        }
        if (reconnectHandler != null && reconnectRunnable != null) {
            reconnectHandler.removeCallbacks(reconnectRunnable);
        }
        if (webView != null) {
            webView.stopLoading();
            webView.destroy();
        }
        super.onDestroy();
    }
}

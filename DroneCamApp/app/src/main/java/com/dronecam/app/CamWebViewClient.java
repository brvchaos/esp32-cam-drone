package com.dronecam.app;

import android.webkit.HttpAuthHandler;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Toast;

/**
 * Top-level WebViewClient - handles HTTP Basic Auth, page loading, and error display.
 * Extracted from MainActivity to avoid d8 8.2.2 EnclosingMethod attribute bug.
 */
public class CamWebViewClient extends WebViewClient {

    private final MainActivity activity;

    public CamWebViewClient(MainActivity activity) {
        this.activity = activity;
    }

    @Override
    public void onReceivedHttpAuthRequest(WebView view, HttpAuthHandler handler, String host, String realm) {
        handler.proceed(activity.camUser, activity.camPass);
    }

    @Override
    public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
        return false;
    }

    @Override
    public void onPageFinished(WebView view, String url) {
        activity.loadingOverlay.setVisibility(android.view.View.GONE);
        activity.tvStatus.setText(activity.camIp + ":" + activity.camPort);
        activity.pageLoadFailed = false;
        view.evaluateJavascript(MainActivity.DOWNLOAD_INTERCEPT_JS, null);
    }

    @Override
    public void onReceivedError(WebView view, WebResourceRequest request, android.webkit.WebResourceError error) {
        // Only handle main page errors (not resource loading errors like images/stream)
        // Do NOT auto-retry - that would kill any active recording.
        // User can manually refresh, or page will reload on resume from background.
        if (request.isForMainFrame()) {
            activity.pageLoadFailed = true;
            activity.loadingOverlay.setVisibility(android.view.View.GONE);
            activity.tvStatus.setText("连接失败，请点刷新重试");
        }
    }
}

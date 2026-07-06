package com.dronecam.app;

import android.webkit.WebChromeClient;
import android.webkit.WebView;

/**
 * Top-level WebChromeClient - handles loading progress display.
 * Extracted from MainActivity to avoid d8 8.2.2 EnclosingMethod attribute bug.
 */
public class CamWebChromeClient extends WebChromeClient {

    private final MainActivity activity;

    public CamWebChromeClient(MainActivity activity) {
        this.activity = activity;
    }

    @Override
    public void onProgressChanged(WebView view, int newProgress) {
        if (newProgress < 100) {
            activity.loadingOverlay.setVisibility(android.view.View.VISIBLE);
        } else {
            activity.loadingOverlay.setVisibility(android.view.View.GONE);
        }
    }
}

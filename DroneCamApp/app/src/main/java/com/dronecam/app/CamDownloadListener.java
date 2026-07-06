package com.dronecam.app;

import android.webkit.DownloadListener;

/**
 * Top-level DownloadListener - handles non-blob HTTP file downloads.
 * Extracted from MainActivity to avoid d8 8.2.2 EnclosingMethod attribute bug.
 */
public class CamDownloadListener implements DownloadListener {

    private final MainActivity activity;

    public CamDownloadListener(MainActivity activity) {
        this.activity = activity;
    }

    @Override
    public void onDownloadStart(String url, String userAgent, String contentDisposition, String mimetype, long contentLength) {
        if (url.startsWith("blob:")) {
            return;
        }
        activity.downloadHttpFile(url, contentDisposition, mimetype);
    }
}

package com.esp32camera.model;

import static com.esp32camera.util.Constants.CAM_CONTROLS_PATH;
import static com.esp32camera.util.Constants.FLASHLIGHT_PATH;
import static com.esp32camera.util.Constants.STREAM_PATH;
import static com.esp32camera.util.Constants.WEBSERVER_HTTP;
import static com.esp32camera.util.Constants.WEBSERVER_PORT;

import android.annotation.SuppressLint;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.os.AsyncTask;
import android.os.Handler;
import android.os.Looper;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.animation.AlphaAnimation;
import android.view.animation.Animation;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;
import android.widget.ToggleButton;

import androidx.cardview.widget.CardView;
import androidx.constraintlayout.widget.ConstraintLayout;

import com.esp32camera.MainPresenter;
import com.esp32camera.R;
import com.esp32camera.util.BitmapToVideoEncoder;
import com.esp32camera.util.CreateFile;
import com.esp32camera.util.TimestampOverlay;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

// webView zoom with different camera framesizes - https://stackoverflow.com/questions/10395292/android-webview-scaling-image-to-fit-the-screen
// create picture/bitmap - https://stackoverflow.com/questions/20942623/which-can-replace-capturepicture-function/20963109#20963109
// save picture/bitmap - https://stackoverflow.com/questions/649154/save-bitmap-to-location

public class CameraCard {
    private final View view;
    private final ImageView iv_recording_circle;
    private final ImageView iv_capture_white;
    private MainPresenter mainPresenter;
    private EspCamera espCamera;
    private WebView webViewStream;
    private ImageButton button_camSettings;
    private ToggleButton button_flashlight;
    private ToggleButton button_recordVideo;
    private final ImageButton button_recordPicture;
    private TextView tv_camera_name;
    private ConstraintLayout streamLayout;
    private LinearLayout errorLayout;
    private Button errorReloadButton;
    private CardView cardView;
    private LinearLayout loadingLayout;
        private final LinearLayout ll_actionButtonCam;

        private TextView tv_stream_timestamp;
        private final Handler streamTimeHandler = new Handler(Looper.getMainLooper());
        private final Runnable streamTimeRunnable = new Runnable() {
            @Override
            public void run() {
                if (tv_stream_timestamp != null) {
                    tv_stream_timestamp.setText(TimestampOverlay.formatNow());
                }
                streamTimeHandler.postDelayed(this, 1000);
            }
        };

        private boolean record = false;

        // 物体检测相关
        private DetectionOverlay detectionOverlay;
        private ImageButton button_detect;
        private ObjectDetector objectDetector;
        private boolean detecting = false;
        private Handler detectHandler;
        private Runnable detectRunnable;

        // 区域入侵/越界相关
        private ZoneManager zoneManager = new ZoneManager();
        private ImageButton button_zone;
        private boolean zoneEditMode = false;

    public CameraCard(MainPresenter mainPresenter, EspCamera espCamera) {
        this.view = LayoutInflater.from(mainPresenter.getActivity()).inflate(R.layout.raw_camera_card_home, null);
        this.mainPresenter = mainPresenter;
        this.espCamera = espCamera;

        cardView = view.findViewById(R.id.cardView);
        webViewStream = view.findViewById(R.id.webViewStream);
        button_camSettings = view.findViewById(R.id.button_camSettings);
        button_flashlight = view.findViewById(R.id.button_flashlight);
        button_flashlight.setChecked(espCamera.flashlightState == 1);

        button_recordVideo = view.findViewById(R.id.button_recordVideo);
        button_recordVideo.setChecked(false);

        button_recordPicture = view.findViewById(R.id.button_recordPicture);

        tv_camera_name = view.findViewById(R.id.tv_camera_name);
        tv_camera_name.setText(espCamera.getName());

        streamLayout = view.findViewById(R.id.streamLayout);
        errorLayout = view.findViewById(R.id.errorLayout);
        errorReloadButton = view.findViewById(R.id.errorReloadButton);

        loadingLayout = view.findViewById(R.id.loadingLayout);
        errorReloadButton = view.findViewById(R.id.errorReloadButton);

        ll_actionButtonCam = view.findViewById(R.id.ll_actionButtonCam);

        iv_recording_circle = view.findViewById(R.id.iv_recording_circle);
        iv_recording_circle.setVisibility(View.GONE);

        iv_capture_white = view.findViewById(R.id.iv_capture_white);

        detectionOverlay = view.findViewById(R.id.detectionOverlay);
        button_detect = view.findViewById(R.id.button_detect);
        button_zone = view.findViewById(R.id.button_zone);
        detectionOverlay.setVisibility(View.GONE);

        // WebView 触摸监听：仅在"划定区域"编辑模式下拦截，收集归一化顶点
        webViewStream.setOnTouchListener((v, event) -> {
            if (!zoneEditMode) return false; // 非编辑模式，交还 WebView 正常处理
            if (event.getAction() == MotionEvent.ACTION_DOWN) {
                int vw = webViewStream.getWidth();
                int vh = webViewStream.getHeight();
                if (vw > 0 && vh > 0) {
                    float nx = event.getX() / vw;
                    float ny = event.getY() / vh;
                    zoneManager.addPoint(nx, ny);
                    detectionOverlay.setZone(zoneManager.getPoints());
                    Toast.makeText(mainPresenter.getActivity(),
                            "已添加顶点 " + zoneManager.getPoints().size() + "（至少 3 个）",
                            Toast.LENGTH_SHORT).show();
                }
                return true; // 消费事件，避免触发 WebView 滚动
            }
            return true;
        });

        button_flashlight.setEnabled(false);

        setupOnListener();

        // create WebView and connect to WebServer
        setupCameraStreamWebView();

        // 实时流时间戳：每秒刷新一次（加载完成前先隐藏，由 onPageFinished 显示）
        tv_stream_timestamp = view.findViewById(R.id.tv_stream_timestamp);
        streamTimeHandler.post(streamTimeRunnable);
    }

    private void setupOnListener() {
        button_camSettings.setOnClickListener(v -> {
            try {
                // navigate to SettingsFragment
                mainPresenter.navigateToCamSettingsFragment(espCamera);
            } catch (Exception e) {
                android.widget.Toast.makeText(mainPresenter.getActivity(),
                        "打开设置失败：" + e.getClass().getSimpleName() + " " + (e.getMessage() != null ? e.getMessage() : ""),
                        android.widget.Toast.LENGTH_LONG).show();
            }
        });

        button_flashlight.setOnClickListener(v -> {
            // toggle flashlight with webSocketAction
            if (button_flashlight.isChecked()) {
                // make off
                mainPresenter.sendWebSocketMessage(espCamera, CAM_CONTROLS_PATH + FLASHLIGHT_PATH + 1);
            } else {
                // make on
                mainPresenter.sendWebSocketMessage(espCamera, CAM_CONTROLS_PATH + FLASHLIGHT_PATH + 0);
            }
        });

        button_recordVideo.setOnClickListener(v -> {
            // toggle recordVideo
            if (record) {
                iv_recording_circle.setVisibility(View.GONE);
                iv_recording_circle.setAnimation(null);
                // stop recording
                record = false;
            } else {
                iv_recording_circle.setVisibility(View.VISIBLE);
                // set pulsing animation for record circle
                Animation anim = new AlphaAnimation(0.3f, 1.0f);
                anim.setDuration(800);
                anim.setRepeatMode(Animation.REVERSE);
                anim.setRepeatCount(Animation.INFINITE);
                iv_recording_circle.startAnimation(anim);

                // start recording
                record = true;
                new BackgroundVideo().execute();
            }
        });
        button_recordPicture.setOnClickListener(v -> {
            // make picture
            Animation anim = new AlphaAnimation(0.8f, 0.0f);
            anim.setDuration(500);
            anim.setAnimationListener(new Animation.AnimationListener() {
                @Override
                public void onAnimationStart(Animation animation) {

                }

                @Override
                public void onAnimationEnd(Animation animation) {
                    iv_capture_white.setAnimation(null);
                }

                @Override
                public void onAnimationRepeat(Animation animation) {

                }
            });
            iv_capture_white.startAnimation(anim);

            // start picture capture
            new BackgroundPng().execute();
        });

        button_detect.setOnClickListener(v -> {
            if (!detecting) {
                startDetection();
            } else {
                stopDetection();
            }
        });

        // 区域入侵/越界：点击进入"划定"模式，再点一次完成并启动监控；长按清除区域
        button_zone.setOnClickListener(v -> {
            if (zoneEditMode) {
                // 完成划定
                zoneEditMode = false;
                button_zone.setSelected(false);
                if (zoneManager.hasEnoughPoints()) {
                    zoneManager.finalizeZone();
                    detectionOverlay.setZone(zoneManager.getPoints());
                    if (!detecting) startDetection(); // 监控依赖检测循环
                    Toast.makeText(mainPresenter.getActivity(),
                            "区域已设定，开始监控（" + zoneManager.getPoints().size() + " 顶点）",
                            Toast.LENGTH_LONG).show();
                } else {
                    zoneManager.clear();
                    detectionOverlay.setZone(null);
                    Toast.makeText(mainPresenter.getActivity(),
                            "顶点不足 3 个，已取消", Toast.LENGTH_SHORT).show();
                }
            } else {
                // 进入划定模式
                zoneEditMode = true;
                button_zone.setSelected(true);
                zoneManager.clear();
                detectionOverlay.setVisibility(View.VISIBLE);
                detectionOverlay.setZone(new ArrayList<>()); // 实时显示正在画的点
                Toast.makeText(mainPresenter.getActivity(),
                        "点击画面添加区域顶点，再次点击本按钮完成", Toast.LENGTH_LONG).show();
            }
        });

        button_zone.setOnLongClickListener(v -> {
            zoneEditMode = false;
            button_zone.setSelected(false);
            zoneManager.clear();
            detectionOverlay.setZone(null);
            detectionOverlay.setZoneStatus(0, 0, null);
            Toast.makeText(mainPresenter.getActivity(), "区域已清除", Toast.LENGTH_SHORT).show();
            return true;
        });
    }

    private void startDetection() {
        try {
            if (objectDetector == null) {
                objectDetector = new ObjectDetector(mainPresenter.getActivity());
            }
            detecting = true;
            button_detect.setSelected(true);
            detectionOverlay.setVisibility(View.VISIBLE);
            detectionOverlay.clear();
            // 若区域已激活，重新把多边形设回 overlay（停止检测会清掉它）
            if (zoneManager.isActive()) {
                detectionOverlay.setZone(zoneManager.getPoints());
            }
            detectHandler = new Handler(Looper.getMainLooper());
            detectRunnable = new Runnable() {
                @Override
                public void run() {
                    if (!detecting) return;
                    new DetectTask().execute();
                    detectHandler.postDelayed(this, 250);
                }
            };
            detectHandler.post(detectRunnable);
        } catch (Exception e) {
            detecting = false;
            android.widget.Toast.makeText(mainPresenter.getActivity(),
                    "检测模型加载失败：" + (e.getMessage() != null ? e.getMessage() : e.getClass().getSimpleName()),
                    android.widget.Toast.LENGTH_LONG).show();
        }
    }

    private void stopDetection() {
        detecting = false;
        button_detect.setSelected(false);
        if (detectHandler != null && detectRunnable != null) {
            detectHandler.removeCallbacks(detectRunnable);
        }
        if (detectionOverlay != null) {
            detectionOverlay.setVisibility(View.GONE);
            detectionOverlay.clear();
        }
    }

    class DetectTask extends AsyncTask<Void, Void, List<ObjectDetector.DetectionResult>> {
        @Override
        protected List<ObjectDetector.DetectionResult> doInBackground(Void... params) {
            if (webViewStream == null || webViewStream.getWidth() == 0 || objectDetector == null) {
                return null;
            }
            Bitmap bitmap = Bitmap.createBitmap(webViewStream.getWidth(), webViewStream.getHeight(), Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(bitmap);
            webViewStream.draw(canvas);
            return objectDetector.detect(bitmap);
        }

        @Override
        protected void onPostExecute(List<ObjectDetector.DetectionResult> results) {
            if (results != null && detecting && detectionOverlay != null) {
                detectionOverlay.setResults(results);
                if (zoneManager.isActive()) {
                    ZoneManager.ZoneEvent ev = zoneManager.update(results, System.currentTimeMillis());
                    detectionOverlay.setZoneStatus(ev.insideCount, ev.dwellMs, ev.statusText);
                    if (ev.entered) {
                        Toast.makeText(mainPresenter.getActivity(), "⚠ 区域入侵：目标进入", Toast.LENGTH_SHORT).show();
                    } else if (ev.left) {
                        Toast.makeText(mainPresenter.getActivity(), "目标离开区域", Toast.LENGTH_SHORT).show();
                    } else if (ev.dwelling) {
                        Toast.makeText(mainPresenter.getActivity(), "⚠ 区域滞留告警", Toast.LENGTH_SHORT).show();
                    }
                }
            }
        }
    }

    /**
     * AsyncTask class to record a single picture from webView to file in DCIM
     */
    class BackgroundPng extends AsyncTask<Void, Void, Bitmap> {
        // gets webView bitmap in background thread
        @Override
        protected Bitmap doInBackground(Void... params) {
            Bitmap bitmap = Bitmap.createBitmap(webViewStream.getWidth(), webViewStream.getHeight(), Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(bitmap);
            webViewStream.draw(canvas);
            return bitmap;
        }

        // saves bitmap after backgroundThread is finished
        @SuppressLint("WrongThread")
        @Override
        protected void onPostExecute(Bitmap result) {
            String jpegFilePath = CreateFile.createJpegFile().getAbsolutePath();

            try {
                // 叠加日期时间水印
                TimestampOverlay.draw(result);
                FileOutputStream fOut = new FileOutputStream(jpegFilePath);
                result.compress(Bitmap.CompressFormat.PNG, 100, fOut);
                fOut.flush(); // Not really required
                fOut.close(); // do not forget to close the stream
                Toast.makeText(mainPresenter.getActivity(), "Made a picture!", Toast.LENGTH_SHORT).show();
            } catch (IOException e) {
                e.printStackTrace();
            }
        }
    }

    /**
     * AsyncTask class to record a video picture from webView to file in DCIM
     */
    class BackgroundVideo extends AsyncTask<Void, Void, List<Bitmap>> {
        // gets webView bitmaps in background thread while record
        @Override
        protected List<Bitmap> doInBackground(Void... params) {
            List<Bitmap> bitmapList = new ArrayList<>();
            while (record) {
                Bitmap bitmap = Bitmap.createBitmap(webViewStream.getWidth(), webViewStream.getHeight(), Bitmap.Config.ARGB_8888);
                Canvas canvas = new Canvas(bitmap);
                webViewStream.draw(canvas);

                // 进阶版：若正在检测，把识别框（含类别名与置信度）也画进录制帧
                if (detecting && detectionOverlay != null) {
                    detectionOverlay.draw(canvas);
                }

                // 逐帧叠加当前日期时间水印（每秒刷新）
                TimestampOverlay.draw(bitmap);
                bitmapList.add(bitmap);
            }
            // when stopped recording
            mainPresenter.getActivity().runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    Toast.makeText(mainPresenter.getActivity(), "Recorded it! Please wait for saving File!", Toast.LENGTH_LONG).show();
                }
            });
            return bitmapList;
        }

        // create video from bitmapList with BitmapToVideoEncoder after backgroundThread is finished
        @SuppressLint("WrongThread")
        @Override
        protected void onPostExecute(List<Bitmap> result) {
            File mp4File = CreateFile.createMp4File();

            BitmapToVideoEncoder bitmapToVideoEncoder = new BitmapToVideoEncoder(new BitmapToVideoEncoder.IBitmapToVideoEncoderCallback() {
                @Override
                public void onEncodingComplete(File outputFile) {
                    mainPresenter.getActivity().runOnUiThread(new Runnable() {
                        @Override
                        public void run() {
                            Toast.makeText(mainPresenter.getActivity(), "Saved the video!", Toast.LENGTH_LONG).show();
                        }
                    });
                }
            });

            bitmapToVideoEncoder.startEncoding(webViewStream.getWidth(), webViewStream.getHeight(), mp4File);
            for (Bitmap bitmap : result) {
                bitmapToVideoEncoder.queueFrame(bitmap);
            }
            bitmapToVideoEncoder.stopEncoding();

        }

    }

    public void setCameraName(String newName) {
        tv_camera_name.setText(newName);
    }

    public void setCameraFlashlight(int flashlightState) {
        button_flashlight.setChecked(flashlightState == 1);
    }

    /**
     * method to setup the webView with camera stream
     * complex because opportunity to reload the webView on Connection error with custom error Label
     */
    private void setupCameraStreamWebView() {
        loadingLayout.setVisibility(View.VISIBLE);

        webViewStream.getSettings().setLoadWithOverviewMode(true); // loads the WebView completely zoomed out
        webViewStream.getSettings().setUseWideViewPort(true); // it scales the webpage as defined in the html

        webViewStream.setWebViewClient(new WebViewClient() {
            @Override
            public void onPageStarted(WebView view, String url, Bitmap favicon) {
                super.onPageStarted(view, url, favicon);
                // when page is loading
                // hide errorLayout
                streamLayout.setVisibility(View.VISIBLE);
                ll_actionButtonCam.setVisibility(View.GONE);
                errorLayout.setVisibility(View.GONE);
            }

            @Override
            public void onPageFinished(WebView view, String url) {
                // when page is loaded
                loadingLayout.setVisibility(View.GONE);
                if (tv_stream_timestamp != null) {
                    tv_stream_timestamp.setText(TimestampOverlay.formatNow());
                    tv_stream_timestamp.setVisibility(View.VISIBLE);
                }
            }

            @Override
            public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
                super.onReceivedError(view, request, error);
                // when page could not load -> error
                // show errorLayout
                streamLayout.setVisibility(View.GONE);
                ll_actionButtonCam.setVisibility(View.GONE);
                errorLayout.setVisibility(View.VISIBLE);
                if (tv_stream_timestamp != null) {
                    tv_stream_timestamp.setVisibility(View.GONE);
                }
            }
        });

        // webChromeClient to get the progressChange
        // to make stream and actions visible when page is fully loaded
        webViewStream.setWebChromeClient(new WebChromeClient() {
            @Override
            public void onProgressChanged(WebView view, int newProgress) {
                super.onProgressChanged(view, newProgress);
                if (newProgress == 100) {
                    streamLayout.setVisibility(View.VISIBLE);
                    ll_actionButtonCam.setVisibility(View.VISIBLE);
                }
            }
        });

        // button to reload the webView and show loadingLayout
        errorReloadButton.setOnClickListener(v -> {
            loadingLayout.setVisibility(View.VISIBLE);

            webViewStream.reload();
        });

        // webViewStream url
        String html = "<html><body><img src=\"" + WEBSERVER_HTTP + espCamera.getIpAddress() + WEBSERVER_PORT + STREAM_PATH + "\" width=\"100%\" height=\"100%\"\"/></body></html>";
        // load webViewContent
        webViewStream.loadData(html, "text/html", null);
    }

    public View getView() {
        return view;
    }

    /**
     * method to enable flashlight when webSocket is available
     */
    public void onWebSocketConnectionOpened() {
        mainPresenter.getActivity().runOnUiThread(() -> {
            button_flashlight.setEnabled(true);
        });
    }

    /**
     * This method will be called when webSocketConnection get lost / is closed
     * ErrorLayout will be shown if it isn't already there, because in most cases the stream is also killed
     */
    public void onWebSocketConnectionClosed() {
        mainPresenter.getActivity().runOnUiThread(() -> {
            button_flashlight.setEnabled(false);

            if (errorLayout.getVisibility() != View.VISIBLE) {
                // show error layout
                errorLayout.setVisibility(View.VISIBLE);
                ll_actionButtonCam.setVisibility(View.GONE);
            }
        });
    }

    public void stop() {
        // 停止检测循环
        stopDetection();
        if (objectDetector != null) {
            objectDetector.close();
            objectDetector = null;
        }
        // 停止时间戳刷新
        streamTimeHandler.removeCallbacks(streamTimeRunnable);
        // kill webView
        webViewStream.destroy();
    }
}

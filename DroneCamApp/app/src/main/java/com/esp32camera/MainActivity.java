package com.esp32camera;

import android.Manifest;
import android.content.Intent;
import android.os.Bundle;
import android.os.Debug;
import android.os.Looper;
import android.os.StrictMode;
import android.view.View;
import android.app.AlertDialog;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

import androidx.appcompat.app.AppCompatActivity;
import androidx.core.app.ActivityCompat;
import androidx.fragment.app.FragmentTransaction;

import com.esp32camera.camSettings.CamSettingsFragment;
import com.esp32camera.camSettings.CamSettingsPresenter;
import com.esp32camera.home.HomeFragment;
import com.esp32camera.home.HomePresenter;
import com.esp32camera.home.gallery.GalleryFragment;
import com.esp32camera.home.gallery.GalleryPresenter;
import com.esp32camera.home.gallery.viewPager.GalleryViewPagerFragment;
import com.esp32camera.home.gallery.viewPager.GalleryViewPagerPresenter;
import com.esp32camera.home.notification.NotificationFragment;
import com.esp32camera.home.notification.NotificationPresenter;
import com.esp32camera.home.sdcard.SdCardFragment;
import com.esp32camera.home.sdcard.SdCardPresenter;
import com.esp32camera.model.EspCamera;
import com.esp32camera.util.NotificationHandler;
import com.google.android.material.bottomnavigation.BottomNavigationView;

import java.util.List;

// bottom navigation view - https://www.youtube.com/watch?v=UETiPd3zR2E&list=PL3m9bHmTF9ihvR-VcvAGSaAxjhZC_PZpP
// animation between fragments - https://gist.github.com/codinginflow/a2b08fb50b0971923176a4e0c062971a && https://developer.android.com/guide/fragments/animate

public class MainActivity extends AppCompatActivity implements MainContract.View {

    private BottomNavigationView bottomNavigationView_home;

    private MainPresenter mainPresenter;
    private HomePresenter homePresenter;
    private GalleryPresenter galleryPresenter;
    private GalleryViewPagerPresenter galleryViewPagerPresenter;
    private NotificationPresenter notificationPresenter;
    private CamSettingsPresenter camSettingsPresenter;
    private SdCardPresenter sdCardPresenter;

    private HomeFragment homeFragment;
    private GalleryFragment galleryFragment;
    private GalleryViewPagerFragment galleryViewPagerFragment;
    private NotificationFragment notificationFragment;
    private CamSettingsFragment camSettingsFragment;
    private SdCardFragment sdCardFragment;

    public enum State {
        StartUp,
        HomeFragment,
        GalleryFragment,
        GalleryViewPagerFragment,
        NotificationFragment,
        CamSettingsFragment,
        SdCardFragment;
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        String fragmentActionFromIntent = intent.getStringExtra("FRAGMENT");

        if (fragmentActionFromIntent == null) {
            // set homeFragment
            bottomNavigationView_home.setSelectedItemId(R.id.nav_item_home);
        } else if (fragmentActionFromIntent.equals("NOTIFICATION")) {
            bottomNavigationView_home.setSelectedItemId(R.id.nav_item_notifications);
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        installCrashHandler();
        setContentView(R.layout.activity_main);

        String fragmentActionFromIntent = getIntent().getStringExtra("FRAGMENT");

        // set network policy, because of some "android.os.NetworkOnMainThreadException" error
        StrictMode.ThreadPolicy policy = new StrictMode.ThreadPolicy.Builder().permitAll().build();
        StrictMode.setThreadPolicy(policy);

        // request permissions - https://stackoverflow.com/questions/33666071/android-marshmallow-request-permission
        ActivityCompat.requestPermissions(MainActivity.this,
                new String[]{
                        Manifest.permission.READ_EXTERNAL_STORAGE,
                        Manifest.permission.WRITE_EXTERNAL_STORAGE
                }, 1);

        // Bottom Navigation View
        bottomNavigationView_home = findViewById(R.id.bottomNavigationView_home);
        bottomNavigationView_home.setSelectedItemId(R.id.nav_item_home);
        setupNavigationViewListener();

        // Setup Notification Handler
        NotificationHandler notificationHandler = new NotificationHandler(this);

        // Setup Presenter
        homePresenter = new HomePresenter(this);
        galleryPresenter = new GalleryPresenter(this);
        galleryViewPagerPresenter = new GalleryViewPagerPresenter(this);
        notificationPresenter = new NotificationPresenter(this);
        camSettingsPresenter = new CamSettingsPresenter(this);
        mainPresenter = new MainPresenter(this, homePresenter, camSettingsPresenter, notificationPresenter, notificationHandler);

        // Setup Fragments
        homeFragment = new HomeFragment(mainPresenter, homePresenter);
        galleryFragment = new GalleryFragment(mainPresenter, galleryPresenter);
        galleryViewPagerFragment = new GalleryViewPagerFragment(mainPresenter, galleryViewPagerPresenter, galleryPresenter);
        notificationFragment = new NotificationFragment(mainPresenter, notificationPresenter);
        camSettingsFragment = new CamSettingsFragment(mainPresenter, camSettingsPresenter);
        sdCardPresenter = new SdCardPresenter(this);
        sdCardFragment = new SdCardFragment(mainPresenter, sdCardPresenter);


        // load all stored EspCameras
        mainPresenter.loadEspCameras();

        // load all stored Notifications
        mainPresenter.loadNotifications();

        // set start-fragment

        if (fragmentActionFromIntent == null) {
            // default: set homeFragment on normal app start
            bottomNavigationView_home.setSelectedItemId(R.id.nav_item_home);
        } else if (fragmentActionFromIntent.equals("NOTIFICATION")) {
            // when clicked on notification: set notificationFragment on app start
            bottomNavigationView_home.setSelectedItemId(R.id.nav_item_notifications);
        }

        // 主线程看门狗：独立线程探测主线程是否被阻塞/死锁，一旦卡住就把主线程调用栈写入文件，
        // 用于在不依赖 USB 的情况下定位 ANR（卡死）的真实代码位置。
        startMainThreadWatchdog();
    }

    /**
     * 主线程看门狗：在新线程里周期性向主线程 post 一个任务，若超过阈值未完成说明主线程被阻塞。
     * 此时通过 Debug.getCallers() / 主线程栈帧随时抓取主线程当前正在执行的方法，写入 anr_trace.txt。
     */
    private void startMainThreadWatchdog() {
        final android.os.Handler mainHandler = new android.os.Handler(Looper.getMainLooper());
        final Thread mainThread = Looper.getMainLooper().getThread();
        final long thresholdMs = 1500; // 主线程超过 1.5s 无响应即认为卡住
        final java.util.concurrent.atomic.AtomicLong lastDone = new java.util.concurrent.atomic.AtomicLong(System.currentTimeMillis());
        final java.util.concurrent.atomic.AtomicBoolean pending = new java.util.concurrent.atomic.AtomicBoolean(false);

        Thread t = new Thread(() -> {
            while (!Thread.interrupted()) {
                try {
                    Thread.sleep(300);
                } catch (InterruptedException e) {
                    break;
                }
                // 向主线程投递一个轻量任务；投递成功说明当前未卡，更新时间戳
                pending.set(true);
                mainHandler.post(() -> {
                    lastDone.set(System.currentTimeMillis());
                    pending.set(false);
                });
                try {
                    Thread.sleep(thresholdMs);
                } catch (InterruptedException e) {
                    break;
                }
                long blockedFor = System.currentTimeMillis() - lastDone.get();
                if (blockedFor >= thresholdMs && pending.get()) {
                    // 主线程疑似卡死：抓取主线程当前堆栈
                    StringBuilder sb = new StringBuilder();
                    sb.append("==== 主线程卡死检测 @ ").append(
                            new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.getDefault()).format(new Date())).append(" ====\n");
                    sb.append("主线程被阻塞约 ").append(blockedFor).append(" ms\n\n");
                    sb.append("----- 主线程调用栈 (Main Thread) -----\n");
                    for (StackTraceElement ste : mainThread.getStackTrace()) {
                        sb.append("    at ").append(ste.toString()).append("\n");
                    }
                    writeWatchdogLog(sb.toString());
                }
            }
        }, "MainThreadWatchdog");
        t.setDaemon(true);
        t.start();
    }

    /**
     * 把看门狗/ANR 日志追加写入应用私有文件 anr_trace.txt（通过 USB 或文件管理器取出均可）。
     */
    private void writeWatchdogLog(String content) {
        try {
            java.io.File logDir = getExternalFilesDir(null);
            if (logDir == null) return;
            java.io.File f = new java.io.File(logDir, "anr_trace.txt");
            FileWriter fw = new FileWriter(f, true);
            fw.write(content);
            fw.write("\n========================\n");
            fw.close();
        } catch (Exception ignored) {
        }
    }

    /**
     * 全局未捕获异常兜底：避免 App 直接闪退退出，改为弹窗显示异常原因并写入日志文件，
     * 便于据此精准定位（而非反复猜测）。
     */
    private void installCrashHandler() {
        final Thread.UncaughtExceptionHandler defaultHandler = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, throwable) -> {
            StringWriter sw = new StringWriter();
            throwable.printStackTrace(new PrintWriter(sw));
            final String stack = sw.toString();
            // 写入应用私有日志文件（/Android/data/<pkg>/files/crash.log）
            try {
                java.io.File logDir = getExternalFilesDir(null);
                if (logDir != null) {
                    java.io.File logFile = new java.io.File(logDir, "crash.log");
                    FileWriter fw = new FileWriter(logFile, true);
                    fw.write(new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.getDefault()).format(new Date()) + "\n");
                    fw.write(stack);
                    fw.write("\n----\n");
                    fw.close();
                }
            } catch (Exception ignored) {
                // 写日志失败也不能让这里再崩
            }
            // 在主线程弹出原因（仅 UI 线程崩溃能弹；非 UI 线程则交给默认处理）
            if (Looper.getMainLooper().getThread() == thread) {
                final String msg = throwable.getClass().getSimpleName() + ": " + (throwable.getMessage() != null ? throwable.getMessage() : "");
                runOnUiThread(() -> {
                    try {
                        new AlertDialog.Builder(MainActivity.this)
                                .setTitle("应用出现异常（已阻止闪退）")
                                .setMessage("原因：\n" + msg + "\n\n堆栈已保存到 crash.log，请把这段原因发给我即可定位。")
                                .setPositiveButton("知道了", (d, w) -> {
                                    // 不退出，返回首页，避免反复崩
                                    try {
                                        mainPresenter.navigateToHomeFragment();
                                    } catch (Exception ignored2) { }
                                })
                                .setCancelable(false)
                                .show();
                    } catch (Exception ignored) {
                        if (defaultHandler != null) defaultHandler.uncaughtException(thread, throwable);
                    }
                });
            } else if (defaultHandler != null) {
                defaultHandler.uncaughtException(thread, throwable);
            }
        });
    }

    /**
     * method/listener to listen to bottomNavigationView changes and change fragments
     * listener called with .setSelectedItemId(...)
     */
    private void setupNavigationViewListener() {
        bottomNavigationView_home.setOnNavigationItemSelectedListener(item -> {
            mainPresenter.changeToSelectedFragment(item);
            return true;
        });
    }

    /**
     * method to navigate to CamSettingsFragment
     */
    @Override
    public void navigateToCamSettingsFragment() {
        bottomNavigationView_home.setVisibility(View.GONE);

        getSupportFragmentManager()
                .beginTransaction()
                .setTransition(FragmentTransaction.TRANSIT_FRAGMENT_OPEN)
                .replace(R.id.fragment_container, camSettingsFragment)
                .commit();
    }

    /**
     * method to navigate to GalleryViewPagerFragment
     */
    @Override
    public void navigateToGalleryViewPagerFragment() {
        bottomNavigationView_home.setVisibility(View.GONE);

        getSupportFragmentManager()
                .beginTransaction()
                .setTransition(FragmentTransaction.TRANSIT_FRAGMENT_OPEN)
                .replace(R.id.fragment_container, galleryViewPagerFragment)
                .commit();
    }

    /**
     * method to navigate to HomeFragment
     */
    @Override
    public void navigateToHomeFragment() {
        getSupportFragmentManager()
                .beginTransaction()
                .setTransition(FragmentTransaction.TRANSIT_FRAGMENT_CLOSE)
                .replace(R.id.fragment_container, homeFragment)
                .commit();

        bottomNavigationView_home.setVisibility(View.VISIBLE);
    }

    /**
     * method to navigate to HomeFragment with custom animation
     */
    @Override
    public void navigateToHomeFragmentWithAnim(int enter, int exit) {
        getSupportFragmentManager()
                .beginTransaction()
                .setTransition(FragmentTransaction.TRANSIT_FRAGMENT_CLOSE)
                .setCustomAnimations(enter, exit)
                .replace(R.id.fragment_container, homeFragment)
                .commit();

        bottomNavigationView_home.setVisibility(View.VISIBLE);
    }

    /**
     * method to navigate to GalleryFragment
     */
    @Override
    public void navigateToGalleryFragment() {
        getSupportFragmentManager()
                .beginTransaction()
                .setTransition(FragmentTransaction.TRANSIT_FRAGMENT_CLOSE)
                .replace(R.id.fragment_container, galleryFragment)
                .commit();

        bottomNavigationView_home.setVisibility(View.VISIBLE);
    }

    /**
     * method to navigate to GalleryFragment with custom animation
     */
    @Override
    public void navigateToGalleryFragmentWithAnim(int enter, int exit) {
        getSupportFragmentManager()
                .beginTransaction()
                .setTransition(FragmentTransaction.TRANSIT_FRAGMENT_CLOSE)
                .setCustomAnimations(enter, exit)
                .replace(R.id.fragment_container, galleryFragment)
                .commit();

        bottomNavigationView_home.setVisibility(View.VISIBLE);
    }

    /**
     * method to navigate to NotificationFragment
     */
    @Override
    public void navigateToNotificationFragment() {
        getSupportFragmentManager()
                .beginTransaction()
                .setTransition(FragmentTransaction.TRANSIT_FRAGMENT_CLOSE)
                .replace(R.id.fragment_container, notificationFragment)
                .commit();

        bottomNavigationView_home.setVisibility(View.VISIBLE);
    }

    /**
     * method to navigate to NotificationFragment with custom animation
     */
    @Override
    public void navigateToNotificationFragmentWithAnim(int enter, int exit) {
        getSupportFragmentManager()
                .beginTransaction()
                .setTransition(FragmentTransaction.TRANSIT_FRAGMENT_CLOSE)
                .setCustomAnimations(enter, exit)
                .replace(R.id.fragment_container, notificationFragment)
                .commit();

        bottomNavigationView_home.setVisibility(View.VISIBLE);
    }

    /**
     * method to navigate to SdCardFragment
     */
    @Override
    public void navigateToSdCardFragment() {
        getSupportFragmentManager()
                .beginTransaction()
                .setTransition(FragmentTransaction.TRANSIT_FRAGMENT_CLOSE)
                .replace(R.id.fragment_container, sdCardFragment)
                .commit();

        bottomNavigationView_home.setVisibility(View.VISIBLE);
    }

    /**
     * delegation: return all stored espCameras (used by the SD card fragment)
     */
    public List<EspCamera> getEspCameraList() {
        return mainPresenter.getEspCameraList();
    }

    /**
     * 固件经 WebSocket 推回的 SD 卡状态消息，转发给当前 SD 标签页刷新 UI。
     */
    public void onSdCardWsMessage(String message) {
        if (sdCardFragment != null) {
            sdCardFragment.onSdCardMessage(message);
        }
    }

    /**
     * delegation: send a webSocket message to the espCamera (used by the SD card fragment capture command)
     */
    public void sendWebSocketMessage(EspCamera espCamera, String message) {
        mainPresenter.sendWebSocketMessage(espCamera, message);
    }

    /**
     * handle the android back pressed button
     */
    @Override
    public void onBackPressed() {
        // GalleryViewPagerFragment -> GalleryFragment
        if (mainPresenter.getViewState().equals(State.GalleryViewPagerFragment)) {
            // go back to GalleryFragment
            mainPresenter.navigateToGalleryFragment();
        }
        // CamSettingsFragment -> HomeFragment
        else if (mainPresenter.getViewState().equals(State.CamSettingsFragment)) {
            // go back to HomeFragment
            mainPresenter.navigateToHomeFragment();
        } else {
            super.onBackPressed();
        }
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        mainPresenter.onDestroy();
    }
}
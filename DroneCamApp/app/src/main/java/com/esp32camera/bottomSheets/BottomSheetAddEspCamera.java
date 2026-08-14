package com.esp32camera.bottomSheets;

import static android.content.Context.WIFI_SERVICE;
import static java.lang.Math.round;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.wifi.WifiManager;
import android.os.AsyncTask;
import android.view.LayoutInflater;
import android.view.View;
import android.view.animation.AlphaAnimation;
import android.view.animation.Animation;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.widget.Toast;

import androidx.annotation.NonNull;
import androidx.constraintlayout.widget.ConstraintLayout;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import com.esp32camera.MainPresenter;
import com.esp32camera.R;
import com.esp32camera.adapter.AddEspCameraRecyclerViewAdapter;
import com.google.android.material.bottomsheet.BottomSheetDialog;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.net.HttpURLConnection;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.Socket;
import java.net.URL;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.Locale;
import java.util.regex.Pattern;

// get list of devices in the same network - https://stackoverflow.com/questions/3345857/how-to-get-a-list-of-ip-connected-in-same-network-subnet-using-java
// get names of the devices in the same network - https://stackoverflow.com/questions/40266930/how-to-get-host-name-of-ip-address-in-android
// get handy ipAddress - https://stackoverflow.com/questions/16730711/get-my-wifi-ip-address-android
// circle progressBar - https://www.youtube.com/watch?v=YsHHXg1vbcc
// textView blinking - https://stackoverflow.com/questions/9294112/how-to-make-the-textview-blinking

public class BottomSheetAddEspCamera extends BottomSheetDialog {
    private final Context context;
    private final View bottomSheetView;
    private final ProgressBar progressBarLoading;
    private final TextView tv_searching;
    private MainPresenter mainPresenter;
    private RecyclerView rv_add_espCameras;
    private ConstraintLayout loadingLayout;
    private LinearLayout ll_manuel_ip_input;
    private EditText et_selectIpAddress;
    private EditText et_selectName;
    private Button button_rv_manuelConnectCamera;
    private TextView tv_errorIpAddress;

    private List<String> espCamerasIp;

    /**
     * constructor where view is init and method is called to load all available EspCameras
     */
    public BottomSheetAddEspCamera(@NonNull Context context, int theme, MainPresenter mainPresenter) {
        super(context, theme);

        this.context = context;
        this.bottomSheetView = LayoutInflater.from(context).inflate(R.layout.sheet_add_espcamera, findViewById(R.id.bottomSheetContainer_addEspCamera));
        this.setContentView(bottomSheetView);
        this.mainPresenter = mainPresenter;

        espCamerasIp = new ArrayList<>();

        loadingLayout = (ConstraintLayout) bottomSheetView.findViewById(R.id.loadingLayout);
        loadingLayout.setVisibility(View.VISIBLE);
        progressBarLoading = (ProgressBar) bottomSheetView.findViewById(R.id.progressBarLoading);
        progressBarLoading.setProgress(0);
        tv_searching = (TextView) bottomSheetView.findViewById(R.id.tv_searching);
        rv_add_espCameras = (RecyclerView) bottomSheetView.findViewById(R.id.rv_add_espCameras);
        rv_add_espCameras.setVisibility(View.GONE);

        ll_manuel_ip_input = (LinearLayout) bottomSheetView.findViewById(R.id.ll_manuel_ip_input);
        ll_manuel_ip_input.setVisibility(View.GONE);
        et_selectIpAddress = (EditText) bottomSheetView.findViewById(R.id.et_selectIpAddress);
        et_selectName = (EditText) bottomSheetView.findViewById(R.id.et_selectName);
        button_rv_manuelConnectCamera = (Button) bottomSheetView.findViewById(R.id.button_rv_manuelConnectCamera);
        tv_errorIpAddress = (TextView) bottomSheetView.findViewById(R.id.tv_errorIpAddress);
        tv_errorIpAddress.setVisibility(View.GONE);

        loadAllEspCameras(new ReadyCallback() {
            @Override
            public void onReady() {
                mainPresenter.getActivity().runOnUiThread(() -> {
                    loadingLayout.setVisibility(View.GONE);
                    if (!espCamerasIp.isEmpty()) {
                        rv_add_espCameras.setVisibility(View.VISIBLE);
                    }
                    ll_manuel_ip_input.setVisibility(View.VISIBLE);

                    setupAddEspCamerasRecyclerView();
                });
            }
        });

        setupOnListener();
    }

    private void setupOnListener() {
        button_rv_manuelConnectCamera.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (!et_selectIpAddress.getText().toString().equals("") && !et_selectName.getText().toString().equals("")) {
                    String ipAddress = et_selectIpAddress.getText().toString().trim();
                    String name = et_selectName.getText().toString().trim();

                    // 1) 先做纯格式校验（快速失败）
                    if (!IPV4_PATTERN.matcher(ipAddress).matches() || mainPresenter.ifCameraExisting(ipAddress)) {
                        showIpError();
                        return;
                    }

                    // 2) 后台线程做 HTTP 探测（禁止在 UI 线程做网络请求）
                    button_rv_manuelConnectCamera.setEnabled(false);
                    AsyncTask.execute(() -> {
                        boolean isCamera = probeEspCamera(ipAddress, 1500);
                        mainPresenter.getActivity().runOnUiThread(() -> {
                            button_rv_manuelConnectCamera.setEnabled(true);
                            if (isCamera) {
                                mainPresenter.setupNewEspCamera(ipAddress, name);
                                mainPresenter.saveEspCameras();
                                closeBottomSheet();
                            } else {
                                showIpError();
                            }
                        });
                    });
                }
            }
        });
    }

    private static final Pattern IPV4_PATTERN = Pattern.compile(
            "^((25[0-5]|2[0-4]\\d|1\\d\\d|[1-9]?\\d)\\.){3}(25[0-5]|2[0-4]\\d|1\\d\\d|[1-9]?\\d)$");

    private void showIpError() {
        tv_errorIpAddress.setVisibility(View.VISIBLE);
        final Animation out = new AlphaAnimation(1.0f, 0.0f);
        out.setDuration(500);
        out.setStartOffset(3000);
        out.setAnimationListener(new Animation.AnimationListener() {
            @Override
            public void onAnimationStart(Animation animation) {
            }

            @Override
            public void onAnimationEnd(Animation animation) {
                tv_errorIpAddress.setVisibility(View.GONE);
            }

            @Override
            public void onAnimationRepeat(Animation animation) {
            }
        });
        tv_errorIpAddress.setAnimation(out);
    }

    /**
     * 通过 HTTP 指纹判断该 IP 是否为 ESP32-Camera。
     * 固件对未知路径返回 200 + "Server is running!" 文本，以此为身份指纹，
     * 不再依赖路由器反向 DNS 主机名（家用路由器普遍不支持，导致旧逻辑永远失败）。
     */
    private boolean probeEspCamera(String ipAddress, int timeoutMs) {
        HttpURLConnection conn = null;
        try {
            URL url = new URL("http://" + ipAddress + "/whoami");
            // 稳健绑定：手机连着 WiFi 时把请求绑到该 WiFi 网络，可绕过 VPN 对 192.168.x
            // 局域流量的隧道劫持（最初“搜不到”的真因），也能覆盖 ESP32 自身 AP 无互联网场景；
            // 若取不到 WiFi 网络或绑定抛异常，则回退系统默认栈，绝不因此导致连接失败。
            Network wifiNet = getWifiNetwork();
            if (wifiNet != null) {
                try {
                    conn = (HttpURLConnection) wifiNet.openConnection(url);
                } catch (Exception e) {
                    conn = (HttpURLConnection) url.openConnection();
                }
            } else {
                conn = (HttpURLConnection) url.openConnection();
            }
            conn.setConnectTimeout(timeoutMs);
            conn.setReadTimeout(timeoutMs);
            conn.setRequestMethod("GET");
            int code = conn.getResponseCode();
            if (code != 200) {
                return false;
            }
            BufferedReader reader = new BufferedReader(new InputStreamReader(conn.getInputStream()));
            StringBuilder sb = new StringBuilder();
            String line;
            int guard = 0;
            while ((line = reader.readLine()) != null && guard++ < 20) {
                sb.append(line).append('\n');
            }
            reader.close();
            return sb.toString().contains("Server is running!");
        } catch (Exception e) {
            return false;
        } finally {
            if (conn != null) {
                conn.disconnect();
            }
        }
    }


    private interface ReadyCallback {
        void onReady();
    }

    /**
     * loads all esp-cameras in an asyncTask
     *
     * @param readyCallback to setup RV of cameras and set loadingScreen to Gone
     */
    private void loadAllEspCameras(ReadyCallback readyCallback) {
        // set pulsing animation for searching text
        Animation anim = new AlphaAnimation(0.3f, 1.0f);
        anim.setDuration(500);
        anim.setStartOffset(100);
        anim.setRepeatMode(Animation.REVERSE);
        anim.setRepeatCount(Animation.INFINITE);
        tv_searching.startAnimation(anim);

        // load all available espCameras
        AsyncTask.execute(() -> {
            // 枚举本机所有 IPv4 网卡（无需定位权限，Android 10+ 也能拿到真实网段），
            // 对每个网段 1-254 并行探测。旧逻辑用 WifiInfo.getIpAddress()，在 Android 10+ 无
            // ACCESS_FINE_LOCATION 权限时返回 0，导致扫描 0.0.0.x 假网段、永远搜不到。
            List<String> subnets = getLocalSubnets();
            if (subnets.isEmpty()) {
                // 兜底：仍拿不到任何网段时回退到 WiFi 直取（兼容极老机型）
                try {
                    WifiManager wifiMgr = (WifiManager) mainPresenter.getActivity().getApplicationContext().getSystemService(WIFI_SERVICE);
                    int ip = wifiMgr.getConnectionInfo().getIpAddress();
                    if (ip != 0) {
                        String s = String.format(Locale.US, "%d.%d.%d.%d",
                                (ip) & 0xff, (ip >> 8) & 0xff, (ip >> 16) & 0xff, (ip >> 24) & 0xff);
                        subnets.add(s.substring(0, s.lastIndexOf(".")));
                    }
                } catch (Exception ignored) {
                }
            }

            List<String> found = Collections.synchronizedList(new ArrayList<>());
            AtomicInteger done = new AtomicInteger(0);
            // 总探测数 = 网段数 × 254
            int totalHosts = Math.max(1, subnets.size() * 254);
            // 发现扫描：使用系统默认网络栈做 TCP 探测，依赖 WiFi 直连路由直达 ESP32（无需强制绑定网络）
            ExecutorService pool = Executors.newFixedThreadPool(64);
            // 连着 WiFi 时把探测套接字绑到 WiFi 网络：绕过 VPN 对局域网流量的劫持，
            // 并确保连 ESP32 自身 AP(无互联网) 时也能直达 192.168.4.x；取不到/失败则回退默认栈。
            final Network wifiNet = getWifiNetwork();
            for (final String currentSubIpAddress : subnets) {
                for (int i = 1; i < 255; i++) {
                    final String host = currentSubIpAddress + "." + i;
                    pool.execute(() -> {
                        try {
                            // 第一步：TCP 快测 80 端口是否开放（比 ICMP ping 可靠，Android 上 isReachable 经常失败）
                            boolean portOpen = false;
                            Socket socket = new Socket();
                            try {
                                if (wifiNet != null) {
                                    try { wifiNet.bindSocket(socket); } catch (Exception ignored) {}
                                }
                                socket.connect(new InetSocketAddress(host, 80), 300);
                                portOpen = true;
                            } catch (Exception ignored) {
                            } finally {
                                try { socket.close(); } catch (Exception ignored) {}
                            }
                            // 第二步：HTTP 指纹确认是 ESP32-Camera
                            if (portOpen && !mainPresenter.ifCameraExisting(host) && probeEspCamera(host, 1200)) {
                                found.add(host);
                            }
                        } finally {
                            int c = done.incrementAndGet();
                            progressBarLoading.setProgress((int) (round(c * (100.0 / totalHosts))));
                        }
                    });
                }
            }
            pool.shutdown();
            try {
                pool.awaitTermination(90, TimeUnit.SECONDS);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
            espCamerasIp.addAll(found);
            // call callback after read all available espCameras
            readyCallback.onReady();
        });
    }

    /**
     * 枚举本机所有 IPv4 网卡，返回其网段前缀（如 "192.168.1"）。
     * 不依赖定位权限，规避 Android 10+ 上 WifiInfo.getIpAddress() 返回 0 的问题。
     */
    private List<String> getLocalSubnets() {
        List<String> subnets = new ArrayList<>();
        try {
            for (NetworkInterface nif : Collections.list(NetworkInterface.getNetworkInterfaces())) {
                if (nif.isLoopback() || !nif.isUp()) continue;
                for (InterfaceAddress ia : nif.getInterfaceAddresses()) {
                    InetAddress addr = ia.getAddress();
                    if (addr instanceof Inet4Address && !addr.isLinkLocalAddress()) {
                        int prefix = ia.getNetworkPrefixLength();
                        if (prefix < 8 || prefix > 30) continue;
                        byte[] raw = addr.getAddress();
                        int mask = 0xffffffff << (32 - prefix);
                        int net = ((raw[0] & 0xff) << 24 | (raw[1] & 0xff) << 16 |
                                (raw[2] & 0xff) << 8 | (raw[3] & 0xff)) & mask;
                        String sub = String.format(Locale.US, "%d.%d.%d",
                                (net >> 24) & 0xff, (net >> 16) & 0xff, (net >> 8) & 0xff);
                        if (!subnets.contains(sub)) subnets.add(sub);
                    }
                }
            }
        } catch (Exception e) {
            // 枚举失败则回退空列表，由调用方兜底
        }
        return subnets;
    }

    /**
     * 返回当前已连接的 WiFi 网络对象（用于把 LAN 扫描套接字/请求绑定到 WiFi，
     * 绕过 VPN 对 192.168.x 局域流量的隧道劫持，并覆盖 ESP32 自身 AP 无互联网场景）。
     * 优先用当前活跃网络（若为 WiFi），否则遍历所有网络找 TRANSPORT_WIFI。取不到返回 null。
     */
    private Network getWifiNetwork() {
        try {
            Context ctx = mainPresenter.getActivity().getApplicationContext();
            ConnectivityManager cm = (ConnectivityManager) ctx.getSystemService(Context.CONNECTIVITY_SERVICE);
            if (cm == null) return null;
            Network active = cm.getActiveNetwork();
            if (active != null) {
                NetworkCapabilities cap = cm.getNetworkCapabilities(active);
                if (cap != null && cap.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) {
                    return active;
                }
            }
            for (Network n : cm.getAllNetworks()) {
                NetworkCapabilities cap = cm.getNetworkCapabilities(n);
                if (cap != null && cap.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) {
                    return n;
                }
            }
        } catch (Exception ignored) {
        }
        return null;
    }

    /**
     * shows all available esp-cameras and setup the handler
     * gets all ipAddresses of cameras to make them visible and selectable
     */
    private void setupAddEspCamerasRecyclerView() {
        rv_add_espCameras.setHasFixedSize(true);
        LinearLayoutManager layoutManager = new LinearLayoutManager(context);
        AddEspCameraRecyclerViewAdapter addEspCameraRecyclerViewAdapter = new AddEspCameraRecyclerViewAdapter(context, mainPresenter, espCamerasIp, this);

        rv_add_espCameras.setLayoutManager(layoutManager);
        rv_add_espCameras.setAdapter(addEspCameraRecyclerViewAdapter);

        addEspCameraRecyclerViewAdapter.setOnItemClickListener(new AddEspCameraRecyclerViewAdapter.OnItemClickListener() {
            @Override
            public void onItemClick(View view, String ipAddress) {
                if (ipAddress != null) {
                    Toast.makeText(context, "short", Toast.LENGTH_SHORT).show();
                }
            }

            @Override
            public void onItemLongClick(View view, String ipAddress) {

                if (ipAddress != null) {
                    Toast.makeText(context, "long", Toast.LENGTH_SHORT).show();
                }
            }
        });
    }

    public void closeBottomSheet() {
        this.dismiss();
    }
}

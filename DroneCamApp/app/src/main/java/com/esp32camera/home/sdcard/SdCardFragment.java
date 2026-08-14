package com.esp32camera.home.sdcard;

import android.os.Bundle;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.ProgressBar;
import android.widget.Spinner;
import android.widget.TextView;
import android.widget.Toast;

import androidx.annotation.NonNull;
import androidx.core.content.FileProvider;
import androidx.annotation.Nullable;
import androidx.fragment.app.Fragment;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import com.esp32camera.MainPresenter;
import com.esp32camera.R;
import com.esp32camera.adapter.SdCardRecyclerViewAdapter;
import com.esp32camera.model.EspCamera;
import com.esp32camera.model.SdFile;

import java.util.ArrayList;
import java.util.List;

public class SdCardFragment extends Fragment implements SdCardContract.View {

    private View view;
    private MainPresenter mainPresenter;
    private SdCardPresenter sdCardPresenter;

    private Spinner spinnerCamera;
    private Button btnRefresh;
    private Button btnCapture;
    private Button btnRecord;
    private TextView tvStatus;
    private ProgressBar pbLoading;
    private RecyclerView rvFiles;

    private SdCardRecyclerViewAdapter adapter;
    private List<EspCamera> cameraList = new ArrayList<>();
    private EspCamera selectedCamera;
    private ArrayAdapter<String> spinnerAdapter;

    public SdCardFragment(MainPresenter mainPresenter, SdCardPresenter sdCardPresenter) {
        this.mainPresenter = mainPresenter;
        this.sdCardPresenter = sdCardPresenter;

        sdCardPresenter.setView(this);
    }

    @Override
    public View onCreateView(LayoutInflater inflater, ViewGroup container,
                             Bundle savedInstanceState) {
        view = inflater.inflate(R.layout.fragment_sdcard, container, false);
        return view;
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);

        spinnerCamera = view.findViewById(R.id.spinner_sd_camera);
        btnRefresh = view.findViewById(R.id.btn_sd_refresh);
        btnCapture = view.findViewById(R.id.btn_sd_capture);
        btnRecord = view.findViewById(R.id.btn_sd_record);
        tvStatus = view.findViewById(R.id.tv_sd_status);
        pbLoading = view.findViewById(R.id.pb_sd_loading);
        rvFiles = view.findViewById(R.id.rv_sd_files);

        adapter = new SdCardRecyclerViewAdapter(new ArrayList<SdFile>());
        rvFiles.setLayoutManager(new LinearLayoutManager(getContext()));
        rvFiles.setAdapter(adapter);

        adapter.setOnItemClickListener(new SdCardRecyclerViewAdapter.OnItemClickListener() {
            @Override
            public void onDownloadClick(SdFile sdFile) {
                if (selectedCamera == null) {
                    toast(getString(R.string.sd_no_camera));
                    return;
                }
                showStatus(getString(R.string.sd_downloading, sdFile.getName()));
                sdCardPresenter.downloadFile(selectedCamera, sdFile);
            }

            @Override
            public void onPreviewClick(SdFile sdFile) {
                if (selectedCamera == null) {
                    toast(getString(R.string.sd_no_camera));
                    return;
                }
                showStatus(getString(R.string.sd_previewing, sdFile.getName()));
                sdCardPresenter.previewFile(selectedCamera, sdFile);
            }
        });

        spinnerCamera.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override
            public void onItemSelected(AdapterView<?> parent, View v, int position, long id) {
                if (position >= 0 && position < cameraList.size()) {
                    selectedCamera = cameraList.get(position);
                }
            }

            @Override
            public void onNothingSelected(AdapterView<?> parent) {
            }
        });

        btnRefresh.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (selectedCamera == null) {
                    refreshCameraSpinner();
                    return;
                }
                sdCardPresenter.loadSdFiles(selectedCamera);
            }
        });

        btnCapture.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                sdCardPresenter.captureToSd(selectedCamera);
            }
        });

        btnRecord.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (selectedCamera == null) {
                    toast(getString(R.string.sd_no_camera));
                    return;
                }
                if (sdCardPresenter.isRecording()) {
                    sdCardPresenter.stopRecording(selectedCamera);
                } else {
                    sdCardPresenter.startRecording(selectedCamera);
                }
            }
        });

        refreshCameraSpinner();
    }

    @Override
    public void onResume() {
        super.onResume();
        // 摄像头列表可能在其他页面被增删，回到本页时刷新
        refreshCameraSpinner();
    }

    /**
     * 根据当前已保存的摄像头列表刷新下拉框
     */
    private void refreshCameraSpinner() {
        cameraList = sdCardPresenter.getCameraList();
        if (cameraList == null || cameraList.isEmpty()) {
            selectedCamera = null;
            // 不禁用 spinner，避免"灰色"视觉；仅提示先添加摄像头
            showStatus(getString(R.string.sd_no_camera));
            return;
        }

        spinnerCamera.setEnabled(true);
        btnRefresh.setEnabled(true);
        btnCapture.setEnabled(true);
        btnRecord.setEnabled(true);
        btnRecord.setText(getString(R.string.sd_record));

        List<String> names = new ArrayList<>();
        for (EspCamera cam : cameraList) {
            names.add(cam.getName() + " (" + cam.getIpAddress() + ")");
        }
        spinnerAdapter = new ArrayAdapter<>(requireContext(), android.R.layout.simple_spinner_item, names);
        spinnerAdapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        spinnerCamera.setAdapter(spinnerAdapter);
        spinnerCamera.setSelection(0);
        selectedCamera = cameraList.get(0);
        showStatus(getString(R.string.sd_select_camera));
    }

    @Override
    public void showLoading(boolean loading) {
        if (pbLoading != null) {
            pbLoading.setVisibility(loading ? View.VISIBLE : View.GONE);
        }
    }

    @Override
    public void showStatus(String message) {
        if (tvStatus != null) {
            tvStatus.setText(message);
        }
    }

    @Override
    public void showSdFiles(List<SdFile> files) {
        if (adapter != null) {
            adapter.setSdFiles(files);
        }
    }

    @Override
    public void onListLoaded(List<SdFile> files) {
        if (adapter != null) {
            adapter.setSdFiles(files);
        }
        if (files == null || files.isEmpty()) {
            showStatus(getString(R.string.sd_empty));
        } else {
            showStatus(getString(R.string.sd_file_count, files.size()));
        }
    }

    @Override
    public void onListFailed(String message) {
        if (adapter != null) {
            adapter.setSdFiles(new ArrayList<SdFile>());
        }
        showStatus(message);
    }

    @Override
    public void onDownloadDone(String savedPath) {
        toast(getString(R.string.sd_download_done, savedPath));
    }

    @Override
    public void onDownloadFail(String message) {
        toast(message);
    }

    @Override
    public void onPreviewReady(java.io.File previewFile) {
        try {
            android.net.Uri uri = FileProvider.getUriForFile(requireContext(),
                    requireContext().getPackageName() + ".fileprovider", previewFile);
            android.content.Intent intent = new android.content.Intent(android.content.Intent.ACTION_VIEW);
            String lower = previewFile.getName().toLowerCase();
            if (lower.endsWith(".mp4") || lower.endsWith(".avi") || lower.endsWith(".mov")) {
                intent.setDataAndType(uri, "video/*");
            } else {
                intent.setDataAndType(uri, "image/*");
            }
            intent.addFlags(android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION);
            startActivity(intent);
        } catch (Exception e) {
            toast(getString(R.string.sd_preview_fail));
        }
    }

    @Override
    public void onPreviewFail(String message) {
        toast(message);
    }

    @Override
    public void onCaptureSent() {
        toast(getString(R.string.sd_capture_sent));
    }

    @Override
    public void onCaptureFail(String message) {
        toast(message);
    }

    @Override
    public void onRecordingStarted() {
        btnRecord.setText(getString(R.string.sd_record_stop));
        showStatus(getString(R.string.sd_recording));
    }

    @Override
    public void onRecordingStopped(String fileName) {
        btnRecord.setText(getString(R.string.sd_record));
        String name = fileName;
        if (name != null && name.startsWith("/sd/")) name = name.substring(4);
        showStatus(getString(R.string.sd_recorded, name));
        if (selectedCamera != null) {
            sdCardPresenter.loadSdFiles(selectedCamera); // 自动刷新列表，让新视频出现
        }
    }

    @Override
    public void onRecordingError(String message) {
        btnRecord.setText(getString(R.string.sd_record));
        showStatus(message);
        toast(message);
        if (sdCardPresenter != null) sdCardPresenter.resetRecordingState();
    }

    @Override
    public void onCaptured() {
        if (selectedCamera != null) {
            sdCardPresenter.loadSdFiles(selectedCamera);
        }
    }

    /**
     * 处理固件经 WebSocket 推回的 SD 卡状态消息（sdCard/recording、recorded <file>、recordFail、captured）。
     * 由 MainActivity.onSdCardWsMessage 转发至此。
     */
    public void onSdCardMessage(String message) {
        if (message == null) return;
        if (message.contains("recording")) {
            sdCardPresenter.onFirmwareRecording();
        } else if (message.contains("recorded")) {
            String name = message.substring(message.indexOf("recorded") + 8).trim();
            sdCardPresenter.onFirmwareRecorded(name);
        } else if (message.contains("recordFail")) {
            sdCardPresenter.onFirmwareRecordFail(mapRecordingFailReason(message));
        } else if (message.contains("captured")) {
            onCaptured();
        }
    }

    /**
     * 把固件回执里的失败原因（nomount/openfail/notrec/noframe）映射为中文提示。
     * 固件回执形如 sdCardrecordFail:nomount，让用户直接看到失败根因而非笼统"录制失败"。
     */
    private String mapRecordingFailReason(String message) {
        int idx = message.indexOf("recordFail:");
        String reason = (idx >= 0) ? message.substring(idx + "recordFail:".length()).trim()
                                    : message.replace("sdCardrecordFail", "").trim();
        if (reason.isEmpty()) reason = "unknown";
        switch (reason) {
            case "nomount": return "录制失败：SD 卡未挂载";
            case "openfail:readonly": return "SD 写入失败：卡被识别为只读或供电不足，请改用稳定 5V/2A 供电并确认无写保护";
            case "openfail:fs": return "SD 写入失败：文件系统错误，请在电脑上检查或重新格式化为 FAT32（32KB 簇）";
            case "openfail": return "录制失败：无法创建录像文件（SD 写入失败）";
            case "noframe": return "录制失败：摄像头取帧失败";
            case "notrec": return "录制失败：当前未在录制";
            default: return "录制失败：" + reason;
        }
    }

    @Override
    public void toast(String message) {
        if (getContext() != null) {
            Toast.makeText(getContext(), message, Toast.LENGTH_SHORT).show();
        }
    }
}

package com.esp32camera.home.sdcard;

import android.os.AsyncTask;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;

import com.esp32camera.MainActivity;
import com.esp32camera.model.EspCamera;
import com.esp32camera.model.SdFile;
import com.esp32camera.util.Constants;
import com.esp32camera.util.SdCardHelper;

import java.io.File;
import java.util.List;

public class SdCardPresenter implements SdCardContract.Presenter {

    private final MainActivity mainActivity;
    private SdCardContract.View sdCardFragment;
    private List<SdFile> currentFiles;
    private boolean recording = false;

    public SdCardPresenter(MainActivity mainActivity) {
        this.mainActivity = mainActivity;
    }

    @Override
    public void setView(SdCardContract.View view) {
        this.sdCardFragment = view;
    }

    @Override
    public List<EspCamera> getCameraList() {
        return mainActivity.getEspCameraList();
    }

    @Override
    public void loadSdFiles(EspCamera espCamera) {
        if (espCamera == null) {
            sdCardFragment.onListFailed(mainActivity.getString(com.esp32camera.R.string.sd_no_camera));
            return;
        }
        new LoadListTask().execute(espCamera);
    }

    @Override
    public void downloadFile(EspCamera espCamera, SdFile sdFile) {
        if (espCamera == null || sdFile == null) {
            return;
        }
        new DownloadTask().execute(espCamera, sdFile);
    }

    @Override
    public void captureToSd(EspCamera espCamera) {
        if (espCamera == null) {
            sdCardFragment.onCaptureFail(mainActivity.getString(com.esp32camera.R.string.sd_no_camera));
            return;
        }
        // 通过 WebSocket 发送拍照存卡指令（需固件支持）
        mainActivity.sendWebSocketMessage(espCamera, Constants.SD_CARD_PATH + Constants.SD_CAPTURE_PATH);
        sdCardFragment.onCaptureSent();
    }

    @Override
    public boolean isRecording() {
        return recording;
    }

    @Override
    public void onFirmwareRecording() {
        recording = true;
        sdCardFragment.onRecordingStarted();
    }

    @Override
    public void onFirmwareRecorded(String fileName) {
        recording = false;
        sdCardFragment.onRecordingStopped(fileName);
    }

    @Override
    public void onFirmwareRecordFail(String reason) {
        recording = false;
        sdCardFragment.onRecordingError(reason);
    }

    @Override
    public void resetRecordingState() {
        recording = false;
    }

    @Override
    public void startRecording(EspCamera espCamera) {
        if (espCamera == null) {
            sdCardFragment.onRecordingError(mainActivity.getString(com.esp32camera.R.string.sd_no_camera));
            return;
        }
        if (recording) return;
        // 仅发指令，录制状态以固件回执为准（避免乐观置位后失败却未复位导致按钮卡死）
        mainActivity.sendWebSocketMessage(espCamera, Constants.SD_CARD_PATH + Constants.SD_RECORD_START_PATH);
        sdCardFragment.showStatus(mainActivity.getString(com.esp32camera.R.string.sd_recording_starting));
        // 兜底：若 10s 内未收到设备确认（recording/recorded/recordFail），视为无响应并复位，
        // 避免永久卡在“正在开始录制”且停止按钮不出现
        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            if (!recording) {
                sdCardFragment.onRecordingError("录制无响应：未收到设备确认，可能设备已离线或重启，请检查连接后重试");
            }
        }, 10000);
    }

    @Override
    public void stopRecording(EspCamera espCamera) {
        if (espCamera == null) {
            recording = false;
            return;
        }
        if (!recording) return;
        // 仅发指令，录制状态以固件回执（recorded / recordFail）为准
        mainActivity.sendWebSocketMessage(espCamera, Constants.SD_CARD_PATH + Constants.SD_RECORD_STOP_PATH);
        sdCardFragment.showStatus(mainActivity.getString(com.esp32camera.R.string.sd_record_stopping));
    }

    @Override
    public void previewFile(EspCamera espCamera, SdFile sdFile) {
        if (espCamera == null || sdFile == null) {
            return;
        }
        new PreviewTask().execute(espCamera, sdFile);
    }

    /**
     * 后台下载文件到本地 DCIM/EspCameraSD，完成后回调 onPreviewReady 用系统查看器打开
     */
    private class PreviewTask extends AsyncTask<Object, Void, File> {
        private Exception error;
        private EspCamera espCamera;
        private SdFile sdFile;

        @Override
        protected void onPreExecute() {
            sdCardFragment.showLoading(true);
        }

        @Override
        protected File doInBackground(Object... params) {
            espCamera = (EspCamera) params[0];
            sdFile = (SdFile) params[1];
            try {
                File dcimDir = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DCIM);
                File destDir = new File(dcimDir.getAbsolutePath() + "/EspCameraSD/");
                return SdCardHelper.downloadFile(espCamera, sdFile, destDir);
            } catch (Exception e) {
                error = e;
                return null;
            }
        }

        @Override
        protected void onPostExecute(File saved) {
            sdCardFragment.showLoading(false);
            if (error != null || saved == null) {
                sdCardFragment.onPreviewFail(mainActivity.getString(com.esp32camera.R.string.sd_preview_fail));
                return;
            }
            sdCardFragment.onPreviewReady(saved);
        }
    }

    public List<SdFile> getCurrentFiles() {
        return currentFiles;
    }

    /**
     * 后台获取 SD 卡文件列表
     */
    private class LoadListTask extends AsyncTask<EspCamera, Void, List<SdFile>> {
        private Exception error;

        @Override
        protected void onPreExecute() {
            sdCardFragment.showLoading(true);
            sdCardFragment.showStatus(mainActivity.getString(com.esp32camera.R.string.sd_loading));
        }

        @Override
        protected List<SdFile> doInBackground(EspCamera... cameras) {
            try {
                return SdCardHelper.fetchFileList(cameras[0]);
            } catch (Exception e) {
                error = e;
                return null;
            }
        }

        @Override
        protected void onPostExecute(List<SdFile> files) {
            sdCardFragment.showLoading(false);
            if (error != null || files == null) {
                sdCardFragment.onListFailed(mainActivity.getString(com.esp32camera.R.string.sd_list_fail));
                return;
            }
            currentFiles = files;
            sdCardFragment.onListLoaded(files);
        }
    }

    /**
     * 后台下载文件到本地 DCIM/EspCameraSD
     */
    private class DownloadTask extends AsyncTask<Object, Void, File> {
        private Exception error;
        private EspCamera espCamera;
        private SdFile sdFile;

        @Override
        protected void onPreExecute() {
            sdCardFragment.showLoading(true);
        }

        @Override
        protected File doInBackground(Object... params) {
            espCamera = (EspCamera) params[0];
            sdFile = (SdFile) params[1];
            try {
                File dcimDir = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DCIM);
                File destDir = new File(dcimDir.getAbsolutePath() + "/EspCameraSD/");
                return SdCardHelper.downloadFile(espCamera, sdFile, destDir);
            } catch (Exception e) {
                error = e;
                return null;
            }
        }

        @Override
        protected void onPostExecute(File saved) {
            sdCardFragment.showLoading(false);
            if (error != null || saved == null) {
                sdCardFragment.onDownloadFail(mainActivity.getString(com.esp32camera.R.string.sd_download_fail));
                return;
            }
            sdCardFragment.onDownloadDone(saved.getAbsolutePath());
        }
    }
}

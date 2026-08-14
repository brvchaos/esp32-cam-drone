package com.esp32camera.home.sdcard;

import com.esp32camera.model.EspCamera;
import com.esp32camera.model.SdFile;

import java.util.List;

public interface SdCardContract {

    interface View {
        void showLoading(boolean loading);

        void showStatus(String message);

        void showSdFiles(List<SdFile> files);

        void onListLoaded(List<SdFile> files);

        void onListFailed(String message);

        void onDownloadDone(String savedPath);

        void onDownloadFail(String message);

        void onPreviewReady(java.io.File previewFile);

        void onPreviewFail(String message);

        void onCaptureSent();

        void onCaptureFail(String message);

        // 录制存卡状态回调（由固件 WS 消息驱动，亦可由按钮乐观更新）
        void onRecordingStarted();

        void onRecordingStopped(String fileName);

        void onRecordingError(String message);

        // 固件确认拍照存卡成功（sdCard/captured），用于自动刷新列表
        void onCaptured();

        void toast(String message);
    }

    interface Presenter {
        void setView(SdCardContract.View view);

        List<EspCamera> getCameraList();

        void loadSdFiles(EspCamera espCamera);

        void downloadFile(EspCamera espCamera, SdFile sdFile);

        void previewFile(EspCamera espCamera, SdFile sdFile);

        void captureToSd(EspCamera espCamera);

        void startRecording(EspCamera espCamera);

        void stopRecording(EspCamera espCamera);

        boolean isRecording();

        // 以固件 WS 回执为准驱动录制状态（避免 App 乐观更新与固件失败脱节导致按钮卡死）
        void onFirmwareRecording();

        void onFirmwareRecorded(String fileName);

        void onFirmwareRecordFail(String reason);

        void resetRecordingState();
    }
}

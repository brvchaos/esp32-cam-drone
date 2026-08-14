package com.esp32camera.model;

/**
 * 代表 ESP32-CAM SD 卡上的一个文件
 */
public class SdFile {
    private String name;
    private long size; // 字节

    public SdFile(String name, long size) {
        this.name = name;
        this.size = size;
    }

    public String getName() {
        return name;
    }

    public void setName(String name) {
        this.name = name;
    }

    public long getSize() {
        return size;
    }

    public void setSize(long size) {
        this.size = size;
    }

    /**
     * 返回人类可读的大小（KB / MB）
     */
    public String getReadableSize() {
        if (size >= 1024 * 1024) {
            return String.format("%.1f MB", size / (1024.0 * 1024.0));
        } else {
            return String.format("%d KB", size / 1024);
        }
    }
}

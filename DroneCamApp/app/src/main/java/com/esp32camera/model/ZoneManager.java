package com.esp32camera.model;

import android.graphics.PointF;

import java.util.ArrayList;
import java.util.List;

/**
 * 区域入侵/越界判定（纯几何，不依赖任何专用模型）。
 * 保存归一化多边形顶点（0..1，相对视频流画面），对每帧检测到的目标做"框内计数"，
 * 据此判定 进入区域 / 离开区域 / 区域内持续滞留（>3s）。
 */
public class ZoneManager {

    /** 滞留告警阈值：目标持续在区域内超过该时长即判滞留 */
    private static final long DWELL_THRESHOLD_MS = 3000;

    private final List<PointF> zonePoints = new ArrayList<>();
    private boolean zoneActive = false;
    private int prevInsideCount = 0;
    private long firstInsideTime = 0;

    public void addPoint(float nx, float ny) {
        zonePoints.add(new PointF(nx, ny));
    }

    public List<PointF> getPoints() {
        return new ArrayList<>(zonePoints);
    }

    public void clear() {
        zonePoints.clear();
        zoneActive = false;
        prevInsideCount = 0;
        firstInsideTime = 0;
    }

    public boolean hasEnoughPoints() {
        return zonePoints.size() >= 3;
    }

    public void finalizeZone() {
        if (hasEnoughPoints()) {
            zoneActive = true;
            prevInsideCount = 0;
            firstInsideTime = 0;
        }
    }

    public boolean isActive() {
        return zoneActive;
    }

    /** 射线法判定点是否在多边形内 */
    public static boolean pointInPolygon(PointF p, List<PointF> poly) {
        boolean inside = false;
        int n = poly.size();
        for (int i = 0, j = n - 1; i < n; j = i++) {
            PointF pi = poly.get(i);
            PointF pj = poly.get(j);
            if (((pi.y > p.y) != (pj.y > p.y)) &&
                    (p.x < (pj.x - pi.x) * (p.y - pi.y) / (pj.y - pi.y) + pi.x)) {
                inside = !inside;
            }
        }
        return inside;
    }

    public static class ZoneEvent {
        public int insideCount = 0;
        public boolean entered = false;   // 由外进入
        public boolean left = false;      // 由内离开
        public boolean dwelling = false;  // 持续滞留超阈值
        public long dwellMs = 0;
        public String statusText = "区域正常";
    }

    /** 用本帧检测结果更新区域状态 */
    public ZoneEvent update(List<ObjectDetector.DetectionResult> results, long now) {
        ZoneEvent ev = new ZoneEvent();
        int inside = 0;
        if (zoneActive && results != null) {
            for (ObjectDetector.DetectionResult r : results) {
                // 取检测框底部中心点作为目标落点，更贴近"是否踏入区域"
                PointF foot = new PointF((r.left + r.right) / 2f, r.bottom);
                if (pointInPolygon(foot, zonePoints)) inside++;
            }
        }
        ev.insideCount = inside;

        if (inside > 0 && prevInsideCount == 0) {
            ev.entered = true;
            firstInsideTime = now;
        } else if (inside == 0 && prevInsideCount > 0) {
            ev.left = true;
            firstInsideTime = 0;
        }

        if (inside > 0) {
            ev.dwellMs = now - firstInsideTime;
            if (ev.dwellMs >= DWELL_THRESHOLD_MS) ev.dwelling = true;
        }

        if (inside > 0) {
            ev.statusText = ev.dwelling
                    ? ("区域滞留告警 " + inside + " 个目标")
                    : ("区域入侵 " + inside + " 个目标");
        } else {
            ev.statusText = "区域正常";
        }

        prevInsideCount = inside;
        return ev;
    }
}

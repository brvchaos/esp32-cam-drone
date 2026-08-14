package com.esp32camera.model;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PointF;
import android.util.AttributeSet;
import android.view.View;

import java.util.ArrayList;
import java.util.List;

/**
 * 覆盖在视频流之上的检测框绘制层。
 * 接收归一化坐标 [0,1] 的检测结果，按自身尺寸映射到屏幕。
 */
public class DetectionOverlay extends View {

    private final Paint boxPaint;
    private final Paint textPaint;
    private List<ObjectDetector.DetectionResult> results = new ArrayList<>();
    private static final int[] COLORS = {
            Color.RED, Color.GREEN, Color.BLUE, Color.YELLOW, Color.CYAN,
            Color.MAGENTA, 0xFFFFA500, 0xFF9ACD32, 0xFF00FFFF, 0xFFFF69B4
    };

    // 区域相关
    private List<PointF> zonePoints = null;     // 归一化多边形顶点，null 表示无区域
    private int zoneStatusColor = Color.GREEN;  // 区域状态色：绿=正常，红=入侵/滞留
    private String zoneStatusText = null;       // 顶部状态横幅文字

    public DetectionOverlay(Context context, AttributeSet attrs) {
        super(context, attrs);
        boxPaint = new Paint();
        boxPaint.setStyle(Paint.Style.STROKE);
        boxPaint.setStrokeWidth(4f);
        boxPaint.setColor(Color.RED);

        textPaint = new Paint();
        textPaint.setColor(Color.WHITE);
        textPaint.setTextSize(26f);
        textPaint.setStyle(Paint.Style.FILL);
        textPaint.setShadowLayer(3f, 1f, 1f, Color.BLACK);
    }

    public void setResults(List<ObjectDetector.DetectionResult> results) {
        this.results = (results != null) ? results : new ArrayList<>();
        invalidate();
    }

    /** 设置/更新区域多边形（归一化顶点），null 表示清除 */
    public void setZone(List<PointF> points) {
        this.zonePoints = (points != null && !points.isEmpty()) ? new ArrayList<>(points) : null;
        invalidate();
    }

    /** 更新区域状态（框内目标数、状态文字），用于决定区域描边/填充颜色与横幅 */
    public void setZoneStatus(int insideCount, long dwellMs, String text) {
        this.zoneStatusText = text;
        this.zoneStatusColor = (insideCount > 0) ? Color.RED : Color.GREEN;
        invalidate();
    }

    public void clear() {
        this.results = new ArrayList<>();
        this.zonePoints = null;
        this.zoneStatusText = null;
        this.zoneStatusColor = Color.GREEN;
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float w = getWidth();
        float h = getHeight();

        // 1) 先画区域多边形（在检测框之下）
        if (zonePoints != null && zonePoints.size() >= 2) {
            Path path = new Path();
            path.moveTo(zonePoints.get(0).x * w, zonePoints.get(0).y * h);
            for (int i = 1; i < zonePoints.size(); i++) {
                path.lineTo(zonePoints.get(i).x * w, zonePoints.get(i).y * h);
            }
            if (zonePoints.size() >= 3) path.close();

            Paint fillPaint = new Paint();
            fillPaint.setColor(zoneStatusColor);
            fillPaint.setStyle(Paint.Style.FILL);
            fillPaint.setAlpha(45);
            if (zonePoints.size() >= 3) canvas.drawPath(path, fillPaint);

            Paint strokePaint = new Paint();
            strokePaint.setColor(zoneStatusColor);
            strokePaint.setStyle(Paint.Style.STROKE);
            strokePaint.setStrokeWidth(3f);
            canvas.drawPath(path, strokePaint);

            // 顶点小圆点，方便确认划定位置
            Paint dotPaint = new Paint();
            dotPaint.setColor(zoneStatusColor);
            dotPaint.setStyle(Paint.Style.FILL);
            for (PointF p : zonePoints) {
                canvas.drawCircle(p.x * w, p.y * h, 5f, dotPaint);
            }
        }

        // 2) 再画检测框与类别标签
        for (int i = 0; i < results.size(); i++) {
            ObjectDetector.DetectionResult r = results.get(i);
            boxPaint.setColor(COLORS[i % COLORS.length]);

            float left = r.left * w;
            float top = r.top * h;
            float right = r.right * w;
            float bottom = r.bottom * h;

            canvas.drawRect(left, top, right, bottom, boxPaint);

            String label = r.label + " " + String.format("%.0f%%", r.score * 100f);
            // 标签画在框上方，避免超出顶部时看不见
            float textY = (top > 30f) ? (top - 6f) : (bottom + 22f);
            canvas.drawText(label, left + 4f, textY, textPaint);
        }

        // 3) 顶部状态横幅（区域正常 / 区域入侵 / 滞留告警）
        if (zoneStatusText != null) {
            Paint bannerBg = new Paint();
            bannerBg.setColor(zoneStatusColor);
            bannerBg.setStyle(Paint.Style.FILL);
            bannerBg.setAlpha(210);
            canvas.drawRect(0, 0, w, 46, bannerBg);

            Paint bannerText = new Paint();
            bannerText.setColor(Color.WHITE);
            bannerText.setTextSize(24f);
            bannerText.setFakeBoldText(true);
            bannerText.setShadowLayer(2f, 1f, 1f, Color.BLACK);
            canvas.drawText(zoneStatusText, 12f, 31f, bannerText);
        }
    }
}

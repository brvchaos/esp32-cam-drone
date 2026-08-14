package com.esp32camera.util;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;

import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * 在截取的摄像头画面上叠加日期时间水印。
 * 照片：绘制当前时刻；视频：每一帧绘制当前时刻（逐帧刷新）。
 */
public class TimestampOverlay {

    /**
     * 在 bitmap 右下角叠加当前时间的黄字黑边水印，返回同一 bitmap（原地绘制）。
     */
    public static Bitmap draw(Bitmap bitmap) {
        if (bitmap == null) return null;
        int w = bitmap.getWidth();
        int h = bitmap.getHeight();
        if (w <= 0 || h <= 0) return bitmap;

        String text = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.getDefault()).format(new Date());

        Canvas canvas = new Canvas(bitmap);

        // 字号随画面尺寸自适应，最小 18px，避免小画面看不见、大画面太小
        float textSize = Math.max(18f, Math.min(w, h) * 0.045f);

        Paint paint = new Paint();
        paint.setTextSize(textSize);
        paint.setTypeface(Typeface.DEFAULT_BOLD);
        paint.setAntiAlias(true);
        paint.setStyle(Paint.Style.FILL);

        // 先用黑色描边（粗），再画黄色字，保证任意背景都清晰
        float stroke = textSize * 0.16f;
        paint.setColor(0xFF000000);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(stroke);
        paint.setTextAlign(Paint.Align.RIGHT);

        float x = w - textSize * 0.6f;
        float y = h - textSize * 0.6f;
        canvas.drawText(text, x, y, paint);

        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xFFFFFF00);
        canvas.drawText(text, x, y, paint);

        return bitmap;
    }

    /**
     * 返回当前时间的格式化字符串，供实时视频流上的文本框使用（与拍照/录像水印格式一致）。
     */
    public static String formatNow() {
        return new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.getDefault()).format(new Date());
    }
}

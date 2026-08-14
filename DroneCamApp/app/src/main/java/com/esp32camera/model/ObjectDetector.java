package com.esp32camera.model;

import android.content.Context;
import android.graphics.Bitmap;

import org.tensorflow.lite.DataType;
import org.tensorflow.lite.Interpreter;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.MappedByteBuffer;
import java.nio.channels.FileChannel;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * 通用物体检测。自动适配两种 TFLite 模型，切换模型只需替换 assets/detect.tflite 与 labelmap.txt：
 *  - COCO SSD MobileNet（4 输出：boxes/classes/scores/num，UINT8 输入 0-255）
 *  - YOLOv8 导出 TFLite（单输出 [1,N,6]，NMS 内置，float32 输入归一化 0-1）
 * 延迟到构造时读取输入输出张量形状，无需为不同模型改别处代码。
 */
public class ObjectDetector {

    private static final float CONF_THRESHOLD = 0.5f;

    private final Interpreter interpreter;
    private final List<String> labels;
    private final ByteBuffer inputBuffer;
    private final int inputSize;
    private final boolean inputQuantized;
    private final boolean yoloMode;
    private final int yoloMaxDet;
    private final int ssdMaxDet;

    /** 单条检测结果，坐标均为归一化 [0,1] */
    public static class DetectionResult {
        public float left;   // xmin
        public float top;    // ymin
        public float right;  // xmax
        public float bottom; // ymax
        public String label;
        public float score;

        public DetectionResult(float left, float top, float right, float bottom, String label, float score) {
            this.left = left;
            this.top = top;
            this.right = right;
            this.bottom = bottom;
            this.label = label;
            this.score = score;
        }
    }

    public ObjectDetector(Context context) throws IOException {
        interpreter = new Interpreter(loadModelFile(context));
        labels = loadLabels(context);

        int[] inShape = interpreter.getInputTensor(0).shape(); // [1, H, W, 3]
        inputSize = inShape[1];
        inputQuantized = (interpreter.getInputTensor(0).dataType() == DataType.UINT8);

        if (inputQuantized) {
            inputBuffer = ByteBuffer.allocateDirect(1 * inputSize * inputSize * 3);
        } else {
            inputBuffer = ByteBuffer.allocateDirect((int) (1L * inputSize * inputSize * 3 * 4));
        }
        inputBuffer.order(ByteOrder.nativeOrder());

        int outCount = interpreter.getOutputTensorCount();
        if (outCount == 1) {
            int[] os = interpreter.getOutputTensor(0).shape();
            yoloMode = (os.length == 3 && os[2] == 6);
            yoloMaxDet = yoloMode ? os[1] : 0;
            ssdMaxDet = 0;
        } else {
            yoloMode = false;
            yoloMaxDet = 0;
            int[] b = interpreter.getOutputTensor(0).shape();
            ssdMaxDet = b[1];
        }
    }

    private MappedByteBuffer loadModelFile(Context context) throws IOException {
        android.content.res.AssetFileDescriptor fd = context.getAssets().openFd("detect.tflite");
        FileChannel fc = fd.createInputStream().getChannel();
        return fc.map(FileChannel.MapMode.READ_ONLY, fd.getStartOffset(), fd.getDeclaredLength());
    }

    private List<String> loadLabels(Context context) throws IOException {
        List<String> out = new ArrayList<>();
        try (InputStream is = context.getAssets().open("labelmap.txt");
             BufferedReader reader = new BufferedReader(new InputStreamReader(is))) {
            String line;
            while ((line = reader.readLine()) != null) {
                String t = line.trim();
                if (!t.isEmpty()) out.add(t);
            }
        }
        return out;
    }

    /**
     * 对一帧 Bitmap 做检测，内部缩放到模型输入尺寸。
     */
    public List<DetectionResult> detect(Bitmap bitmap) {
        if (bitmap == null || interpreter == null) return new ArrayList<>();

        Bitmap scaled = Bitmap.createScaledBitmap(bitmap, inputSize, inputSize, true);
        inputBuffer.rewind();

        int[] intValues = new int[inputSize * inputSize];
        scaled.getPixels(intValues, 0, inputSize, 0, 0, inputSize, inputSize);
        if (inputQuantized) {
            for (int pixel : intValues) {
                inputBuffer.put((byte) ((pixel >> 16) & 0xFF)); // R
                inputBuffer.put((byte) ((pixel >> 8) & 0xFF));  // G
                inputBuffer.put((byte) (pixel & 0xFF));         // B
            }
        } else {
            for (int pixel : intValues) {
                inputBuffer.putFloat(((pixel >> 16) & 0xFF) / 255.0f);
                inputBuffer.putFloat(((pixel >> 8) & 0xFF) / 255.0f);
                inputBuffer.putFloat((pixel & 0xFF) / 255.0f);
            }
        }

        List<DetectionResult> results = new ArrayList<>();
        if (yoloMode) {
            float[][][] out = new float[1][yoloMaxDet][6];
            Map<Integer, Object> outputs = new HashMap<>();
            outputs.put(0, out);
            interpreter.runForMultipleInputsOutputs(new Object[]{inputBuffer}, outputs);
            for (int i = 0; i < yoloMaxDet; i++) {
                float score = out[0][i][4];
                if (score < CONF_THRESHOLD) continue;
                float xc = out[0][i][0], yc = out[0][i][1], w = out[0][i][2], h = out[0][i][3];
                // 坐标可能是像素或归一化 [0,1]，按数值自适应
                if (xc > 1.0f || yc > 1.0f) {
                    xc /= inputSize; yc /= inputSize; w /= inputSize; h /= inputSize;
                }
                float left = clamp01(xc - w / 2), top = clamp01(yc - h / 2);
                float right = clamp01(xc + w / 2), bottom = clamp01(yc + h / 2);
                if (right <= left || bottom <= top) continue;
                int cls = (int) out[0][i][5];
                String label = (cls >= 0 && cls < labels.size()) ? labels.get(cls) : ("class_" + cls);
                results.add(new DetectionResult(left, top, right, bottom, label, score));
            }
        } else {
            float[][][] boxes = new float[1][ssdMaxDet][4];
            float[][] classes = new float[1][ssdMaxDet];
            float[][] scores = new float[1][ssdMaxDet];
            float[] num = new float[1];
            Map<Integer, Object> outputs = new HashMap<>();
            outputs.put(0, boxes);
            outputs.put(1, classes);
            outputs.put(2, scores);
            outputs.put(3, num);
            interpreter.runForMultipleInputsOutputs(new Object[]{inputBuffer}, outputs);
            int count = (int) num[0];
            for (int i = 0; i < count && i < ssdMaxDet; i++) {
                float score = scores[0][i];
                if (score < CONF_THRESHOLD) continue;
                int cls = (int) classes[0][i];
                String label = (cls >= 0 && cls < labels.size()) ? labels.get(cls) : ("class_" + cls);
                // COCO SSD 输出框顺序为 ymin, xmin, ymax, xmax
                float ymin = boxes[0][i][0];
                float xmin = boxes[0][i][1];
                float ymax = boxes[0][i][2];
                float xmax = boxes[0][i][3];
                results.add(new DetectionResult(xmin, ymin, xmax, ymax, label, score));
            }
        }
        return results;
    }

    private static float clamp01(float v) {
        return v < 0f ? 0f : (v > 1f ? 1f : v);
    }

    public void close() {
        if (interpreter != null) {
            interpreter.close();
        }
    }
}

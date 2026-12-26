package org.huxerui;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;
import android.graphics.Rect;
import android.graphics.Region;
import java.nio.ByteBuffer;
import java.util.ArrayList;

final class HuxerUIBackdropFallback {
    private static final class BackdropCanvas extends Canvas {
        final Bitmap bitmap;
        final Rect sample = new Rect();
        BackdropCanvas child;

        BackdropCanvas(int width, int height) {
            this(Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888));
        }

        private BackdropCanvas(Bitmap bitmap) {
            super(bitmap);
            this.bitmap = bitmap;
        }
    }

    private final ArrayList<BackdropCanvas> slices = new ArrayList<>();
    private int recordedSlices;
    private Bitmap cropBitmap;
    private ByteBuffer buffer;
    private final Canvas cropCanvas = new Canvas();
    private final Paint opacityPaint = new Paint();
    private final Paint replacePaint = new Paint();
    private final Paint fadePaint = new Paint();
    private final Paint addPaint = new Paint();

    HuxerUIBackdropFallback() {
        replacePaint.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.SRC));
        fadePaint.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.DST_OUT));
        addPaint.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.ADD));
    }

    static boolean isBackdropCanvas(Canvas canvas) {
        return canvas instanceof BackdropCanvas;
    }

    Canvas beginCanvas(Canvas parent, int width, int height, float density, int layer, int windowClearColor,
                       boolean bootstrap, int x, int y, int sampleWidth, int sampleHeight) {
        if (layer == 0) {
            if (!(parent instanceof BackdropCanvas)) return null;
            // Nested groups must not clear an ancestor that is still being painted.
            final BackdropCanvas source = (BackdropCanvas) parent;
            if (source.child == null) source.child = new BackdropCanvas(width, height);
            final BackdropCanvas capture = source.child;
            resetCanvas(capture);
            capture.bitmap.eraseColor(0);
            capture.sample.set(x, y, x + sampleWidth, y + sampleHeight);
            capture.drawBitmap(source.bitmap, capture.sample, capture.sample, replacePaint);
            capture.setMatrix(parent.getMatrix());
            capture.clipRect(parent.getClipBounds());
            return capture;
        }
        final BackdropCanvas capture = bootstrap ? new BackdropCanvas(width, height)
                                                : acquireSlice(parent, width, height);
        resetCanvas(capture);
        capture.bitmap.eraseColor(layer == 1 ? windowClearColor : 0);
        capture.scale(density, density);
        return capture;
    }

    Bitmap finishCanvas(Canvas parent, Canvas capture, float density, float opacity) {
        final Bitmap result = ((BackdropCanvas) capture).bitmap;
        final int saved = parent.save();
        final int alpha = Math.round(opacity * 255.0f);
        if (parent instanceof BackdropCanvas) {
            parent.setMatrix(null);
            final Rect sample = ((BackdropCanvas) capture).sample;
            // The sample already includes the parent. DST_OUT and ADD interpolate premultiplied color
            // and alpha there. Exclude it from the ordinary draw below to avoid blending it twice.
            fadePaint.setAlpha(alpha);
            addPaint.setAlpha(alpha);
            parent.drawRect(sample, fadePaint);
            parent.drawBitmap(result, sample, sample, addPaint);
            parent.clipRect(sample, Region.Op.DIFFERENCE);
        } else {
            parent.scale(1.0f / density, 1.0f / density);
        }
        opacityPaint.setAlpha(alpha);
        parent.drawBitmap(result, 0.0f, 0.0f, opacityPaint);
        parent.restoreToCount(saved);
        return result;
    }

    void endDraw() {
        while (slices.size() > Math.max(1, recordedSlices)) slices.remove(slices.size() - 1);
        recordedSlices = 0;
    }

    ByteBuffer cropPixels(Canvas canvas, int left, int top, int width, int height) {
        if (!(canvas instanceof BackdropCanvas) || width <= 0 || height <= 0) {
            return null;
        }
        final Bitmap source = ((BackdropCanvas) canvas).bitmap;
        ensureCropBitmap(width, height);
        cropCanvas.setBitmap(cropBitmap);
        cropCanvas.drawBitmap(source, -left, -top, replacePaint);
        cropCanvas.setBitmap(null);
        final int bytes = cropBitmap.getByteCount();
        if (buffer == null || buffer.capacity() < bytes) {
            buffer = ByteBuffer.allocateDirect(bytes);
        }
        buffer.clear();
        cropBitmap.copyPixelsToBuffer(buffer);
        buffer.rewind();
        return buffer;
    }

    Bitmap makeBitmap(int width, int height, ByteBuffer pixels) {
        ensureCropBitmap(width, height);
        cropBitmap.copyPixelsFromBuffer(pixels);
        return cropBitmap;
    }

    void drawBitmap(Canvas canvas, Bitmap bitmap, float left, float top) {
        final int saved = canvas.save();
        canvas.setMatrix(null);
        canvas.drawBitmap(bitmap, left, top, replacePaint);
        canvas.restoreToCount(saved);
    }

    private BackdropCanvas acquireSlice(Canvas parent, int width, int height) {
        // Hardware Canvas records bitmap references across the entire draw. Software Canvas consumes them immediately.
        final int index = parent.isHardwareAccelerated() ? recordedSlices++ : 0;
        if (index == slices.size()) slices.add(new BackdropCanvas(width, height));
        BackdropCanvas slice = slices.get(index);
        if (slice.getWidth() != width || slice.getHeight() != height) {
            slice = new BackdropCanvas(width, height);
            slices.set(index, slice);
        }
        return slice;
    }

    private void ensureCropBitmap(int width, int height) {
        if (cropBitmap == null || cropBitmap.getWidth() != width || cropBitmap.getHeight() != height) {
            cropBitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        }
    }

    private static void resetCanvas(BackdropCanvas canvas) {
        canvas.setMatrix(null);
        canvas.restoreToCount(1);
        canvas.save();
    }
}

package org.huxerui;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;
import java.nio.ByteBuffer;

final class HuxerUIBackdropFallback {
    private static final class BackdropCanvas extends Canvas {
        final Bitmap bitmap;

        BackdropCanvas(int width, int height) {
            this(Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888));
        }

        private BackdropCanvas(Bitmap bitmap) {
            super(bitmap);
            this.bitmap = bitmap;
        }
    }

    private BackdropCanvas rootCanvas;
    private BackdropCanvas groupCanvas;
    private Bitmap cropBitmap;
    private ByteBuffer buffer;
    private final Canvas cropCanvas = new Canvas();
    private final Paint opacityPaint = new Paint();
    private final Paint replacePaint = new Paint();

    HuxerUIBackdropFallback() {
        replacePaint.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.SRC));
    }

    static boolean isBackdropCanvas(Canvas canvas) {
        return canvas instanceof BackdropCanvas;
    }

    Canvas beginCanvas(Canvas parent, int width, int height, float density, int layer, boolean bootstrap) {
        final boolean group = layer == 0;
        final BackdropCanvas capture;
        if (group && (parent instanceof BackdropCanvas)) {
            if (groupCanvas == null || groupCanvas.bitmap.getWidth() != width ||
                    groupCanvas.bitmap.getHeight() != height) {
                groupCanvas = new BackdropCanvas(width, height);
            }
            capture = groupCanvas;
            resetCanvas(capture);
            capture.bitmap.eraseColor(0);
            capture.setMatrix(parent.getMatrix());
            capture.clipRect(parent.getClipBounds());
        } else if (!group && !bootstrap) {
            if (rootCanvas == null || rootCanvas.bitmap.getWidth() != width ||
                    rootCanvas.bitmap.getHeight() != height) {
                rootCanvas = new BackdropCanvas(width, height);
            }
            capture = rootCanvas;
            resetCanvas(capture);
            if (layer == 1) {
                capture.drawColor(0xFFF7F8FA);
            } else {
                capture.bitmap.eraseColor(0);
            }
            capture.scale(density, density);
        } else {
            capture = new BackdropCanvas(width, height);
            if (group) {
                capture.setMatrix(parent.getMatrix());
                capture.clipRect(parent.getClipBounds());
            } else {
                if (layer == 1) {
                    capture.drawColor(0xFFF7F8FA);
                }
                capture.scale(density, density);
            }
        }
        return capture;
    }

    Bitmap finishCanvas(Canvas parent, Canvas capture, float density, float opacity) {
        final Bitmap result = ((BackdropCanvas) capture).bitmap;
        final int saved = parent.save();
        if (parent instanceof BackdropCanvas) {
            parent.setMatrix(null);
        } else {
            parent.scale(1.0f / density, 1.0f / density);
        }
        opacityPaint.setAlpha(Math.round(opacity * 255.0f));
        parent.drawBitmap(result, 0.0f, 0.0f, opacityPaint);
        parent.restoreToCount(saved);
        return result;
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

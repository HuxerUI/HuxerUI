package org.huxerui;

import android.graphics.Bitmap;
import android.graphics.BlurMaskFilter;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;
import android.graphics.RectF;
import android.graphics.Region;
import android.os.Build;
import android.util.ArraySet;
import android.util.LruCache;

final class HuxerUIShadowRenderer {
    private static final int MINIMUM_CACHE_BYTES = 4 * 1024 * 1024;
    private static final int MAXIMUM_CACHE_BYTES = 8 * 1024 * 1024;

    private final Paint shadowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint erasePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint bitmapPaint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final Path outline = new Path();
    private final RectF destination = new RectF();
    private final RectF caster = new RectF();
    private final float density;
    private final LruCache<ShadowKey, Bitmap> cache;
    private final ArraySet<Bitmap> frameMasks = new ArraySet<>();
    private int frameBytes;

    HuxerUIShadowRenderer(float density) {
        this.density = density;
        erasePaint.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.DST_OUT));
        // A full-height panel at high density can need more than 3 MiB for its alpha mask.
        long adaptiveBytes = Runtime.getRuntime().maxMemory() / 64L;
        int cacheBytes = (int) Math.max(MINIMUM_CACHE_BYTES, Math.min(MAXIMUM_CACHE_BYTES, adaptiveBytes));
        cache = new LruCache<ShadowKey, Bitmap>(cacheBytes) {
            @Override
            protected int sizeOf(ShadowKey key, Bitmap bitmap) {
                return bitmap.getAllocationByteCount();
            }
        };
    }

    void clear() {
        endFrame();
        cache.evictAll();
    }

    void endFrame() {
        frameMasks.clear();
        frameBytes = 0;
    }

    void draw(Canvas canvas, float x, float y, float width, float height, int color, float blurRadius,
            float cornerRadius, float offsetX, float offsetY, float spread, float originalRadius) {
        if (width <= 0.0F || height <= 0.0F || (color >>> 24) == 0) {
            return;
        }
        // HWUI handles uniform round rects directly. Leave room for masks of arbitrary paths.
        boolean direct = Build.VERSION.SDK_INT >= Build.VERSION_CODES.P && canvas.isHardwareAccelerated();
        if (!direct && blurRadius > 0.0F && drawCachedShadow(canvas, x, y, color, new ShadowKey(null, null,
                width, height, blurRadius, offsetX, offsetY, cornerRadius, spread, originalRadius))) {
            return;
        }
        outline.rewind();
        outline.addRoundRect(x - offsetX + spread, y - offsetY + spread,
                x + width - offsetX - spread, y + height - offsetY - spread,
                originalRadius, originalRadius, Path.Direction.CW);
        caster.set(x, y, x + width, y + height);
        int saveCount = canvas.save();
        excludeOutline(canvas, outline);
        prepareShadow(canvas, caster, color, blurRadius);
        canvas.drawRoundRect(caster, cornerRadius, cornerRadius, shadowPaint);
        shadowPaint.clearShadowLayer();
        canvas.restoreToCount(saveCount);
    }

    void drawPath(Canvas canvas, Path path, Path excludedPath, RectF bounds, int color, float offsetX, float offsetY,
            float blurRadius) {
        if (bounds.isEmpty() || (color >>> 24) == 0) {
            return;
        }
        if (blurRadius > 0.0F && drawCachedShadow(canvas, bounds.left + offsetX, bounds.top + offsetY, color,
                new ShadowKey(path, excludedPath, bounds.width(), bounds.height(), blurRadius, offsetX, offsetY,
                        0.0F, 0.0F, 0.0F))) {
            return;
        }
        int saveCount = canvas.save();
        excludeOutline(canvas, excludedPath);
        canvas.translate(offsetX, offsetY);
        prepareShadow(canvas, bounds, color, blurRadius);
        canvas.drawPath(path, shadowPaint);
        shadowPaint.clearShadowLayer();
        canvas.restoreToCount(saveCount);
    }

    private boolean drawCachedShadow(Canvas canvas, float x, float y, int color, ShadowKey key) {
        int width = (int) Math.ceil((key.width + key.blurRadius * 2) * density);
        int height = (int) Math.ceil((key.height + key.blurRadius * 2) * density);
        long bytes = ((width + 3L) & ~3L) * height;
        if (width <= 0 || height <= 0 || bytes > cache.maxSize()
                || width > canvas.getMaximumBitmapWidth() || height > canvas.getMaximumBitmapHeight()) {
            return false;
        }
        Bitmap bitmap = cache.get(key);
        if (bitmap == null) {
            // Evicting masks used earlier in this frame forces the same sequence of misses on every replay.
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P && frameBytes + bytes > cache.maxSize()) {
                return false;
            }
            try {
                bitmap = createShadowBitmap(key, x, y, width, height);
            } catch (OutOfMemoryError ignored) {
                return false;
            }
            cache.put(key, bitmap);
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P && frameMasks.add(bitmap)) {
            frameBytes += bitmap.getAllocationByteCount();
        }
        float left = x - key.blurRadius;
        float top = y - key.blurRadius;
        destination.set(left, top, left + bitmap.getWidth() / density, top + bitmap.getHeight() / density);
        bitmapPaint.setColor(color);
        canvas.drawBitmap(bitmap, null, destination, bitmapPaint);
        return true;
    }

    private Bitmap createShadowBitmap(ShadowKey key, float x, float y, int width, int height) {
        Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ALPHA_8);
        Canvas canvas = new Canvas(bitmap);
        canvas.scale(density, density);
        canvas.translate(key.blurRadius, key.blurRadius);
        Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        paint.setMaskFilter(new BlurMaskFilter(key.blurRadius / 3.0F, BlurMaskFilter.Blur.NORMAL));

        // Exclude the unshifted outline once. Applying clipOutPath on every frame can upload a screen-sized mask.
        if (key.path != null) {
            canvas.translate(key.offsetX - x, key.offsetY - y);
            canvas.drawPath(key.path, paint);
            canvas.translate(-key.offsetX, -key.offsetY);
            canvas.drawPath(key.excludedPath, erasePaint);
        } else {
            canvas.drawRoundRect(0, 0, key.width, key.height, key.cornerRadius, key.cornerRadius, paint);
            canvas.translate(-key.offsetX, -key.offsetY);
            canvas.drawRoundRect(key.spread, key.spread, key.width - key.spread, key.height - key.spread,
                    key.originalRadius, key.originalRadius, erasePaint);
        }
        return bitmap;
    }

    @SuppressWarnings("deprecation")
    private static void excludeOutline(Canvas canvas, Path excludedPath) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            canvas.clipOutPath(excludedPath);
        } else {
            canvas.clipPath(excludedPath, Region.Op.DIFFERENCE);
        }
    }

    private void prepareShadow(Canvas canvas, RectF bounds, int color, float blurRadius) {
        if (blurRadius <= 0.0F) {
            shadowPaint.setColor(color);
            return;
        }
        // Keep the opaque source outside the clip. Only the shadow is translated back into view.
        float shift = bounds.width() + blurRadius + 1.0F;
        canvas.clipRect(bounds.left - blurRadius, bounds.top - blurRadius,
                bounds.right + blurRadius, bounds.bottom + blurRadius);
        canvas.translate(shift, 0.0F);
        shadowPaint.setColor(0xFF000000);
        shadowPaint.setShadowLayer(blurRadius / 3.0F, -shift, 0.0F, color);
    }

    // HuxerUIView interns immutable paths. Tint and canvas translation do not change the mask.
    private static final class ShadowKey {
        final Path path;
        final Path excludedPath;
        final float width;
        final float height;
        final float blurRadius;
        final float offsetX;
        final float offsetY;
        final float cornerRadius;
        final float spread;
        final float originalRadius;

        ShadowKey(Path path, Path excludedPath, float width, float height, float blurRadius,
                float offsetX, float offsetY, float cornerRadius, float spread, float originalRadius) {
            this.path = path;
            this.excludedPath = excludedPath;
            this.width = width;
            this.height = height;
            this.blurRadius = blurRadius;
            this.offsetX = offsetX;
            this.offsetY = offsetY;
            this.cornerRadius = cornerRadius;
            this.spread = spread;
            this.originalRadius = originalRadius;
        }

        @Override
        public boolean equals(Object other) {
            if (this == other) {
                return true;
            }
            if (!(other instanceof ShadowKey)) {
                return false;
            }
            ShadowKey key = (ShadowKey) other;
            return path == key.path && excludedPath == key.excludedPath
                    && Float.compare(width, key.width) == 0 && Float.compare(height, key.height) == 0
                    && Float.compare(blurRadius, key.blurRadius) == 0 && Float.compare(offsetX, key.offsetX) == 0
                    && Float.compare(offsetY, key.offsetY) == 0 && Float.compare(cornerRadius, key.cornerRadius) == 0
                    && Float.compare(spread, key.spread) == 0 && Float.compare(originalRadius, key.originalRadius) == 0;
        }

        @Override
        public int hashCode() {
            int result = System.identityHashCode(path);
            result = 31 * result + System.identityHashCode(excludedPath);
            result = 31 * result + Float.floatToIntBits(width);
            result = 31 * result + Float.floatToIntBits(height);
            result = 31 * result + Float.floatToIntBits(blurRadius);
            result = 31 * result + Float.floatToIntBits(offsetX);
            result = 31 * result + Float.floatToIntBits(offsetY);
            result = 31 * result + Float.floatToIntBits(cornerRadius);
            result = 31 * result + Float.floatToIntBits(spread);
            return 31 * result + Float.floatToIntBits(originalRadius);
        }
    }
}

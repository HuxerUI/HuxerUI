package org.huxerui;

import android.app.Activity;
import android.app.Instrumentation;
import android.os.Bundle;
import android.os.Build;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.text.Layout;
import android.text.TextPaint;

import java.lang.reflect.Method;

/** Android-runtime regression checks; host checks require the matching native HuxerUI library. */
public final class HuxerUIRuntimeTest extends Instrumentation {
    static {
        System.loadLibrary("huxerui");
    }

    @Override
    public void onCreate(Bundle arguments) {
        super.onCreate(arguments);
        start();
    }

    @Override
    public void onStart() {
        assertions = 0;
        Bundle status = new Bundle();
        status.putString("class", getClass().getName());
        status.putString("test", "androidRuntime");
        status.putInt("numtests", 1);
        status.putInt("current", 1);
        sendStatus(1, status);
        Bundle result = new Bundle();
        try {
            verifyHostFocusHighlight();
            verifyGradientBrushes();
            verifyOuterShadows();
            verifyGeometry();
            int notificationAssertions = HuxerUILocalNotificationTest.verify(getTargetContext());
            int systemTaskAssertions = HuxerUISystemTasksTest.verify(this);
            sendStatus(0, status);
            result.putString("stream",
                    "HuxerUI Android runtime: " + (assertions + notificationAssertions + systemTaskAssertions)
                            + " assertions passed\n");
        } catch (Throwable error) {
            String stack = android.util.Log.getStackTraceString(error);
            status.putString("stack", stack);
            sendStatus(-2, status);
            result.putString("stream", stack);
        }
        finish(Activity.RESULT_OK, result);
    }

    private static int assertions;

    private void verifyHostFocusHighlight() {
        final Throwable[] failure = new Throwable[1];
        runOnMainSync(() -> {
            try {
                HuxerUIView host = new HuxerUIView(getTargetContext());
                check(host.isFocusable(), "The host must remain focusable for keyboard input");
                check(host.isFocusableInTouchMode(), "The host must remain focusable in touch mode for IME input");
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    check(!host.getDefaultFocusHighlightEnabled(),
                            "Android default focus highlighting must not cover the HuxerUI host");
                }
            } catch (Throwable error) {
                // Report main-thread setup and assertion failures through the instrumentation result.
                failure[0] = error;
            }
        });
        if (failure[0] != null) {
            throw new AssertionError("HuxerUI host focus regression failed", failure[0]);
        }
    }

    private static void check(boolean value, String message) {
        ++assertions;
        if (!value) {
            throw new AssertionError(message);
        }
    }

    private void verifyGradientBrushes() {
        final Throwable[] failure = new Throwable[1];
        runOnMainSync(() -> {
            Bitmap target = Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888);
            try {
                HuxerUIView host = new HuxerUIView(getTargetContext());
                Method draw = HuxerUIView.class.getDeclaredMethod("drawBrushRect", Canvas.class, float.class,
                        float.class, float.class, float.class, int.class, int.class, float[].class, float[].class,
                        int[].class, float.class);
                draw.setAccessible(true);
                Canvas canvas = new Canvas(target);
                float[] geometry = {0.0F, 0.0F, 1.0F, 0.0F, 8.0F, 0.0F, 0.0F, 8.0F, 0.0F, 0.0F};
                float[] stops = {0.0F, 1.0F};
                draw.invoke(host, canvas, 0.0F, 0.0F, 8.0F, 8.0F, 2, 0, geometry, stops,
                        new int[] {0xFFFF0000, 0xFF0000FF}, 0.0F);
                check((target.getPixel(4, 4) >>> 24) == 255, "Gradient alpha comes from its stops");
                check(((target.getPixel(0, 4) >>> 16) & 255) > (target.getPixel(0, 4) & 255),
                        "Linear gradient retains its starting color");
                check((target.getPixel(7, 4) & 255) > ((target.getPixel(7, 4) >>> 16) & 255),
                        "Linear gradient retains its ending color");
                target.eraseColor(0);
                geometry[0] = 0.5F;
                geometry[1] = 0.5F;
                geometry[2] = 0.5F;
                geometry[3] = 0.5F;
                draw.invoke(host, canvas, 0.0F, 0.0F, 8.0F, 8.0F, 3, 0, geometry, stops,
                        new int[] {0x40FF0000, 0x400000FF}, 0.0F);
                check((target.getPixel(4, 4) >>> 24) == 64, "Radial gradient preserves translucent stop alpha");
            } catch (Throwable error) {
                failure[0] = error;
            } finally {
                target.recycle();
            }
        });
        if (failure[0] != null) {
            throw new AssertionError("Android gradient brush checks failed", failure[0]);
        }
    }

    private static void verifyOuterShadows() {
        Bitmap target = Bitmap.createBitmap(64, 48, Bitmap.Config.ARGB_8888);
        class ShadowCanvas extends Canvas {
            Bitmap mask;

            ShadowCanvas() {
                super(target);
            }

            @Override
            public void drawBitmap(Bitmap bitmap, Rect source, RectF destination, Paint paint) {
                mask = bitmap;
                super.drawBitmap(bitmap, source, destination, paint);
            }
        }
        ShadowCanvas canvas = new ShadowCanvas();
        HuxerUIShadowRenderer shadows = new HuxerUIShadowRenderer(1.0F);
        try {
            shadows.draw(canvas, 14, 10, 28, 24, 0xffff0000, 6, 5, 4, 0, 2, 3);
            Bitmap rounded = canvas.mask;
            check(rounded != null && rounded.getPixel(27, 18) == 0, "The cached mask excludes the original rectangle");
            check(target.getPixel(35, 22) == 0 && target.getPixel(37, 22) != 0, "Spread preserves the inner edge");
            canvas.mask = null;
            target.eraseColor(0);
            shadows.draw(canvas, 22, 10, 28, 24, 0xff0000ff, 6, 5, 4, 0, 2, 3);
            check(canvas.mask == rounded && (target.getPixel(45, 22) & 255) == 255, "Moving and tinting reuse masks");
            target.eraseColor(0);
            shadows.draw(canvas, 14, 10, 28, 24, 0xffff0000, 6, 5, -4, 0, 2, 3);
            check(target.getPixel(37, 22) == 0, "Changing the offset moves the excluded rectangle");

            canvas.mask = null;
            target.eraseColor(0);
            shadows.draw(canvas, 12, 12, 4096, 4096, 0xff000000, 6, 0, -4, 0, 0, 0);
            check(canvas.mask == null && target.getPixel(13, 22) != 0, "Oversized shadows draw outside the cache");

            Path path = new Path();
            RectF bounds = new RectF(12, 12, 36, 32);
            path.addRoundRect(bounds, 3, 3, Path.Direction.CW);
            target.eraseColor(0);
            shadows.drawPath(canvas, path, path, bounds, 0xff000000, 4, 0, 6);
            Bitmap mask = canvas.mask;
            check(mask != null && mask.getPixel(25, 16) == 0, "The path exclusion is baked into the mask");
            check(target.getPixel(35, 22) == 0 && target.getPixel(37, 22) != 0, "Offset path shadows stay outside");
            canvas.mask = null;
            canvas.translate(6, 0);
            shadows.drawPath(canvas, path, path, bounds, 0xff000000, 4, 0, 6);
            check(canvas.mask == mask, "Translating a path reuses its shadow");
            Path outline = new Path();
            outline.addRect(12, 12, 39, 32, Path.Direction.CW);
            target.eraseColor(0);
            shadows.drawPath(canvas, path, outline, bounds, 0xff000000, 4, 0, 6);
            check(target.getPixel(43, 22) == 0, "Changing only the excluded path invalidates the mask");

            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                // Each mask fits on its own, but three together exceed even the largest cache.
                shadows.endFrame();
                shadows.draw(canvas, 12, 12, 1800, 1800, 0xff000000, 6, 0, -4, 0, 0, 0);
                Bitmap panel = canvas.mask;
                shadows.draw(canvas, 12, 12, 1800, 1800, 0xff000000, 6, 0, -5, 0, 0, 0);
                canvas.mask = null;
                shadows.draw(canvas, 12, 12, 1800, 1800, 0xff000000, 6, 0, -6, 0, 0, 0);
                check(canvas.mask == null, "Cache pressure falls back without evicting this frame's masks");
                shadows.endFrame();
                shadows.draw(canvas, 12, 12, 1800, 1800, 0xff000000, 6, 0, -4, 0, 0, 0);
                check(panel != null && canvas.mask == panel, "A busy frame keeps the first shadow for the next frame");
            }
        } finally {
            target.recycle();
        }
    }

    private static HuxerUITextLayout layout(String text, float width, Layout.Alignment alignment, boolean wrap,
                                            int direction) {
        Typeface typeface = Typeface.MONOSPACE;
        TextPaint paint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        paint.setTypeface(typeface);
        paint.setTextSize(20.25F);
        return new HuxerUITextLayout(text, paint, width, alignment, wrap, direction);
    }

    private static float[] caret(HuxerUITextLayout layout, int offset, boolean upstream) throws Exception {
        Method method = HuxerUITextLayout.class.getDeclaredMethod("caret", long.class, boolean.class);
        method.setAccessible(true);
        return (float[]) method.invoke(layout, (long) offset, upstream);
    }

    private static long hit(HuxerUITextLayout layout, float[] caret) throws Exception {
        Method method = HuxerUITextLayout.class.getDeclaredMethod("hitTest", float.class, float.class);
        method.setAccessible(true);
        return (long) method.invoke(layout, caret[0], caret[1] + caret[3] * 0.5F);
    }

    private static float[] range(HuxerUITextLayout layout, int start, int end) throws Exception {
        Method method = HuxerUITextLayout.class.getDeclaredMethod("range", long.class, long.class);
        method.setAccessible(true);
        return (float[]) method.invoke(layout, (long) start, (long) end);
    }

    private static void verifyGeometry() throws Exception {
        for (int direction : new int[] {1, 2}) {
            String text = direction == 1 ? "abcdefghijklm" : "אבגדהוזחטיכלמ";
            for (Layout.Alignment alignment :
                 new Layout.Alignment[] {Layout.Alignment.ALIGN_NORMAL, Layout.Alignment.ALIGN_CENTER,
                                         Layout.Alignment.ALIGN_OPPOSITE}) {
                HuxerUITextLayout layout = layout(text, 62.0F, alignment, true, direction);
                int boundary = 1;
                while (boundary < text.length() && caret(layout, boundary, false)[1] == caret(layout, 0, false)[1]) {
                    ++boundary;
                }
                check(boundary < text.length(), "Expected automatic wrapping");
                float[] before = caret(layout, boundary, true);
                float[] after = caret(layout, boundary, false);
                check(before[1] < after[1], "Upstream must stay on the preceding visual line");
                long encoded = hit(layout, before);
                check(encoded == -(long) boundary - 1L,
                      "Soft-wrap hit must preserve upstream affinity: " + direction + " / " + boundary + " / " + encoded
                              + " / " + before[0]);
            }
        }
        for (String separator : new String[] {"\n", "\r\n"}) {
            HuxerUITextLayout layout =
                    layout("abc" + separator + "xyz", 200.0F, Layout.Alignment.ALIGN_NORMAL, true, 1);
            int offset = 3 + separator.length();
            float[] before = caret(layout, offset, true);
            float[] after = caret(layout, offset, false);
            check(before[0] == after[0] && before[1] == after[1], "Hard breaks must not move the caret backwards");
        }
        String bidi = "abc אבג xyz";
        for (Layout.Alignment alignment : new Layout.Alignment[] {
                     Layout.Alignment.ALIGN_NORMAL, Layout.Alignment.ALIGN_CENTER, Layout.Alignment.ALIGN_OPPOSITE}) {
            HuxerUITextLayout layout = layout(bidi, 300.0F, alignment, false, 1);
            for (int offset = 0; offset <= bidi.length(); ++offset) {
                for (boolean upstream : new boolean[] {false, true}) {
                    float[] position = caret(layout, offset, upstream);
                    long encoded = hit(layout, position);
                    float[] resolved = caret(layout, (int) (encoded < 0 ? -encoded - 1 : encoded), encoded < 0);
                    check(Math.abs(position[0] - resolved[0]) < 0.1F && position[1] == resolved[1],
                          "Bidi caret geometry must round-trip at offset " + offset + " / " + alignment);
                }
            }
            check(range(layout, 2, 5).length >= 8, "Disjoint bidi selection fragments must remain separate");
        }
        HuxerUITextLayout emoji = layout("a\u0301👩‍💻b", 300.0F, Layout.Alignment.ALIGN_NORMAL, false, 1);
        float[] selected = range(emoji, 2, 7);
        check(selected.length >= 4 && selected[2] > 0.0F, "Emoji selection must retain nonempty geometry");
        HuxerUITextLayout fractional = layout("abc", 300.0F, Layout.Alignment.ALIGN_NORMAL, false, 1);
        float[] fragment = range(fractional, 0, 1);
        float[] leading = caret(fractional, 0, false);
        float[] trailing = caret(fractional, 1, true);
        check(fragment.length == 4 && Math.abs(fragment[0] - leading[0]) <= 1.0F / 64.0F
                      && Math.abs(fragment[0] + fragment[2] - trailing[0]) <= 1.0F / 64.0F,
              "Region conversion must preserve subpixel selection edges");
        StringBuilder longText = new StringBuilder();
        for (int line = 0; line < 1000; ++line) {
            longText.append("abc\n");
        }
        HuxerUITextLayout longLayout = layout(longText.toString(), 300.0F, Layout.Alignment.ALIGN_NORMAL, false, 1);
        float[] tail = range(longLayout, longText.length() - 4, longText.length() - 1);
        check(tail.length >= 4 && tail[1] > 10000.0F, "Selection must preserve the origin of distant lines");
    }
}

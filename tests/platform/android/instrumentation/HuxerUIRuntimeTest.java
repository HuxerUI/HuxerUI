package org.huxerui;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.ClipData;
import android.content.ClipDescription;
import android.content.Context;
import android.net.Uri;
import android.os.Bundle;
import android.os.Build;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.HardwareRenderer;
import android.graphics.Insets;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.RectF;
import android.graphics.RenderNode;
import android.graphics.Typeface;
import android.hardware.HardwareBuffer;
import android.media.Image;
import android.media.ImageReader;
import android.text.Layout;
import android.text.TextPaint;
import android.view.WindowInsets;
import android.view.WindowInsetsAnimation;

import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.util.Collections;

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
            verifyWindowHost();
            verifyFileDragClip();
            verifyContentDragClip();
            verifyGradientBrushes();
            verifyShadowAlignment();
            verifyBackdropSlices();
            verifyHardwareBackdrop();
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

    private void verifyWindowHost() {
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
                host.setBackgroundColor(0xFF131315);
                check(host.resolveWindowClearColor() == 0xFF131315, "The window background must override the theme");
                host.setBackgroundColor(Color.TRANSPARENT);
                check(Color.alpha(host.resolveWindowClearColor()) == 255, "The window clear must remain opaque");
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) verifyKeyboardAnimation(host);
            } catch (Throwable error) {
                // Report main-thread setup and assertion failures through the instrumentation result.
                failure[0] = error;
            }
        });
        if (failure[0] != null) {
            throw new AssertionError("HuxerUI window host regression failed", failure[0]);
        }
    }

    private static WindowInsets keyboardInsets(int bottom) {
        return new WindowInsets.Builder().setInsets(WindowInsets.Type.ime(), Insets.of(0, 0, 0, bottom)).build();
    }

    private static void verifyKeyboardAnimation(HuxerUIView host) {
        HuxerUIView.KeyboardAnimation callback = new HuxerUIView.KeyboardAnimation(host);
        WindowInsetsAnimation show = new WindowInsetsAnimation(WindowInsets.Type.ime(), null, 240);
        WindowInsetsAnimation hide = new WindowInsetsAnimation(WindowInsets.Type.ime(), null, 240);
        callback.onPrepare(show);
        host.dispatchApplyWindowInsets(keyboardInsets(480));
        check(host.resizeImeInset(900, 0) == 0, "The destination inset must not shrink the first frame");
        callback.onProgress(keyboardInsets(220), Collections.singletonList(show));
        check(host.resizeImeInset(900, 0) == 220, "Resize must follow the visible keyboard");
        check(host.resizeImeInset(900, 40) == 180, "Only the overlapping part of an embedded host should resize");

        callback.onPrepare(hide);
        host.dispatchApplyWindowInsets(keyboardInsets(0));
        callback.onEnd(show);
        check(host.resizeImeInset(900, 0) == 220, "Ending a replaced animation must not jump to the destination");
        callback.onProgress(keyboardInsets(90), Collections.singletonList(hide));
        check(host.resizeImeInset(900, 0) == 90, "Resize must follow the closing keyboard");
        callback.onEnd(hide);
        check(host.resizeImeInset(900, 0) == 0, "The final inset must apply without a last progress callback");
        host.dispatchApplyWindowInsets(keyboardInsets(320));
        check(host.resizeImeInset(900, 0) == 320, "Non-animated insets must apply immediately");
    }

    private void verifyContentDragClip() throws Exception {
        Context context = getTargetContext();
        String link = "https://example.org/guide";
        String title = "文档 📎";
        byte[] plain = title.getBytes(StandardCharsets.UTF_8);
        byte[] html = "<b>文档 📎</b>".getBytes(StandardCharsets.UTF_8);
        byte[] url = link.getBytes(StandardCharsets.UTF_8);
        String[] linkTypes = {"text/uri-list"};
        ClipData direct = HuxerUIApplication.dragClip(context, plain, html, linkTypes, new byte[][]{url});
        check(direct.getItemCount() == 1, "Representations must share one ClipData item");
        ClipData.Item item = direct.getItemAt(0);
        check(title.contentEquals(item.getText()), "Dragged plain text must retain Unicode");
        check("<b>文档 📎</b>".equals(item.getHtmlText()), "HTML must keep its plain alternative");
        check(Uri.parse(link).equals(item.getUri()), "An ordinary link must not need a grant");
        check(HuxerUIApplication.dragClip(context, null, html, linkTypes, new byte[][]{url}) == null,
                "ClipData cannot publish HTML without text");

        String[] types = {"image/png", "text/uri-list", "application/x-huxerui-test"};
        byte[][] data = {{1, 2, 3}, url, {0, -1, 0}};
        ClipData offered = HuxerUIApplication.dragClip(context, plain, html, types, data);
        Uri provider = offered.getItemAt(0).getUri();
        try {
            check("content".equals(provider.getScheme()), "Binary content must use a grantable URI");
            for (int i = 0; i < types.length; ++i) {
                check(offered.getDescription().hasMimeType(types[i]), "ClipDescription must advertise each stream");
                try (android.content.res.AssetFileDescriptor stream = context.getContentResolver()
                        .openTypedAssetFileDescriptor(provider, types[i], null);
                     java.io.InputStream input = stream.createInputStream()) {
                    for (byte value : data[i]) check(input.read() == (value & 255), "Changed transfer byte");
                    check(input.read() == -1, "Unexpected trailing data");
                }
            }
        } finally {
            HuxerUIApplication.releaseDragClip(provider);
        }
        check(context.getContentResolver().getType(provider) == null, "Released drag data must be inaccessible");
    }

    private void verifyFileDragClip() throws Exception {
        Context context = getTargetContext();
        Uri[] uris = new Uri[3];
        try {
            uris[0] = HuxerUIApplication.ExternalFileProvider.publishDrag(context, 1, 0, null, "a.txt", "text/plain");
            uris[1] = HuxerUIApplication.ExternalFileProvider.publishDrag(context, 1, 1, null, "b.png", "image/png");
            uris[2] = HuxerUIApplication.ExternalFileProvider.publishDrag(context, 1, 2, null, "c.txt", "text/plain");
            ClipData clip = HuxerUIExternalDrop.Source.createClip(context.getContentResolver(), uris);
            check(clip.getItemCount() == uris.length, "A drag must include every file");
            for (int i = 0; i < uris.length; ++i) {
                check(uris[i].equals(clip.getItemAt(i).getUri()), "File drag order must match the source");
            }
            ClipDescription description = clip.getDescription();
            check(description.hasMimeType("image/png"), "Later files must contribute MIME types on API 24 and 25");
            String[] textTypes = description.filterMimeTypes("text/plain");
            check(textTypes != null && textTypes.length == 1, "Repeated MIME types must appear once");
        } finally {
            for (Uri uri : uris) {
                if (uri != null) HuxerUIApplication.ExternalFileProvider.releaseDrag(uri);
            }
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
                        int[].class, float.class, float.class, float.class, float.class);
                draw.setAccessible(true);
                Canvas canvas = new Canvas(target);
                float[] geometry = {0.0F, 0.0F, 1.0F, 0.0F, 8.0F, 0.0F, 0.0F, 8.0F, 0.0F, 0.0F};
                float[] stops = {0.0F, 1.0F};
                draw.invoke(host, canvas, 0.0F, 0.0F, 8.0F, 8.0F, 2, 0, geometry, stops,
                        new int[] {0xFFFF0000, 0xFF0000FF}, 0.0F, 4.0F, 0.0F, 4.0F);
                check(target.getPixel(0, 0) != 0 && target.getPixel(7, 0) == 0
                                && target.getPixel(7, 7) != 0 && target.getPixel(0, 7) == 0,
                        "Gradient preserves each corner in clockwise order");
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
                        new int[] {0x40FF0000, 0x400000FF}, 0.0F, 0.0F, 0.0F, 0.0F);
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

    private static void verifyShadowAlignment() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.P) return;
        HuxerUIShadowRenderer renderer = new HuxerUIShadowRenderer(2.0F);
        RectF bounds = new RectF(0, 0, 80, 120);
        Path path = new Path();
        path.addRect(bounds, Path.Direction.CW);
        class ShadowCanvas extends Canvas {
            boolean hardware = true;
            boolean excluded;
            float dx;
            float dy;

            @Override
            public boolean isHardwareAccelerated() {
                return hardware;
            }

            @Override
            public boolean clipOutPath(Path outline) {
                excluded = outline == path;
                return true;
            }

            @Override
            public void translate(float x, float y) {
                // Only the first translation after exclusion positions the shadow mask.
                if (excluded) {
                    dx = x;
                    dy = y;
                    excluded = false;
                }
            }

            void verify(float blur, float origin, float x, float y) {
                dx = dy = Float.NaN;
                renderer.drawPath(this, path, path, bounds, 0x80000000, 1.125F, -0.5F, blur, origin, origin - 0.5F);
                check(dx == x && dy == y, "Only broad hardware shadow masks may align to half pixels");
                check(getSaveCount() == 1, "Shadow translation must not affect subsequent drawing");
            }
        }
        ShadowCanvas canvas = new ShadowCanvas();
        canvas.verify(16.0F, 0.125F, 1.1875F, -0.5625F);
        canvas.verify(15.0F, 0.125F, 1.125F, -0.5F);
        canvas.verify(0.0F, 0.125F, 1.125F, -0.5F);
        canvas.verify(16.0F, Float.NaN, 1.125F, -0.5F);
        canvas.hardware = false;
        canvas.verify(16.0F, 0.125F, 1.125F, -0.5F);
    }

    private static void verifyBackdropSlices() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return;
        HuxerUIBackdropFallback fallback = new HuxerUIBackdropFallback();
        int[] colors = {0xFFFF0000, 0xFF00FF00, 0xFF0000FF};
        Bitmap[] slices = new Bitmap[colors.length];
        RenderNode node = new RenderNode("Backdrop slices");
        Canvas parent = node.beginRecording(3, 1);
        Paint paint = new Paint();
        for (int i = 0; i < colors.length; ++i) {
            Canvas slice = fallback.beginCanvas(parent, 3, 1, 1.0F, i == 0 ? 1 : 2, 0xFF131315, false, 0, 0, 0, 0);
            paint.setColor(colors[i]);
            slice.drawRect(0, 0, 1, 1, paint);
            slices[i] = fallback.finishCanvas(parent, slice, 1.0F, 1.0F);
            check(slices[i].getPixel(2, 0) == (i == 0 ? 0xFF131315 : 0), "Incorrect backdrop slice background");
        }
        node.endRecording();
        fallback.endDraw();

        // Hardware playback reads these pixels only after all slices have been recorded.
        for (int i = 0; i < colors.length; ++i) {
            check(slices[i].getPixel(0, 0) == colors[i], "A later backdrop slice overwrote an earlier slice");
        }
        parent = node.beginRecording(3, 1);
        Canvas overlay = fallback.beginCanvas(parent, 3, 1, 1.0F, 2, 0xFF131315, false, 0, 0, 0, 0);
        Bitmap next = fallback.finishCanvas(parent, overlay, 1.0F, 1.0F);
        node.endRecording();
        fallback.endDraw();
        check(next == slices[0] && next.getPixel(0, 0) == 0, "The next draw must reuse and clear the first slice");
    }

    private static void recordOpaqueBackdrop(HuxerUIBackdropRenderer backdrop, Canvas output) {
        backdrop.beginSlice(true);
        Canvas content = backdrop.beginPart(1, 0, 32, 60, 32);
        Paint paint = new Paint();
        paint.setColor(Color.BLACK);
        content.drawRect(0, 32, 60, 64, paint);
        paint.setColor(Color.WHITE);
        content.drawRect(20, 32, 40, 64, paint);

        // Both clips read the same batch. The right edge also samples the window background.
        backdrop.prepareBlur(0, 32, 80, 32, 4.0F);
        for (int x : new int[] {20, 60}) {
            Canvas effect = backdrop.beginPart(0, x - 8, 32, 16, 32);
            effect.clipRect(x - 8, 32, x + 8, 64);
            backdrop.drawBlur(effect);
        }
        backdrop.finishSlice(output);
    }

    private static void verifyHardwareBackdrop() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) return;
        HuxerUIBackdropRenderer backdrop = new HuxerUIBackdropRenderer(1.0F, Color.RED);
        RenderNode root = new RenderNode("Backdrop output");
        root.setPosition(0, 0, 80, 64);
        Canvas output = root.beginRecording(80, 64);
        recordOpaqueBackdrop(backdrop, output);
        backdrop.beginSlice(false);
        Canvas content = backdrop.beginPart(2, 0, 0, 64, 32);
        Paint paint = new Paint();
        paint.setColor(0x80FF0000);
        content.drawRect(0, 0, 32, 32, paint);
        paint.setColor(0x800000FF);
        content.drawRect(32, 0, 64, 32, paint);

        backdrop.pushGroup(0, 0, 64, 32, 0.5F);
        backdrop.pushGroup(0, 0, 64, 32, 0.5F);
        backdrop.prepareBlur(0, 0, 64, 32, 4.0F);
        Canvas effect = backdrop.beginPart(0, 16, 0, 32, 32);
        effect.clipRect(16, 0, 48, 32);
        backdrop.drawBlur(effect);
        backdrop.popGroup();
        backdrop.popGroup();
        backdrop.finishSlice(output);
        backdrop.beginSlice(false);
        backdrop.beginPart(3, 64, 0, 16, 32).drawColor(0xFF00FF00);
        backdrop.finishSlice(output);
        root.endRecording();
        backdrop.endDraw();

        // Read the combined result only after HWUI has recorded every slice.
        long usage = HardwareBuffer.USAGE_GPU_SAMPLED_IMAGE | HardwareBuffer.USAGE_GPU_COLOR_OUTPUT;
        try (ImageReader reader = ImageReader.newInstance(80, 64, PixelFormat.RGBA_8888, 2, usage)) {
            HardwareRenderer renderer = new HardwareRenderer();
            try {
                renderer.setOpaque(false);
                renderer.setSurface(reader.getSurface());
                renderer.setContentRoot(root);
                renderer.createRenderRequest().setWaitForPresent(true).syncAndDraw();
                try (Image image = reader.acquireNextImage()) {
                    check(image != null, "Missing hardware backdrop output");
                    try (HardwareBuffer buffer = image.getHardwareBuffer()) {
                        Bitmap hardware = Bitmap.wrapHardwareBuffer(buffer, null);
                        Bitmap pixels = hardware.copy(Bitmap.Config.ARGB_8888, false);
                        hardware.recycle();
                        for (int x : new int[] {20, 60}) {
                            int color = pixels.getPixel(x - 1, 48);
                            check(Color.alpha(color) == 255 && Color.red(color) > 70 && Color.red(color) < 180,
                                    "Incorrect opaque batch blur at " + x + ": " + Integer.toHexString(color));
                            if (x == 60) check(Color.green(color) < 5, "Opaque blur must sample the red window clear");
                        }
                        check(pixels.getPixel(39, 48) == Color.WHITE && pixels.getPixel(40, 48) == Color.BLACK,
                                "A shared blur changed the gap between clips");
                        int edge = pixels.getPixel(31, 16);
                        int blue = Color.blue(edge);
                        check(blue > 8 && blue < 50, "Incorrect blur at quarter opacity " + Integer.toHexString(edge));
                        check(Math.abs(Color.alpha(edge) - 128) <= 2, "Inherited alpha was counted twice");
                        check(pixels.getPixel(0, 16) == 0x80FF0000, "Filtering changed pixels outside the clip");
                        check(pixels.getPixel(72, 16) == 0xFF00FF00, "A second hardware slice lost its content");
                    }
                }

                backdrop.beginSlice(true);
                check(backdrop.beginPart(1, 0, 32, 60, 32) == null, "Stable content should reuse its display list");
                backdrop.endDraw();
                backdrop.beginSlice(true);
                check(backdrop.beginPart(1, 1, 32, 60, 32) != null, "Moving the bounds requires a new display list");
                backdrop.endDraw();
            } finally {
                renderer.destroy();
            }
        }
    }

    private static HuxerUITextLayout layout(String text, float width, Layout.Alignment alignment, boolean wrap,
                                            int direction) {
        Typeface typeface = Typeface.MONOSPACE;
        TextPaint paint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        paint.setTypeface(typeface);
        paint.setTextSize(20.25F);
        HuxerUITextLayout.AttributedParagraph paragraph =
                new HuxerUITextLayout.AttributedParagraph(text, HuxerUITextLayout.EMPTY_BACKGROUNDS);
        return new HuxerUITextLayout(paragraph, paint, width, alignment, wrap, direction);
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

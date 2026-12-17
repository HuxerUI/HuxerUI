package org.huxerui;

import android.app.Activity;
import android.app.Instrumentation;
import android.os.Bundle;
import android.os.Build;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.HardwareRenderer;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.Typeface;
import android.media.Image;
import android.media.ImageReader;
import android.text.Layout;
import android.text.TextPaint;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;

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
            verifyBackdropCanvases();
            verifyShadowRendererAndTranslate();
            verifyRenderNodeCache();
            verifyGradientBrushes();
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

    private static Method hostMethod(String name, Class<?>... parameters) throws Exception {
        Method method = HuxerUIView.class.getDeclaredMethod(name, parameters);
        method.setAccessible(true);
        return method;
    }

    private void verifyGradientBrushes() {
        final Throwable[] failure = new Throwable[1];
        runOnMainSync(() -> {
            Bitmap target = Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888);
            try {
                HuxerUIView host = new HuxerUIView(getTargetContext());
                Method draw = hostMethod("drawBrushRect", Canvas.class, float.class, float.class, float.class,
                        float.class, int.class, int.class, float[].class, float[].class, int[].class, float.class);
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

    private void verifyBackdropCanvases() {
        final Throwable[] failure = new Throwable[1];
        runOnMainSync(() -> {
            Bitmap target = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
            HuxerUIView host = new HuxerUIView(getTargetContext());
            host.layout(0, 0, 16, 16);
            try {
                Method begin = hostMethod("beginBackdropCanvas", Canvas.class, int.class);
                Method finish = hostMethod("finishBackdropCanvas", Canvas.class, Canvas.class, float.class);
                Method capture = hostMethod("backdropPixels", Canvas.class, int.class, int.class, int.class, int.class);
                Method makeBitmap = hostMethod("makeBackdropBitmap", int.class, int.class, java.nio.ByteBuffer.class);
                Method drawBitmap = hostMethod("drawBackdropBitmap", Canvas.class, Bitmap.class, float.class, float.class);

                Canvas parent = new Canvas(target);
                Canvas root = (Canvas) begin.invoke(host, parent, 1);
                java.nio.ByteBuffer full = (java.nio.ByteBuffer) capture.invoke(host, root, 0, 0, 16, 16);
                check(full != null && full.remaining() == 16 * 16 * 4,
                        "Full backdrop capture returns tightly packed RGBA bytes");
                check((full.get(0) & 0xFF) == 0xF7 && (full.get(1) & 0xFF) == 0xF8 && (full.get(2) & 0xFF) == 0xFA
                                && (full.get(3) & 0xFF) == 0xFF,
                        "Backdrop capture starts with the opaque background color");

                // Write a red region at [4..8, 4..8] and verify tight local region capture reads only that crop.
                java.nio.ByteBuffer patch = java.nio.ByteBuffer.allocateDirect(4 * 4 * 4);
                for (int i = 0; i < 16; ++i) {
                    patch.put((byte) 0xFF).put((byte) 0x00).put((byte) 0x00).put((byte) 0xFF);
                }
                patch.rewind();
                Bitmap filtered = (Bitmap) makeBitmap.invoke(host, 4, 4, patch);
                drawBitmap.invoke(host, root, filtered, 4.0F, 4.0F);

                java.nio.ByteBuffer crop = (java.nio.ByteBuffer) capture.invoke(host, root, 4, 4, 4, 4);
                check(crop != null && crop.remaining() == 4 * 4 * 4,
                        "Local backdrop capture allocates only the requested crop");
                check((crop.get(0) & 0xFF) == 0xFF && (crop.get(1) & 0xFF) == 0x00 && (crop.get(2) & 0xFF) == 0x00
                                && (crop.get(3) & 0xFF) == 0xFF,
                        "Local backdrop capture preserves written pixel values");
                java.nio.ByteBuffer outside = (java.nio.ByteBuffer) capture.invoke(host, root, 0, 0, 2, 2);
                check(outside != null && (outside.get(0) & 0xFF) == 0xF7 && (outside.get(3) & 0xFF) == 0xFF,
                        "Writing a cropped backdrop leaves surrounding pixels intact");

                // Nested opacity group starts transparent and returns its pooled canvas synchronously on finish.
                Canvas group = (Canvas) begin.invoke(host, root, 0);
                java.nio.ByteBuffer groupPixels = (java.nio.ByteBuffer) capture.invoke(host, group, 0, 0, 4, 4);
                check(groupPixels != null && groupPixels.get(3) == 0,
                        "Opacity group backdrop capture starts transparent");
                finish.invoke(host, root, group, 0.5F);
                finish.invoke(host, parent, root, 1.0F);

                // Reusing a pooled canvas on the next frame clears previous frame output cleanly.
                hostMethod("recycleInFlightBackdropCanvases").invoke(host);
                Canvas next = (Canvas) begin.invoke(host, parent, 1);
                java.nio.ByteBuffer nextCrop = (java.nio.ByteBuffer) capture.invoke(host, next, 4, 4, 4, 4);
                check(nextCrop != null && (nextCrop.get(0) & 0xFF) == 0xF7 && (nextCrop.get(1) & 0xFF) == 0xF8
                                && (nextCrop.get(2) & 0xFF) == 0xFA,
                        "Pooled backdrop canvas resets pixels between frames");
                finish.invoke(host, parent, next, 1.0F);
            } catch (Throwable error) {
                failure[0] = error;
            } finally {
                try {
                    hostMethod("clearBackdropFallbackPools").invoke(host);
                } catch (Throwable error) {
                    if (failure[0] == null) failure[0] = error;
                }
                target.recycle();
            }
        });
        if (failure[0] != null) {
            throw new AssertionError("Android backdrop Canvas checks failed", failure[0]);
        }
    }

    private void verifyShadowRendererAndTranslate() {
        final Throwable[] failure = new Throwable[1];
        runOnMainSync(() -> {
            Bitmap target = Bitmap.createBitmap(260, 140, Bitmap.Config.ARGB_8888);
            try {
                HuxerUIShadowRenderer shadows = new HuxerUIShadowRenderer(1.0F);
                Canvas canvas = new Canvas(target);

                // Large caster uses the 8-slice minimal ALPHA_8 mask and excludes the caster interior.
                shadows.draw(canvas, 30.0F, 30.0F, 200.0F, 80.0F, 0xFF000000, 12.0F, 12.0F);
                check((target.getPixel(130, 70) >>> 24) == 0,
                        "8-slice rect shadow must exclude the caster interior");
                check((target.getPixel(26, 70) >>> 24) > 0,
                        "8-slice rect shadow must illuminate outside the left caster edge");
                check((target.getPixel(130, 26) >>> 24) > 0,
                        "8-slice rect shadow must illuminate outside the top caster edge");
                check((target.getPixel(234, 70) >>> 24) > 0,
                        "8-slice rect shadow must illuminate outside the right caster edge");
                check((target.getPixel(130, 114) >>> 24) > 0,
                        "8-slice rect shadow must illuminate outside the bottom caster edge");
                check((target.getPixel(0, 0) >>> 24) == 0,
                        "8-slice rect shadow must stay zero far outside blur radius");

                // Small caster falls back to exact-size cached ALPHA_8 mask and also excludes its interior.
                target.eraseColor(0);
                shadows.draw(canvas, 40.0F, 40.0F, 24.0F, 24.0F, 0xFF000000, 8.0F, 6.0F);
                check((target.getPixel(52, 52) >>> 24) == 0,
                        "Small cached rect shadow must exclude the caster interior");
                check((target.getPixel(37, 52) >>> 24) > 0,
                        "Small cached rect shadow must illuminate outside the caster edge");
                shadows.clear();

                // pushTranslate shifts subsequent primitives cleanly without allocating a Matrix transform.
                target.eraseColor(0);
                HuxerUIView host = new HuxerUIView(getTargetContext());
                hostMethod("pushTranslate", Canvas.class, float.class, float.class).invoke(host, canvas, 10.0F, 20.0F);
                hostMethod("drawCircle", Canvas.class, float.class, float.class, float.class, int.class)
                        .invoke(host, canvas, 4.0F, 4.0F, 3.0F, 0xFF00FF00);
                hostMethod("popTransform", Canvas.class).invoke(host, canvas);
                check(target.getPixel(14, 24) == 0xFF00FF00, "pushTranslate offsets drawn geometry accurately");
                check(target.getPixel(4, 4) == 0, "pushTranslate leaves the untranslated origin empty");
            } catch (Throwable error) {
                failure[0] = error;
            } finally {
                target.recycle();
            }
        });
        if (failure[0] != null) {
            throw new AssertionError("Android shadow and translate checks failed", failure[0]);
        }
    }

    private void verifyRenderNodeCache() {
        final Throwable[] failure = new Throwable[1];
        runOnMainSync(() -> {
            Bitmap softwareTarget = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
            try {
                HuxerUIView host = new HuxerUIView(getTargetContext());
                Method generation = hostMethod("renderNodeCacheGeneration", Canvas.class);
                Canvas softwareCanvas = new Canvas(softwareTarget);
                check(((Integer) generation.invoke(host, softwareCanvas)) == 0,
                        "Software canvases must disable RenderNode display-list caching");

                if (Build.VERSION.SDK_INT >= 29) {
                    android.graphics.RenderNode parentNode = new android.graphics.RenderNode("test-parent");
                    parentNode.setClipToBounds(false);
                    parentNode.setPosition(0, 0, 64, 64);
                    Canvas hwCanvas = parentNode.beginRecording();
                    try {
                        int gen1 = (Integer) generation.invoke(host, hwCanvas);
                        check(gen1 > 0, "Hardware canvas on API 29+ enables RenderNode caching");

                        Method beginNode = hostMethod("beginCachedRenderNode", long.class, int.class, int.class,
                                int.class, int.class);
                        Method endNode = hostMethod("endCachedRenderNode", Canvas.class, long.class, boolean.class);
                        Method drawNode = hostMethod("drawCachedRenderNode", Canvas.class, long.class);
                        Method evictNode = hostMethod("evictCachedRenderNode", long.class);

                        // Nested subtree + leaf drawing recording must balance its recording stack and protect
                        // actively recording handles from eviction.
                        Canvas subtreeCanvas = (Canvas) beginNode.invoke(host, 100L, 0, 0, 64, 64);
                        check(subtreeCanvas != null && subtreeCanvas.isHardwareAccelerated(),
                                "Cached subtree recording yields a hardware RecordingCanvas");
                        evictNode.invoke(host, 100L);
                        Canvas leafCanvas = (Canvas) beginNode.invoke(host, 101L, 0, 0, 32, 32);
                        check(leafCanvas != null && leafCanvas.isHardwareAccelerated(),
                                "Nested leaf recording yields a hardware RecordingCanvas");
                        hostMethod("drawCircle", Canvas.class, float.class, float.class, float.class, int.class)
                                .invoke(host, leafCanvas, 8.0F, 8.0F, 4.0F, 0xFFFF0000);
                        endNode.invoke(host, subtreeCanvas, 101L, true);
                        endNode.invoke(host, hwCanvas, 100L, true);

                        check((Boolean) drawNode.invoke(host, hwCanvas, 100L),
                                "Recorded subtree RenderNode replays on cache hit");
                        check((Boolean) drawNode.invoke(host, hwCanvas, 101L),
                                "Recorded leaf RenderNode replays on cache hit");

                        evictNode.invoke(host, 101L);
                        check(!(Boolean) drawNode.invoke(host, hwCanvas, 101L),
                                "Evicting a RenderNode removes it from the cache");

                        hostMethod("clearRenderNodeCache").invoke(host);
                        int gen2 = (Integer) generation.invoke(host, hwCanvas);
                        check(gen2 != gen1, "Clearing RenderNode cache advances its generation");
                        check(!(Boolean) drawNode.invoke(host, hwCanvas, 100L),
                                "Clearing RenderNode cache invalidates previously cached nodes");
                    } finally {
                        parentNode.endRecording();
                        parentNode.discardDisplayList();
                    }

                    // Verify real HWUI rasterization on the first frame (record + immediate draw) and second frame
                    // (cached replay) for Text (drawParagraph/StaticLayout), Opacity (saveLayerAlpha), ClipChildren
                    // (pushClip), and negative local coordinates outside (0, 0, 1, 1).
                    final int surfaceWidth = 160;
                    final int surfaceHeight = 120;
                    ImageReader reader = ImageReader.newInstance(surfaceWidth, surfaceHeight, PixelFormat.RGBA_8888, 2);
                    HardwareRenderer hwRenderer = new HardwareRenderer();
                    android.graphics.RenderNode rootNode = new android.graphics.RenderNode("test-hw-root");
                    try {
                        hwRenderer.setSurface(reader.getSurface());
                        hwRenderer.setContentRoot(rootNode);
                        rootNode.setPosition(0, 0, surfaceWidth, surfaceHeight);

                        Method beginNode = hostMethod("beginCachedRenderNode", long.class, int.class, int.class,
                                int.class, int.class);
                        Method endNode = hostMethod("endCachedRenderNode", Canvas.class, long.class, boolean.class);
                        Method drawNode = hostMethod("drawCachedRenderNode", Canvas.class, long.class);
                        Method drawParagraph = hostMethod("drawParagraph", Canvas.class, HuxerUITextLayout.class,
                                float.class, float.class, float.class, float.class, float.class, float.class,
                                int.class);
                        Method pushClip = hostMethod("pushClip", Canvas.class, float.class, float.class, float.class,
                                float.class, float.class);
                        Method popClip = hostMethod("popClip", Canvas.class);
                        Method pushOpacity = hostMethod("pushOpacity", Canvas.class, float.class);
                        Method popOpacity = hostMethod("popOpacity", Canvas.class);
                        Method pushTranslate = hostMethod("pushTranslate", Canvas.class, float.class, float.class);
                        Method popTransform = hostMethod("popTransform", Canvas.class);
                        Method drawBrushRect = hostMethod("drawBrushRect", Canvas.class, float.class, float.class,
                                float.class, float.class, int.class, int.class, float[].class, float[].class,
                                int[].class, float.class);

                        HuxerUITextLayout textLayout =
                                layout("8888", 110.0F, Layout.Alignment.ALIGN_NORMAL, false, 1);

                        for (int frameIndex = 0; frameIndex < 2; ++frameIndex) {
                            Canvas rootCanvas = rootNode.beginRecording(surfaceWidth, surfaceHeight);
                            try {
                                rootCanvas.drawColor(0xFF000000);
                                if (frameIndex == 0) {
                                    check(((Integer) generation.invoke(host, rootCanvas)) > 0,
                                            "Hardware root canvas enables RenderNode cache");
                                    Canvas subtreeCanvas =
                                            (Canvas) beginNode.invoke(host, 200L, 16, 16, 150, 110);
                                    check(subtreeCanvas != null, "Subtree RenderNode opens with real DIP bounds");
                                    pushClip.invoke(host, subtreeCanvas, 18.0F, 18.0F, 130.0F, 90.0F, 0.0F);

                                    // Cached leaf Text at (x = 24, y = 24), well outside (0, 0, 1, 1).
                                    Canvas textLeaf = (Canvas) beginNode.invoke(host, 201L, 23, 23, 135, 55);
                                    check(textLeaf != null, "Text leaf RenderNode opens with real DIP bounds");
                                    drawParagraph.invoke(host, textLeaf, textLayout, 24.0F, 24.0F, 24.0F, 24.0F,
                                            110.0F, 30.0F, 0xFFFFFFFF);
                                    endNode.invoke(host, subtreeCanvas, 201L, true);

                                    // Opacity (saveLayerAlpha) child at (x = 30, y = 60) inside ClipChildren.
                                    pushOpacity.invoke(host, subtreeCanvas, 0.5F);
                                    drawBrushRect.invoke(host, subtreeCanvas, 30.0F, 60.0F, 60.0F, 24.0F, 1,
                                            0xFFFF0000, null, null, null, 0.0F);
                                    popOpacity.invoke(host, subtreeCanvas);

                                    // Cached leaf with negative local coordinates translated into (120, 72).
                                    pushTranslate.invoke(host, subtreeCanvas, 120.0F, 72.0F);
                                    Canvas negLeaf = (Canvas) beginNode.invoke(host, 202L, -11, -11, 11, 11);
                                    check(negLeaf != null, "Negative-origin leaf RenderNode opens cleanly");
                                    drawBrushRect.invoke(host, negLeaf, -10.0F, -10.0F, 20.0F, 20.0F, 1,
                                            0xFF00FF00, null, null, null, 0.0F);
                                    endNode.invoke(host, subtreeCanvas, 202L, true);
                                    popTransform.invoke(host, subtreeCanvas);

                                    popClip.invoke(host, subtreeCanvas);
                                    endNode.invoke(host, rootCanvas, 200L, true);
                                } else {
                                    check((Boolean) drawNode.invoke(host, rootCanvas, 200L),
                                            "Second frame replays cached subtree RenderNode");
                                }
                            } finally {
                                rootNode.endRecording();
                            }

                            hwRenderer.createRenderRequest().setWaitForPresent(true).syncAndDraw();
                            Image image = reader.acquireNextImage();
                            check(image != null, "HardwareRenderer produced output image on frame " + frameIndex);
                            try {
                                Image.Plane plane = image.getPlanes()[0];
                                ByteBuffer buffer = plane.getBuffer();
                                int pixelStride = plane.getPixelStride();
                                int rowStride = plane.getRowStride();

                                int brightTextPixels = 0;
                                for (int y = 24; y < 54; ++y) {
                                    for (int x = 24; x < 134; ++x) {
                                        int offset = y * rowStride + x * pixelStride;
                                        int r = buffer.get(offset) & 0xFF;
                                        int g = buffer.get(offset + 1) & 0xFF;
                                        int b = buffer.get(offset + 2) & 0xFF;
                                        if (r > 128 && g > 128 && b > 128) {
                                            ++brightTextPixels;
                                        }
                                    }
                                }
                                check(brightTextPixels > 20,
                                        "Cached Text at (24, 24) must render visible glyphs on frame " + frameIndex
                                                + " (got " + brightTextPixels + " pixels)");

                                int opacityOffset = 72 * rowStride + 60 * pixelStride;
                                int opacityR = buffer.get(opacityOffset) & 0xFF;
                                int opacityG = buffer.get(opacityOffset + 1) & 0xFF;
                                int opacityB = buffer.get(opacityOffset + 2) & 0xFF;
                                check(opacityR >= 100 && opacityR <= 155 && opacityG < 10 && opacityB < 10,
                                        "Opacity child inside cached subtree must render blended red on frame "
                                                + frameIndex + " (got rgb=" + opacityR + "," + opacityG + ","
                                                + opacityB + ")");

                                int negOffset = 66 * rowStride + 114 * pixelStride;
                                int negR = buffer.get(negOffset) & 0xFF;
                                int negG = buffer.get(negOffset + 1) & 0xFF;
                                int negB = buffer.get(negOffset + 2) & 0xFF;
                                check(negG > 240 && negR < 10 && negB < 10,
                                        "Negative-origin cached leaf must render unclipped green on frame "
                                                + frameIndex + " (got rgb=" + negR + "," + negG + "," + negB + ")");
                            } finally {
                                image.close();
                            }
                        }
                        hostMethod("clearRenderNodeCache").invoke(host);

                        // Active HuxerUIBackdropLayer capture canvases must never share the main View's RenderNode
                        // cache across independent HardwareRenderer instances.
                        Field activeBackdropField = HuxerUIView.class.getDeclaredField("activeGpuBackdropCanvas");
                        activeBackdropField.setAccessible(true);
                        Method evictNode = hostMethod("evictCachedRenderNode", long.class);
                        Method clearCache = hostMethod("clearRenderNodeCache");

                        // Verify same-frame over-capacity LRU eviction (exceeding 2,048 nodes before syncAndDraw),
                        // cross-frame parent subtree hits after child RenderNodes were evicted, in-place key
                        // replacement immutability, and in-flight safety across clearRenderNodeCache().
                        for (int evictionFrame = 0; evictionFrame < 2; ++evictionFrame) {
                            Canvas rootCanvas = rootNode.beginRecording(surfaceWidth, surfaceHeight);
                            try {
                                rootCanvas.drawColor(0xFF000000);
                                if (evictionFrame == 0) {
                                    activeBackdropField.set(host, rootCanvas);
                                    check(((Integer) generation.invoke(host, rootCanvas)) == 0,
                                            "GPU backdrop capture canvas must bypass main View RenderNode cache");
                                    activeBackdropField.set(host, null);
                                    check(((Integer) generation.invoke(host, rootCanvas)) > 0,
                                            "Main hardware canvas re-enables RenderNode cache");

                                    // Nested cached parent (300) -> child subtree (301) -> cyan leaf (302).
                                    Canvas parentSubtree = (Canvas) beginNode.invoke(host, 300L, 8, 8, 76, 60);
                                    Canvas childSubtree = (Canvas) beginNode.invoke(host, 301L, 10, 10, 74, 58);
                                    Canvas childLeaf = (Canvas) beginNode.invoke(host, 302L, 12, 12, 72, 56);
                                    drawBrushRect.invoke(host, childLeaf, 14.0F, 14.0F, 56.0F, 40.0F, 1,
                                            0xFF00FFFF, null, null, null, 0.0F);
                                    endNode.invoke(host, childSubtree, 302L, true);
                                    endNode.invoke(host, parentSubtree, 301L, true);
                                    endNode.invoke(host, rootCanvas, 300L, true);

                                    // Standalone early-frame yellow leaf (303) drawn directly to rootCanvas.
                                    Canvas earlyLeaf = (Canvas) beginNode.invoke(host, 303L, 86, 12, 152, 56);
                                    drawBrushRect.invoke(host, earlyLeaf, 88.0F, 14.0F, 60.0F, 40.0F, 1,
                                            0xFFFFFF00, null, null, null, 0.0F);
                                    endNode.invoke(host, rootCanvas, 303L, true);

                                    // Exceed the 2,048-node LRU capacity and evict child and early-frame handles
                                    // before onDraw/endRecording returns and before RenderThread syncs the frame.
                                    for (long churnKey = 10000L; churnKey < 12150L; ++churnKey) {
                                        Canvas churnCanvas = (Canvas) beginNode.invoke(host, churnKey, 0, 116, 4, 120);
                                        drawBrushRect.invoke(host, churnCanvas, 0.0F, 116.0F, 2.0F, 2.0F, 1,
                                                0xFF101010, null, null, null, 0.0F);
                                        endNode.invoke(host, rootCanvas, churnKey, true);
                                        evictNode.invoke(host, churnKey);
                                    }
                                    evictNode.invoke(host, 301L);
                                    evictNode.invoke(host, 302L);
                                    evictNode.invoke(host, 303L);
                                    check(!(Boolean) drawNode.invoke(host, rootCanvas, 301L),
                                            "Evicted child subtree handle is removed from Java lookup table");
                                    check(!(Boolean) drawNode.invoke(host, rootCanvas, 302L),
                                            "Evicted child leaf handle is removed from Java lookup table");
                                    check(!(Boolean) drawNode.invoke(host, rootCanvas, 303L),
                                            "Evicted same-frame leaf handle is removed from Java lookup table");
                                    System.gc();
                                } else {
                                    // Frame 1 hits parent subtree 300 while 301/302 stay evicted from Java table.
                                    check((Boolean) drawNode.invoke(host, rootCanvas, 300L),
                                            "Parent subtree replays on cross-frame cache hit after child eviction");

                                    // Re-recording an existing key allocates a fresh immutable RenderNode without
                                    // mutating the earlier-drawn instance, and clearRenderNodeCache() preserves
                                    // in-flight frame DisplayLists.
                                    Canvas first304 = (Canvas) beginNode.invoke(host, 304L, 12, 68, 72, 112);
                                    drawBrushRect.invoke(host, first304, 14.0F, 70.0F, 56.0F, 40.0F, 1,
                                            0xFFFF00FF, null, null, null, 0.0F);
                                    endNode.invoke(host, rootCanvas, 304L, true);

                                    Canvas second304 = (Canvas) beginNode.invoke(host, 304L, 86, 68, 152, 112);
                                    drawBrushRect.invoke(host, second304, 88.0F, 70.0F, 60.0F, 40.0F, 1,
                                            0xFF0000FF, null, null, null, 0.0F);
                                    endNode.invoke(host, rootCanvas, 304L, true);

                                    clearCache.invoke(host);
                                }
                            } finally {
                                rootNode.endRecording();
                            }

                            hwRenderer.createRenderRequest().setWaitForPresent(true).syncAndDraw();
                            Image image = reader.acquireNextImage();
                            check(image != null,
                                    "HardwareRenderer produced output image on eviction frame " + evictionFrame);
                            try {
                                Image.Plane plane = image.getPlanes()[0];
                                ByteBuffer buffer = plane.getBuffer();
                                int pixelStride = plane.getPixelStride();
                                int rowStride = plane.getRowStride();

                                int cyanOffset = 34 * rowStride + 40 * pixelStride;
                                int cyanR = buffer.get(cyanOffset) & 0xFF;
                                int cyanG = buffer.get(cyanOffset + 1) & 0xFF;
                                int cyanB = buffer.get(cyanOffset + 2) & 0xFF;
                                check(cyanR < 10 && cyanG > 240 && cyanB > 240,
                                        "Evicted child leaf inside cached parent subtree must stay visible on frame "
                                                + evictionFrame + " (got rgb=" + cyanR + "," + cyanG + ","
                                                + cyanB + ")");

                                if (evictionFrame == 0) {
                                    int yellowOffset = 34 * rowStride + 118 * pixelStride;
                                    int yellowR = buffer.get(yellowOffset) & 0xFF;
                                    int yellowG = buffer.get(yellowOffset + 1) & 0xFF;
                                    int yellowB = buffer.get(yellowOffset + 2) & 0xFF;
                                    check(yellowR > 240 && yellowG > 240 && yellowB < 10,
                                            "Same-frame evicted RenderNode must stay visible after DrawSlice flush "
                                                    + "(got rgb=" + yellowR + "," + yellowG + "," + yellowB + ")");
                                } else {
                                    int magentaOffset = 90 * rowStride + 40 * pixelStride;
                                    int magR = buffer.get(magentaOffset) & 0xFF;
                                    int magG = buffer.get(magentaOffset + 1) & 0xFF;
                                    int magB = buffer.get(magentaOffset + 2) & 0xFF;
                                    check(magR > 240 && magG < 10 && magB > 240,
                                            "Earlier RenderNode must not be mutated when its key is re-recorded "
                                                    + "or cleared (got rgb=" + magR + "," + magG + "," + magB + ")");

                                    int blueOffset = 90 * rowStride + 118 * pixelStride;
                                    int blueR = buffer.get(blueOffset) & 0xFF;
                                    int blueG = buffer.get(blueOffset + 1) & 0xFF;
                                    int blueB = buffer.get(blueOffset + 2) & 0xFF;
                                    check(blueR < 10 && blueG < 10 && blueB > 240,
                                            "Replacement RenderNode must remain intact across in-flight cache clear "
                                                    + "(got rgb=" + blueR + "," + blueG + "," + blueB + ")");
                                }
                            } finally {
                                image.close();
                            }
                        }
                    } finally {
                        rootNode.discardDisplayList();
                        hwRenderer.destroy();
                        reader.close();
                    }
                }
            } catch (Throwable error) {
                failure[0] = error;
            } finally {
                softwareTarget.recycle();
            }
        });
        if (failure[0] != null) {
            throw new AssertionError("Android RenderNode cache checks failed", failure[0]);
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

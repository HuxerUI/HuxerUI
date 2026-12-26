package org.huxerui;

import android.graphics.BlendMode;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RenderEffect;
import android.graphics.RenderNode;
import android.graphics.Shader;

import java.util.ArrayList;

/** Records a slice into the host's hardware Canvas. Only filter inputs need a separate render target. */
@android.annotation.TargetApi(31)
final class HuxerUIBackdropRenderer {
    private static final class Part {
        final RenderNode node = new RenderNode("HuxerUI content");
        final Rect bounds = new Rect();
        final Rect inherited = new Rect();
        long key;
        int first;
        float radius;

        Canvas record() {
            node.setPosition(bounds.left, bounds.top, bounds.right, bounds.bottom);
            Canvas canvas = node.beginRecording(bounds.width(), bounds.height());
            canvas.translate(-bounds.left, -bounds.top);
            return canvas;
        }
    }

    private final float density;
    private final int windowClearColor;
    private final Paint replace = new Paint();
    private final Paint fade = new Paint();
    private final Paint add = new Paint();
    private final ArrayList<Part> pool = new ArrayList<>();
    private final ArrayList<Part> parts = new ArrayList<>();
    private final ArrayList<Part> groups = new ArrayList<>();
    private final Rect bounds = new Rect();
    private int used;
    private boolean opaque;
    private Part recording;
    private Part input;

    HuxerUIBackdropRenderer(float density, int windowClearColor) {
        this.density = density;
        this.windowClearColor = windowClearColor;
        replace.setBlendMode(BlendMode.SRC);
        fade.setBlendMode(BlendMode.DST_OUT);
        add.setBlendMode(BlendMode.PLUS);
    }

    void beginSlice(boolean background) {
        opaque = background;
    }

    Canvas beginPart(long key, int x, int y, int width, int height) {
        seal();
        Part part = acquire(0);
        bounds.set(x, y, x + width, y + height);
        if (key != 0 && key == part.key && bounds.equals(part.bounds) && part.node.hasDisplayList()) {
            parts.add(part);
            return null;
        }
        part.bounds.set(bounds);
        part.key = key;
        recording = part;
        Canvas canvas = part.record();
        canvas.scale(density, density);
        return canvas;
    }

    void prepareBlur(int x, int y, int width, int height, float sigma) {
        seal();
        // Android blur radii correspond to sigma = radius / sqrt(3) + 0.5 in device pixels.
        input = acquire(Math.max(0.05f, (sigma - 0.5f) * 1.7320508f));
        input.key = 0;
        input.bounds.set(x, y, x + width, y + height);
        // Compatible draws share this prefix. The filter input itself never becomes part of the output.
        Canvas sample = input.record();
        if (opaque) sample.drawColor(windowClearColor);
        replay(sample, 0, parts.size(), input.bounds);
        input.node.endRecording();
    }

    void drawBlur(Canvas canvas) {
        int save = canvas.save();
        canvas.scale(1.0f / density, 1.0f / density);
        Rect area = input.bounds;
        if (!opaque) canvas.saveLayer(area.left, area.top, area.right, area.bottom, replace);
        canvas.drawRenderNode(input.node);
        canvas.restoreToCount(save);
    }

    void pushGroup(int x, int y, int width, int height, float opacity) {
        seal();
        Part group = acquire(0);
        group.key = 0;
        group.first = parts.size();
        group.node.setAlpha(opacity);
        group.node.setHasOverlappingRendering(true);
        if (!opaque) group.inherited.set(x, y, x + width, y + height);
        groups.add(group);
    }

    void popGroup() {
        seal();
        Part group = groups.remove(groups.size() - 1);
        if (group.first == parts.size()) return;
        group.bounds.setEmpty();
        for (int i = group.first; i < parts.size(); i++) group.bounds.union(parts.get(i).bounds);
        Canvas canvas = group.record();
        if (!group.inherited.isEmpty() && group.inherited.intersect(group.bounds)) {
            int save = canvas.save();
            canvas.clipRect(group.inherited);
            replay(canvas, 0, group.first, group.inherited);
            canvas.restoreToCount(save);
        } else {
            group.inherited.setEmpty();
        }
        replay(canvas, group.first, parts.size(), group.bounds);
        group.node.endRecording();
        parts.subList(group.first, parts.size()).clear();
        parts.add(group);
    }

    void finishSlice(Canvas canvas) {
        seal();
        int save = canvas.save();
        canvas.scale(1.0f / density, 1.0f / density);
        bounds.setEmpty();
        for (Part part : parts) bounds.union(part.bounds);
        // A transparent slice must not replace any pixels belonging to a PlatformView below it.
        if (!opaque) canvas.saveLayer(bounds.left, bounds.top, bounds.right, bounds.bottom, null);
        replay(canvas, 0, parts.size(), bounds);
        canvas.restoreToCount(save);
        parts.clear();
        input = null;
    }

    void endDraw() {
        // A hardware Canvas retains node references until the entire View draw has been submitted.
        if (recording != null) {
            recording.key = 0;
            seal();
        }
        groups.clear();
        parts.clear();
        input = null;
        while (pool.size() > used) pool.remove(pool.size() - 1).node.discardDisplayList();
        used = 0;
    }

    private Part acquire(float radius) {
        if (used == pool.size()) pool.add(new Part());
        Part part = pool.get(used++);
        part.inherited.setEmpty();
        part.node.setAlpha(1.0f);
        if (part.radius != radius) {
            part.node.setRenderEffect(radius == 0 ? null
                    : RenderEffect.createBlurEffect(radius, radius, Shader.TileMode.CLAMP));
            part.radius = radius;
        }
        return part;
    }

    private void seal() {
        if (recording == null) return;
        recording.node.endRecording();
        parts.add(recording);
        recording = null;
    }

    private void replay(Canvas canvas, int first, int end, Rect area) {
        for (int i = first; i < end; i++) {
            Part part = parts.get(i);
            if (!Rect.intersects(area, part.bounds)) continue;
            Rect sample = part.inherited;
            if (sample.isEmpty()) {
                canvas.drawRenderNode(part.node);
                continue;
            }
            // Only the inherited area already contains the parent. Interpolate premultiplied RGBA there,
            // then composite the rest of the opacity group normally.
            int save = canvas.save();
            canvas.clipRect(sample);
            fade.setAlpha(Math.round(part.node.getAlpha() * 255.0f));
            canvas.drawRect(sample, fade);
            canvas.saveLayer(sample.left, sample.top, sample.right, sample.bottom, add);
            canvas.drawRenderNode(part.node);
            canvas.restoreToCount(save);
            save = canvas.save();
            canvas.clipOutRect(sample);
            canvas.drawRenderNode(part.node);
            canvas.restoreToCount(save);
        }
    }
}

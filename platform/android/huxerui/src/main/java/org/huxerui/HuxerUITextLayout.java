package org.huxerui;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Matrix;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Region;
import android.graphics.RegionIterator;
import android.text.Layout;
import android.text.Spanned;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.TextDirectionHeuristics;
import android.text.style.LineHeightSpan;
import android.text.style.ReplacementSpan;

import java.util.Arrays;

final class HuxerUITextLayout {
    // Region uses integer coordinates; this grid retains selection edges to 1/64 of a logical pixel.
    private static final float SELECTION_COORDINATE_SCALE = 64.0F;
    static final SpanBackground[] EMPTY_BACKGROUNDS = new SpanBackground[0];
    private final CharSequence text;
    private final SpanBackground[] backgrounds;
    private final TextPaint paint;
    private final StaticLayout layout;
    private final float horizontalOffset;

    static final class AttributedParagraph {
        final CharSequence text;
        final SpanBackground[] backgrounds;

        AttributedParagraph(CharSequence text, SpanBackground[] backgrounds) {
            this.text = text;
            this.backgrounds = backgrounds;
        }
    }

    // StaticLayout.Builder.setLineSpacing adds trailing spacing only and skips single/final lines on older APIs.
    // A custom LineHeightSpan enforces symmetric half-leading per line while expanding top/bottom for includePad=true.
    static final class ParagraphLineHeightSpan implements LineHeightSpan {
        private final int targetHeight;

        ParagraphLineHeightSpan(float minLineHeight) {
            this.targetHeight = Math.max(1, Math.round(minLineHeight));
        }

        @Override
        public void chooseHeight(CharSequence text, int start, int end, int spanstartv, int lineHeight,
                Paint.FontMetricsInt fm) {
            int natural = fm.descent - fm.ascent;
            if (natural >= targetHeight) {
                return;
            }
            int extra = targetHeight - natural;
            int topHalf = extra / 2;
            int bottomHalf = extra - topHalf;
            fm.ascent -= topHalf;
            fm.descent += bottomHalf;
            fm.top = Math.min(fm.top, fm.ascent);
            fm.bottom = Math.max(fm.bottom, fm.descent);
        }
    }

    static final class SpanBackground {
        final int start;
        int end;
        final int color;
        final int borderColor;
        final float borderWidth;
        final float cornerRadius;
        final float outsetLeft;
        final float outsetTop;
        final float outsetRight;
        final float outsetBottom;
        float ascent;
        float descent;

        SpanBackground(int start, int end, int color, int borderColor, float borderWidth, float cornerRadius,
                float outsetLeft, float outsetTop, float outsetRight, float outsetBottom, float ascent,
                float descent) {
            this.start = start;
            this.end = end;
            this.color = color;
            this.borderColor = borderColor;
            this.borderWidth = borderWidth;
            this.cornerRadius = cornerRadius;
            this.outsetLeft = outsetLeft;
            this.outsetTop = outsetTop;
            this.outsetRight = outsetRight;
            this.outsetBottom = outsetBottom;
            this.ascent = ascent;
            this.descent = descent;
        }

        boolean sameAppearance(int otherColor, int otherBorderColor, float otherBorderWidth, float otherCornerRadius,
                float otherOutsetLeft, float otherOutsetTop, float otherOutsetRight, float otherOutsetBottom) {
            return color == otherColor && borderColor == otherBorderColor
                    && Float.compare(borderWidth, otherBorderWidth) == 0
                    && Float.compare(cornerRadius, otherCornerRadius) == 0
                    && Float.compare(outsetLeft, otherOutsetLeft) == 0
                    && Float.compare(outsetTop, otherOutsetTop) == 0
                    && Float.compare(outsetRight, otherOutsetRight) == 0
                    && Float.compare(outsetBottom, otherOutsetBottom) == 0;
        }

        void extend(int nextEnd, float runAscent, float runDescent) {
            end = nextEnd;
            ascent = Math.max(ascent, runAscent);
            descent = Math.max(descent, runDescent);
        }
    }

    static final class InlineObjectSpan extends ReplacementSpan {
        private final float rawAscentValue;
        private final float rawDescentValue;
        private final int width;
        private final int ascent;
        private final int descent;

        InlineObjectSpan(float width, float ascent, float descent) {
            this.rawAscentValue = ascent;
            this.rawDescentValue = descent;
            // Round outwards because StaticLayout accepts only integer replacement metrics.
            this.width = (int) Math.ceil(width);
            this.ascent = (int) Math.ceil(ascent);
            this.descent = (int) Math.ceil(descent);
        }

        float rawAscent() {
            return rawAscentValue;
        }

        float rawDescent() {
            return rawDescentValue;
        }

        @Override
        public int getSize(Paint paint, CharSequence text, int start, int end, Paint.FontMetricsInt metrics) {
            if (metrics != null) {
                metrics.ascent = -ascent;
                metrics.top = -ascent;
                metrics.descent = descent;
                metrics.bottom = descent;
                metrics.leading = 0;
            }
            return width;
        }

        @Override
        public void draw(Canvas canvas, CharSequence text, int start, int end, float x, int top, int baseline,
                int bottom, Paint paint) {}
    }

    HuxerUITextLayout(AttributedParagraph paragraph, TextPaint paint, float maxWidth, Layout.Alignment alignment,
            boolean wrap, int direction) {
        this.text = paragraph.text;
        this.backgrounds = paragraph.backgrounds;
        this.paint = paint;
        // Wrapped layouts already have a width constraint; NoWrap keeps natural width and aligns by translation.
        float requestedWidth = wrap && Float.isFinite(maxWidth)
                ? maxWidth : StaticLayout.getDesiredWidth(text, paint);
        int width = Math.max(1, (int) Math.ceil(requestedWidth));
        StaticLayout.Builder builder = StaticLayout.Builder.obtain(text, 0, text.length(), paint, width)
                                               .setAlignment(alignment)
                                               .setIncludePad(true);
        if (direction == 1) {
            builder.setTextDirection(TextDirectionHeuristics.LTR);
        } else if (direction == 2) {
            builder.setTextDirection(TextDirectionHeuristics.RTL);
        } else {
            builder.setTextDirection(TextDirectionHeuristics.FIRSTSTRONG_LTR);
        }
        layout = builder.build();
        horizontalOffset = wrap ? 0.0F : resolveHorizontalOffset(text, maxWidth, width, alignment, direction);
    }

    float[] measure() {
        float width = 0.0F;
        for (int line = 0; line < layout.getLineCount(); ++line) {
            width = Math.max(width, layout.getLineWidth(line));
        }
        return new float[] {
                (float) Math.ceil(width),
                (float) Math.ceil(layout.getHeight()),
                layout.getLineBaseline(0),
                layout.getLineBaseline(layout.getLineCount() - 1),
                layout.getLineCount(),
        };
    }

    private double[] lineMetrics() {
        int count = layout.getLineCount();
        double[] result = new double[count * 7];
        for (int line = 0; line < count; ++line) {
            int slot = line * 7;
            result[slot] = layout.getLineStart(line);
            result[slot + 1] = layout.getLineEnd(line);
            result[slot + 2] = horizontalOffset + layout.getLineLeft(line);
            result[slot + 3] = layout.getLineTop(line);
            result[slot + 4] = layout.getLineWidth(line);
            result[slot + 5] = layout.getLineBottom(line) - layout.getLineTop(line);
            result[slot + 6] = layout.getLineBaseline(line);
        }
        return result;
    }

    private long hitTest(float x, float y) {
        int line = layout.getLineForVertical((int) Math.max(0.0F, y));
        int offset = layout.getOffsetForHorizontal(line, x - horizontalOffset);
        if (offset > layout.getLineStart(line) && offset == layout.getLineEnd(line) && isHardBreak(offset - 1)) {
            offset = (int) previous(offset);
        }
        // Affinity chooses a visual position, so compare candidates on the actual hit line rather than only offsets.
        float[] before = caret(offset, true);
        float[] after = caret(offset, false);
        float beforeDistance = before[1] == layout.getLineTop(line) ? Math.abs(x - before[0]) : Float.POSITIVE_INFINITY;
        float afterDistance = after[1] == layout.getLineTop(line) ? Math.abs(x - after[0]) : Float.POSITIVE_INFINITY;
        // Android may return the last character at a soft line end; include the boundary after that character.
        int lineEnd = layout.getLineEnd(line);
        if (line + 1 < layout.getLineCount() && lineEnd > layout.getLineStart(line) && !isHardBreak(lineEnd - 1)) {
            float[] boundary = caret(lineEnd, true);
            if (Math.abs(x - boundary[0]) <= Math.min(beforeDistance, afterDistance)) {
                return -(long) lineEnd - 1L;
            }
        }
        return beforeDistance < afterDistance ? -(long) offset - 1L : offset;
    }

    private float[] caret(long requestedOffset, boolean upstream) {
        int offset = (int) Math.max(0L, Math.min(requestedOffset, text.length()));
        // Hard breaks consume source characters; only an automatic wrap shares one offset between adjacent lines.
        upstream = upstream && offset > 0 && !isHardBreak(offset - 1);
        int line = layout.getLineForOffset(offset);
        if (upstream && line > 0 && layout.getLineStart(line) == offset) {
            --line;
        }
        float x = horizontal(offset, upstream, line) + horizontalOffset;
        return new float[] {
                x,
                layout.getLineTop(line),
                1.0F,
                layout.getLineBottom(line) - layout.getLineTop(line),
        };
    }

    private boolean isHardBreak(int offset) {
        return offset >= 0 && offset < text.length() && (text.charAt(offset) == '\n' || text.charAt(offset) == '\r');
    }

    private float horizontal(int offset, boolean upstream, int line) {
        int start = upstream ? (int) previous(offset) : offset;
        int end = upstream ? offset : (int) next(offset);
        if (start == end || isHardBreak(start)) {
            return layout.getPrimaryHorizontal(offset);
        }
        RectF bounds = clusterBounds(start, end, line);
        boolean rtl = layout.isRtlCharAt(start);
        if (bounds.isEmpty()) {
            return rtl == upstream ? layout.getLineLeft(line) : layout.getLineRight(line);
        }
        return rtl == upstream ? bounds.left : bounds.right;
    }

    private RectF clusterBounds(int start, int end, int line) {
        // Use the adjacent cluster's Layout-reported edge; primary/secondary horizontals do not select a wrap side.
        Path selection = new Path();
        layout.getSelectionPath(start, end, selection);
        Path clip = new Path();
        clip.addRect(layout.getLineLeft(line), layout.getLineTop(line), layout.getLineRight(line),
                layout.getLineBottom(line), Path.Direction.CW);
        if (!selection.op(clip, Path.Op.INTERSECT)) {
            throw new IllegalStateException("HuxerUI could not resolve the text caret path");
        }
        RectF bounds = new RectF();
        selection.computeBounds(bounds, true);
        return bounds;
    }

    private float[] inlineObjectPlacement(long requestedOffset) {
        int offset = (int) requestedOffset;
        int line = layout.getLineForOffset(offset);
        InlineObjectSpan[] objects = ((Spanned) text).getSpans(offset, offset + 1, InlineObjectSpan.class);
        if (objects.length != 1) {
            return new float[0];
        }
        int width = objects[0].width;
        boolean rtl = layout.isRtlCharAt(offset);
        float leading;
        if (width > layout.getWidth()) {
            // Selection paths include continuation padding at a wrap, which can erase part of an overflowing object.
            leading = layout.getPrimaryHorizontal(offset);
        } else {
            RectF bounds = clusterBounds(offset, offset + 1, line);
            if (bounds.isEmpty()) {
                return new float[0];
            }
            leading = rtl ? bounds.right : bounds.left;
        }
        return new float[] {
                horizontalOffset + leading,
                horizontalOffset + leading + (rtl ? -width : width),
                layout.getLineBaseline(line),
        };
    }

    int height() {
        return layout.getHeight();
    }

    float horizontalOffset() {
        return horizontalOffset;
    }

    float horizontalOffset(float availableWidth, Layout.Alignment alignment, int direction) {
        return resolveHorizontalOffset(text, availableWidth, layout.getWidth(), alignment, direction);
    }

    void draw(Canvas canvas, int color) {
        if (backgrounds.length != 0) {
            // Canvas is already translated by horizontalOffset in drawParagraph; paint capsules in layout-local space.
            drawBackgrounds(canvas);
        }
        // Default foreground is late-bound for cache reuse; explicit span colors override it during drawing.
        layout.getPaint().setColor(color);
        layout.draw(canvas);
    }

    private void drawBackgrounds(Canvas canvas) {
        Paint capsulePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        Matrix scale = new Matrix();
        scale.setScale(SELECTION_COORDINATE_SCALE, SELECTION_COORDINATE_SCALE);
        Path selection = new Path();
        RectF bounds = new RectF();
        Region region = new Region();
        Region clip = new Region();
        Rect rect = new Rect();
        RectF box = new RectF();
        float[] intervals = new float[8];
        for (SpanBackground bg : backgrounds) {
            int firstLine = layout.getLineForOffset(bg.start);
            int lastLine = layout.getLineForOffset(bg.end);
            for (int line = firstLine; line <= lastLine; ++line) {
                int lineStart = Math.max(bg.start, layout.getLineStart(line));
                int contentEnd = layout.getLineEnd(line);
                while (contentEnd > lineStart && isHardBreak(contentEnd - 1)) {
                    --contentEnd;
                }
                int lineEnd = Math.min(bg.end, contentEnd);
                if (lineStart >= lineEnd) {
                    continue;
                }
                layout.getSelectionPath(lineStart, lineEnd, selection);
                includeOverflowingObjects(selection, line, lineStart, lineEnd);
                selection.computeBounds(bounds, true);
                float originX = bounds.left;
                float originY = layout.getLineTop(line);
                selection.offset(-originX, -originY);
                selection.transform(scale);
                selection.computeBounds(bounds, true);
                double right = Math.ceil(bounds.right);
                double bottom = Math.ceil((layout.getLineBottom(line) - originY) * SELECTION_COORDINATE_SCALE);
                if (!Double.isFinite(right) || !Double.isFinite(bottom)
                        || right <= 0.0 || bottom <= 0.0
                        || right >= Integer.MAX_VALUE || bottom >= Integer.MAX_VALUE) {
                    continue;
                }
                clip.set(0, 0, (int) right, (int) bottom);
                region.setPath(selection, clip);
                RegionIterator fragments = new RegionIterator(region);
                int intervalCount = 0;
                while (fragments.next(rect)) {
                    if (rect.width() <= 0) {
                        continue;
                    }
                    float fragLeft = rect.left / SELECTION_COORDINATE_SCALE + originX;
                    float fragRight = (rect.left + rect.width()) / SELECTION_COORDINATE_SCALE + originX;
                    if (intervalCount * 2 + 2 > intervals.length) {
                        intervals = Arrays.copyOf(intervals, intervals.length * 2);
                    }
                    intervals[intervalCount * 2] = fragLeft;
                    intervals[intervalCount * 2 + 1] = fragRight;
                    ++intervalCount;
                }
                if (intervalCount == 0) {
                    continue;
                }
                for (int i = 1; i < intervalCount; ++i) {
                    float leftKey = intervals[i * 2];
                    float rightKey = intervals[i * 2 + 1];
                    int j = i - 1;
                    while (j >= 0 && intervals[j * 2] > leftKey) {
                        intervals[(j + 1) * 2] = intervals[j * 2];
                        intervals[(j + 1) * 2 + 1] = intervals[j * 2 + 1];
                        --j;
                    }
                    intervals[(j + 1) * 2] = leftKey;
                    intervals[(j + 1) * 2 + 1] = rightKey;
                }
                float baseline = layout.getLineBaseline(line);
                float top = baseline - bg.ascent - bg.outsetTop;
                float boxBottom = baseline + bg.descent + bg.outsetBottom;
                if (boxBottom <= top) {
                    continue;
                }
                int idx = 0;
                while (idx < intervalCount) {
                    float mergedLeft = intervals[idx * 2];
                    float mergedRight = intervals[idx * 2 + 1];
                    ++idx;
                    while (idx < intervalCount && intervals[idx * 2] <= mergedRight + 0.5F) {
                        mergedRight = Math.max(mergedRight, intervals[idx * 2 + 1]);
                        ++idx;
                    }
                    float left = mergedLeft - bg.outsetLeft;
                    float boxRight = mergedRight + bg.outsetRight;
                    if (boxRight <= left) {
                        continue;
                    }
                    box.set(left, top, boxRight, boxBottom);
                    float maxRadius = Math.min(box.width(), box.height()) * 0.5F;
                    float radius = Math.min(bg.cornerRadius, maxRadius);
                    if ((bg.color >>> 24) != 0) {
                        capsulePaint.setStyle(Paint.Style.FILL);
                        capsulePaint.setColor(bg.color);
                        if (radius > 0.0F) {
                            canvas.drawRoundRect(box, radius, radius, capsulePaint);
                        } else {
                            canvas.drawRect(box, capsulePaint);
                        }
                    }
                    if ((bg.borderColor >>> 24) != 0 && bg.borderWidth > 0.0F) {
                        float stroke = Math.min(bg.borderWidth, Math.min(box.width(), box.height()));
                        float inset = stroke * 0.5F;
                        box.inset(inset, inset);
                        float strokeRadius = Math.max(0.0F, radius - inset);
                        capsulePaint.setStyle(Paint.Style.STROKE);
                        capsulePaint.setStrokeWidth(stroke);
                        capsulePaint.setColor(bg.borderColor);
                        if (strokeRadius > 0.0F) {
                            canvas.drawRoundRect(box, strokeRadius, strokeRadius, capsulePaint);
                        } else {
                            canvas.drawRect(box, capsulePaint);
                        }
                    }
                }
            }
        }
    }

    private float[] range(long requestedStart, long requestedEnd) {
        int start = (int) Math.max(0L, Math.min(requestedStart, text.length()));
        int end = (int) Math.max(start, Math.min(requestedEnd, text.length()));
        if (start == end) {
            return new float[0];
        }
        int firstLine = layout.getLineForOffset(start);
        int lastLine = layout.getLineForOffset(end);
        float[] result = new float[(lastLine - firstLine + 1) * 4];
        int output = 0;
        Matrix scale = new Matrix();
        scale.setScale(SELECTION_COORDINATE_SCALE, SELECTION_COORDINATE_SCALE);
        Path selection = new Path();
        RectF bounds = new RectF();
        Region region = new Region();
        Region clip = new Region();
        Rect rect = new Rect();
        for (int line = firstLine; line <= lastLine; ++line) {
            int lineStart = Math.max(start, layout.getLineStart(line));
            int lineEnd = Math.min(end, layout.getLineEnd(line));
            if (lineStart >= lineEnd) {
                continue;
            }
            layout.getSelectionPath(lineStart, lineEnd, selection);
            includeOverflowingObjects(selection, line, lineStart, lineEnd);
            selection.computeBounds(bounds, true);
            // Scale local coordinates, not a distant line's absolute position, to preserve Region's integer range.
            float originX = bounds.left;
            float originY = layout.getLineTop(line);
            selection.offset(-originX, -originY);
            selection.transform(scale);
            selection.computeBounds(bounds, true);
            double right = Math.ceil(bounds.right);
            double bottom = Math.ceil((layout.getLineBottom(line) - originY) * SELECTION_COORDINATE_SCALE);
            if (!Double.isFinite(right) || !Double.isFinite(bottom)
                    || right >= Integer.MAX_VALUE || bottom >= Integer.MAX_VALUE) {
                throw new IllegalArgumentException("HuxerUI text selection exceeds the supported coordinate range");
            }
            // Preserve disjoint bidi fragments without including the next line's continuation path.
            clip.set(0, 0, (int) right, (int) bottom);
            region.setPath(selection, clip);
            RegionIterator fragments = new RegionIterator(region);
            while (fragments.next(rect)) {
                if (output + 4 > result.length) {
                    result = Arrays.copyOf(result, Math.max(output + 4, result.length * 2));
                }
                result[output++] = rect.left / SELECTION_COORDINATE_SCALE + originX + horizontalOffset;
                result[output++] = rect.top / SELECTION_COORDINATE_SCALE + originY;
                result[output++] = rect.width() / SELECTION_COORDINATE_SCALE;
                result[output++] = rect.height() / SELECTION_COORDINATE_SCALE;
            }
        }
        return output == result.length ? result : Arrays.copyOf(result, output);
    }

    private void includeOverflowingObjects(Path selection, int line, int start, int end) {
        if (!(text instanceof Spanned) || layout.getLineWidth(line) <= layout.getWidth()) {
            return;
        }
        Spanned attributed = (Spanned) text;
        Path overflow = new Path();
        for (InlineObjectSpan object : attributed.getSpans(start, end, InlineObjectSpan.class)) {
            if (object.width <= layout.getWidth()) {
                continue;
            }
            int offset = attributed.getSpanStart(object);
            float leading = layout.getPrimaryHorizontal(offset);
            float trailing = leading + (layout.isRtlCharAt(offset) ? -object.width : object.width);
            overflow.addRect(Math.min(leading, trailing), layout.getLineTop(line), Math.max(leading, trailing),
                    layout.getLineBottom(line), Path.Direction.CW);
        }
        if (!overflow.isEmpty() && !selection.op(overflow, Path.Op.UNION)) {
            throw new IllegalStateException("HuxerUI could not resolve inline object selection");
        }
    }

    static float resolveHorizontalOffset(
            CharSequence text, float availableWidth, float layoutWidth, Layout.Alignment alignment, int direction) {
        if (!Float.isFinite(availableWidth)) {
            return 0.0F;
        }
        if (alignment == Layout.Alignment.ALIGN_CENTER) {
            return (availableWidth - layoutWidth) * 0.5F;
        }
        boolean rightToLeft = isRightToLeft(text, direction);
        if ((alignment == Layout.Alignment.ALIGN_NORMAL && rightToLeft)
                || (alignment == Layout.Alignment.ALIGN_OPPOSITE && !rightToLeft)) {
            return availableWidth - layoutWidth;
        }
        return 0.0F;
    }

    static boolean isRightToLeft(CharSequence text, int direction) {
        return direction == 2
                || (direction != 1 && TextDirectionHeuristics.FIRSTSTRONG_LTR.isRtl(text, 0, text.length()));
    }

    private long previous(long requestedOffset) {
        int offset = (int) Math.max(0L, Math.min(requestedOffset, text.length()));
        if (offset == 0) {
            return 0L;
        }
        int result = paint.getTextRunCursor(text, 0, text.length(), false, offset, Paint.CURSOR_BEFORE);
        return result < 0 ? 0L : result;
    }

    private long next(long requestedOffset) {
        int offset = (int) Math.max(0L, Math.min(requestedOffset, text.length()));
        if (offset == text.length()) {
            return offset;
        }
        int result = paint.getTextRunCursor(text, 0, text.length(), false, offset, Paint.CURSOR_AFTER);
        return result < 0 ? text.length() : result;
    }
}

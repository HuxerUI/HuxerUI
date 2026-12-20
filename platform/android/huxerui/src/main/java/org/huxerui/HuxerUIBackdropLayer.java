package org.huxerui;

import android.graphics.Canvas;
import android.graphics.SurfaceTexture;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLExt;
import android.opengl.EGLSurface;
import android.opengl.GLES11Ext;
import android.opengl.GLES20;
import android.os.SystemClock;
import android.view.Surface;
import android.view.TextureView;

final class HuxerUIBackdropLayer extends TextureView implements TextureView.SurfaceTextureListener {
    static final int UNAVAILABLE = 0;
    static final int REUSE = 1;
    static final int RECORD = 2;
    private static final long NO_REVISION = -1L;
    // Detect stalled input buffers and a first output buffer that never latches.
    private static final long BUFFER_STALL_MS = 250;

    private final HuxerUIView owner;

    private EGLDisplay display = EGL14.EGL_NO_DISPLAY;
    private EGLContext context = EGL14.EGL_NO_CONTEXT;
    private EGLSurface output = EGL14.EGL_NO_SURFACE;
    private int generation;
    private int outputWidth;
    private int outputHeight;
    private int maximumTextureSize;
    private boolean bound;
    private boolean canRecover;

    private Capture capture;
    private boolean canRetryCapture;
    private boolean captureDisabled;

    // A new request can supersede the scene, but the capture in flight always completes with its own revision.
    private long requestedRevision = NO_REVISION;
    private long submittedRevision = NO_REVISION;
    private long failedRevision = NO_REVISION;
    private boolean fallbackAfterFailure;

    // The timestamp identifies the first buffer submitted for this activation.
    private long firstOutputTimestamp;
    private long outputDeadline;
    private boolean outputLatched;
    private final Runnable checkOutput = this::confirmOutput;

    HuxerUIBackdropLayer(HuxerUIView owner) {
        super(owner.getContext());
        this.owner = owner;
        setOpaque(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        setSurfaceTextureListener(this);
    }

    int maximumTextureSize(int width, int height) {
        return !captureDisabled && width == outputWidth && height == outputHeight ? maximumTextureSize : 0;
    }

    boolean canReuse(long revision) {
        return !fallbackAfterFailure && failedRevision != revision && (submittedRevision == revision ||
                (requestedRevision == revision && awaitingBackdropOutput()));
    }

    int use(long revision) {
        if (fallbackAfterFailure) {
            // The failed capture may trail the current scene. Show that scene through Canvas before trying again.
            fallbackAfterFailure = false;
            if (failedRevision != revision) requestFrame();
            return UNAVAILABLE;
        }
        if (failedRevision == revision) return UNAVAILABLE;
        if (capture != null && capture.pending() && capture.discard) return UNAVAILABLE;
        if (awaitingBackdropOutput()) {
            requestedRevision = revision;
            return REUSE;
        }
        return RECORD;
    }

    private boolean awaitingBackdropOutput() {
        return (hasSubmission() && !outputLatched) || (capture != null && capture.pending() && !capture.discard);
    }

    void deactivate() {
        requestedRevision = submittedRevision = NO_REVISION;
        outputLatched = false;
        removeCallbacks(checkOutput);
        if (capture != null) capture.cancel();
    }

    boolean hasSubmission() { return submittedRevision != NO_REVISION; }

    boolean hasLatchedOutput() {
        if (!outputLatched && hasSubmission()) {
            final SurfaceTexture texture = getSurfaceTexture();
            if (texture != null && texture.getTimestamp() >= firstOutputTimestamp) {
                outputLatched = true;
                canRecover = true;
                removeCallbacks(checkOutput);
                requestFrame();
            }
        }
        return outputLatched;
    }

    private void confirmOutput() {
        if (!hasSubmission() || hasLatchedOutput()) return;
        if (SystemClock.uptimeMillis() < outputDeadline) postOnAnimation(checkOutput);
        else recover();
    }

    Canvas beginCapture(int width, int height) {
        if (width <= 0 || height <= 0 || width > maximumTextureSize || height > maximumTextureSize) return null;
        try {
            if (capture == null || capture.width != width || capture.height != height) {
                if (!bind()) {
                    recover();
                    return null;
                }
                try {
                    closeCapture();
                    capture = new Capture(width, height);
                } finally {
                    unbind();
                }
            }
            return capture.surface.lockHardwareCanvas();
        } catch (IllegalStateException | Surface.OutOfResourcesException error) {
            if (capture != null) retryCapture(capture);
            else recover();
            return null;
        }
    }

    int endCapture(Canvas canvas, long revision, boolean complete) {
        final Capture current = capture;
        current.revision = revision;
        current.discard = !complete;
        try {
            current.surface.unlockCanvasAndPost(canvas);
            postDelayed(current.stalled, BUFFER_STALL_MS);
            if (!complete) return 0;
            requestedRevision = revision;
            return generation;
        } catch (IllegalStateException error) {
            retryCapture(current);
            return 0;
        }
    }

    private void present(long revision) {
        final boolean first = !hasSubmission();
        if (first) {
            // QueueBuffer's automatic timestamp uses the same monotonic clock if the EGL extension is unavailable.
            firstOutputTimestamp = System.nanoTime();
            EGLExt.eglPresentationTimeANDROID(display, output, firstOutputTimestamp);
        }
        if (EGL14.eglSwapBuffers(display, output)) {
            submittedRevision = revision;
            if (first) {
                outputDeadline = SystemClock.uptimeMillis() + BUFFER_STALL_MS;
                postOnAnimation(checkOutput);
            }
        } else if (lost(EGL14.eglGetError())) {
            recover();
        } else {
            rejectCapture(revision);
        }
    }

    private void rejectCapture(long revision) {
        failedRevision = revision;
        fallbackAfterFailure = true;
    }

    @Override
    public void onSurfaceTextureAvailable(SurfaceTexture texture, int width, int height) {
        outputWidth = width;
        outputHeight = height;
        canRecover = true;
        initialize(texture);
        if (maximumTextureSize == 0) recover();
    }

    @Override
    public void onSurfaceTextureSizeChanged(SurfaceTexture texture, int width, int height) {
        close();
        onSurfaceTextureAvailable(texture, width, height);
    }

    @Override
    public boolean onSurfaceTextureDestroyed(SurfaceTexture texture) {
        close();
        outputWidth = outputHeight = 0;
        return true;
    }

    @Override
    public void onSurfaceTextureUpdated(SurfaceTexture texture) {
        // TextureView can report an update before RenderThread has consumed the buffer.
        hasLatchedOutput();
    }

    private void initialize(SurfaceTexture texture) {
        if (EGL14.eglGetCurrentContext() != EGL14.EGL_NO_CONTEXT) return;
        display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
        // Older Android EGL bindings require both version outputs even when the caller ignores them.
        final int[] version = new int[2];
        if (!EGL14.eglInitialize(display, version, 0, version, 1)) {
            display = EGL14.EGL_NO_DISPLAY;
            return;
        }
        final EGLConfig[] configs = new EGLConfig[1];
        final int[] count = new int[1];
        final int[] options = {
            EGL14.EGL_SURFACE_TYPE, EGL14.EGL_WINDOW_BIT, EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
            EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_ALPHA_SIZE, 8,
            EGL14.EGL_NONE,
        };
        if (!EGL14.eglChooseConfig(display, options, 0, configs, 0, 1, count, 0) || count[0] == 0) {
            close();
            return;
        }
        context = EGL14.eglCreateContext(display, configs[0], EGL14.EGL_NO_CONTEXT,
                new int[]{EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE}, 0);
        if (context == EGL14.EGL_NO_CONTEXT) {
            close();
            return;
        }
        output = EGL14.eglCreateWindowSurface(display, configs[0], texture, new int[]{EGL14.EGL_NONE}, 0);
        if (output == EGL14.EGL_NO_SURFACE || !bind()) {
            close();
            return;
        }

        final int[] limit = new int[1];
        GLES20.glGetIntegerv(GLES20.GL_MAX_TEXTURE_SIZE, limit, 0);
        maximumTextureSize = limit[0];
        ++generation;
        canRetryCapture = true;
        captureDisabled = false;
        unbind();
        requestFrame();
    }

    private void requestFrame() {
        if (isAttachedToWindow()) owner.postInvalidateOnAnimation();
    }

    private static boolean lost(int error) {
        return error == EGL14.EGL_CONTEXT_LOST || error == EGL14.EGL_BAD_CONTEXT ||
                error == EGL14.EGL_BAD_SURFACE || error == EGL14.EGL_BAD_NATIVE_WINDOW;
    }

    private boolean bind() {
        if (EGL14.eglGetCurrentContext() != EGL14.EGL_NO_CONTEXT) return false;
        bound = EGL14.eglMakeCurrent(display, output, output, context);
        return bound;
    }

    private void unbind() {
        EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
        bound = false;
    }

    private void recover() {
        close();
        requestFrame();
        if (!canRecover || !isAvailable()) return;
        canRecover = false;
        final SurfaceTexture texture = getSurfaceTexture();
        final int lostGeneration = generation;
        postOnAnimation(() -> {
            if (maximumTextureSize == 0 && isAttachedToWindow() && isAvailable() &&
                    texture == getSurfaceTexture() && generation == lostGeneration) {
                initialize(texture);
            }
        });
    }

    private void retryCapture(Capture current) {
        if (capture != current) return;
        if (!bound && !bind()) {
            recover();
            return;
        }
        // An input timeout can be a lost Canvas buffer. Renew only its queue and keep the last complete output.
        closeCapture();
        unbind();
        captureDisabled = !canRetryCapture;
        canRetryCapture = false;
        requestFrame();
    }

    private void closeCapture() {
        if (capture != null) {
            capture.close();
            capture = null;
        }
    }

    private void close() {
        maximumTextureSize = 0;
        deactivate();
        failedRevision = NO_REVISION;
        fallbackAfterFailure = false;
        closeCapture();
        if (bound) unbind();
        if (context != EGL14.EGL_NO_CONTEXT) {
            EGL14.eglDestroyContext(display, context);
            context = EGL14.EGL_NO_CONTEXT;
        }
        if (output != EGL14.EGL_NO_SURFACE) {
            EGL14.eglDestroySurface(display, output);
            output = EGL14.EGL_NO_SURFACE;
        }
        if (display != EGL14.EGL_NO_DISPLAY) {
            EGL14.eglTerminate(display);
            display = EGL14.EGL_NO_DISPLAY;
        }
    }

    private final class Capture {
        final SurfaceTexture texture;
        final Surface surface;
        final int width;
        final int height;
        final int outputGeneration = generation;
        final int[] name = new int[1];
        final float[] transform = new float[16];
        long revision = NO_REVISION;
        long timestamp;
        boolean discard;
        final Runnable stalled = () -> {
            if (capture == this && pending()) retryCapture(this);
        };

        Capture(int width, int height) {
            this.width = width;
            this.height = height;
            GLES20.glGenTextures(1, name, 0);
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, name[0]);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_NEAREST);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_NEAREST);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_S,
                    GLES20.GL_CLAMP_TO_EDGE);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_T,
                    GLES20.GL_CLAMP_TO_EDGE);
            texture = new SurfaceTexture(name[0]);
            // Size the consumer before connecting its producer so the first hardware Canvas has the new dimensions.
            texture.setDefaultBufferSize(width, height);
            texture.setOnFrameAvailableListener(ignored -> consume(), getHandler());
            surface = new Surface(texture);
        }

        boolean pending() { return revision != NO_REVISION; }

        private void consume() {
            if (capture != this || outputGeneration != generation || !pending()) return;
            if (!bind()) {
                recover();
                return;
            }
            final long ready = revision;
            final boolean cancelled = discard;
            try {
                texture.updateTexImage();
                final long next = texture.getTimestamp();
                if (next <= timestamp) return;
                timestamp = next;
                revision = NO_REVISION;
                discard = false;
                canRetryCapture = true;
                removeCallbacks(stalled);
                if (!cancelled) {
                    texture.getTransformMatrix(transform);
                    if (owner.completeGpuBackdropCapture(ready, outputGeneration, name[0], transform)) {
                        present(ready);
                    } else {
                        rejectCapture(ready);
                    }
                }
            } catch (IllegalStateException error) {
                retryCapture(this);
                return;
            } finally {
                if (bound) unbind();
            }
            if (cancelled || (requestedRevision != NO_REVISION &&
                    (!outputLatched || submittedRevision != requestedRevision))) {
                requestFrame();
            }
        }

        void cancel() {
            if (!pending() || discard) return;
            discard = true;
            owner.completeGpuBackdropCapture(revision, outputGeneration, 0, null);
        }

        void close() {
            cancel();
            removeCallbacks(stalled);
            texture.setOnFrameAvailableListener(null);
            surface.release();
            texture.release();
            if (bound) GLES20.glDeleteTextures(1, name, 0);
        }
    }
}

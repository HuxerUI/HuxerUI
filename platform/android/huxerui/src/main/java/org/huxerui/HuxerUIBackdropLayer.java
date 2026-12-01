package org.huxerui;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.SurfaceTexture;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES11Ext;
import android.opengl.GLES20;
import android.os.Handler;
import android.os.HandlerThread;
import android.view.Surface;
import android.view.TextureView;
import android.view.View;
import android.view.ViewParent;

import java.util.concurrent.Semaphore;
import java.util.concurrent.TimeUnit;

final class HuxerUIBackdropLayer extends TextureView implements TextureView.SurfaceTextureListener {
    private static final long FRAME_WAIT_MS = 16;
    private static final long CAPTURE_STALL_MS = 250;

    // The EGL context and output surface follow the TextureView surface's lifetime.
    private EGLDisplay display = EGL14.EGL_NO_DISPLAY;
    private EGLContext context = EGL14.EGL_NO_CONTEXT;
    private EGLSurface output = EGL14.EGL_NO_SURFACE;
    private HandlerThread notifications;
    private Capture capture;

    // Store the texture name and a generation that changes even when EGL reuses a context handle.
    private final int[] textureInfo = new int[2];
    private int maximumTextureSize;

    // Discard the first capture after changing the producer's buffer size.
    private int atlasWidth;
    private int atlasHeight;
    private boolean primeAtlas;

    private boolean bound;
    private boolean canRecover;
    private long initialOutputTimestamp;
    private boolean outputLatched;

    HuxerUIBackdropLayer(Context owner) {
        super(owner);
        setOpaque(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        setSurfaceTextureListener(this);
    }

    int maximumTextureSize() {
        return capture == null ? 0 : maximumTextureSize;
    }

    Canvas beginCapture(int width, int height) {
        final Capture current = capture;
        if (current == null || width <= 0 || height <= 0 || width > maximumTextureSize || height > maximumTextureSize) {
            return null;
        }
        if (current.pending) {
            // Drain an earlier submission before changing atlas geometry or posting another buffer.
            if (!latch(current, null, 0)) return null;
            unbind();
        }
        try {
            if (width != atlasWidth || height != atlasHeight) {
                current.texture.setDefaultBufferSize(width, height);
                atlasWidth = width;
                atlasHeight = height;
                primeAtlas = true;
            }
            return current.surface.lockHardwareCanvas();
        } catch (IllegalStateException | Surface.OutOfResourcesException error) {
            if (!current.surface.isValid()) recover();
            return null;
        }
    }

    void endCapture(Canvas canvas) {
        capture.pending = true;
        try {
            capture.surface.unlockCanvasAndPost(canvas);
        } catch (IllegalStateException error) {
            recover();
        }
    }

    int[] acquire(float[] transform) {
        final Capture current = capture;
        if (current == null || !current.pending) return null;
        if (!primeAtlas && latch(current, transform, FRAME_WAIT_MS)) return textureInfo;
        // A newly sized producer may still post the old buffer size. Drain this frame on a later draw.
        primeAtlas = false;
        if (capture == current) current.retryWhenReady();
        return null;
    }

    private boolean latch(Capture current, float[] transform, long wait) {
        if (EGL14.eglGetCurrentContext() != EGL14.EGL_NO_CONTEXT) return false;
        if (!current.awaitFrame(wait)) {
            if (transform == null) current.retryWhenReady();
            return false;
        }
        if (!bind()) {
            if (lost(EGL14.eglGetError())) {
                recover();
            } else {
                current.signalFrame();
            }
            return false;
        }
        try {
            if (current.latch(transform)) return true;
        } catch (IllegalStateException error) {
            recover();
            return false;
        }
        unbind();
        if (transform == null) current.retryWhenReady();
        return false;
    }

    boolean present(boolean frame_ready) {
        if (!bound) return false;
        final boolean swapped = frame_ready && EGL14.eglSwapBuffers(display, output);
        final int error = frame_ready && !swapped ? EGL14.eglGetError() : EGL14.EGL_SUCCESS;
        unbind();
        if (swapped) canRecover = true;
        else if (lost(error)) recover();
        return swapped;
    }

    boolean hasLatchedOutput() {
        if (!outputLatched) {
            final SurfaceTexture texture = getSurfaceTexture();
            outputLatched = texture != null && texture.getTimestamp() != initialOutputTimestamp;
        }
        return outputLatched;
    }

    @Override
    public void onSurfaceTextureAvailable(SurfaceTexture texture, int width, int height) {
        canRecover = true;
        initialize(texture);
        if (capture == null) recover();
    }

    private void initialize(SurfaceTexture texture) {
        if (EGL14.eglGetCurrentContext() != EGL14.EGL_NO_CONTEXT) return;
        display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
        if (!EGL14.eglInitialize(display, null, 0, null, 0)) {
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

        // The UI thread can wait for the capture during drawing, so frame callbacks need a separate thread.
        notifications = new HandlerThread("HuxerUI backdrop capture");
        notifications.start();
        Handler handler = new Handler(notifications.getLooper());
        GLES20.glGetIntegerv(GLES20.GL_MAX_TEXTURE_SIZE, textureInfo, 0);
        maximumTextureSize = textureInfo[0];
        GLES20.glGenTextures(1, textureInfo, 0);
        ++textureInfo[1];
        capture = new Capture(textureInfo[0], handler);
        initialOutputTimestamp = texture.getTimestamp();
        outputLatched = false;
        unbind();
        requestFrame();
    }

    @Override
    public void onSurfaceTextureSizeChanged(SurfaceTexture texture, int width, int height) {
        close();
        onSurfaceTextureAvailable(texture, width, height);
    }

    @Override
    public boolean onSurfaceTextureDestroyed(SurfaceTexture texture) {
        close();
        return true;
    }

    @Override
    public void onSurfaceTextureUpdated(SurfaceTexture texture) {}

    private void requestFrame() {
        final ViewParent parent = getParent();
        if (isAttachedToWindow() && parent instanceof View) ((View) parent).postInvalidateOnAnimation();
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
        if (!canRecover || !isAvailable()) return;
        canRecover = false;
        final SurfaceTexture texture = getSurfaceTexture();
        final int generation = textureInfo[1];
        postOnAnimation(() -> {
            if (capture == null && isAttachedToWindow() && isAvailable() &&
                    texture == getSurfaceTexture() && generation == textureInfo[1]) {
                initialize(texture);
            }
        });
    }

    private void close() {
        atlasWidth = atlasHeight = 0;
        primeAtlas = false;
        if (bound) unbind();
        if (capture != null) {
            capture.close();
            capture = null;
        }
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
        if (notifications != null) {
            notifications.quitSafely();
            notifications = null;
        }
    }

    private final class Capture {
        final Surface surface;
        private final SurfaceTexture texture;
        private final Semaphore available = new Semaphore(0);
        private long timestamp;

        // At most one posted atlas may be awaiting consumption. Only the UI thread changes pending.
        private boolean pending;
        private boolean retrying;
        private boolean wakeWhenReady;
        private final Runnable redraw = () -> {
            if (capture == this && pending) requestFrame();
        };
        private final Runnable stalled = () -> {
            if (capture != this || !pending) return;
            retrying = false;
            if (available.availablePermits() == 0) recover();
            else requestFrame();
        };

        Capture(int name, Handler handler) {
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, name);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_NEAREST);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_NEAREST);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_S,
                    GLES20.GL_CLAMP_TO_EDGE);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_T,
                    GLES20.GL_CLAMP_TO_EDGE);
            texture = new SurfaceTexture(name);
            texture.setOnFrameAvailableListener(ignored -> signalFrame(), handler);
            surface = new Surface(texture);
        }

        synchronized void signalFrame() {
            if (available.availablePermits() == 0) available.release();
            if (wakeWhenReady) {
                wakeWhenReady = false;
                post(redraw);
            }
        }

        synchronized void retryWhenReady() {
            // The notification may have raced with the UI thread giving up this frame.
            if (available.availablePermits() == 0) {
                wakeWhenReady = true;
            } else {
                removeCallbacks(redraw);
                post(redraw);
            }
            if (!retrying) {
                retrying = true;
                postDelayed(stalled, CAPTURE_STALL_MS);
            }
        }

        boolean awaitFrame(long wait) {
            if (wait == 0) return available.tryAcquire();
            try {
                return available.tryAcquire(wait, TimeUnit.MILLISECONDS);
            } catch (InterruptedException error) {
                Thread.currentThread().interrupt();
                return false;
            }
        }

        boolean latch(float[] output) {
            texture.updateTexImage();
            final long next = texture.getTimestamp();
            if (next <= timestamp) return false;
            timestamp = next;
            if (output != null) texture.getTransformMatrix(output);
            pending = false;
            if (retrying) cancelRetry();
            return true;
        }

        private synchronized void cancelRetry() {
            wakeWhenReady = false;
            retrying = false;
            removeCallbacks(redraw);
            removeCallbacks(stalled);
        }

        void close() {
            texture.setOnFrameAvailableListener(null);
            cancelRetry();
            surface.release();
            texture.release();
        }
    }
}

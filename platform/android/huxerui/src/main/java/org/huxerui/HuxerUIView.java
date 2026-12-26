package org.huxerui;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.DashPathEffect;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.LinearGradient;
import android.graphics.RadialGradient;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.os.SystemClock;
import android.os.Build;
import android.os.Bundle;
import android.text.Layout;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.CharacterStyle;
import android.text.style.MetricAffectingSpan;
import android.text.TextPaint;
import android.util.AttributeSet;
import android.util.LongSparseArray;
import android.util.LruCache;
import android.util.SparseIntArray;
import android.util.TypedValue;
import android.view.KeyEvent;
import android.view.DragEvent;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.Surface;
import android.view.SurfaceView;
import android.view.VelocityTracker;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.view.ViewTreeObserver;
import android.view.WindowInsets;
import android.view.WindowInsetsAnimation;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeProvider;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

import java.nio.charset.StandardCharsets;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Objects;

public final class HuxerUIView extends ViewGroup {
    private static final int POINTER_DOWN = 0;
    private static final int POINTER_UP = 1;
    private static final int POINTER_MOVE = 2;
    private static final int POINTER_CANCEL = 3;

    private static final int POINTER_DEVICE_MOUSE = 0;
    private static final int POINTER_DEVICE_TOUCH = 1;
    private static final int POINTER_DEVICE_PEN = 2;

    // These values mirror PointerCursorKind across JNI.
    private static final int POINTER_CURSOR_TEXT = 1;
    private static final int POINTER_CURSOR_HAND = 2;
    private static final int POINTER_CURSOR_CROSSHAIR = 3;
    private static final int POINTER_CURSOR_MOVE = 4;
    private static final int POINTER_CURSOR_GRAB = 5;
    private static final int POINTER_CURSOR_GRABBING = 6;
    private static final int POINTER_CURSOR_RESIZE_HORIZONTAL = 7;
    private static final int POINTER_CURSOR_RESIZE_VERTICAL = 8;
    private static final int POINTER_CURSOR_RESIZE_NORTHEAST_SOUTHWEST = 9;
    private static final int POINTER_CURSOR_RESIZE_NORTHWEST_SOUTHEAST = 10;
    private static final int POINTER_CURSOR_NOT_ALLOWED = 11;
    private static final int POINTER_CURSOR_WAIT = 12;

    // These values form the JNI protocol decoded explicitly by the platform adapter.
    private static final int BACK_BEGIN = 0;
    private static final int BACK_UPDATE = 1;
    private static final int BACK_CANCEL = 2;
    private static final int BACK_COMMIT = 3;

    private static final int TEXT_ALIGN_CENTER = 1;
    private static final int TEXT_ALIGN_TRAILING = 2;
    private static final int TEXT_VERTICAL_ALIGN_CENTER = 1;
    private static final int TEXT_VERTICAL_ALIGN_BOTTOM = 2;
    private static final int TEXT_WRAP_WORD = 1;
    private static final int TEXT_DIRECTION_LEFT_TO_RIGHT = 1;
    private static final int TEXT_DIRECTION_RIGHT_TO_LEFT = 2;
    private static final int FONT_FAMILY_MONOSPACE = 1;
    private static final int FONT_FAMILY_NAMED = 2;
    private static final int FONT_FAMILY_CUSTOM = 3;
    private static final int TEXT_DECORATION_UNDERLINE = 1;
    private static final int TEXT_DECORATION_STRIKE_THROUGH = 2;
    private static final int STROKE_CAP_ROUND = 1;
    private static final int STROKE_CAP_SQUARE = 2;
    private static final int STROKE_JOIN_ROUND = 1;
    private static final int STROKE_JOIN_BEVEL = 2;
    private static final int PATH_FILL_EVEN_ODD = 1;
    private static final int ROUND_RECT_PATH_KEY = -1;
    private static final int BRUSH_COLOR = 1;
    private static final int BRUSH_LINEAR_GRADIENT = 2;
    private static final int BRUSH_RADIAL_GRADIENT = 3;

    private static final int PATH_MOVE_TO = 0;
    private static final int PATH_LINE_TO = 1;
    private static final int PATH_QUADRATIC_TO = 2;
    private static final int PATH_CUBIC_TO = 3;
    private static final int PATH_CLOSE = 4;
    private static final int IMAGE_CACHE_BUDGET = 64 * 1024 * 1024;
    private static final long[] EMPTY_PLATFORM_COMPOSITION = new long[0];

    static final int SYSTEM_BAR_CONTENT_LIGHT = 1;
    static final int SYSTEM_BAR_CONTENT_DARK = 2;

    interface SystemBarsController {
        void setContentBrightness(int statusBar, int navigationBar);
    }

    /**
     * Activity-owned presentation operations; request codes are allocated by HuxerUI and must be forwarded unchanged.
     * The host reserves codes 0x40000000 through 0x7ffffffe for this route; other result handlers use a different range.
     */
    public interface ActivityResultHost {
        /** Starts a result-producing Activity on the main thread; a launch failure may throw RuntimeException. */
        void launch(Intent intent, int requestCode);

        /** Requests dismissal on the main thread; completion still requires the matching result or host closure. */
        void cancel(int requestCode);
    }

    /** Supplies a drag grant from the owning Activity without assuming the View's Context is an Activity. */
    public interface FileDropPermissionRequester {
        /** Returns a grant held through the last file reference or pending content read, or null if unavailable. */
        AutoCloseable request(DragEvent event);
    }

    /**
     * Visibility and activation of this native window attachment, independent of aggregate application lifecycle.
     * ACTIVE accepts input, INACTIVE is visible without focus, and BACKGROUND is not presented.
     */
    public enum WindowLifecycleState {
        ACTIVE(0),
        INACTIVE(1),
        BACKGROUND(2);

        private final int nativeValue;

        WindowLifecycleState(int nativeValue) {
            this.nativeValue = nativeValue;
        }
    }

    private static final float SCROLL_STEP = 48.0F;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
    private final TextPaint textPaint = new TextPaint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
    private final Rect textBounds = new Rect();
    private final RectF rect = new RectF();
    private final Path scratchPath = new Path();
    private final LruCache<PathKey, Path> pathCache = new LruCache<>(128);
    private final LruCache<FontKey, Typeface> fontCache = new LruCache<>(32);
    private final LruCache<String, Typeface> customFontCache = new LruCache<>(32);
    private final ParagraphCache paragraphCache = new ParagraphCache();
    private final LruCache<Long, Bitmap> imageCache = new LruCache<Long, Bitmap>(IMAGE_CACHE_BUDGET) {
        @Override
        protected int sizeOf(Long identity, Bitmap bitmap) {
            // Cap one entry at the budget so an oversized image remains cached until another image evicts it.
            return Math.min(bitmap.getAllocationByteCount(), IMAGE_CACHE_BUDGET);
        }
    };
    private HuxerUIShadowRenderer shadowRenderer;
    private final Matrix transform = new Matrix();
    private final float[] transformValues = new float[9];
    private float[] pixelTranslations = new float[32];
    private int translationIndex;
    private final int[] screenLocation = new int[2];
    private final HuxerUIAccessibilityProvider accessibilityProvider;
    private HuxerUIFilePicker filePicker;
    private HuxerUIApplication application;
    private final LongSparseArray<PlatformViewContainer> platformViews = new LongSparseArray<>();
    private final LongSparseArray<HuxerUITextureLayer> textureLayers = new LongSparseArray<>();

    // Keep a complete base slice visible until the TextureView consumes this activation's first output buffer.
    private HuxerUIBackdropLayer backdropLayer;
    private HuxerUIBackdropRenderer backdropRenderer;
    private HuxerUIBackdropFallback backdropFallback;
    private boolean backdropActive;
    private boolean captureBackdropBootstrap;
    private Bitmap backdropBootstrap;

    private final SparseIntArray pointerButtons = new SparseIntArray();
    private float density;
    private int windowClearColor;
    private final ViewTreeObserver.OnPreDrawListener preDrawListener = this::prepareDraw;
    private final ViewTreeObserver.OnGlobalFocusChangeListener platformViewFocusListener =
            this::synchronizePlatformViewFocus;
    private final Runnable frameCallback = this::runScheduledFrame;

    private long nativeHandle;
    private boolean frameScheduled;
    private long frameTime;
    private HuxerUIInputConnection inputConnection;
    private long keyboardRequestGeneration;
    private int resizeImeInsetBottom;
    private int keyboardInsetBottom;
    private int keyboardAnimationInsetBottom = -1;
    private boolean resizeForKeyboard;
    private final int[] locationInWindow = new int[2];
    private int safeInsetLeft;
    private int safeInsetTop;
    private int safeInsetRight;
    private int safeInsetBottom;
    private int legacyRootSafeInsetBottom;
    private SystemBarsController systemBarsController;
    private ActivityResultHost activityResultHost;
    private HuxerUIActivityResultLauncher activityResults = new HuxerUIActivityResultLauncher(null);
    private boolean activityResultResumed;
    private FileDropPermissionRequester fileDropPermissionRequester;
    private HuxerUIExternalDrop.Source externalDragSource;
    private long externalDropSession;
    private boolean externalDropStarted;
    private boolean externalDropHover;
    private String[] externalDropTypes = new String[0];
    private HuxerUIApplication.PermissionLauncher permissionLauncher;
    private long presentationIdentity = 1;
    private long[] platformComposition = EMPTY_PLATFORM_COMPOSITION;
    private boolean nativeDrawing;
    private boolean applyingPlatformViewFocus;
    private boolean platformAccessibilityStructureChanged;
    private long touchPlatformViewIdentity;
    private VelocityTracker scrollTracker;
    private float lastScrollX;
    private float lastScrollY;
    private boolean platformTabKeyHandled;
    private HuxerUIApplicationActivation startupApplicationActivation;
    private final ArrayList<HuxerUIApplicationActivation> pendingApplicationActivations = new ArrayList<>();
    private WindowLifecycleState windowLifecycleState = WindowLifecycleState.ACTIVE;

    public HuxerUIView(Context context) {
        this(context, null);
    }

    public HuxerUIView(Context context, AttributeSet attributes) {
        this(context, attributes, 0);
    }

    public HuxerUIView(Context context, AttributeSet attributes, int defaultStyleAttribute) {
        super(context, attributes, defaultStyleAttribute);
        accessibilityProvider = new HuxerUIAccessibilityProvider(this);
        filePicker = new HuxerUIFilePicker(this, activityResults);
        density = getResources().getDisplayMetrics().density;
        setFocusable(true);
        setFocusableInTouchMode(true);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            // HuxerUI paints component focus indication within this host.
            setDefaultFocusHighlightEnabled(false);
        }
        setClickable(true);
        setWillNotDraw(false);
        if (Build.VERSION.SDK_INT >= 29) {
            setForceDarkAllowed(false);
        }
    }

    void setSystemBarsController(SystemBarsController controller) {
        systemBarsController = controller;
    }

    /**
     * Supplies temporary URI access for dropped files and content streams such as images and custom formats.
     * Passing null disables file reception and leaves streams subject to existing permissions.
     * Inline text, HTML and links do not require a grant.
     */
    public void setFileDropPermissionRequester(FileDropPermissionRequester requester) {
        endExternalDropHover();
        externalDropStarted = false;
        fileDropPermissionRequester = requester;
    }

    private void endExternalDropHover() {
        if (externalDropHover) {
            externalDropHover = false;
            if (nativeHandle != 0L) {
                try {
                    nativeExternalDrag(nativeHandle, externalDropSession, 2, 0, 0, null, null);
                } catch (RuntimeException ignored) {
                }
            }
        }
    }

    private boolean updateExternalDropHover(DragEvent event) {
        int phase = externalDropHover ? 1 : 0;
        if (!externalDropHover) {
            ++externalDropSession;
            externalDropHover = true;
        }
        return nativeExternalDrag(nativeHandle, externalDropSession, phase,
                event.getX() / density, event.getY() / density, externalDropTypes, null);
    }

    private boolean beginFileDrag(long id, String[] values) {
        if (Build.VERSION.SDK_INT < 24 || externalDragSource != null) return false;
        externalDragSource = new HuxerUIExternalDrop.Source(id);
        if (externalDragSource.begin(this, values)) return true;
        externalDragSource.finish(false);
        externalDragSource = null;
        return false;
    }

    private boolean beginContentDrag(long id, byte[] text, byte[] html, String[] types, byte[][] bytes) {
        if (Build.VERSION.SDK_INT < 24 || externalDragSource != null) return false;
        externalDragSource = new HuxerUIExternalDrop.Source(id);
        if (externalDragSource.beginContent(this, text, html, types, bytes)) return true;
        externalDragSource.finish(false);
        externalDragSource = null;
        return false;
    }

    private void cancelExternalDrag() {
        if (Build.VERSION.SDK_INT < 24 || externalDragSource == null) return;
        HuxerUIExternalDrop.Source source = externalDragSource;
        externalDragSource = null;
        source.finish(false);
        if (isAttachedToWindow()) cancelDragAndDrop();
    }

    private void endExternalDrag(boolean copied) {
        HuxerUIExternalDrop.Source source = externalDragSource;
        if (source == null) return;
        externalDragSource = null;
        source.finish(copied && !source.droppedLocally);
        if (nativeHandle != 0L) nativeLocalDrag(nativeHandle, source.id, DragEvent.ACTION_DRAG_ENDED, 0, 0, copied);
    }

    @Override
    public boolean onDragEvent(DragEvent event) {
        if (Build.VERSION.SDK_INT < 24 || nativeHandle == 0L) return false;
        try {
            if (event.getLocalState() instanceof HuxerUIExternalDrop.Source) {
                if (event.getLocalState() != externalDragSource) return false;
                if (event.getAction() == DragEvent.ACTION_DRAG_STARTED) return true;
                if (event.getAction() == DragEvent.ACTION_DRAG_ENDED) {
                    endExternalDrag(event.getResult());
                    return true;
                }
                HuxerUIExternalDrop.Source source = externalDragSource;
                boolean accepted = nativeLocalDrag(nativeHandle, source.id, event.getAction(),
                        event.getX() / density, event.getY() / density, false);
                if (event.getAction() == DragEvent.ACTION_DROP) source.droppedLocally = accepted;
                return accepted;
            }
            switch (event.getAction()) {
                case DragEvent.ACTION_DRAG_STARTED:
                    endExternalDropHover();
                    ClipDescription description = event.getClipDescription();
                    externalDropStarted = description != null && description.getMimeTypeCount() > 0;
                    if (externalDropStarted) {
                        externalDropTypes = new String[description.getMimeTypeCount()];
                        for (int index = 0; index < externalDropTypes.length; ++index) {
                            externalDropTypes[index] = description.getMimeType(index);
                        }
                    }
                    return externalDropStarted;
                case DragEvent.ACTION_DRAG_ENTERED:
                case DragEvent.ACTION_DRAG_LOCATION:
                    return externalDropStarted && updateExternalDropHover(event);
                case DragEvent.ACTION_DRAG_EXITED:
                    endExternalDropHover();
                    return externalDropStarted;
                case DragEvent.ACTION_DROP:
                    if (!externalDropStarted || !updateExternalDropHover(event)) {
                        endExternalDropHover();
                        return false;
                    }
                    HuxerUIExternalDrop.Incoming incoming =
                            new HuxerUIExternalDrop.Incoming(getContext(), event, fileDropPermissionRequester);
                    boolean accepted = false;
                    try {
                        accepted = nativeExternalDrag(nativeHandle, externalDropSession, 3,
                                event.getX() / density, event.getY() / density, externalDropTypes, incoming);
                        return accepted;
                    } finally {
                        endExternalDropHover();
                        if (!accepted && incoming.access != null) incoming.access.close();
                    }
                case DragEvent.ACTION_DRAG_ENDED:
                    endExternalDropHover();
                    externalDropStarted = false;
                    externalDropTypes = new String[0];
                    return true;
                default:
                    return false;
            }
        } catch (RuntimeException exception) {
            endExternalDropHover();
            externalDropStarted = false;
            return false;
        }
    }

    /**
     * Replaces this window's Activity endpoint on the main thread. Old launchers permanently lose presentation access.
     * Pass null before destroying the host. Custom hosts forward lifecycle, saved state, and result callbacks below.
     * Install before native attachment; changing the endpoint requires recreating its window modules and services.
     * @param host Activity-owned operations, or null to disable result-producing presentation.
     */
    public void setActivityResultHost(ActivityResultHost host) {
        HuxerUIActivityResultLauncher.requireThread();
        if (activityResultHost == host) return;
        filePicker.cancelActive();
        activityResults.close();
        activityResultHost = host;
        activityResults = new HuxerUIActivityResultLauncher(host);
        filePicker = new HuxerUIFilePicker(this, activityResults);
        activityResults.setResumed(activityResultResumed);
    }

    /**
     * Returns this attachment's launcher on the main thread, including when presentation is unavailable.
     * Capture it once during window-module creation, not on each invocation; unavailable launches report onFailure.
     */
    public HuxerUIActivityResultLauncher getActivityResultLauncher() {
        HuxerUIActivityResultLauncher.requireThread();
        return activityResults;
    }

    /** Forwards onActivityResult on the main thread; false leaves an unrelated result to the host's other handlers. */
    public boolean dispatchActivityResult(int requestCode, int resultCode, Intent data) {
        return activityResults.dispatchResult(requestCode, resultCode, data);
    }

    /**
     * Forwards Activity onResume/onPause on the main thread, independently of View focus.
     * Focus alone does not establish Activity readiness. False defers new launches without canceling active work.
     */
    public void setActivityResultResumed(boolean resumed) {
        HuxerUIActivityResultLauncher.requireThread();
        activityResultResumed = resumed;
        activityResults.setResumed(resumed);
    }

    /** Pauses admission and saves request-code progress in onSaveInstanceState; pending operations are not restored. */
    public void saveActivityResultState(Bundle state) {
        setActivityResultResumed(false);
        HuxerUIActivityResultLauncher.saveState(state);
    }

    /** Restores a nullable saved Bundle on the main thread in onCreate, before any result-producing activities start. */
    public static void restoreActivityResultState(Bundle state) {
        HuxerUIActivityResultLauncher.restoreState(state);
    }

    /**
     * Replaces the presentation endpoint for requests originating from this View on the main thread.
     * @param launcher Activity-owned operations, or null to remove presentation support.
     * Pending requests belonging to the previous launcher are invalidated and its generation is advanced.
     */
    public void setPermissionLauncher(HuxerUIApplication.PermissionLauncher launcher) {
        if (permissionLauncher == launcher) {
            return;
        }
        HuxerUIApplication owner = HuxerUIApplication.current();
        if (owner != null) owner.retireLauncher(permissionLauncher);
        ++presentationIdentity;
        permissionLauncher = launcher;
    }

    /**
     * Forwards an Activity permission completion to the active application host on the main thread.
     * @param requestCode Correlation code from the launcher's original request.
     * @param permissions Android permission names returned by the Activity.
     * @param grantResults Corresponding Android grant results, possibly empty on cancellation.
     * @return Whether the application recognized and consumed this completion.
     */
    public boolean dispatchPermissionResult(int requestCode, String[] permissions, int[] grantResults) {
        HuxerUIApplication owner = HuxerUIApplication.current();
        return owner != null && owner.dispatchPermissionResult(requestCode, permissions, grantResults);
    }

    /**
     * Supplies input once on attachment: startup for a new Runtime, a later activation for an existing Runtime.
     * @param intent Initial Intent, or null; do not replay it for an Activity recreation.
     * @throws IllegalStateException If this View already has a native attachment.
     */
    public void setStartupApplicationIntent(Intent intent) {
        if (nativeHandle != 0L) {
            throw new IllegalStateException(
                    "HuxerUI startup application Intent must be set before the View is attached");
        }
        startupApplicationActivation = HuxerUIApplicationActivation.fromIntent(getContext(), intent);
    }

    /**
     * Delivers a later supported Intent to the application, queueing it until View attachment when necessary.
     * @param intent New activation Intent, or null; hosts are responsible for avoiding duplicate delivery.
     * @return Whether the Intent decoded to a supported activation and was delivered or queued.
     */
    public boolean dispatchApplicationIntent(Intent intent) {
        HuxerUIApplicationActivation activation = HuxerUIApplicationActivation.fromIntent(getContext(), intent);
        if (activation == null) {
            return false;
        }
        if (nativeHandle == 0L) {
            pendingApplicationActivations.add(activation);
        } else {
            handleNativeApplicationActivation(activation);
        }
        return true;
    }

    /**
     * {@inheritDoc}
     * Updates this window's native lifecycle after Android focus changes.
     * @param hasWindowFocus Whether the containing window now has input focus.
     */
    @Override
    public void onWindowFocusChanged(boolean hasWindowFocus) {
        super.onWindowFocusChanged(hasWindowFocus);
        updateWindowLifecycle();
    }

    /**
     * {@inheritDoc}
     * @param visibility Android visibility of the containing window; used to update the attachment's lifecycle.
     */
    @Override
    protected void onWindowVisibilityChanged(int visibility) {
        super.onWindowVisibilityChanged(visibility);
        updateWindowLifecycle();
    }

    /**
     * Derives window lifecycle from Android visibility and focus on the main thread.
     */
    private void updateWindowLifecycle() {
        setWindowLifecycleState(getWindowVisibility() != VISIBLE ? WindowLifecycleState.BACKGROUND
                : hasWindowFocus() ? WindowLifecycleState.ACTIVE : WindowLifecycleState.INACTIVE);
    }

    /**
     * Publishes this attachment's lifecycle independently of application Activity aggregation.
     * @param state Non-null window state supplied on the main thread; retained for future native attachment.
     */
    public void setWindowLifecycleState(WindowLifecycleState state) {
        windowLifecycleState = Objects.requireNonNull(state);
        if (nativeHandle != 0L) {
            if (state != WindowLifecycleState.BACKGROUND) {
                nativeUpdateSystemTheme(nativeHandle, systemDarkTheme());
            }
            nativeUpdateWindowLifecycleState(nativeHandle, state.nativeValue);
        }
    }

    /**
     * Borrows this View's explicit presentation endpoint on the main thread.
     * @return The configured launcher, or null; callers check native attachment and visibility separately.
     */
    HuxerUIApplication.PermissionLauncher permissionLauncher() {
        return permissionLauncher;
    }

    /**
     * Identifies the current View presentation endpoint for stale-request checks.
     * @return Generation incremented when the launcher is replaced or the View detaches.
     */
    long presentationIdentity() { return presentationIdentity; }

    HuxerUIFilePicker filePicker() { return filePicker; }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        windowClearColor = resolveWindowClearColor();
        ViewTreeObserver observer = getViewTreeObserver();
        observer.addOnPreDrawListener(preDrawListener);
        observer.addOnGlobalFocusChangeListener(platformViewFocusListener);
        requestFocus();
        if (nativeHandle == 0L) {
            if (activityResults.closed()) {
                activityResults = new HuxerUIActivityResultLauncher(activityResultHost);
                filePicker = new HuxerUIFilePicker(this, activityResults);
                activityResults.setResumed(activityResultResumed);
            }
            boolean applicationAlreadyRunning = HuxerUIApplication.current() != null;
            application = HuxerUIApplication.initialize(getContext(), startupApplicationActivation, true);
            application.attach(this);
            updateWindowLifecycle();
            ViewConfiguration config = ViewConfiguration.get(getContext());
            nativeHandle = nativeCreate(this, windowLifecycleState.nativeValue, ViewConfiguration.getScrollFriction(),
                    config.getScaledMinimumFlingVelocity() / density, config.getScaledMaximumFlingVelocity() / density);
            if (applicationAlreadyRunning && startupApplicationActivation != null) {
                application.dispatchActivation(startupApplicationActivation);
            }
            startupApplicationActivation = null;
            updateWindowLifecycle();
            resizeRuntime(getWidth(), getHeight());
            for (HuxerUIApplicationActivation activation : pendingApplicationActivations) {
                handleNativeApplicationActivation(activation);
            }
            pendingApplicationActivations.clear();
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            setWindowInsetsAnimationCallback(new KeyboardAnimation(this));
        }
        requestApplyInsets();
    }

    @Override
    protected void onDetachedFromWindow() {
        releaseScrollTracker();
        endExternalDrag(false);
        endExternalDropHover();
        externalDropStarted = false;
        ViewTreeObserver observer = getViewTreeObserver();
        if (observer.isAlive()) {
            observer.removeOnPreDrawListener(preDrawListener);
            observer.removeOnGlobalFocusChangeListener(platformViewFocusListener);
        }
        removeCallbacks(frameCallback);
        if (shadowRenderer != null) {
            shadowRenderer.clear();
            shadowRenderer = null;
        }
        pathCache.evictAll();
        paragraphCache.clear();
        imageCache.evictAll();
        frameScheduled = false;
        frameTime = 0L;
        if (inputConnection != null) {
            inputConnection.deactivate();
            inputConnection = null;
        }
        releaseWindow();
        resizeImeInsetBottom = 0;
        keyboardInsetBottom = 0;
        keyboardAnimationInsetBottom = -1;
        if (application != null) application.detach(this);
        application = null;
        accessibilityProvider.reset();
        super.onDetachedFromWindow();
    }

    @Override
    protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
        super.onSizeChanged(width, height, oldWidth, oldHeight);
        backdropRenderer = null;
        if (backdropLayer != null) backdropLayer.deactivate();
        backdropBootstrap = null;
        resizeRuntime(width, height);
    }

    @Override
    protected void onConfigurationChanged(Configuration newConfiguration) {
        super.onConfigurationChanged(newConfiguration);
        paragraphCache.clear();
        if (nativeHandle != 0L) {
            float displayScale = resourceScale();
            int clearColor = resolveWindowClearColor();
            if (density != displayScale || windowClearColor != clearColor) {
                backdropRenderer = null;
                if (backdropLayer != null) backdropLayer.deactivate();
                backdropBootstrap = null;
                windowClearColor = clearColor;
                invalidate();
            }
            if (density != displayScale) {
                density = displayScale;
                if (shadowRenderer != null) {
                    shadowRenderer.clear();
                    shadowRenderer = null;
                }
                resizeRuntime(getWidth(), getHeight());
            }
            nativeUpdateResourceConfiguration(nativeHandle, resourceLocale(), displayScale);
            nativeUpdateSystemTheme(nativeHandle, systemDarkTheme());
        }
        requestApplyInsets();
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        if (backdropLayer != null) backdropLayer.layout(0, 0, right - left, bottom - top);
        for (int index = 0; index < platformViews.size(); ++index) {
            platformViews.valueAt(index).applyLayout();
        }
        for (int index = 0; index < textureLayers.size(); ++index) {
            textureLayers.valueAt(index).applyLayout();
        }
        if (changed && inputConnection != null) {
            inputConnection.updateCursorAnchorPosition();
        }
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
        if (backdropLayer != null) {
            backdropLayer.measure(MeasureSpec.makeMeasureSpec(getMeasuredWidth(), MeasureSpec.EXACTLY),
                    MeasureSpec.makeMeasureSpec(getMeasuredHeight(), MeasureSpec.EXACTLY));
        }
        for (int index = 0; index < platformViews.size(); ++index) {
            PlatformViewContainer container = platformViews.valueAt(index);
            container.measure(MeasureSpec.makeMeasureSpec(container.containerWidth, MeasureSpec.EXACTLY),
                    MeasureSpec.makeMeasureSpec(container.containerHeight, MeasureSpec.EXACTLY));
        }
        for (int index = 0; index < textureLayers.size(); ++index) {
            HuxerUITextureLayer layer = textureLayers.valueAt(index);
            layer.measure(MeasureSpec.makeMeasureSpec(layer.layerWidth(), MeasureSpec.EXACTLY),
                    MeasureSpec.makeMeasureSpec(layer.layerHeight(), MeasureSpec.EXACTLY));
        }
    }

    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            android.graphics.Insets systemBars = insets.getInsets(WindowInsets.Type.systemBars());
            android.graphics.Insets displayCutout = insets.getInsets(WindowInsets.Type.displayCutout());
            safeInsetLeft = Math.max(systemBars.left, displayCutout.left);
            safeInsetTop = Math.max(systemBars.top, displayCutout.top);
            safeInsetRight = Math.max(systemBars.right, displayCutout.right);
            safeInsetBottom = Math.max(systemBars.bottom, displayCutout.bottom);
            resizeImeInsetBottom = insets.getInsets(WindowInsets.Type.ime()).bottom;
            WindowInsets rootInsets = getRootWindowInsets();
            keyboardInsetBottom = rootInsets != null ? rootInsets.getInsets(WindowInsets.Type.ime()).bottom
                    : resizeImeInsetBottom;
        } else {
            safeInsetLeft = insets.getStableInsetLeft();
            safeInsetTop = insets.getStableInsetTop();
            safeInsetRight = insets.getStableInsetRight();
            safeInsetBottom = insets.getStableInsetBottom();
            resizeImeInsetBottom = Math.max(0, insets.getSystemWindowInsetBottom() - safeInsetBottom);
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P && insets.getDisplayCutout() != null) {
                safeInsetLeft = Math.max(safeInsetLeft, insets.getDisplayCutout().getSafeInsetLeft());
                safeInsetTop = Math.max(safeInsetTop, insets.getDisplayCutout().getSafeInsetTop());
                safeInsetRight = Math.max(safeInsetRight, insets.getDisplayCutout().getSafeInsetRight());
                safeInsetBottom = Math.max(safeInsetBottom, insets.getDisplayCutout().getSafeInsetBottom());
            }
            // DecorView can consume the stable insets before dispatching to this View. Compare the root values.
            WindowInsets rootInsets = getRootWindowInsets();
            if (rootInsets == null) {
                rootInsets = insets;
            }
            legacyRootSafeInsetBottom = rootInsets.getStableInsetBottom();
            int contentBottom = rootInsets.getSystemWindowInsetBottom();
            keyboardInsetBottom = contentBottom > legacyRootSafeInsetBottom ? contentBottom : 0;
        }
        resizeRuntime(getWidth(), getHeight());
        return super.onApplyWindowInsets(insets);
    }

    private boolean prepareDraw() {
        // A paused or rounded IME animation may have no new inset to deliver this frame.
        if (resizeForKeyboard && keyboardAnimationInsetBottom >= 0) commitDueFrame();
        if (inputConnection != null) {
            inputConnection.updateCursorAnchorPosition();
        }
        return true;
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        backdropActive = false;
        captureBackdropBootstrap = false;
        canvas.drawColor(windowClearColor);
        if (nativeHandle == 0L || textureLayers.size() != 0) {
            return;
        }
        nativeBeginDraw(nativeHandle);
        nativeDrawing = true;
        int saveCount = canvas.save();
        canvas.scale(density, density);
        nativeDrawBase(nativeHandle, canvas);
        canvas.restoreToCount(saveCount);
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            touchPlatformViewIdentity = platformViewAt(event.getX(), event.getY());
        }
        boolean handled = super.dispatchTouchEvent(event);
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            touchPlatformViewIdentity = 0L;
        }
        return handled;
    }

    @Override
    public boolean onInterceptTouchEvent(MotionEvent event) {
        return touchPlatformViewIdentity == 0L;
    }

    @Override
    protected void dispatchDraw(Canvas canvas) {
        try {
            if (nativeHandle == 0L) {
                return;
            }
            if (!nativeDrawing) {
                nativeBeginDraw(nativeHandle);
                nativeDrawing = true;
            }
            if (textureLayers.size() != 0) {
                if (!canvas.isHardwareAccelerated()) {
                    throw new IllegalStateException("HuxerUI Android GPU textures require a hardware-accelerated host");
                }
                int saveCount = canvas.save();
                canvas.scale(density, density);
                nativeDrawBase(nativeHandle, canvas);
                canvas.restoreToCount(saveCount);
            }
            long drawingTime = getDrawingTime();
            if (canvas.isHardwareAccelerated() && backdropLayer != null && backdropLayer.getParent() == this) {
                if (!backdropActive) backdropLayer.deactivate();
                if (!backdropLayer.isAvailable() || (backdropActive && backdropLayer.hasSubmission())) {
                    drawChild(canvas, backdropLayer, drawingTime);
                }
                if (backdropActive && !backdropLayer.hasLatchedOutput() && backdropBootstrap != null) {
                    canvas.drawBitmap(backdropBootstrap, 0.0f, 0.0f, null);
                } else if (!captureBackdropBootstrap) {
                    backdropBootstrap = null;
                }
            }
            for (int index = 0; index < platformComposition.length; index += 3) {
                long kind = platformComposition[index];
                if (kind == 0L) {
                    int saveCount = canvas.save();
                    canvas.scale(density, density);
                    nativeDrawSlice(
                            nativeHandle, canvas, platformComposition[index + 1], platformComposition[index + 2]);
                    canvas.restoreToCount(saveCount);
                    continue;
                }
                PlatformViewContainer container = platformViews.get(platformComposition[index + 1]);
                if (container != null && container.getVisibility() == VISIBLE) {
                    drawChild(canvas, container, drawingTime);
                }
            }
        } finally {
            translationIndex = 0;
            if (backdropRenderer != null) backdropRenderer.endDraw();
            if (backdropFallback != null) backdropFallback.endDraw();
            if (nativeDrawing && nativeHandle != 0L) {
                nativeDrawing = false;
                nativeEndDraw(nativeHandle);
            }
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (nativeHandle == 0L) {
            return false;
        }
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            releaseScrollTracker();
            if (Build.VERSION.SDK_INT >= 34
                    && event.getClassification() == MotionEvent.CLASSIFICATION_TWO_FINGER_SWIPE) {
                scrollTracker = VelocityTracker.obtain();
                lastScrollX = event.getX();
                lastScrollY = event.getY();
            }
        }
        if (scrollTracker != null) {
            sendScrollGesture(event);
            return true;
        }
        int actionIndex = event.getActionIndex();
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            requestFocus();
            sendPointer(event, actionIndex, POINTER_DOWN);
        } else if (action == MotionEvent.ACTION_MOVE) {
            for (int index = 0; index < event.getPointerCount(); ++index) {
                sendPointer(event, index, POINTER_MOVE);
            }
        } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) {
            sendPointer(event, actionIndex, POINTER_UP);
        } else if (action == MotionEvent.ACTION_CANCEL) {
            for (int index = 0; index < event.getPointerCount(); ++index) {
                sendPointer(event, index, POINTER_CANCEL);
            }
        }
        return true;
    }

    @Override
    public AccessibilityNodeProvider getAccessibilityNodeProvider() {
        return accessibilityProvider;
    }

    @Override
    public boolean dispatchHoverEvent(MotionEvent event) {
        boolean accessibilityHandled = accessibilityProvider.dispatchHoverEvent(event);
        boolean viewHandled = super.dispatchHoverEvent(event);
        return accessibilityHandled || viewHandled;
    }

    @Override
    public boolean onInterceptHoverEvent(MotionEvent event) {
        return platformViewAt(event.getX(), event.getY()) == 0L;
    }

    @Override
    public boolean onHoverEvent(MotionEvent event) {
        if (nativeHandle == 0L) {
            return false;
        }
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_HOVER_ENTER || action == MotionEvent.ACTION_HOVER_MOVE) {
            sendPointer(event, 0, POINTER_MOVE);
            return true;
        }
        if (action == MotionEvent.ACTION_HOVER_EXIT) {
            sendPointer(event, 0, POINTER_CANCEL);
            return true;
        }
        return super.onHoverEvent(event);
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        if (nativeHandle == 0L) {
            return super.onGenericMotionEvent(event);
        }
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_BUTTON_PRESS || action == MotionEvent.ACTION_BUTTON_RELEASE) {
            if (action == MotionEvent.ACTION_BUTTON_PRESS) {
                requestFocus();
            }
            sendPointer(event, event.getActionIndex(),
                    action == MotionEvent.ACTION_BUTTON_PRESS ? POINTER_DOWN : POINTER_UP);
            return true;
        }
        if (action == MotionEvent.ACTION_SCROLL) {
            float horizontal = event.getAxisValue(MotionEvent.AXIS_HSCROLL);
            float vertical = event.getAxisValue(MotionEvent.AXIS_VSCROLL);
            float stepX = SCROLL_STEP;
            float stepY = SCROLL_STEP;
            if (Build.VERSION.SDK_INT >= 26) {
                ViewConfiguration config = ViewConfiguration.get(getContext());
                stepX = config.getScaledHorizontalScrollFactor() / density;
                stepY = config.getScaledVerticalScrollFactor() / density;
            }
            // Android reports positive wheel deltas to the right and up.
            if (sendScroll(event, horizontal * stepX, -vertical * stepY, 0.0F, 0.0F)) {
                return true;
            }
            return super.onGenericMotionEvent(event);
        }
        return super.onGenericMotionEvent(event);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        int action = event.getActionMasked();
        boolean huxeruiPointerEvent = action == MotionEvent.ACTION_SCROLL || action == MotionEvent.ACTION_BUTTON_PRESS
                || action == MotionEvent.ACTION_BUTTON_RELEASE;
        if (huxeruiPointerEvent && platformViewAt(event.getX(), event.getY()) == 0L) {
            return onGenericMotionEvent(event);
        }
        return super.dispatchGenericMotionEvent(event);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (nativeHandle != 0L && event.getKeyCode() == KeyEvent.KEYCODE_TAB) {
            long identity = platformViewIdentity(findFocus());
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                if (event.getRepeatCount() == 0) {
                    platformTabKeyHandled = identity != 0L
                            && nativeMoveFocusFromPlatformView(nativeHandle, identity, event.isShiftPressed());
                }
                if (platformTabKeyHandled) {
                    return true;
                }
            } else if (event.getAction() == KeyEvent.ACTION_UP && platformTabKeyHandled) {
                platformTabKeyHandled = false;
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (keyCode == KeyEvent.KEYCODE_BACK) {
            return super.onKeyDown(keyCode, event);
        }
        if (nativeHandle == 0L) {
            return super.onKeyDown(keyCode, event);
        }
        return sendKey(event, true) || super.onKeyDown(keyCode, event);
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        if (keyCode == KeyEvent.KEYCODE_BACK) {
            return super.onKeyUp(keyCode, event);
        }
        if (nativeHandle == 0L) {
            return super.onKeyUp(keyCode, event);
        }
        return sendKey(event, false) || super.onKeyUp(keyCode, event);
    }

    public boolean handleBack() {
        return nativeHandle != 0L && nativeHandleBack(nativeHandle, BACK_COMMIT, 1.0F);
    }

    boolean beginBack() {
        return nativeHandle != 0L && nativeHandleBack(nativeHandle, BACK_BEGIN, 0.0F);
    }

    boolean updateBack(float progress) {
        return nativeHandle != 0L && nativeHandleBack(nativeHandle, BACK_UPDATE, progress);
    }

    boolean cancelBack() {
        return nativeHandle != 0L && nativeHandleBack(nativeHandle, BACK_CANCEL, 0.0F);
    }

    boolean commitBack() {
        return nativeHandle != 0L && nativeHandleBack(nativeHandle, BACK_COMMIT, 1.0F);
    }

    @Override
    public boolean onCheckIsTextEditor() {
        return inputConnection != null && inputConnection.isActive();
    }

    @Override
    public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        if (inputConnection == null || !inputConnection.isActive()) {
            return null;
        }
        inputConnection.configureEditorInfo(outAttrs);
        return inputConnection;
    }

    private void startTextInput(long sessionId, int type, int capitalization, int action, boolean multiline,
            boolean secure, boolean autocorrect, long revision, long anchor, long active, int affinity,
            long composingStart, long composingEnd, int geometryResult, float caretX, float caretY, float caretWidth,
            float caretHeight) {
        replaceInputConnection(sessionId, type, capitalization, action, multiline, secure, autocorrect, anchor, active,
                composingStart, composingEnd);
        inputConnection.updateCaretGeometry(geometryResult, caretX, caretY, caretWidth, caretHeight);
        post(() -> {
            if (!hasTextInputSession(sessionId)) {
                return;
            }
            requestFocus();
            inputMethodManager().restartInput(this);
        });
    }

    private void updateTextInput(long sessionId, long revision, long anchor, long active, int affinity,
            long composingStart, long composingEnd, int geometryResult, float caretX, float caretY, float caretWidth,
            float caretHeight) {
        if (!hasTextInputSession(sessionId)) {
            return;
        }
        inputConnection.updateState(anchor, active, composingStart, composingEnd);
        inputConnection.updateCaretGeometry(geometryResult, caretX, caretY, caretWidth, caretHeight);
        inputConnection.notifyStateChanged();
    }

    private void restartTextInput(long sessionId, int type, int capitalization, int action, boolean multiline,
            boolean secure, boolean autocorrect, long revision, long anchor, long active, int affinity,
            long composingStart, long composingEnd, int geometryResult, float caretX, float caretY, float caretWidth,
            float caretHeight) {
        if (!hasTextInputSession(sessionId)) {
            return;
        }
        replaceInputConnection(sessionId, type, capitalization, action, multiline, secure, autocorrect, anchor, active,
                composingStart, composingEnd);
        inputConnection.updateCaretGeometry(geometryResult, caretX, caretY, caretWidth, caretHeight);
        post(() -> {
            if (hasTextInputSession(sessionId)) {
                inputMethodManager().restartInput(this);
            }
        });
    }

    private void stopTextInput(long sessionId) {
        if (!hasTextInputSession(sessionId)) {
            return;
        }
        inputConnection.deactivate();
        inputConnection = null;
        post(() -> {
            if (inputConnection == null) {
                inputMethodManager().hideSoftInputFromWindow(getWindowToken(), 0);
            }
        });
    }

    private void requestTextInputKeyboard(long sessionId, boolean show) {
        if (!hasTextInputSession(sessionId)) {
            return;
        }
        final long generation = ++keyboardRequestGeneration;
        post(() -> {
            if (generation != keyboardRequestGeneration || !hasTextInputSession(sessionId)) {
                return;
            }
            if (show) {
                requestFocus();
                inputMethodManager().showSoftInput(this, InputMethodManager.SHOW_IMPLICIT);
            } else if (isFocused() && getWindowToken() != null) {
                hideInputMethod();
            }
        });
    }

    private void replaceInputConnection(long sessionId, int type, int capitalization, int action, boolean multiline,
            boolean secure, boolean autocorrect, long anchor, long active, long composingStart, long composingEnd) {
        if (inputConnection != null) {
            inputConnection.deactivate();
        }
        inputConnection = new HuxerUIInputConnection(this, nativeHandle, sessionId, type, capitalization, action,
                multiline, secure, autocorrect, anchor, active, composingStart, composingEnd);
    }

    private boolean hasTextInputSession(long sessionId) {
        return inputConnection != null && inputConnection.isActive() && inputConnection.sessionId() == sessionId;
    }

    private InputMethodManager inputMethodManager() {
        return (InputMethodManager) getContext().getSystemService(Context.INPUT_METHOD_SERVICE);
    }

    private boolean systemDarkTheme() {
        return (getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK)
                == Configuration.UI_MODE_NIGHT_YES;
    }

    int resolveWindowClearColor() {
        Drawable background = getRootView().getBackground();
        if (background instanceof ColorDrawable) {
            int color = ((ColorDrawable) background).getColor();
            if (Color.alpha(color) == 255) return color;
        }
        // A themed window may wrap its solid background in an inset drawable.
        TypedValue value = new TypedValue();
        for (int attribute : new int[] {android.R.attr.windowBackground, android.R.attr.colorBackground}) {
            if (getContext().getTheme().resolveAttribute(attribute, value, true)
                    && value.type >= TypedValue.TYPE_FIRST_COLOR_INT && value.type <= TypedValue.TYPE_LAST_COLOR_INT
                    && Color.alpha(value.data) == 255) return value.data;
        }
        return systemDarkTheme() ? 0xFF131315 : 0xFFF7F8FA;
    }

    private byte[] resourceLocale() {
        Configuration configuration = getResources().getConfiguration();
        Locale locale = Build.VERSION.SDK_INT >= Build.VERSION_CODES.N && !configuration.getLocales().isEmpty()
                ? configuration.getLocales().get(0)
                : configuration.locale;
        if (locale == null) {
            locale = Locale.getDefault();
        }
        return locale.toLanguageTag().getBytes(StandardCharsets.UTF_8);
    }

    private float resourceScale() {
        return getResources().getDisplayMetrics().density;
    }

    int resizeImeInset(int height, int bottomGap) {
        return keyboardAnimationInsetBottom < 0 ? resizeImeInsetBottom
                : Math.min(height, Math.max(0, keyboardAnimationInsetBottom - bottomGap));
    }

    private void resizeRuntime(int width, int height) {
        if (nativeHandle == 0L) {
            return;
        }
        getLocationInWindow(locationInWindow);
        int viewBottomInWindow = locationInWindow[1] + height;
        int rootHeight = getRootView() == this ? height : getRootView().getHeight();
        int bottomGap = Math.max(0, rootHeight - viewBottomInWindow);
        int resizeInset = resizeImeInset(height, bottomGap);
        int keyboardOverlap = keyboardAnimationInsetBottom >= 0 ? resizeInset
                : Math.min(height, Math.max(0, keyboardInsetBottom - bottomGap));
        int overlaySafeBottom = Math.max(safeInsetBottom, legacyRootSafeInsetBottom - bottomGap);
        resizeForKeyboard = nativeResize(nativeHandle, width / density, height / density, safeInsetLeft / density,
                safeInsetTop / density, safeInsetRight / density, safeInsetBottom / density,
                resizeInset / density, keyboardOverlap / density, overlaySafeBottom / density);
    }

    private void updateKeyboardAnimation(int inset) {
        if (keyboardAnimationInsetBottom == inset) return;
        keyboardAnimationInsetBottom = inset;
        resizeRuntime(getWidth(), getHeight());
        if (resizeForKeyboard) commitDueFrame();
    }

    static final class KeyboardAnimation extends WindowInsetsAnimation.Callback {
        private final HuxerUIView host;
        private WindowInsetsAnimation current;
        private boolean started;

        KeyboardAnimation(HuxerUIView host) {
            super(DISPATCH_MODE_CONTINUE_ON_SUBTREE);
            this.host = host;
        }

        @Override
        public void onPrepare(WindowInsetsAnimation animation) {
            if ((animation.getTypeMask() & WindowInsets.Type.ime()) == 0) return;
            current = animation;
            started = false;
            // onApplyWindowInsets reports the destination before the keyboard has moved.
            if (host.keyboardAnimationInsetBottom < 0) host.keyboardAnimationInsetBottom = host.keyboardInsetBottom;
            if (Build.VERSION.SDK_INT == Build.VERSION_CODES.R) {
                // Android 11 omits onEnd when an animation is cancelled before its first progress callback.
                host.postOnAnimation(() -> host.post(() -> {
                    if (current == animation && !started) onEnd(animation);
                }));
            }
        }

        @Override
        public WindowInsets onProgress(WindowInsets insets, List<WindowInsetsAnimation> running) {
            if (current != null && running.contains(current)) {
                started = true;
                host.updateKeyboardAnimation(insets.getInsets(WindowInsets.Type.ime()).bottom);
            }
            return insets;
        }

        @Override
        public void onEnd(WindowInsetsAnimation animation) {
            if (current != animation) return;
            current = null;
            host.updateKeyboardAnimation(-1);
        }
    }

    private void setSystemBarsContentBrightness(int statusBar, int navigationBar) {
        if (systemBarsController != null) {
            systemBarsController.setContentBrightness(statusBar, navigationBar);
        }
    }

    private void sendPointer(MotionEvent event, int index, int type) {
        int pointerId = event.getPointerId(index);
        int previousButtons = pointerButtons.get(pointerId, 0);
        int pressedButtons = pressedPointerButtons(event, index, type);
        int changedButton = mapPointerButtons(event.getActionButton());
        if (changedButton != 0 && ((type == POINTER_DOWN && (previousButtons & changedButton) != 0)
                || (type == POINTER_UP && (previousButtons & changedButton) == 0))) {
            return;
        }
        if (changedButton == 0 && type == POINTER_UP && previousButtons == 0
                && pointerDeviceKind(event, index) == POINTER_DEVICE_MOUSE) {
            return;
        }
        if (changedButton == 0 && (type == POINTER_DOWN || type == POINTER_UP)) {
            changedButton = Integer.lowestOneBit(previousButtons ^ pressedButtons);
            if (changedButton == 0) {
                changedButton = MotionEvent.BUTTON_PRIMARY;
            }
        }
        if (pressedButtons == 0 && (type == POINTER_UP || type == POINTER_CANCEL)) {
            pointerButtons.delete(pointerId);
        } else {
            pointerButtons.put(pointerId, pressedButtons);
        }
        int modifiers = KeyEvent.normalizeMetaState(event.getMetaState());
        nativePointer(nativeHandle, type, pointerDeviceKind(event, index), event.getPointerId(index),
                event.getX(index) / density, event.getY(index) / density, changedButton, pressedButtons,
                (modifiers & KeyEvent.META_SHIFT_ON) != 0, (modifiers & KeyEvent.META_CTRL_ON) != 0,
                (modifiers & KeyEvent.META_ALT_ON) != 0, (modifiers & KeyEvent.META_META_ON) != 0);
    }

    private int pressedPointerButtons(MotionEvent event, int index, int type) {
        int buttons = mapPointerButtons(event.getButtonState());
        if (pointerDeviceKind(event, index) != POINTER_DEVICE_MOUSE && type != POINTER_UP && type != POINTER_CANCEL) {
            buttons |= MotionEvent.BUTTON_PRIMARY;
        }
        return buttons;
    }

    private int mapPointerButtons(int buttons) {
        int result = buttons & (MotionEvent.BUTTON_PRIMARY | MotionEvent.BUTTON_SECONDARY |
                MotionEvent.BUTTON_TERTIARY | MotionEvent.BUTTON_BACK | MotionEvent.BUTTON_FORWARD);
        if ((buttons & (MotionEvent.BUTTON_STYLUS_PRIMARY | MotionEvent.BUTTON_STYLUS_SECONDARY)) != 0) {
            result |= MotionEvent.BUTTON_SECONDARY;
        }
        return result;
    }

    float density() {
        return density;
    }

    void transformToScreen(Matrix result) {
        result.reset();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            transformMatrixToGlobal(result);
            return;
        }

        // Older APIs expose only per-View matrices, so compose the same root-to-leaf order without retaining parents.
        transformToScreenBeforeQ(this, result);
    }

    private void transformToScreenBeforeQ(View view, Matrix result) {
        ViewParent parent = view.getParent();
        if (!(parent instanceof View)) {
            view.getLocationOnScreen(screenLocation);
            result.setTranslate(screenLocation[0], screenLocation[1]);
            return;
        }

        View parentView = (View) parent;
        transformToScreenBeforeQ(parentView, result);
        result.preTranslate(-parentView.getScrollX(), -parentView.getScrollY());
        result.preTranslate(view.getLeft(), view.getTop());
        if (!view.getMatrix().isIdentity()) {
            result.preConcat(view.getMatrix());
        }
    }

    boolean performSemanticAction(int nodeId, int actionKind, String text, long argument0, long argument1,
            double number, float x, float y, long customId) {
        if (nativeHandle == 0L) {
            return false;
        }
        byte[] encodedText = text == null ? null : text.getBytes(StandardCharsets.UTF_8);
        return nativePerformSemanticAction(nativeHandle, nodeId, actionKind, encodedText, argument0, argument1, number,
                x, y, customId);
    }

    private int pointerDeviceKind(MotionEvent event, int index) {
        int toolType = event.getToolType(index);
        if (toolType == MotionEvent.TOOL_TYPE_MOUSE) {
            return POINTER_DEVICE_MOUSE;
        }
        if (toolType == MotionEvent.TOOL_TYPE_STYLUS || toolType == MotionEvent.TOOL_TYPE_ERASER) {
            return POINTER_DEVICE_PEN;
        }
        return POINTER_DEVICE_TOUCH;
    }

    private void releaseScrollTracker() {
        if (scrollTracker != null) {
            scrollTracker.recycle();
            scrollTracker = null;
        }
    }

    private void sendScrollGesture(MotionEvent event) {
        // Android reports a classified two-finger swipe as one moving pointer. Position differences
        // include batched moves and follow the display orientation, just like the tracked velocity.
        int action = event.getActionMasked();
        scrollTracker.addMovement(event);
        float dx = lastScrollX - event.getX();
        float dy = lastScrollY - event.getY();
        lastScrollX = event.getX();
        lastScrollY = event.getY();
        float vx = 0.0F;
        float vy = 0.0F;
        if (action == MotionEvent.ACTION_UP) {
            scrollTracker.computeCurrentVelocity(1000);
            vx = -scrollTracker.getXVelocity() / density;
            vy = -scrollTracker.getYVelocity() / density;
        }
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            releaseScrollTracker();
        }
        sendScroll(event, dx / density, dy / density, vx, vy);
    }

    private boolean sendScroll(MotionEvent event, float dx, float dy, float vx, float vy) {
        int metaState = event.getMetaState();
        return nativeScroll(nativeHandle, event.getActionMasked(), event.getX() / density, event.getY() / density,
                dx, dy, vx, vy, (metaState & KeyEvent.META_SHIFT_ON) != 0, (metaState & KeyEvent.META_CTRL_ON) != 0,
                (metaState & KeyEvent.META_ALT_ON) != 0, (metaState & KeyEvent.META_META_ON) != 0);
    }

    private boolean sendKey(KeyEvent event, boolean down) {
        int unicode = down ? event.getUnicodeChar() : 0;
        byte[] text =
                unicode == 0 ? new byte[0] : new String(Character.toChars(unicode)).getBytes(StandardCharsets.UTF_8);
        return nativeKey(nativeHandle, down, event.getKeyCode(), text, event.isShiftPressed(), event.isCtrlPressed(),
                event.isAltPressed(), event.isMetaPressed(), down && event.getRepeatCount() > 0);
    }

    long platformViewAt(float x, float y) {
        if (nativeHandle == 0L) {
            return 0L;
        }
        long identity = nativeHitTestPlatformView(nativeHandle, x / density, y / density);
        PlatformViewContainer container = identity == 0L ? null : platformViews.get(identity);
        return container != null && container.getVisibility() == VISIBLE ? identity : 0L;
    }

    private long platformViewIdentity(View view) {
        if (view == null) {
            return 0L;
        }
        for (int index = 0; index < platformViews.size(); ++index) {
            PlatformViewContainer container = platformViews.valueAt(index);
            if (container.contains(view)) {
                return platformViews.keyAt(index);
            }
        }
        return 0L;
    }

    private void synchronizePlatformViewFocus(View oldFocus, View newFocus) {
        if (applyingPlatformViewFocus || nativeHandle == 0L) {
            return;
        }
        long oldIdentity = platformViewIdentity(oldFocus);
        long newIdentity = platformViewIdentity(newFocus);
        if (newIdentity != 0L) {
            nativeSynchronizePlatformViewFocus(nativeHandle, newIdentity, !isInTouchMode());
        } else if (oldIdentity != 0L) {
            nativeSynchronizePlatformViewFocus(nativeHandle, 0L, false);
            hidePlatformViewInput();
        }
    }

    private boolean applyPlatformViewFocus(long identity) {
        PlatformViewContainer container = identity == 0L ? null : platformViews.get(identity);
        if (container != null && container.getVisibility() != VISIBLE) {
            container = null;
        }
        applyingPlatformViewFocus = true;
        try {
            if (identity == 0L) {
                if (platformViewIdentity(findFocus()) != 0L) {
                    requestFocus();
                    hidePlatformViewInput();
                }
                return platformViewIdentity(findFocus()) == 0L;
            }
            if (platformViewIdentity(findFocus()) == identity) {
                return true;
            }
            return container != null && container.requestContentFocus()
                    && platformViewIdentity(findFocus()) == identity;
        } finally {
            applyingPlatformViewFocus = false;
        }
    }

    private void hidePlatformViewInput() {
        post(() -> {
            if (inputConnection == null && platformViewIdentity(findFocus()) == 0L && getWindowToken() != null) {
                hideInputMethod();
            }
        });
    }

    private void hideInputMethod() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && getWindowInsetsController() != null) {
            getWindowInsetsController().hide(WindowInsets.Type.ime());
        } else {
            inputMethodManager().hideSoftInputFromWindow(getWindowToken(), 0);
        }
    }

    private int validatePlatformView(Object candidate) {
        if (!(candidate instanceof View)) {
            return 1;
        }
        View content = (View) candidate;
        if (containsSurfaceView(content)) {
            return 2;
        }
        return content.getParent() == null ? 0 : 3;
    }

    private int mountPlatformView(long identity, Object candidate) {
        int validation = validatePlatformView(candidate);
        if (validation != 0) {
            return validation;
        }
        if (platformViews.get(identity) != null) {
            return 3;
        }
        View content = (View) candidate;
        PlatformViewContainer container = new PlatformViewContainer(this, content);
        container.setVisibility(INVISIBLE);
        platformViews.put(identity, container);
        addView(container);
        platformAccessibilityStructureChanged = true;
        return 0;
    }

    private void placePlatformView(long identity, float worldX, float worldY, float worldWidth, float worldHeight,
            float visibleX, float visibleY, float visibleWidth, float visibleHeight, boolean visible) {
        PlatformViewContainer container = platformViews.get(identity);
        if (container == null) {
            throw new IllegalStateException("HuxerUI Android PlatformView placement has no mounted View");
        }
        platformAccessibilityStructureChanged |= container.place(density, worldX, worldY, worldWidth, worldHeight,
                visibleX, visibleY, visibleWidth, visibleHeight, visible);
    }

    private void removePlatformView(long identity) {
        PlatformViewContainer container = platformViews.get(identity);
        if (container == null) {
            return;
        }
        boolean focused = container.contains(findFocus());
        applyingPlatformViewFocus = true;
        try {
            container.clearAccessibilityParent();
            removeView(container);
            platformViews.remove(identity);
            platformAccessibilityStructureChanged = true;
            if (focused) {
                requestFocus();
            }
        } finally {
            applyingPlatformViewFocus = false;
        }
        hidePlatformViewInput();
    }

    void resetPlatformViewAccessibility() {
        for (int index = 0; index < platformViews.size(); ++index) {
            platformViews.valueAt(index).clearAccessibilityParent();
        }
    }

    void configurePlatformViewAccessibility(long identity, int parentId) {
        PlatformViewContainer container = platformViews.get(identity);
        if (container != null && container.getVisibility() == VISIBLE) {
            container.setAccessibilityParent(parentId);
        }
    }

    View platformViewAccessibilityChild(long identity) {
        PlatformViewContainer container = platformViews.get(identity);
        return container != null && container.hasAccessibilityParent() ? container : null;
    }

    void removePlatformViewAccessibilityChildren(AccessibilityNodeInfo info) {
        for (int index = 0; index < platformViews.size(); ++index) {
            info.removeChild(platformViews.valueAt(index));
        }
    }

    private void commitPlatformComposition(long[] composition) {
        if (composition == null || composition.length % 3 != 0) {
            throw new IllegalArgumentException("HuxerUI Android RenderComposition descriptor is invalid");
        }
        platformComposition = composition.length == 0 ? EMPTY_PLATFORM_COMPOSITION : composition;
        for (int index = 0; index < platformViews.size(); ++index) {
            platformViews.valueAt(index).allowContentFocus();
        }
        synchronizePlatformViewOrder();
        invalidate();
    }

    private void commitTextureLayers(long[] identities, float[] logicalSizes) {
        if (identities == null || logicalSizes == null || logicalSizes.length != identities.length * 2) {
            throw new IllegalArgumentException("HuxerUI Android texture layer descriptor is invalid");
        }
        LongSparseArray<HuxerUITextureLayer> retained = new LongSparseArray<>(identities.length);
        boolean structureChanged = false;
        for (int index = 0; index < identities.length; ++index) {
            long identity = identities[index];
            HuxerUITextureLayer layer = textureLayers.get(identity);
            if (layer == null) {
                layer = new HuxerUITextureLayer(getContext(), this, identity);
                addView(layer);
                structureChanged = true;
            }
            int width = Math.max(1, Math.round(Math.max(0.0F, logicalSizes[index * 2]) * density));
            int height = Math.max(1, Math.round(Math.max(0.0F, logicalSizes[index * 2 + 1]) * density));
            layer.resize(width, height);
            retained.put(identity, layer);
        }
        for (int index = 0; index < textureLayers.size(); ++index) {
            long identity = textureLayers.keyAt(index);
            if (retained.get(identity) == null) {
                HuxerUITextureLayer layer = textureLayers.valueAt(index);
                layer.detachLayer();
                removeView(layer);
                structureChanged = true;
            }
        }
        textureLayers.clear();
        for (int index = 0; index < retained.size(); ++index) {
            textureLayers.put(retained.keyAt(index), retained.valueAt(index));
        }
        if (structureChanged) {
            synchronizePlatformViewOrder();
            requestLayout();
        }
        invalidate();
    }

    void textureLayerSurfaceAvailable(long identity, Surface surface, int width, int height) {
        if (nativeHandle != 0L) {
            nativeSetTextureLayerSurface(nativeHandle, identity, surface, width, height);
            invalidate();
        }
    }

    void textureLayerSurfaceDestroyed(long identity) {
        if (nativeHandle != 0L) {
            nativeClearTextureLayerSurface(nativeHandle, identity);
        }
    }

    private void drawTextureLayer(Canvas canvas, long identity, float destinationX, float destinationY,
            float destinationWidth, float destinationHeight, float opacity) {
        HuxerUITextureLayer layer = textureLayers.get(identity);
        if (layer == null || layer.getVisibility() != VISIBLE || destinationWidth <= 0.0F || destinationHeight <= 0.0F
                || opacity <= 0.0F) {
            return;
        }
        int saveCount = opacity >= 1.0F
                ? canvas.save()
                : canvas.saveLayerAlpha(null, Math.round(Math.max(0.0F, Math.min(opacity, 1.0F)) * 255.0F));
        canvas.translate(destinationX, destinationY);
        canvas.scale(destinationWidth / layer.layerWidth(), destinationHeight / layer.layerHeight());
        drawChild(canvas, layer, getDrawingTime());
        canvas.restoreToCount(saveCount);
    }

    private void synchronizePlatformViewOrder() {
        int childIndex = 0;
        boolean orderChanged = false;
        for (int index = 0; index < platformComposition.length; index += 3) {
            if (platformComposition[index] != 1L) {
                continue;
            }
            PlatformViewContainer container = platformViews.get(platformComposition[index + 1]);
            if (container != null) {
                orderChanged |= childIndex >= getChildCount() || getChildAt(childIndex) != container;
                ++childIndex;
            }
        }
        if (!orderChanged) {
            return;
        }
        for (int index = 0; index < platformComposition.length; index += 3) {
            if (platformComposition[index] == 1L) {
                PlatformViewContainer container = platformViews.get(platformComposition[index + 1]);
                if (container != null) {
                    bringChildToFront(container);
                }
            }
        }
    }

    private static boolean containsSurfaceView(View view) {
        if (view instanceof SurfaceView) {
            return true;
        }
        if (!(view instanceof ViewGroup)) {
            return false;
        }
        ViewGroup group = (ViewGroup) view;
        for (int index = 0; index < group.getChildCount(); ++index) {
            if (containsSurfaceView(group.getChildAt(index))) {
                return true;
            }
        }
        return false;
    }

    private void scheduleFrame(long delayMilliseconds) {
        long now = SystemClock.uptimeMillis();
        long targetTime = now + Math.max(0L, delayMilliseconds);
        if (frameScheduled && targetTime >= frameTime) {
            return;
        }
        if (frameScheduled) {
            removeCallbacks(frameCallback);
        }
        frameScheduled = true;
        frameTime = targetTime;
        if (delayMilliseconds <= 0L) {
            postOnAnimation(frameCallback);
        } else {
            postDelayed(frameCallback, delayMilliseconds);
        }
    }

    private void runScheduledFrame() {
        // Choreographer runs animation callbacks before IME progress. Committing now would queue the old
        // viewport for painting and defer this frame's resize until the next vsync.
        if (resizeForKeyboard && keyboardAnimationInsetBottom >= 0) {
            invalidate();
            return;
        }
        commitFrame();
    }

    private void commitDueFrame() {
        if (!frameScheduled || frameTime > SystemClock.uptimeMillis()) return;
        removeCallbacks(frameCallback);
        commitFrame();
    }

    private void commitFrame() {
        frameScheduled = false;
        frameTime = 0L;
        if (nativeHandle == 0L) return;
        byte[] semantics = nativeCommitFrame(nativeHandle);
        boolean platformViewStructureChanged = platformAccessibilityStructureChanged;
        platformAccessibilityStructureChanged = false;
        if (semantics != null) {
            accessibilityProvider.commitFrame(semantics, platformViewStructureChanged);
        } else if (platformViewStructureChanged) {
            accessibilityProvider.commitPlatformViews();
        }
    }

    private void setHuxerUIPointerCursor(int kind) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.N) {
            return;
        }
        int type;
        switch (kind) {
        case POINTER_CURSOR_TEXT:
            type = PointerIcon.TYPE_TEXT;
            break;
        case POINTER_CURSOR_HAND:
            type = PointerIcon.TYPE_HAND;
            break;
        case POINTER_CURSOR_CROSSHAIR:
            type = PointerIcon.TYPE_CROSSHAIR;
            break;
        case POINTER_CURSOR_MOVE:
            type = PointerIcon.TYPE_ALL_SCROLL;
            break;
        case POINTER_CURSOR_GRAB:
            type = PointerIcon.TYPE_GRAB;
            break;
        case POINTER_CURSOR_GRABBING:
            type = PointerIcon.TYPE_GRABBING;
            break;
        case POINTER_CURSOR_RESIZE_HORIZONTAL:
            type = PointerIcon.TYPE_HORIZONTAL_DOUBLE_ARROW;
            break;
        case POINTER_CURSOR_RESIZE_VERTICAL:
            type = PointerIcon.TYPE_VERTICAL_DOUBLE_ARROW;
            break;
        case POINTER_CURSOR_RESIZE_NORTHEAST_SOUTHWEST:
            type = PointerIcon.TYPE_TOP_RIGHT_DIAGONAL_DOUBLE_ARROW;
            break;
        case POINTER_CURSOR_RESIZE_NORTHWEST_SOUTHEAST:
            type = PointerIcon.TYPE_TOP_LEFT_DIAGONAL_DOUBLE_ARROW;
            break;
        case POINTER_CURSOR_NOT_ALLOWED:
            type = PointerIcon.TYPE_NO_DROP;
            break;
        case POINTER_CURSOR_WAIT:
            type = PointerIcon.TYPE_WAIT;
            break;
        default:
            type = PointerIcon.TYPE_DEFAULT;
            break;
        }
        setPointerIcon(PointerIcon.getSystemIcon(getContext(), type));
    }

    private void invalidateFullFrame() {
        invalidate();
    }

    private static final class PlatformViewContainer extends ViewGroup {
        private final HuxerUIView root;
        private final View content;
        private int accessibilityParentId = AccessibilityNodeProvider.HOST_VIEW_ID;
        private boolean accessibilityParentSet;
        private int containerLeft;
        private int containerTop;
        private int containerWidth;
        private int containerHeight;
        private int contentLeft;
        private int contentTop;
        private int contentWidth;
        private int contentHeight;

        PlatformViewContainer(HuxerUIView root, View content) {
            super(content.getContext());
            this.root = root;
            this.content = content;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                setPointerIcon(PointerIcon.getSystemIcon(getContext(), PointerIcon.TYPE_DEFAULT));
            }
            setClipChildren(true);
            setClipToPadding(true);
            setDescendantFocusability(FOCUS_BLOCK_DESCENDANTS);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
            addView(content);
        }

        void allowContentFocus() {
            if (getDescendantFocusability() == FOCUS_BLOCK_DESCENDANTS) {
                setDescendantFocusability(FOCUS_AFTER_DESCENDANTS);
            }
        }

        boolean place(float density, float worldX, float worldY, float worldWidth, float worldHeight, float visibleX,
                float visibleY, float visibleWidth, float visibleHeight, boolean visible) {
            int nextContainerLeft = Math.round(visibleX * density);
            int nextContainerTop = Math.round(visibleY * density);
            int nextContainerRight = Math.round((visibleX + visibleWidth) * density);
            int nextContainerBottom = Math.round((visibleY + visibleHeight) * density);
            int worldLeft = Math.round(worldX * density);
            int worldTop = Math.round(worldY * density);
            int worldRight = Math.round((worldX + worldWidth) * density);
            int worldBottom = Math.round((worldY + worldHeight) * density);
            int nextContainerWidth = Math.max(0, nextContainerRight - nextContainerLeft);
            int nextContainerHeight = Math.max(0, nextContainerBottom - nextContainerTop);
            int nextContentWidth = Math.max(0, worldRight - worldLeft);
            int nextContentHeight = Math.max(0, worldBottom - worldTop);
            int nextContentLeft = worldLeft - nextContainerLeft;
            int nextContentTop = worldTop - nextContainerTop;
            boolean geometryChanged = containerLeft != nextContainerLeft || containerTop != nextContainerTop
                    || containerWidth != nextContainerWidth || containerHeight != nextContainerHeight
                    || contentLeft != nextContentLeft || contentTop != nextContentTop
                    || contentWidth != nextContentWidth || contentHeight != nextContentHeight;
            containerLeft = nextContainerLeft;
            containerTop = nextContainerTop;
            containerWidth = nextContainerWidth;
            containerHeight = nextContainerHeight;
            contentLeft = nextContentLeft;
            contentTop = nextContentTop;
            contentWidth = nextContentWidth;
            contentHeight = nextContentHeight;
            int nextVisibility = visible ? VISIBLE : INVISIBLE;
            boolean visibilityChanged = getVisibility() != nextVisibility;
            if (visibilityChanged) {
                setVisibility(nextVisibility);
            }
            if (geometryChanged) {
                requestLayout();
            }
            return visibilityChanged;
        }

        void setAccessibilityParent(int parentId) {
            accessibilityParentId = parentId;
            accessibilityParentSet = true;
        }

        void clearAccessibilityParent() {
            accessibilityParentSet = false;
        }

        boolean hasAccessibilityParent() {
            return accessibilityParentSet && getVisibility() == VISIBLE;
        }

        void applyLayout() {
            layout(containerLeft, containerTop, containerLeft + containerWidth, containerTop + containerHeight);
        }

        boolean contains(View view) {
            View current = view;
            while (current != null) {
                if (current == this) {
                    return true;
                }
                ViewParent parent = current.getParent();
                current = parent instanceof View ? (View) parent : null;
            }
            return false;
        }

        boolean requestContentFocus() {
            return content.requestFocus();
        }

        @Override
        public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
            super.onInitializeAccessibilityNodeInfo(info);
            if (accessibilityParentSet) {
                if (accessibilityParentId == AccessibilityNodeProvider.HOST_VIEW_ID) {
                    info.setParent(root);
                } else {
                    info.setParent(root, accessibilityParentId);
                }
            }
            info.setFocusable(false);
            info.setClickable(false);
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                info.setScreenReaderFocusable(false);
            }
        }

        @Override
        protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
            setMeasuredDimension(MeasureSpec.getSize(widthMeasureSpec), MeasureSpec.getSize(heightMeasureSpec));
            content.measure(MeasureSpec.makeMeasureSpec(contentWidth, MeasureSpec.EXACTLY),
                    MeasureSpec.makeMeasureSpec(contentHeight, MeasureSpec.EXACTLY));
        }

        @Override
        protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
            content.layout(contentLeft, contentTop, contentLeft + contentWidth, contentTop + contentHeight);
        }
    }

    private float[] fontMetrics(float fontSize, int familyKind, byte[] familyName, int weight, int slant) {
        prepareTextPaint(fontSize, 0xFF000000, familyKind, familyName, weight, slant, 0, null);
        Paint.FontMetrics metrics = textPaint.getFontMetrics();
        float underlineThickness = Math.max(1.0F, fontSize / 16.0F);
        return new float[] {
                -metrics.ascent,
                metrics.descent,
                metrics.leading,
                Math.max(0.0F, metrics.descent * 0.5F),
                underlineThickness,
                -metrics.ascent * 0.5F,
                underlineThickness,
        };
    }


    private HuxerUITextLayout.AttributedParagraph attributedText(String text, byte[] attributes) {
        if (attributes.length == 0) {
            return new HuxerUITextLayout.AttributedParagraph(text, HuxerUITextLayout.EMPTY_BACKGROUNDS);
        }
        SpannableString result = new SpannableString(text);
        // Decode the AndroidTextAttributes record layout; start/end are UTF-16 indices, not UTF-8 byte positions.
        ByteBuffer data = ByteBuffer.wrap(attributes).order(ByteOrder.LITTLE_ENDIAN);
        if (data.remaining() < 8) {
            throw new IllegalArgumentException("HuxerUI received malformed paragraph attributes");
        }
        float minLineHeight = data.getFloat();
        if (minLineHeight > 0.0F) {
            result.setSpan(new HuxerUITextLayout.ParagraphLineHeightSpan(minLineHeight), 0, result.length(),
                    Spanned.SPAN_INCLUSIVE_INCLUSIVE);
        }
        int objectCount = data.getInt();
        if (objectCount < 0 || objectCount > data.remaining() / 16) {
            throw new IllegalArgumentException("HuxerUI received malformed inline object attributes");
        }
        for (int index = 0; index < objectCount; ++index) {
            int offset = data.getInt();
            float width = data.getFloat();
            float ascent = data.getFloat();
            float descent = data.getFloat();
            if (offset < 0 || offset >= text.length() || text.charAt(offset) != '\uFFFC') {
                throw new IllegalArgumentException("HuxerUI received an invalid inline object offset");
            }
            result.setSpan(new HuxerUITextLayout.InlineObjectSpan(width, ascent, descent),
                    offset, offset + 1, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        ArrayList<HuxerUITextLayout.SpanBackground> backgrounds = null;
        TextPaint metricPaint = null;
        while (data.hasRemaining()) {
            if (data.remaining() < 68) {
                throw new IllegalArgumentException("HuxerUI received malformed paragraph attributes");
            }
            int start = data.getInt();
            int end = data.getInt();
            float size = data.getFloat();
            int family = data.getInt();
            int weight = data.getInt();
            int slant = data.getInt();
            int foreground = data.getInt();
            int decoration = data.getInt();
            int backgroundColor = data.getInt();
            int borderColor = data.getInt();
            float borderWidth = data.getFloat();
            float cornerRadius = data.getFloat();
            float outsetLeft = data.getFloat();
            float outsetTop = data.getFloat();
            float outsetRight = data.getFloat();
            float outsetBottom = data.getFloat();
            int familyLength = data.getInt();
            if (start < 0 || end < start || end > text.length() || familyLength < 0 || familyLength > data.remaining()) {
                throw new IllegalArgumentException("HuxerUI received malformed paragraph attribute range");
            }
            byte[] name = new byte[familyLength];
            data.get(name);
            Typeface font = resolveTypeface(family, new String(name, StandardCharsets.UTF_8), weight, slant);
            result.setSpan(new ParagraphFontSpan(font, size), start, end, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            result.setSpan(new ParagraphPaintSpan(foreground, decoration), start, end,
                    Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            if (start < end && ((backgroundColor >>> 24) != 0 || ((borderColor >>> 24) != 0 && borderWidth > 0.0F))) {
                float runAscent;
                float runDescent;
                HuxerUITextLayout.InlineObjectSpan[] inlineObjects =
                        (end == start + 1 && text.charAt(start) == '\uFFFC')
                        ? result.getSpans(start, end, HuxerUITextLayout.InlineObjectSpan.class)
                        : null;
                if (inlineObjects != null && inlineObjects.length == 1) {
                    runAscent = inlineObjects[0].rawAscent();
                    runDescent = inlineObjects[0].rawDescent();
                } else {
                    if (metricPaint == null) {
                        metricPaint = new TextPaint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
                    }
                    metricPaint.setTypeface(font);
                    metricPaint.setTextSize(size);
                    Paint.FontMetrics fm = metricPaint.getFontMetrics();
                    runAscent = -fm.ascent;
                    runDescent = fm.descent;
                }
                if (backgrounds == null) {
                    backgrounds = new ArrayList<>();
                }
                HuxerUITextLayout.SpanBackground previous = backgrounds.isEmpty()
                        ? null : backgrounds.get(backgrounds.size() - 1);
                if (previous != null && previous.end == start
                        && previous.sameAppearance(backgroundColor, borderColor, borderWidth, cornerRadius,
                                outsetLeft, outsetTop, outsetRight, outsetBottom)) {
                    previous.extend(end, runAscent, runDescent);
                } else {
                    backgrounds.add(new HuxerUITextLayout.SpanBackground(start, end, backgroundColor, borderColor,
                            borderWidth, cornerRadius, outsetLeft, outsetTop, outsetRight, outsetBottom,
                            runAscent, runDescent));
                }
            }
        }
        HuxerUITextLayout.SpanBackground[] resolvedBackgrounds = backgrounds == null
                ? HuxerUITextLayout.EMPTY_BACKGROUNDS
                : backgrounds.toArray(new HuxerUITextLayout.SpanBackground[0]);
        return new HuxerUITextLayout.AttributedParagraph(result, resolvedBackgrounds);
    }

    // Keep font metrics separate from paint-only overrides so appearance does not create metric-affecting spans.
    private static final class ParagraphFontSpan extends MetricAffectingSpan {
        private final Typeface font;
        private final float size;

        ParagraphFontSpan(Typeface font, float size) {
            this.font = font;
            this.size = size;
        }

        @Override
        public void updateMeasureState(TextPaint paint) {
            paint.setTypeface(font);
            paint.setTextSize(size);
        }

        @Override
        public void updateDrawState(TextPaint paint) {
            updateMeasureState(paint);
        }
    }

    private static final class ParagraphPaintSpan extends CharacterStyle {
        private final int foreground;
        private final int decoration;

        ParagraphPaintSpan(int foreground, int decoration) {
            this.foreground = foreground;
            this.decoration = decoration;
        }

        @Override
        public void updateDrawState(TextPaint paint) {
            paint.setColor(foreground);
            paint.setUnderlineText((decoration & TEXT_DECORATION_UNDERLINE) != 0);
            paint.setStrikeThruText((decoration & TEXT_DECORATION_STRIKE_THROUGH) != 0);
        }
    }

    private float[] measureText(byte[] utf8, float fontSize, float maxWidth, int familyKind, byte[] familyName,
            int weight, int slant, int alignment, int wrap, int direction, byte[] utf8Locale, byte[] attributes) {
        if (Float.isFinite(maxWidth) && maxWidth <= 0.0F) {
            return new float[5];
        }
        HuxerUITextLayout layout = paragraphFor(utf8, fontSize, maxWidth, familyKind,
                familyName, weight, slant, 0, alignment, wrap, direction, utf8Locale, attributes, false);
        float[] metrics = layout.measure();
        if (Float.isFinite(maxWidth)) {
            metrics[0] = (float) Math.ceil(Math.min(metrics[0], maxWidth));
        }
        return metrics;
    }

    private float[] measureTextRun(byte[] utf8, float fontSize, int familyKind, byte[] familyName, int weight,
            int slant, int decoration, int direction, byte[] utf8Locale) {
        prepareTextPaint(fontSize, 0xFF000000, familyKind, familyName, weight, slant, decoration, utf8Locale);
        String text = new String(utf8, StandardCharsets.UTF_8);
        boolean rightToLeft = HuxerUITextLayout.isRightToLeft(text, direction);
        float advance = textPaint.getRunAdvance(text, 0, text.length(), 0, text.length(), rightToLeft, text.length());
        Paint.FontMetrics metrics = textPaint.getFontMetrics();
        textBounds.setEmpty();
        textPaint.getTextBounds(text, 0, text.length(), textBounds);
        float left = Math.min(0.0F, textBounds.left);
        float top = Math.min(metrics.ascent, textBounds.top);
        float right = Math.max(advance, textBounds.right);
        float bottom = Math.max(metrics.descent, textBounds.bottom);
        float decorationThickness = Math.max(1.0F, fontSize / 16.0F);
        if ((decoration & TEXT_DECORATION_UNDERLINE) != 0) {
            float center = Math.max(0.0F, metrics.descent * 0.5F);
            top = Math.min(top, center - decorationThickness * 0.5F);
            bottom = Math.max(bottom, center + decorationThickness * 0.5F);
        }
        if ((decoration & TEXT_DECORATION_STRIKE_THROUGH) != 0) {
            float center = metrics.ascent * 0.5F;
            top = Math.min(top, center - decorationThickness * 0.5F);
            bottom = Math.max(bottom, center + decorationThickness * 0.5F);
        }
        return new float[] {
                advance,
                left,
                top,
                right - left,
                bottom - top,
                -metrics.ascent,
                metrics.descent,
                metrics.leading,
                Math.max(0.0F, metrics.descent * 0.5F),
                decorationThickness,
                -metrics.ascent * 0.5F,
                decorationThickness,
        };
    }

    private Object createTextLayout(byte[] utf8, float fontSize, float maxWidth, int familyKind, byte[] familyName,
            int weight, int slant, int decoration, int alignment, int wrap, int direction, byte[] utf8Locale,
            byte[] attributes) {
        prepareTextPaint(fontSize, 0xFF000000, familyKind, familyName, weight, slant, decoration, utf8Locale);
        // Geometry may contain secure editing text; keep it uncached and detach its Paint from the reusable host Paint.
        return new HuxerUITextLayout(attributedText(new String(utf8, StandardCharsets.UTF_8), attributes),
                new TextPaint(textPaint), maxWidth, toTextAlignment(alignment), wrap == TEXT_WRAP_WORD, direction);
    }

    private Bitmap prepareOffscreenBitmap(int width, int height, float scale) {
        density = scale;
        layout(0, 0, width, height);
        return Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
    }

    private void drawBrushRect(Canvas canvas, float x, float y, float width, float height, int brushKind, int color,
            float[] geometry, float[] stops, int[] colors, float topLeft, float topRight, float bottomRight,
            float bottomLeft) {
        if (width <= 0.0F || height <= 0.0F) {
            return;
        }
        if (!prepareBrush(brushKind, color, geometry, stops, colors, Paint.Style.FILL, 0.0F)) {
            return;
        }
        rect.set(x, y, x + width, y + height);
        drawRoundedRect(canvas, topLeft, topRight, bottomRight, bottomLeft);
        paint.setShader(null);
    }

    private void drawText(Canvas canvas, byte[] utf8, float x, float y, float width, float height,
            float paragraphOffsetX, float paragraphOffsetY, int color, float fontSize, int familyKind,
            byte[] familyName, int weight, int slant, int decoration, int alignment, int verticalAlignment, int wrap,
            int direction, byte[] utf8Locale, byte[] attributes) {
        if (width <= 0.0F || height <= 0.0F) {
            return;
        }
        HuxerUITextLayout layout = paragraphFor(utf8, fontSize, width, familyKind, familyName, weight, slant,
                decoration, alignment, wrap, direction, utf8Locale, attributes, true);
        float remainingHeight = Math.max(0.0F, height - layout.height());
        float verticalOffset = 0.0F;
        if (verticalAlignment == TEXT_VERTICAL_ALIGN_CENTER) {
            verticalOffset = remainingHeight * 0.5F;
        } else if (verticalAlignment == TEXT_VERTICAL_ALIGN_BOTTOM) {
            verticalOffset = remainingHeight;
        }
        float horizontalOffset = wrap == TEXT_WRAP_WORD ? 0.0F
                : layout.horizontalOffset(width, toTextAlignment(alignment), direction);
        drawParagraph(canvas, layout, x + horizontalOffset + paragraphOffsetX, y + (verticalOffset + paragraphOffsetY),
                x, y, width, height, color);
    }

    private HuxerUITextLayout paragraphFor(byte[] utf8, float fontSize, float width, int familyKind, byte[] familyName,
            int weight, int slant, int decoration, int alignment, int wrap, int direction, byte[] utf8Locale,
            byte[] attributes, boolean drawing) {
        Locale defaultLocale = utf8Locale.length == 0 ? Locale.getDefault() : null;
        // NoWrap shapes at natural width. The viewport offset belongs to the draw, not the cached layout.
        float layoutWidth = wrap == TEXT_WRAP_WORD ? width : Float.POSITIVE_INFINITY;
        ParagraphKey key = new ParagraphKey(utf8, attributes, fontSize, familyKind, familyName, weight,
                slant, decoration, alignment, wrap, direction, utf8Locale, defaultLocale, layoutWidth);
        HuxerUITextLayout cached = paragraphCache.get(key, drawing);
        if (cached != null) {
            return cached;
        }
        String text = new String(utf8, StandardCharsets.UTF_8);
        String family = new String(familyName, StandardCharsets.UTF_8);
        Locale locale = defaultLocale != null ? defaultLocale
                : Locale.forLanguageTag(new String(utf8Locale, StandardCharsets.UTF_8));
        prepareTextPaint(fontSize, 0xFF000000, familyKind, family, weight, slant, decoration, locale);
        HuxerUITextLayout layout = new HuxerUITextLayout(attributedText(text, attributes), new TextPaint(textPaint),
                layoutWidth, toTextAlignment(alignment), wrap == TEXT_WRAP_WORD, direction);
        paragraphCache.put(key, layout, drawing);
        return layout;
    }

    private void drawPreparedText(Canvas canvas, Object paragraph, float x, float y, float width, float height,
            float paragraphOffsetX, float paragraphOffsetY, int color) {
        HuxerUITextLayout layout = (HuxerUITextLayout) paragraph;
        drawParagraph(canvas, layout, x + layout.horizontalOffset() + paragraphOffsetX, y + paragraphOffsetY,
                x, y, width, height, color);
    }

    private void drawParagraph(Canvas canvas, HuxerUITextLayout layout, float originX, float originY,
            float x, float y, float width, float height, int color) {
        int saveCount = canvas.save();
        canvas.clipRect(x, y, x + width, y + height);
        canvas.translate(originX, originY);
        layout.draw(canvas, color);
        canvas.restoreToCount(saveCount);
    }

    private void drawTextRuns(Canvas canvas, byte[] textData, int[] textRanges, float[] baselines, int[] colors,
            float[] fontSizes, int[] styles, byte[] metadata, int[] metadataRanges) {
        int count = colors.length;
        if (textRanges.length != count * 2 || baselines.length != count * 2 || fontSizes.length != count
                || styles.length != count * 5 || metadataRanges.length != count * 4) {
            throw new IllegalArgumentException("HuxerUI received malformed text run data");
        }
        for (int index = 0; index < count; ++index) {
            int textIndex = index * 2;
            int styleIndex = index * 5;
            int metadataIndex = index * 4;
            String text =
                    new String(textData, textRanges[textIndex], textRanges[textIndex + 1], StandardCharsets.UTF_8);
            String familyName = new String(
                    metadata, metadataRanges[metadataIndex], metadataRanges[metadataIndex + 1], StandardCharsets.UTF_8);
            String locale = new String(metadata, metadataRanges[metadataIndex + 2], metadataRanges[metadataIndex + 3],
                    StandardCharsets.UTF_8);
            prepareTextPaint(fontSizes[index], colors[index], styles[styleIndex], familyName, styles[styleIndex + 1],
                    styles[styleIndex + 2], styles[styleIndex + 3], textLocale(locale));
            boolean rightToLeft = HuxerUITextLayout.isRightToLeft(text, styles[styleIndex + 4]);
            canvas.drawTextRun(text, 0, text.length(), 0, text.length(), baselines[textIndex], baselines[textIndex + 1],
                    rightToLeft, textPaint);
        }
    }

    private void drawCircle(Canvas canvas, float centerX, float centerY, float radius, int color) {
        if (radius <= 0.0F) {
            return;
        }
        preparePaint(color, Paint.Style.FILL, 0.0F);
        canvas.drawCircle(centerX, centerY, radius, paint);
    }

    private void drawLine(Canvas canvas, float startX, float startY, float endX, float endY, int color, float width,
            int cap, int join, float miterLimit, float[] dashPattern, float dashOffset) {
        if ((startX == endX && startY == endY) || width <= 0.0F) {
            return;
        }
        prepareStrokePaint(color, width, cap, join, miterLimit, dashPattern, dashOffset);
        canvas.drawLine(startX, startY, endX, endY, paint);
    }

    private void drawArc(Canvas canvas, float centerX, float centerY, float radius, float startAngle, float sweepAngle,
            int color, float width, int cap, int join, float miterLimit, float[] dashPattern, float dashOffset) {
        if (radius <= 0.0F || width <= 0.0F) {
            return;
        }
        prepareStrokePaint(color, width, cap, join, miterLimit, dashPattern, dashOffset);
        rect.set(centerX - radius, centerY - radius, centerX + radius, centerY + radius);
        if (Math.abs(sweepAngle) >= 359.994F) {
            scratchPath.reset();
            scratchPath.addArc(rect, startAngle, Math.copySign(360.0F, sweepAngle));
            scratchPath.close();
            canvas.drawPath(scratchPath, paint);
        } else {
            canvas.drawArc(rect, startAngle, sweepAngle, false, paint);
        }
    }

    private void drawBorder(Canvas canvas, float x, float y, float width, float height, int color, float strokeWidth,
            float topLeft, float topRight, float bottomRight, float bottomLeft) {
        if (width <= 0.0F || height <= 0.0F || strokeWidth <= 0.0F) {
            return;
        }
        preparePaint(color, Paint.Style.STROKE, strokeWidth);
        float inset = strokeWidth * 0.5F;
        rect.set(x + inset, y + inset, x + Math.max(inset, width - inset), y + Math.max(inset, height - inset));
        drawRoundedRect(canvas, Math.max(0.0F, topLeft - inset), Math.max(0.0F, topRight - inset),
                Math.max(0.0F, bottomRight - inset), Math.max(0.0F, bottomLeft - inset));
    }

    private void drawShadow(Canvas canvas, float x, float y, float width, float height, int color, float blurRadius,
            float offsetX, float offsetY, float spread, float topLeft, float topRight, float bottomRight,
            float bottomLeft, float originalTopLeft, float originalTopRight, float originalBottomRight,
            float originalBottomLeft) {
        if (shadowRenderer == null) {
            shadowRenderer = new HuxerUIShadowRenderer(density);
        }
        if (originalTopLeft == originalTopRight && originalTopLeft == originalBottomRight
                && originalTopLeft == originalBottomLeft) {
            shadowRenderer.draw(canvas, x, y, width, height, color, blurRadius, topLeft,
                    offsetX, offsetY, spread, originalTopLeft);
            return;
        }
        // drawPath applies the offset after clipping out the unshifted surface.
        rect.set(x - offsetX, y - offsetY, x - offsetX + width, y - offsetY + height);
        Path caster = roundedRectPath(rect, topLeft, topRight, bottomRight, bottomLeft);
        Path outline = caster;
        if (spread != 0.0F) {
            rect.inset(spread, spread);
            outline = roundedRectPath(rect, originalTopLeft, originalTopRight, originalBottomRight, originalBottomLeft);
            rect.inset(-spread, -spread);
        }
        shadowRenderer.drawPath(canvas, caster, outline, rect, color, offsetX, offsetY, blurRadius,
                pixelTranslations[translationIndex], pixelTranslations[translationIndex + 1]);
    }

    private void fillBrushPath(Canvas canvas, float[] elements, int fillRule, int brushKind, int color,
            float[] geometry, float[] stops, int[] colors) {
        if (!prepareBrush(brushKind, color, geometry, stops, colors, Paint.Style.FILL, 0.0F)) {
            return;
        }
        Path drawPath = preparePath(elements, fillRule);
        canvas.drawPath(drawPath, paint);
        paint.setShader(null);
    }

    private boolean prepareBrush(int brushKind, int color, float[] geometry, float[] stops, int[] colors,
            Paint.Style style, float strokeWidth) {
        // Gradient stops own their alpha; the unused solid-color argument must not make the shader transparent.
        preparePaint(brushKind == BRUSH_COLOR ? color : 0xFFFFFFFF, style, strokeWidth);
        if (brushKind == BRUSH_COLOR) {
            return true;
        }
        if (geometry == null || geometry.length != 10 || stops == null || colors == null || stops.length == 0
                || stops.length != colors.length) {
            return false;
        }
        Shader shader;
        if (brushKind == BRUSH_LINEAR_GRADIENT) {
            shader = new LinearGradient(geometry[0], geometry[1], geometry[2], geometry[3], colors, stops,
                    Shader.TileMode.CLAMP);
        } else if (brushKind == BRUSH_RADIAL_GRADIENT && geometry[2] > 0.0F && geometry[3] > 0.0F) {
            shader = new RadialGradient(geometry[0], geometry[1], geometry[2], colors, stops, Shader.TileMode.CLAMP);
        } else {
            return false;
        }
        applyGradientTransform(shader, geometry[4], geometry[5], geometry[6], geometry[7], geometry[8], geometry[9]);
        paint.setShader(shader);
        return true;
    }

    private void applyGradientTransform(Shader gradient, float m11, float m12, float m21, float m22,
            float translateX, float translateY) {
        transformValues[0] = m11;
        transformValues[1] = m21;
        transformValues[2] = translateX;
        transformValues[3] = m12;
        transformValues[4] = m22;
        transformValues[5] = translateY;
        transformValues[6] = 0.0F;
        transformValues[7] = 0.0F;
        transformValues[8] = 1.0F;
        transform.setValues(transformValues);
        gradient.setLocalMatrix(transform);
    }

    private void strokeBrushPath(Canvas canvas, float[] elements, int brushKind, int color, float[] geometry,
            float[] stops, int[] colors, float width, int cap, int join, float miterLimit, float[] dashPattern,
            float dashOffset) {
        if (width <= 0.0F) {
            return;
        }
        if (!prepareBrush(brushKind, color, geometry, stops, colors, Paint.Style.STROKE, width)) {
            return;
        }
        applyStrokeStyle(cap, join, miterLimit, dashPattern, dashOffset);
        Path drawPath = preparePath(elements, 0);
        canvas.drawPath(drawPath, paint);
        paint.setShader(null);
    }

    private void prepareStrokePaint(int color, float width, int cap, int join, float miterLimit, float[] dashPattern,
            float dashOffset) {
        preparePaint(color, Paint.Style.STROKE, width);
        applyStrokeStyle(cap, join, miterLimit, dashPattern, dashOffset);
    }

    private void applyStrokeStyle(int cap, int join, float miterLimit, float[] dashPattern, float dashOffset) {
        if (cap == STROKE_CAP_ROUND) {
            paint.setStrokeCap(Paint.Cap.ROUND);
        } else if (cap == STROKE_CAP_SQUARE) {
            paint.setStrokeCap(Paint.Cap.SQUARE);
        }
        if (join == STROKE_JOIN_ROUND) {
            paint.setStrokeJoin(Paint.Join.ROUND);
        } else if (join == STROKE_JOIN_BEVEL) {
            paint.setStrokeJoin(Paint.Join.BEVEL);
        }
        paint.setStrokeMiter(miterLimit);
        if (dashPattern != null && dashPattern.length != 0) {
            paint.setPathEffect(new DashPathEffect(dashPattern, dashOffset));
        }
    }

    private void drawPathShadow(Canvas canvas, float[] elements, float[] excludedPath, float x, float y, float width,
            float height, int color, float offsetX, float offsetY, float blurRadius, int fillRule) {
        Path drawPath = preparePath(elements, fillRule);
        Path outline = excludedPath == null ? drawPath : preparePath(excludedPath, fillRule);
        if (shadowRenderer == null) {
            shadowRenderer = new HuxerUIShadowRenderer(density);
        }
        rect.set(x, y, x + width, y + height);
        shadowRenderer.drawPath(canvas, drawPath, outline, rect, color, offsetX, offsetY, blurRadius,
                pixelTranslations[translationIndex], pixelTranslations[translationIndex + 1]);
    }

    private void pushClip(Canvas canvas, float x, float y, float width, float height, float topLeft,
            float topRight, float bottomRight, float bottomLeft) {
        canvas.save();
        rect.set(x, y, x + width, y + height);
        if (topLeft != topRight || topLeft != bottomRight || topLeft != bottomLeft) {
            canvas.clipPath(roundedRectPath(rect, topLeft, topRight, bottomRight, bottomLeft));
        } else if (topLeft > 0.0F) {
            scratchPath.reset();
            scratchPath.addRoundRect(rect, topLeft, topLeft, Path.Direction.CW);
            canvas.clipPath(scratchPath);
        } else {
            canvas.clipRect(rect);
        }
    }

    private void pushPathClip(Canvas canvas, float[] elements, int fillRule) {
        canvas.save();
        canvas.clipPath(preparePath(elements, fillRule));
    }

    private void popClip(Canvas canvas) {
        canvas.restore();
    }

    private float backdropDensity() {
        return density;
    }

    private boolean beginHardwareBackdrop(Canvas canvas, boolean background) {
        if (Build.VERSION.SDK_INT < 31 || !canvas.isHardwareAccelerated()) return false;
        if (backdropRenderer == null) backdropRenderer = new HuxerUIBackdropRenderer(density, windowClearColor);
        backdropRenderer.beginSlice(background);
        return true;
    }

    private Canvas beginBackdropPart(long key, int x, int y, int width, int height) {
        return backdropRenderer.beginPart(key, x, y, width, height);
    }

    private void prepareBackdropBlur(int x, int y, int width, int height, float sigma) {
        backdropRenderer.prepareBlur(x, y, width, height, sigma);
    }

    private void drawBackdropBlur(Canvas canvas) {
        backdropRenderer.drawBlur(canvas);
    }

    private void pushBackdropGroup(int x, int y, int width, int height, float opacity) {
        backdropRenderer.pushGroup(x, y, width, height, opacity);
    }

    private void popBackdropGroup() {
        backdropRenderer.popGroup();
    }

    private void finishHardwareBackdrop(Canvas canvas) {
        backdropRenderer.finishSlice(canvas);
    }

    private boolean canDrawGpuBackdrop(Canvas canvas) {
        return canvas.isHardwareAccelerated() && platformComposition.length == 0 && textureLayers.size() == 0 &&
                getWidth() > 0 && getHeight() > 0;
    }

    private boolean reuseGpuBackdrop(Canvas canvas, long revision) {
        backdropActive = backdropLayer != null && canDrawGpuBackdrop(canvas) &&
                backdropLayer.maximumTextureSize(getWidth(), getHeight()) > 0 && backdropLayer.canReuse(revision);
        return backdropActive;
    }

    private int prepareGpuBackdrop(Canvas canvas) {
        if (!canDrawGpuBackdrop(canvas)) return 0;
        if (backdropLayer == null) {
            backdropLayer = new HuxerUIBackdropLayer(this);
            post(() -> {
                if (isAttachedToWindow() && nativeHandle != 0L) addView(backdropLayer);
                else backdropLayer = null;
            });
        }
        if (!backdropLayer.isAvailable()) captureBackdropBootstrap = true;
        return backdropLayer.maximumTextureSize(getWidth(), getHeight());
    }

    private int useGpuBackdrop(long revision) {
        final int action = backdropLayer.use(revision);
        if (action == HuxerUIBackdropLayer.UNAVAILABLE) return action;
        if (!backdropLayer.hasSubmission() && (backdropBootstrap == null ||
                backdropBootstrap.getWidth() != getWidth() || backdropBootstrap.getHeight() != getHeight())) {
            captureBackdropBootstrap = true;
            return HuxerUIBackdropLayer.UNAVAILABLE;
        }
        backdropActive = action == HuxerUIBackdropLayer.REUSE;
        return action;
    }

    private Canvas beginGpuBackdrop(int width, int height) {
        final Canvas canvas = backdropLayer.beginCapture(width, height);
        if (canvas != null) canvas.drawColor(0, android.graphics.PorterDuff.Mode.SRC);
        return canvas;
    }

    private void pushGpuBackdropTile(Canvas canvas, int x, int y, int width, int height, int atlasX, int atlasY) {
        canvas.save();
        canvas.clipRect(atlasX, atlasY, atlasX + width, atlasY + height);
        canvas.translate(atlasX - x, atlasY - y);
        canvas.scale(density, density);
    }

    private int endGpuBackdrop(Canvas canvas, long revision, boolean complete) {
        final int generation = backdropLayer.endCapture(canvas, revision, complete);
        backdropActive = generation != 0;
        return generation;
    }

    boolean completeGpuBackdropCapture(long revision, int generation, int texture, float[] transform) {
        return nativeHandle != 0L &&
                nativeCompleteBackdropCapture(nativeHandle, revision, generation, texture, transform);
    }

    private HuxerUIBackdropFallback ensureBackdropFallback() {
        if (backdropFallback == null) {
            backdropFallback = new HuxerUIBackdropFallback();
        }
        return backdropFallback;
    }

    private Canvas beginBackdropCanvas(Canvas parent, int layer, int x, int y, int width, int height) {
        return ensureBackdropFallback().beginCanvas(
                parent, getWidth(), getHeight(), density, layer, windowClearColor, captureBackdropBootstrap,
                x, y, width, height);
    }

    private void finishBackdropCanvas(Canvas parent, Canvas capture, float opacity) {
        final Bitmap result = ensureBackdropFallback().finishCanvas(parent, capture, density, opacity);
        if (captureBackdropBootstrap && !HuxerUIBackdropFallback.isBackdropCanvas(parent)) {
            backdropBootstrap = result;
            if (backdropLayer.maximumTextureSize(getWidth(), getHeight()) > 0) postInvalidateOnAnimation();
        }
    }

    private ByteBuffer backdropCropPixels(Canvas canvas, int left, int top, int width, int height) {
        return backdropFallback == null ? null : backdropFallback.cropPixels(canvas, left, top, width, height);
    }

    private Bitmap makeBackdropBitmap(int width, int height, ByteBuffer pixels) {
        return ensureBackdropFallback().makeBitmap(width, height, pixels);
    }

    private void drawBackdropBitmap(Canvas canvas, Bitmap bitmap, float left, float top) {
        ensureBackdropFallback().drawBitmap(canvas, bitmap, left, top);
    }

    private void pushOpacity(Canvas canvas, float opacity) {
        int alpha = Math.round(Math.max(0.0F, Math.min(opacity, 1.0F)) * 255.0F);
        canvas.saveLayerAlpha(null, alpha);
    }

    private void popOpacity(Canvas canvas) {
        canvas.restore();
    }

    // Track host-local translations in pixels. Backdrop tiles only add integer pixel offsets.
    private void pushPixelTranslation(float x, float y) {
        int next = translationIndex + 2;
        if (next == pixelTranslations.length) {
            pixelTranslations = Arrays.copyOf(pixelTranslations, next * 2);
        }
        pixelTranslations[next] = pixelTranslations[translationIndex] + x;
        pixelTranslations[next + 1] = pixelTranslations[translationIndex + 1] + y;
        translationIndex = next;
    }

    private void pushTranslate(Canvas canvas, float translateX, float translateY) {
        canvas.save();
        canvas.translate(translateX, translateY);
        pushPixelTranslation(translateX * density, translateY * density);
    }

    private void pushTransform(
            Canvas canvas, float m11, float m12, float m21, float m22, float translateX, float translateY) {
        canvas.save();
        transformValues[Matrix.MSCALE_X] = m11;
        transformValues[Matrix.MSKEW_X] = m21;
        transformValues[Matrix.MTRANS_X] = translateX;
        transformValues[Matrix.MSKEW_Y] = m12;
        transformValues[Matrix.MSCALE_Y] = m22;
        transformValues[Matrix.MTRANS_Y] = translateY;
        transformValues[Matrix.MPERSP_0] = 0.0F;
        transformValues[Matrix.MPERSP_1] = 0.0F;
        transformValues[Matrix.MPERSP_2] = 1.0F;
        transform.setValues(transformValues);
        canvas.concat(transform);
        // A non-translation invalidates the pixel grid for this subtree, including nested translations.
        pushPixelTranslation(Float.NaN, Float.NaN);
    }

    private void popTransform(Canvas canvas) {
        canvas.restore();
        translationIndex -= 2;
    }

    private void preparePaint(int color, Paint.Style style, float strokeWidth) {
        paint.setColor(color);
        paint.setShader(null);
        paint.setStyle(style);
        paint.setStrokeWidth(strokeWidth);
        paint.setStrokeCap(Paint.Cap.BUTT);
        paint.setStrokeJoin(Paint.Join.MITER);
        paint.setStrokeMiter(4.0F);
        paint.setPathEffect(null);
    }

    private void drawRoundedRect(Canvas canvas, float topLeft, float topRight, float bottomRight, float bottomLeft) {
        if (topLeft == topRight && topLeft == bottomRight && topLeft == bottomLeft) {
            canvas.drawRoundRect(rect, topLeft, topLeft, paint);
        } else {
            canvas.drawPath(roundedRectPath(rect, topLeft, topRight, bottomRight, bottomLeft), paint);
        }
    }

    private Path roundedRectPath(RectF bounds, float topLeft, float topRight, float bottomRight, float bottomLeft) {
        // The pre-P software shadow cache retains the path by identity. Never mutate a published path.
        PathKey key = new PathKey(new float[] {bounds.left, bounds.top, bounds.right, bounds.bottom,
                topLeft, topRight, bottomRight, bottomLeft}, ROUND_RECT_PATH_KEY);
        Path path = pathCache.get(key);
        if (path == null) {
            // Preserve the round rect so HWUI can clip and blur it without rasterizing a cubic path mask.
            path = new Path();
            path.addRoundRect(bounds, new float[] {topLeft, topLeft, topRight, topRight,
                    bottomRight, bottomRight, bottomLeft, bottomLeft}, Path.Direction.CW);
            pathCache.put(key, path);
        }
        return path;
    }

    private Path preparePath(float[] elements, int fillRule) {
        PathKey key = new PathKey(elements, fillRule);
        Path cached = pathCache.get(key);
        if (cached != null) {
            return cached;
        }

        Path result = new Path();
        result.setFillType(fillRule == PATH_FILL_EVEN_ODD ? Path.FillType.EVEN_ODD : Path.FillType.WINDING);
        int index = 0;
        while (index < elements.length) {
            int verb = (int) elements[index++];
            if (verb == PATH_MOVE_TO) {
                result.moveTo(elements[index++], elements[index++]);
            } else if (verb == PATH_LINE_TO) {
                result.lineTo(elements[index++], elements[index++]);
            } else if (verb == PATH_QUADRATIC_TO) {
                result.quadTo(elements[index++], elements[index++], elements[index++], elements[index++]);
            } else if (verb == PATH_CUBIC_TO) {
                result.cubicTo(elements[index++], elements[index++], elements[index++], elements[index++],
                        elements[index++], elements[index++]);
            } else if (verb == PATH_CLOSE) {
                result.close();
            } else {
                throw new IllegalArgumentException("HuxerUI path contains an unsupported verb");
            }
        }
        pathCache.put(key, result);
        return result;
    }

    private static final class PathKey {
        final float[] elements;
        final int fillRule;
        final int hashCode;

        PathKey(float[] elements, int fillRule) {
            this.elements = elements;
            this.fillRule = fillRule;
            hashCode = 31 * Arrays.hashCode(elements) + fillRule;
        }

        @Override
        public boolean equals(Object other) {
            if (this == other) {
                return true;
            }
            if (!(other instanceof PathKey)) {
                return false;
            }
            PathKey key = (PathKey) other;
            return fillRule == key.fillRule && Arrays.equals(elements, key.elements);
        }

        @Override
        public int hashCode() {
            return hashCode;
        }
    }

    private static final class FontKey {
        final int familyKind;
        final String familyName;
        final int weight;
        final int slant;

        FontKey(int familyKind, String familyName, int weight, int slant) {
            this.familyKind = familyKind;
            this.familyName = familyName;
            this.weight = weight;
            this.slant = slant;
        }

        @Override
        public boolean equals(Object other) {
            if (this == other) {
                return true;
            }
            if (!(other instanceof FontKey)) {
                return false;
            }
            FontKey key = (FontKey) other;
            return familyKind == key.familyKind && weight == key.weight && slant == key.slant
                    && Objects.equals(familyName, key.familyName);
        }

        @Override
        public int hashCode() {
            return Objects.hash(familyKind, familyName, weight, slant);
        }
    }

    private void prepareTextPaint(float fontSize, int color, int familyKind, byte[] utf8FamilyName, int weight,
            int slant, int decoration, byte[] utf8Locale) {
        String familyName = utf8FamilyName == null ? "" : new String(utf8FamilyName, StandardCharsets.UTF_8);
        String locale = utf8Locale == null ? "" : new String(utf8Locale, StandardCharsets.UTF_8);
        prepareTextPaint(fontSize, color, familyKind, familyName, weight, slant, decoration, textLocale(locale));
    }

    private static Locale textLocale(String locale) {
        return locale.isEmpty() ? Locale.getDefault() : Locale.forLanguageTag(locale);
    }

    private static final class ParagraphCache {
        private static final int MAX_ENTRIES = 512;
        private static final int BYTE_BUDGET = 8 * 1024 * 1024;
        private final LinkedHashMap<ParagraphKey, HuxerUITextLayout> measured = new LinkedHashMap<>(16, 0.75F, true);
        private final LinkedHashMap<ParagraphKey, HuxerUITextLayout> drawn = new LinkedHashMap<>(16, 0.75F, true);
        private int bytes;
        private int drawnBytes;

        HuxerUITextLayout get(ParagraphKey key, boolean drawing) {
            HuxerUITextLayout layout = drawn.get(key);
            if (layout != null) {
                return layout;
            }
            layout = drawing ? measured.remove(key) : measured.get(key);
            if (drawing && layout != null) {
                drawn.put(key, layout);
                drawnBytes += key.retainedBytes();
            }
            return layout;
        }

        void put(ParagraphKey key, HuxerUITextLayout layout, boolean drawing) {
            int cost = key.retainedBytes();
            // Measurement can use the remaining budget without displacing a paragraph used for drawing.
            if (cost > BYTE_BUDGET || (!drawing &&
                    (drawn.size() >= MAX_ENTRIES || drawnBytes + cost > BYTE_BUDGET))) {
                return;
            }
            while (measured.size() + drawn.size() >= MAX_ENTRIES || bytes + cost > BYTE_BUDGET) {
                if (measured.isEmpty()) {
                    int removed = evictOldest(drawn);
                    bytes -= removed;
                    drawnBytes -= removed;
                } else {
                    bytes -= evictOldest(measured);
                }
            }
            if (drawing) {
                drawn.put(key, layout);
                drawnBytes += cost;
            } else {
                measured.put(key, layout);
            }
            bytes += cost;
        }

        private static int evictOldest(LinkedHashMap<ParagraphKey, HuxerUITextLayout> entries) {
            java.util.Iterator<ParagraphKey> keys = entries.keySet().iterator();
            int cost = keys.next().retainedBytes();
            keys.remove();
            return cost;
        }

        void clear() {
            measured.clear();
            drawn.clear();
            bytes = 0;
            drawnBytes = 0;
        }
    }

    private static final class ParagraphKey {
        final byte[] text;
        final byte[] attributes;
        final float fontSize;
        final int familyKind;
        final byte[] familyName;
        final int weight;
        final int slant;
        final int decoration;
        final int alignment;
        final int wrap;
        final int direction;
        final byte[] locale;
        final Locale defaultLocale;
        final float width;
        private final int hash;

        ParagraphKey(byte[] text, byte[] attributes, float fontSize, int familyKind, byte[] familyName, int weight,
                int slant, int decoration, int alignment, int wrap, int direction, byte[] locale, Locale defaultLocale,
                float width) {
            this.text = text;
            this.attributes = attributes;
            this.fontSize = fontSize;
            this.familyKind = familyKind;
            this.familyName = familyName;
            this.weight = weight;
            this.slant = slant;
            this.decoration = decoration;
            this.alignment = alignment;
            this.wrap = wrap;
            this.direction = direction;
            this.locale = locale;
            this.defaultLocale = defaultLocale;
            this.width = width;

            // JNI supplies fresh byte arrays. A lookup can visit both buckets without decoding or rehashing them.
            int result = Arrays.hashCode(text);
            result = 31 * result + Arrays.hashCode(attributes);
            result = 31 * result + Float.floatToIntBits(fontSize);
            result = 31 * result + familyKind;
            result = 31 * result + Arrays.hashCode(familyName);
            result = 31 * result + weight;
            result = 31 * result + slant;
            result = 31 * result + decoration;
            result = 31 * result + alignment;
            result = 31 * result + wrap;
            result = 31 * result + direction;
            result = 31 * result + Arrays.hashCode(locale);
            result = 31 * result + Objects.hashCode(defaultLocale);
            hash = 31 * result + Float.floatToIntBits(width);
        }

        int retainedBytes() {
            long bytes = 256L + text.length * 32L + attributes.length * 2L + familyName.length + locale.length;
            return (int) Math.min(Integer.MAX_VALUE, bytes);
        }

        @Override
        public boolean equals(Object other) {
            if (this == other) {
                return true;
            }
            if (!(other instanceof ParagraphKey)) {
                return false;
            }
            ParagraphKey key = (ParagraphKey) other;
            return Float.compare(fontSize, key.fontSize) == 0 && familyKind == key.familyKind && weight == key.weight
                    && slant == key.slant && decoration == key.decoration && alignment == key.alignment
                    && wrap == key.wrap && direction == key.direction && Float.compare(width, key.width) == 0
                    && Arrays.equals(text, key.text) && Arrays.equals(familyName, key.familyName)
                    && Arrays.equals(locale, key.locale) && Objects.equals(defaultLocale, key.defaultLocale)
                    && Arrays.equals(attributes, key.attributes);
        }

        @Override
        public int hashCode() {
            return hash;
        }
    }

    private Typeface resolveTypeface(int familyKind, String familyName, int weight, int slant) {
        if (familyKind == FONT_FAMILY_CUSTOM) {
            Typeface cached = customFontCache.get(familyName);
            if (cached != null) return cached;
            Typeface result = Typeface.DEFAULT;
            File snapshot = null;
            try {
                byte[] bytes = nativeFontBytes(Long.parseLong(familyName));
                if (bytes == null) throw new IOException("font data is unavailable");
                // The file-based loader supports API 23; Typeface retains the face after the snapshot is deleted.
                snapshot = File.createTempFile("huxerui-font-", ".font", getContext().getCacheDir());
                try (FileOutputStream stream = new FileOutputStream(snapshot)) {
                    stream.write(bytes);
                }
                result = Typeface.createFromFile(snapshot);
            } catch (IOException | RuntimeException error) {
                android.util.Log.e("HuxerUI", "HuxerUI could not decode a custom font; using the system font", error);
            } finally {
                if (snapshot != null && !snapshot.delete()) {
                    android.util.Log.w("HuxerUI", "HuxerUI could not remove a font snapshot");
                }
            }
            customFontCache.put(familyName, result);
            return result;
        }
        FontKey key = new FontKey(familyKind, familyName, weight, slant);
        Typeface typeface = fontCache.get(key);
        if (typeface == null) {
            Typeface base;
            if (familyKind == FONT_FAMILY_MONOSPACE) {
                base = Typeface.MONOSPACE;
            } else if (familyKind == FONT_FAMILY_NAMED) {
                base = Typeface.create(familyName, Typeface.NORMAL);
            } else {
                base = Typeface.DEFAULT;
            }
            boolean italic = slant != 0;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                typeface = Typeface.create(base, Math.max(1, Math.min(weight, 1000)), italic);
            } else {
                int style = weight >= 600 ? Typeface.BOLD : Typeface.NORMAL;
                if (italic) {
                    style |= Typeface.ITALIC;
                }
                typeface = Typeface.create(base, style);
            }
            fontCache.put(key, typeface);
        }
        return typeface;
    }

    private void prepareTextPaint(float fontSize, int color, int familyKind, String familyName, int weight, int slant,
            int decoration, Locale locale) {
        Typeface typeface = resolveTypeface(familyKind, familyName, weight, slant);
        textPaint.setTextSize(fontSize);
        textPaint.setColor(color);
        textPaint.setStyle(Paint.Style.FILL);
        textPaint.setTypeface(typeface);
        textPaint.setUnderlineText((decoration & TEXT_DECORATION_UNDERLINE) != 0);
        textPaint.setStrikeThruText((decoration & TEXT_DECORATION_STRIKE_THROUGH) != 0);
        textPaint.setTextAlign(Paint.Align.LEFT);
        textPaint.setTextLocale(locale);
    }

    private Layout.Alignment toTextAlignment(int alignment) {
        if (alignment == TEXT_ALIGN_CENTER) {
            return Layout.Alignment.ALIGN_CENTER;
        }
        if (alignment == TEXT_ALIGN_TRAILING) {
            return Layout.Alignment.ALIGN_OPPOSITE;
        }
        return Layout.Alignment.ALIGN_NORMAL;
    }

    private boolean drawImage(Canvas canvas, long identity, byte[] encoded, Bitmap decoded,
            float sourceX, float sourceY, float sourceWidth, float sourceHeight,
            float destinationX, float destinationY, float destinationWidth, float destinationHeight,
            float opacity, int sampling) {
        Bitmap bitmap = imageCache.get(identity);
        if (bitmap == null) {
            bitmap = decoded;
            if (bitmap == null && encoded != null) {
                bitmap = BitmapFactory.decodeByteArray(encoded, 0, encoded.length);
            }
            if (bitmap != null) {
                imageCache.put(identity, bitmap);
            }
        }
        if (bitmap == null) {
            return false;
        }
        drawBitmap(canvas, bitmap, sourceX, sourceY, sourceWidth, sourceHeight, destinationX, destinationY,
                destinationWidth, destinationHeight, opacity, sampling);
        return true;
    }

    private void drawExternalTexture(Canvas canvas, Bitmap bitmap, float sourceX, float sourceY, float sourceWidth,
            float sourceHeight, float destinationX, float destinationY, float destinationWidth,
            float destinationHeight, float opacity, int generation, int sampling) {
        if (bitmap.isRecycled()) {
            throw new IllegalStateException("HuxerUI Android external texture Bitmap was recycled while retained");
        }
        if (bitmap.getGenerationId() != generation) {
            throw new IllegalStateException("HuxerUI Android external texture Bitmap changed after publication");
        }
        drawBitmap(canvas, bitmap, sourceX, sourceY, sourceWidth, sourceHeight, destinationX, destinationY,
                destinationWidth, destinationHeight, opacity, sampling);
    }

    private void drawBitmap(Canvas canvas, Bitmap bitmap, float sourceX, float sourceY, float sourceWidth,
            float sourceHeight, float destinationX, float destinationY, float destinationWidth,
            float destinationHeight, float opacity, int sampling) {
        Rect source = new Rect(Math.round(sourceX), Math.round(sourceY), Math.round(sourceX + sourceWidth),
                Math.round(sourceY + sourceHeight));
        rect.set(destinationX, destinationY, destinationX + destinationWidth, destinationY + destinationHeight);
        paint.reset();
        paint.setAlpha(Math.round(Math.max(0.0F, Math.min(1.0F, opacity)) * 255.0F));
        paint.setFilterBitmap(sampling != 0);
        canvas.drawBitmap(bitmap, source, rect, paint);
    }

    /**
     * Cancels scheduled frames and retires the original native UiWindow on the main thread.
     */
    void releaseWindow() {
        endExternalDrag(false);
        if (backdropLayer != null) backdropLayer.deactivate();
        backdropBootstrap = null;
        backdropRenderer = null;
        backdropFallback = null;
        filePicker.cancelActive();
        activityResults.close();
        removeCallbacks(frameCallback);
        frameScheduled = false;
        if (nativeHandle != 0L) {
            nativeDestroy(nativeHandle);
            nativeHandle = 0L;
        }
        paragraphCache.clear();
        customFontCache.evictAll();
        fontCache.evictAll();
    }

    private void handleNativeApplicationActivation(HuxerUIApplicationActivation activation) {
        if (application != null) application.dispatchActivation(activation);
    }

    private static native long nativeCreate(HuxerUIView view, int lifecycleState, float friction,
            float minimumFlingVelocity, float maximumFlingVelocity);
    /**
     * Publishes native attachment activity without changing the application's aggregate lifecycle.
     * @param handle Original native UiWindow handle.
     * @param lifecycleState WindowLifecycleState wire value: active (0), inactive (1), or background (2).
     */
    private static native void nativeUpdateWindowLifecycleState(long handle, int lifecycleState);

    private static native void nativeDestroy(long handle);
    private static native byte[] nativeFontBytes(long identity);

    private static native boolean nativeResize(
            long handle, float width, float height, float safeLeft, float safeTop, float safeRight, float safeBottom,
            float resizeImeInset, float keyboardOverlap, float overlaySafeBottom);

    private static native void nativeUpdateResourceConfiguration(long handle, byte[] languageTag, float displayScale);
    private static native void nativeUpdateSystemTheme(long handle, boolean dark);

    private static native byte[] nativeCommitFrame(long handle);

    private static native boolean nativePerformSemanticAction(long handle, int nodeId, int actionKind, byte[] text,
            long argument0, long argument1, double number, float x, float y, long customId);

    private static native void nativeBeginDraw(long handle);

    private static native void nativeDrawBase(long handle, Canvas canvas);

    private static native void nativeDrawSlice(long handle, Canvas canvas, long firstCommand, long commandCount);

    private static native boolean nativeCompleteBackdropCapture(
            long handle, long revision, int generation, int texture, float[] transform);

    private static native void nativeSetTextureLayerSurface(
            long handle, long identity, Surface surface, int pixelWidth, int pixelHeight);

    private static native void nativeClearTextureLayerSurface(long handle, long identity);

    private static native void nativeEndDraw(long handle);


    private static native long nativeHitTestPlatformView(long handle, float x, float y);

    private static native void nativeSynchronizePlatformViewFocus(long handle, long identity, boolean focusVisible);

    private static native boolean nativeMoveFocusFromPlatformView(long handle, long identity, boolean reverse);

    private static native boolean nativeLocalDrag(long handle, long id, int action, float x, float y, boolean copied);

    private static native boolean nativeExternalDrag(long handle, long session, int phase, float x, float y,
            String[] contentTypes, HuxerUIExternalDrop.Incoming incoming);

    private static native void nativePointer(long handle, int type, int deviceKind, long pointerId, float x, float y,
            int changedButton, int pressedButtons, boolean shift, boolean control, boolean alt, boolean meta);

    private static native boolean nativeScroll(long handle, int action, float x, float y, float deltaX, float deltaY,
            float velocityX, float velocityY, boolean shift, boolean control, boolean alt, boolean meta);

    private static native boolean nativeKey(long handle, boolean down, int keyCode, byte[] text, boolean shift,
            boolean control, boolean alt, boolean meta, boolean repeat);

    private static native boolean nativeHandleBack(long handle, int phase, float progress);
}

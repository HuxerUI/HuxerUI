package org.huxerui;

import android.app.Activity;
import android.app.Application;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.content.ComponentCallbacks2;
import android.content.ContentProvider;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.res.AssetFileDescriptor;
import android.content.res.Configuration;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Debug;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.util.Log;
import android.webkit.MimeTypeMap;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileDescriptor;
import java.io.FileNotFoundException;
import java.io.FileWriter;
import java.io.IOException;
import java.io.InputStream;
import java.lang.ref.WeakReference;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.IdentityHashMap;
import java.util.LinkedHashMap;
import java.util.Locale;
import java.util.Map;
import java.util.UUID;
import java.util.WeakHashMap;

/**
 * Owns one native Runtime independently of attached HuxerUI Views.
 * <p>All host operations run on the Android main thread unless explicitly stated otherwise. The existing Android
 * Application remains the process owner; this object registers lifecycle callbacks and holds its application Context.
 * A background host can initialize services without creating a View. Native permission presentation requires either
 * an attached source View or an explicitly installed launcher whose Activity is resumed.
 * <p>Foreground Activity setup, with a host-provided PermissionLauncher:
 * <pre>{@code
 * HuxerUIApplication application = HuxerUIApplication.initialize(this, getIntent(), launcher);
 * // Forward later onNewIntent calls to application.dispatchIntent(intent).
 * // Forward onRequestPermissionsResult to application.dispatchPermissionResult(...).
 * }</pre>
 */
public final class HuxerUIApplication implements Application.ActivityLifecycleCallbacks, ComponentCallbacks2 {
    /**
     * Activity-owned presentation operations used by permissions and notification authorization on the main thread.
     * Implementations forward Android permission results to dispatchPermissionResult. Removal invalidates pending
     * requests associated with this exact launcher; they are not transferred to a replacement Activity.
     */
    public interface PermissionLauncher {
        /**
         * Presents one Android permission request through the owning Activity.
         * @param permission Android manifest permission name selected by the framework.
         * @param requestCode Framework correlation code to preserve when forwarding the permission result.
         */
        void request(String permission, int requestCode);
        /**
         * Requests the Android permissions needed for one HuxerUI capability through the owning Activity.
         * @param permissions Android permission names required by the selected capability.
         * @param requestCode Framework correlation code to preserve in the result.
         * @throws UnsupportedOperationException If this launcher does not support the supplied permission group.
         */
        default void request(String[] permissions, int requestCode) {
            if (permissions.length != 1) {
                throw new UnsupportedOperationException("HuxerUI permission launcher requires a single permission");
            }
            request(permissions[0], requestCode);
        }
        /**
         * Opens Settings for this application's permissions through the owning Activity.
         * @return Whether the settings activity was successfully requested.
         */
        boolean openSettings();
        /**
         * Opens the requested permission settings page through the owning Activity.
         * @param intent Public Android settings intent selected by the framework.
         * @return Whether opening the page was requested successfully. The default implementation returns false.
         */
        default boolean openSettings(Intent intent) { return false; }
    }

    private static HuxerUIApplication active;
    private final Context context;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Map<Activity, Integer> activities = new IdentityHashMap<>();
    private final Map<HuxerUIView, Boolean> views = new WeakHashMap<>();
    private final HuxerUIPermission permission;
    private final HuxerUILocalNotification localNotification;
    private HuxerUISystemTasks systemTasks;
    private WeakReference<Activity> presentationOwner = new WeakReference<>(null);
    private PermissionLauncher permissionLauncher;
    private long presentationIdentity = 1;
    private long nativeHandle;

    private HuxerUIApplication(Context context) {
        this.context = context.getApplicationContext();
        permission = new HuxerUIPermission(this.context);
        localNotification = new HuxerUILocalNotification(this.context);
    }

    /**
     * Ensures application services exist for a background host without creating a UI or launch activation.
     * @param context Android Context whose application Context is the process Application.
     * @return The existing Runtime host, or a newly initialized background host.
     * @throws IllegalStateException If called off the main thread.
     */
    public static HuxerUIApplication initialize(Context context) {
        return initialize(context, null, false);
    }

    /**
     * Ensures a foreground Runtime exists; only a newly created Runtime consumes the startup Intent.
     * @param context Android Context whose application Context is the process Application.
     * @param intent Initial Intent, or null; unsupported input becomes a normal foreground launch.
     * @return The current application host without replaying activation when it already exists.
     * @throws IllegalStateException If called off the main thread.
     */
    public static HuxerUIApplication initialize(Context context, Intent intent) {
        return initialize(context, HuxerUIApplicationActivation.fromIntent(context, intent), true);
    }

    /**
     * Ensures a foreground Runtime and optionally installs presentation independent of a HuxerUIView.
     * @param activity Activity owning the native permission launcher.
     * @param intent Startup Intent consumed only by a newly created Runtime; use dispatchIntent for later Intents.
     * @param launcher Activity presentation operations, or null to leave an existing endpoint unchanged.
     * @return The active application host.
     * @throws IllegalStateException If called off the main thread.
     */
    public static HuxerUIApplication initialize(Activity activity, Intent intent, PermissionLauncher launcher) {
        return initialize(activity, HuxerUIApplicationActivation.fromIntent(activity, intent), true, launcher);
    }

    /**
     * Initializes from a predecoded activation without installing an application permission launcher.
     * @param context Context providing the process Application.
     * @param activation Startup payload, or null; consumed only by a new foreground Runtime.
     * @param foreground Whether startup should deliver activation rather than begin as a background host.
     * @return The existing or newly created host, accessed on the main thread.
     */
    static HuxerUIApplication initialize(Context context, HuxerUIApplicationActivation activation, boolean foreground) {
        return initialize(context, activation, foreground, null);
    }

    /**
     * Creates the native lifetime after Java callbacks and any explicit presentation endpoint are ready.
     * @param context Context providing the process Application; must be an Activity when launcher is non-null.
     * @param activation Decoded startup payload, or null for the default foreground launch.
     * @param foreground Whether to deliver startup activation; false creates services without activation.
     * @param launcher Optional Activity presentation endpoint, also applied to an already active host.
     * @return The single active application host.
     */
    private static HuxerUIApplication initialize(Context context, HuxerUIApplicationActivation activation,
                                                 boolean foreground, PermissionLauncher launcher) {
        requireMainThread();
        if (active != null) {
            if (launcher != null) active.setPermissionLauncher((Activity) context, launcher);
            return active;
        }
        HuxerUIApplication application = new HuxerUIApplication(context);
        if (context instanceof Activity) application.activities.put((Activity) context, foreground ? 1 : 2);
        if (launcher != null) {
            application.presentationOwner = new WeakReference<>((Activity) context);
            application.permissionLauncher = launcher;
        }
        active = application;
        try {
            Application owner = (Application) application.context;
            owner.registerActivityLifecycleCallbacks(application);
            owner.registerComponentCallbacks(application);
            application.nativeHandle = nativeInitialize(application, foreground, application.lifecycleState(),
                    activation == null ? 0 : activation.kind, activation == null ? null : activation.value,
                    activation == null ? null : activation.name, activation == null ? -1L : activation.size,
                    activation == null ? null : activation.contentType, activation != null && activation.writable,
                    activation == null ? null : activation.data);
            if (application.nativeHandle != 0L) application.confirmDevelopmentRevision();
            return application;
        } catch (RuntimeException | Error exception) {
            application.onRuntimeStopped();
            throw exception;
        }
    }

    /**
     * Requests Runtime shutdown on the main thread; calls after retirement have no effect.
     * Native retirement releases attached windows, removes process callbacks and the active host, and finishes
     * tracked HuxerUIActivity instances.
     */
    public void requestShutdown() {
        requireMainThread();
        if (nativeHandle != 0L) nativeRequestShutdown(nativeHandle);
    }

    /**
     * Replaces the application presentation endpoint on the main thread without requiring a HuxerUIView.
     * @param owner Activity kept weakly and required to be resumed before presentation; null removes the owner.
     * @param launcher Native operations for owner; pass null together with a null owner to remove the endpoint.
     * Pending requests belonging to a replaced launcher are invalidated, and the presentation generation advances.
     */
    public void setPermissionLauncher(Activity owner, PermissionLauncher launcher) {
        requireMainThread();
        if (presentationOwner.get() == owner && permissionLauncher == launcher) return;
        retireLauncher(permissionLauncher);
        ++presentationIdentity;
        presentationOwner = new WeakReference<>(owner);
        permissionLauncher = launcher;
    }

    /**
     * Resolves the original presentation source on the main thread.
     * @param source Original HuxerUIView, or null to request the explicitly installed application endpoint.
     * @return A usable launcher, or null when that source is unavailable; a View source never falls back to another
     * host.
     */
    PermissionLauncher presentationLauncher(HuxerUIView source) {
        if (source != null) return source.isAttachedToWindow() && source.getWindowVisibility() == android.view.View.VISIBLE
                ? source.permissionLauncher() : null;
        Activity owner = presentationOwner.get();
        Integer state = activities.get(owner);
        return owner != null && !owner.isFinishing() && state != null && state == 0 ? permissionLauncher : null;
    }

    /**
     * Identifies the selected endpoint generation for stale-completion checks.
     * @param source Original View, or null for the application endpoint.
     * @return A generation meaningful only for the selected source.
     */
    private long presentationIdentity(HuxerUIView source) {
        return source == null ? presentationIdentity : source.presentationIdentity();
    }

    /**
     * Invalidates pending permission and notification requests tied to an endpoint being removed.
     * @param launcher Exact former endpoint, or null for no work; called on the main thread.
     */
    void retireLauncher(PermissionLauncher launcher) {
        if (launcher == null) return;
        permission.launcherRemoved(launcher);
    }

    /**
     * Routes an Activity permission completion to the operation that issued it, on the main thread.
     * @param requestCode Android correlation code supplied by PermissionLauncher.request.
     * @param permissions Permission names from onRequestPermissionsResult.
     * @param grantResults Corresponding Android grant results, including an empty cancellation result.
     * @return Whether HuxerUI recognized and consumed this request code.
     */
    public boolean dispatchPermissionResult(int requestCode, String[] permissions, int[] grantResults) {
        requireMainThread();
        return permission.dispatchResult(requestCode, permissions, grantResults);
    }

    /**
     * Delivers a supported new Intent on the main thread; it does not deduplicate repeated calls.
     * @param intent New activation Intent, or null; never replay an Activity recreation Intent through this method.
     * @return Whether a supported activation was delivered to a live Runtime.
     */
    public boolean dispatchIntent(Intent intent) {
        requireMainThread();
        HuxerUIApplicationActivation activation = HuxerUIApplicationActivation.fromIntent(context, intent);
        if (activation == null || nativeHandle == 0L) return false;
        dispatchActivation(activation);
        return true;
    }

    /**
     * Passes a decoded activation to the native Runtime on the main thread.
     * @param activation Non-null payload whose JNI values are consumed synchronously; ignored after retirement.
     */
    void dispatchActivation(HuxerUIApplicationActivation activation) {
        if (nativeHandle == 0L) return;
        nativeHandleActivation(nativeHandle, activation.kind, activation.value, activation.name,
                activation.size, activation.contentType, activation.writable, activation.data);
    }

    /**
     * Tracks a View weakly so Runtime shutdown can release its native window.
     * @param view Attached View, accessed on the main thread.
     */
    void attach(HuxerUIView view) { views.put(view, Boolean.TRUE); }
    /**
     * Removes a View from application shutdown tracking on the main thread.
     * @param view Original View whose attachment is ending.
     */
    void detach(HuxerUIView view) { views.remove(view); }
    /**
     * Returns the application Context without retaining an Activity.
     * @return The process Application Context owned by this host.
     */
    Context getContext() { return context; }
    /**
     * Looks up the active host on the main thread without creating a Runtime.
     * @return The current host, or null before initialization and after retirement.
     */
    static HuxerUIApplication current() { return active; }

    HuxerUISystemTasks systemTasks() {
        requireMainThread();
        if (systemTasks == null) systemTasks = new HuxerUISystemTasks(this, context);
        return systemTasks;
    }

    boolean isForegroundForSystemTasks() { return lifecycleState() == 0; }

    boolean dispatchSystemTaskEvent(PlatformPayload event) {
        requireMainThread();
        return nativeHandle != 0L && nativeSystemTaskEvent(nativeHandle, event);
    }

    /**
     * Posts a native queue drain to the main Handler from any calling thread.
     * The posted callback rechecks the native handle and becomes inert after Runtime retirement.
     */
    private void schedulePlatformTasks() {
        handler.post(() -> { if (nativeHandle != 0L) nativeDrainTasks(nativeHandle); });
    }

    /**
     * Releases tracked windows, invalidates presentation, unregisters lifecycle callbacks, and finishes tracked
     * HuxerUIActivity hosts on the main thread when a live Runtime stops.
     * Called by native retirement or failed initialization; an old host cannot clear a replacement active host.
     */
    private void onRuntimeStopped() {
        ArrayList<Activity> trackedActivities = nativeHandle != 0L ? new ArrayList<>(activities.keySet()) : null;
        for (HuxerUIView view : new ArrayList<>(views.keySet())) view.releaseWindow();
        views.clear();
        nativeHandle = 0L;
        retireLauncher(permissionLauncher);
        permissionLauncher = null;
        ((Application) context).unregisterActivityLifecycleCallbacks(this);
        ((Application) context).unregisterComponentCallbacks(this);
        activities.clear();
        if (active == this) active = null;
        if (trackedActivities != null) {
            for (Activity activity : trackedActivities) {
                if (activity instanceof HuxerUIActivity && !activity.isFinishing()) {
                    activity.finish();
                }
            }
        }
    }

    /**
     * Aggregates tracked Activity state independently of HuxerUIView attachments.
     * @return Native lifecycle value: active (0), inactive (1), or background (2); no Activities means background.
     */
    private int lifecycleState() {
        int result = 2;
        for (int state : activities.values()) result = Math.min(result, state);
        return result;
    }

    /**
     * Records an Activity state and publishes the resulting aggregate to a live Runtime.
     * @param activity Activity reported by Application.ActivityLifecycleCallbacks on the main thread.
     * @param state Native lifecycle value: active (0), inactive (1), or background (2).
     */
    private void update(Activity activity, int state) {
        activities.put(activity, state);
        if (nativeHandle != 0L) nativeUpdateLifecycleState(nativeHandle, lifecycleState());
    }

    /**
     * {@inheritDoc}
     * Tracks the newly created Activity as inactive.
     * @param activity Activity reported on the main thread.
     * @param state Android saved-instance data; not retained by this host.
     */
    @Override public void onActivityCreated(Activity activity, Bundle state) { update(activity, 1); }

    /**
     * {@inheritDoc}
     * Tracks a visible Activity as inactive until resumed.
     * @param activity Activity reported on the main thread.
     */
    @Override public void onActivityStarted(Activity activity) { update(activity, 1); }

    /**
     * {@inheritDoc}
     * Tracks the Activity as active and makes its launcher eligible for presentation.
     * @param activity Activity reported on the main thread.
     */
    @Override public void onActivityResumed(Activity activity) { update(activity, 0); }

    /**
     * {@inheritDoc}
     * Tracks the Activity as inactive, making its application launcher unavailable.
     * @param activity Activity reported on the main thread.
     */
    @Override public void onActivityPaused(Activity activity) { update(activity, 1); }

    /**
     * {@inheritDoc}
     * Tracks the stopped Activity as background.
     * @param activity Activity reported on the main thread.
     */
    @Override public void onActivityStopped(Activity activity) { update(activity, 2); }

    /**
     * {@inheritDoc}
     * Keeps Runtime ownership independent of Activity saved-instance state.
     * @param activity Activity reported on the main thread.
     * @param state Android saved-instance data; not retained by this host.
     */
    @Override public void onActivitySaveInstanceState(Activity activity, Bundle state) {}

    /**
     * {@inheritDoc}
     * Removes the Activity and retires its explicit permission endpoint if selected.
     * @param activity Activity reported on the main thread.
     */
    @Override public void onActivityDestroyed(Activity activity) {
        if (presentationOwner.get() == activity) setPermissionLauncher(null, null);
        activities.remove(activity);
        if (nativeHandle != 0L) nativeUpdateLifecycleState(nativeHandle, lifecycleState());
    }

    /**
     * {@inheritDoc}
     * Refreshes application resources from the process Context on the main thread.
     * @param configuration New Android configuration; native resources reread the current Context.
     */
    @Override public void onConfigurationChanged(Configuration configuration) {
        if (nativeHandle != 0L) nativeUpdateResources(nativeHandle);
    }

    /**
     * {@inheritDoc}
     * No additional application-wide cache is owned by this Java host.
     */
    @Override public void onLowMemory() {}

    /**
     * {@inheritDoc}
     * @param level Android memory-pressure level; no additional host cache needs trimming.
     */
    @Override public void onTrimMemory(int level) {}

    /**
     * Checks the Java host's application-thread invariant.
     * @throws IllegalStateException If the caller is not on the Android main Looper.
     */
    private static void requireMainThread() {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            throw new IllegalStateException("HuxerUI application operations require the main thread");
        }
    }

    /**
     * Reads the first clipboard item through the application Context for the native clipboard bridge.
     * @return UTF-8 text, or null when no item can be read as text.
     */
    private byte[] readClipboardText() {
        ClipboardManager clipboard = (ClipboardManager) context.getSystemService(Context.CLIPBOARD_SERVICE);
        if (clipboard == null) return null;
        try {
            ClipData clip = clipboard.getPrimaryClip();
            if (clip == null || clip.getItemCount() == 0) return null;
            CharSequence text = clip.getItemAt(0).getText();
            return text == null ? null : text.toString().getBytes(StandardCharsets.UTF_8);
        } catch (RuntimeException ignored) {
            return null;
        }
    }

    /**
     * Publishes plain text for the native clipboard bridge on the main thread.
     * @param utf8 Non-null UTF-8 text bytes.
     * @return Whether an Android clipboard service was available to receive the text.
     */
    private boolean writeClipboardText(byte[] utf8) {
        return publishClipboard(ClipData.newPlainText("HuxerUI", new String(utf8, StandardCharsets.UTF_8)),
                Collections.emptyMap());
    }

    private boolean writeClipboardItem(byte[] utf8, byte[] html, String[] types, byte[][] bytes) {
        Map<Uri, ClipboardProvider.Entry> entries = new HashMap<>();
        ClipData clip = transferClip(context, utf8, html, types, bytes, entries);
        return clip != null && publishClipboard(clip, entries);
    }

    static ClipData dragClip(Context context, byte[] text, byte[] html, String[] types, byte[][] bytes) {
        return transferClip(context, text, html, types, bytes, ClipboardProvider.dragged);
    }

    static void releaseDragClip(Uri uri) {
        ClipboardProvider.dragged.remove(uri);
    }

    private static ClipData transferClip(Context context, byte[] utf8, byte[] html, String[] types, byte[][] bytes,
            Map<Uri, ClipboardProvider.Entry> entries) {
        String text = utf8 == null ? null : new String(utf8, StandardCharsets.UTF_8);
        String markup = html == null ? null : new String(html, StandardCharsets.UTF_8);
        // ClipData.Item requires a text value when it carries HTML.
        if (markup != null && text == null) return null;
        ArrayList<String> formats = new ArrayList<>();
        if (text != null) formats.add(ClipDescription.MIMETYPE_TEXT_PLAIN);
        if (markup != null) formats.add(ClipDescription.MIMETYPE_TEXT_HTML);
        Map<String, byte[]> streams = new LinkedHashMap<>();
        for (int index = 0; index < types.length; ++index) {
            streams.put(types[index], bytes[index]);
            formats.add(types[index]);
        }
        // A ClipData.Item has one URI slot. Keep the link as a typed stream when an image needs the slot.
        Uri uri = null;
        if (streams.size() == 1 && streams.containsKey(ClipDescription.MIMETYPE_TEXT_URILIST)) {
            uri = Uri.parse(new String(streams.get(ClipDescription.MIMETYPE_TEXT_URILIST), StandardCharsets.UTF_8));
        } else if (!streams.isEmpty()) {
            uri = new Uri.Builder().scheme(ContentResolver.SCHEME_CONTENT)
                    .authority(context.getPackageName() + ".huxerui.clipboard")
                    .appendPath(UUID.randomUUID().toString()).build();
            entries.put(uri, new ClipboardProvider.Entry(streams));
        }
        return new ClipData("HuxerUI", formats.toArray(new String[0]), new ClipData.Item(text, markup, null, uri));
    }

    private boolean writeClipboardFiles(String[] paths, String[] uris) {
        Map<Uri, ClipboardProvider.Entry> entries = new HashMap<>();
        ClipData clip = null;
        boolean published = false;
        try {
            for (int index = 0; index < paths.length; ++index) {
                Uri uri;
                if (paths[index] != null) {
                    uri = newClipboardUri();
                    entries.put(uri, new ClipboardProvider.Entry(new File(paths[index])));
                } else {
                    uri = Uri.parse(uris[index]);
                    if (!ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) return false;
                    if (clipboardAuthority().equals(uri.getAuthority())) {
                        ClipboardProvider.Entry entry = ClipboardProvider.entries.get(uri);
                        if (entry == null) return false;
                        entries.put(uri, entry);
                    }
                }
                if (clip == null) {
                    clip = ClipData.newRawUri("HuxerUI", uri);
                } else {
                    clip.addItem(new ClipData.Item(uri));
                }
            }
            published = clip != null && publishClipboard(clip, entries);
            return published;
        } catch (ErrnoException | IOException | RuntimeException ignored) {
            return false;
        } finally {
            if (!published) ClipboardProvider.closeUnused(entries, ClipboardProvider.entries);
        }
    }

    private String clipboardAuthority() {
        return context.getPackageName() + ".huxerui.clipboard";
    }

    private Uri newClipboardUri() {
        return new Uri.Builder().scheme(ContentResolver.SCHEME_CONTENT).authority(clipboardAuthority())
                .appendPath(UUID.randomUUID().toString()).build();
    }

    private boolean publishClipboard(ClipData clip, Map<Uri, ClipboardProvider.Entry> entries) {
        ClipboardManager clipboard = (ClipboardManager) context.getSystemService(Context.CLIPBOARD_SERVICE);
        if (clipboard == null) return false;
        Map<Uri, ClipboardProvider.Entry> previous = ClipboardProvider.entries;
        if (!entries.isEmpty()) {
            // System queries can arrive before setPrimaryClip returns. Keep both sets readable until it accepts.
            Map<Uri, ClipboardProvider.Entry> pending = new HashMap<>(previous);
            pending.putAll(entries);
            ClipboardProvider.entries = pending;
        }
        try {
            clipboard.setPrimaryClip(clip);
        } catch (RuntimeException ignored) {
            ClipboardProvider.entries = previous;
            return false;
        }
        ClipboardProvider.entries = entries;
        ClipboardProvider.closeUnused(previous, entries);
        return true;
    }

    private boolean mayHaveClipboardText() {
        ClipboardManager clipboard = (ClipboardManager) context.getSystemService(Context.CLIPBOARD_SERVICE);
        if (clipboard == null) return false;
        try {
            ClipDescription description = clipboard.getPrimaryClipDescription();
            return description != null && description.hasMimeType(ClipDescription.MIMETYPE_TEXT_PLAIN);
        } catch (SecurityException ignored) {
            return false;
        }
    }

    private static final int CLIPBOARD_MISSING = 1;
    private static final int CLIPBOARD_UNSUPPORTED = 2;
    private static final int CLIPBOARD_DENIED = 3;
    private static final int CLIPBOARD_TOO_LARGE = 4;
    private static final int CLIPBOARD_IO = 5;

    private ClipData captureClipboard() {
        ClipboardManager clipboard = (ClipboardManager) context.getSystemService(Context.CLIPBOARD_SERVICE);
        if (clipboard == null) throw new UnsupportedOperationException();
        ClipData clip = clipboard.getPrimaryClip();
        if (clip == null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            for (Activity activity : activities.keySet()) {
                if (activity.hasWindowFocus()) return null;
            }
            throw new SecurityException();
        }
        return clip;
    }

    private TransferItemRead captureClipboardItem(String[] types, int textLimit, int imageLimit, int customLimit) {
        TransferItemRead read =
                new TransferItemRead(context.getContentResolver(), types, textLimit, imageLimit, customLimit);
        try {
            read.clip = captureClipboard();
        } catch (UnsupportedOperationException ignored) {
            read.status = CLIPBOARD_UNSUPPORTED;
        } catch (SecurityException ignored) {
            read.status = CLIPBOARD_DENIED;
        } catch (RuntimeException ignored) {
            read.status = CLIPBOARD_IO;
        }
        return read;
    }

    private ClipboardFilesRead captureClipboardFiles(int fileLimit) {
        ClipboardFilesRead read = new ClipboardFilesRead(context.getContentResolver(), fileLimit);
        try {
            read.clip = captureClipboard();
        } catch (UnsupportedOperationException ignored) {
            read.status = CLIPBOARD_UNSUPPORTED;
        } catch (SecurityException ignored) {
            read.status = CLIPBOARD_DENIED;
        } catch (RuntimeException ignored) {
            read.status = CLIPBOARD_IO;
        }
        return read;
    }

    /** Loads only requested representations from the captured clip and one of its items. */
    static final class TransferItemRead {
        private ClipData.Item dropped;

        void captureDrop(ClipData data, int index) {
            clip = data;
            dropped = data.getItemAt(index);
        }

        private final ContentResolver resolver;
        private final String[] types;
        private final int textLimit;
        private final int imageLimit;
        private int customLimit;
        private ClipData clip;
        private int status;
        private byte[][] bytes;

        TransferItemRead(ContentResolver resolver, String[] types, int textLimit, int imageLimit, int customLimit) {
            this.resolver = resolver;
            this.types = types;
            this.textLimit = textLimit;
            this.imageLimit = imageLimit;
            this.customLimit = customLimit;
        }

        private void load() {
            if (status != 0) return;
            if (clip == null) {
                status = CLIPBOARD_MISSING;
                return;
            }
            ClipDescription description = clip.getDescription();
            boolean files = dropped == null && description.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST) &&
                    !description.hasMimeType("image/*") && description.getMimeTypeCount() == 1;
            try {
                if (dropped != null) {
                    if (!loadItem(dropped, description, false)) status = CLIPBOARD_MISSING;
                    return;
                }
                for (int index = 0; index < clip.getItemCount(); ++index) {
                    if (loadItem(clip.getItemAt(index), description, files)) return;
                }
            } catch (SecurityException ignored) {
                status = CLIPBOARD_DENIED;
                return;
            } catch (RuntimeException ignored) {
                status = CLIPBOARD_IO;
                return;
            }
            status = CLIPBOARD_MISSING;
        }

        private boolean loadItem(ClipData.Item item, ClipDescription description, boolean files) {
            Uri uri = item.getUri();
            boolean contentUri = !files && uri != null && ContentResolver.SCHEME_CONTENT.equals(uri.getScheme());
            boolean queriedStreams = false;
            String[] streams = null;
            String primaryType = null;
            int streamError = 0;
            boolean selected = false;
            bytes = new byte[types.length][];
            for (int index = 0; index < types.length; ++index) {
                String type = types[index];
                boolean plain = ClipDescription.MIMETYPE_TEXT_PLAIN.equals(type);
                boolean html = ClipDescription.MIMETYPE_TEXT_HTML.equals(type);
                boolean image = "image/png".equals(type) || "image/jpeg".equals(type);
                CharSequence text = plain ? item.getText() : html ? item.getHtmlText() : null;
                boolean link = ClipDescription.MIMETYPE_TEXT_URILIST.equals(type);
                if (link && uri != null && !ContentResolver.SCHEME_CONTENT.equalsIgnoreCase(uri.getScheme()) &&
                        !ContentResolver.SCHEME_FILE.equalsIgnoreCase(uri.getScheme())) text = uri.toString();
                boolean advertisedStream = !plain && !html && contentUri &&
                        description.hasMimeType(image ? "image/*" : type);
                if (advertisedStream && !queriedStreams) {
                    queriedStreams = true;
                    try {
                        streams = resolver.getStreamTypes(uri, "*/*");
                        primaryType = resolver.getType(uri);
                    } catch (SecurityException ignored) {
                        streamError = CLIPBOARD_DENIED;
                    } catch (RuntimeException ignored) {
                        streamError = CLIPBOARD_IO;
                    }
                }
                boolean typedStream = advertisedStream && streams != null && Arrays.asList(streams).contains(type);
                boolean directStream = advertisedStream && type.equals(primaryType);
                boolean unsupportedImage = image && advertisedStream &&
                        primaryType != null && primaryType.startsWith("image/") &&
                        !"image/png".equals(primaryType) && !"image/jpeg".equals(primaryType);
                boolean inaccessibleStream = advertisedStream && streamError != 0;
                if (text == null && !typedStream && !directStream && !unsupportedImage && !inaccessibleStream) continue;
                selected = true;
                int limit = plain || html || link ? textLimit : image ? imageLimit : customLimit;
                try {
                    if (text != null) {
                        if (text.length() > limit) {
                            recordError(CLIPBOARD_TOO_LARGE);
                            continue;
                        }
                        byte[] value = text.toString().getBytes(StandardCharsets.UTF_8);
                        if (value.length > limit) recordError(CLIPBOARD_TOO_LARGE);
                        else bytes[index] = value;
                    } else if (typedStream) {
                        try (AssetFileDescriptor stream = resolver.openTypedAssetFileDescriptor(uri, type, null)) {
                            bytes[index] = readStream(stream == null ? null : stream.createInputStream(), limit);
                        }
                    } else if (directStream) {
                        bytes[index] = readStream(resolver.openInputStream(uri), limit);
                    } else {
                        recordError(inaccessibleStream ? streamError : CLIPBOARD_UNSUPPORTED);
                    }
                    if (!plain && !html && !image && bytes[index] != null) customLimit -= bytes[index].length;
                } catch (SecurityException ignored) {
                    recordError(CLIPBOARD_DENIED);
                } catch (IOException | RuntimeException ignored) {
                    recordError(CLIPBOARD_IO);
                }
            }
            return selected;
        }

        private byte[] readStream(InputStream input, int limit) throws IOException {
            if (input == null) {
                recordError(CLIPBOARD_IO);
                return null;
            }
            try (InputStream source = input) {
                ByteArrayOutputStream output = new ByteArrayOutputStream();
                byte[] buffer = new byte[16 * 1024];
                for (int count; (count = source.read(buffer)) != -1;) {
                    if (count > limit - output.size()) {
                        recordError(CLIPBOARD_TOO_LARGE);
                        return null;
                    }
                    output.write(buffer, 0, count);
                }
                return output.toByteArray();
            }
        }

        private void recordError(int code) {
            if (status == 0) status = code;
        }
    }

    /** Retains access to the complete file list captured on the application thread. */
    private static final class ClipboardFilesRead {
        private final ContentResolver resolver;
        private final int fileLimit;
        private ClipData clip;
        private int status;
        private HuxerUIFileReference.Metadata[] files;

        ClipboardFilesRead(ContentResolver resolver, int fileLimit) {
            this.resolver = resolver;
            this.fileLimit = fileLimit;
        }

        private void load() {
            if (status != 0) return;
            if (clip == null || clip.getItemCount() == 0) {
                status = CLIPBOARD_MISSING;
                return;
            }
            try {
                ClipDescription description = clip.getDescription();
                boolean uriList = description.hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST);
                ClipData.Item first = clip.getItemAt(0);
                Uri uri = first.getUri();
                if (!uriList && (uri == null || first.getText() != null || description.hasMimeType("image/*") ||
                        (uri.getAuthority() != null && uri.getAuthority().endsWith(".huxerui.clipboard")))) {
                    status = CLIPBOARD_MISSING;
                } else {
                    readFiles();
                }
            } catch (SecurityException ignored) {
                status = CLIPBOARD_DENIED;
            } catch (FileNotFoundException ignored) {
                status = CLIPBOARD_MISSING;
            } catch (ErrnoException | IOException | RuntimeException ignored) {
                status = CLIPBOARD_IO;
            }
        }

        private void readFiles() throws IOException, ErrnoException {
            int count = clip.getItemCount();
            if (count > fileLimit) {
                status = CLIPBOARD_TOO_LARGE;
                return;
            }
            files = new HuxerUIFileReference.Metadata[count];
            for (int index = 0; index < count; ++index) {
                Uri uri = clip.getItemAt(index).getUri();
                if (uri == null || !ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) {
                    status = CLIPBOARD_UNSUPPORTED;
                    return;
                }
                HuxerUIFileReference.Metadata metadata = HuxerUIFileReference.describe(resolver, uri, 0);
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(metadata.contentType)) {
                    status = CLIPBOARD_UNSUPPORTED;
                    return;
                }
                try (ParcelFileDescriptor file = resolver.openFileDescriptor(uri, "r")) {
                    if (file == null) {
                        status = CLIPBOARD_IO;
                        return;
                    }
                    if (OsConstants.S_ISDIR(Os.fstat(file.getFileDescriptor()).st_mode)) {
                        status = CLIPBOARD_UNSUPPORTED;
                        return;
                    }
                }
                files[index] = metadata;
            }
        }
    }

    /** Drag grants outlive the source view and must not be revoked by a clipboard update. */
    public static final class ClipboardProvider extends ContentProvider {
        private static final Map<Uri, Entry> dragged = new java.util.concurrent.ConcurrentHashMap<>();

        private static Entry lookup(Uri uri) {
            Entry drag = dragged.get(uri);
            return drag != null ? drag : entries.get(uri);
        }

        private static volatile Map<Uri, Entry> entries = Collections.emptyMap();

        private static final class Entry {
            private final String name;
            private final String type;
            private final long size;
            private final Map<String, byte[]> streams;
            private ParcelFileDescriptor file;
            private long promise;
            private int index;

            Entry(long promise, int index, String name, String mime) {
                this.promise = promise;
                this.index = index;
                this.name = name;
                type = mime.isEmpty() ? "application/octet-stream" : mime;
                streams = Collections.emptyMap();
                size = -1;
            }

            Entry(Map<String, byte[]> streams) {
                this.streams = Collections.unmodifiableMap(streams);
                type = streams.keySet().iterator().next();
                name = "image/png".equals(type) ? "image.png" : "image/jpeg".equals(type) ? "image.jpg" : "clipboard";
                size = streams.get(type).length;
            }

            Entry(File source) throws ErrnoException, IOException {
                name = source.getName();
                String extension = MimeTypeMap.getFileExtensionFromUrl(Uri.fromFile(source).toString());
                String mime = MimeTypeMap.getSingleton().getMimeTypeFromExtension(extension.toLowerCase(Locale.ROOT));
                type = mime == null ? "application/octet-stream" : mime;
                streams = Collections.emptyMap();
                FileDescriptor descriptor = Os.open(source.getPath(),
                        OsConstants.O_RDONLY | OsConstants.O_NONBLOCK | OsConstants.O_CLOEXEC, 0);
                try {
                    android.system.StructStat stat = Os.fstat(descriptor);
                    if (!OsConstants.S_ISREG(stat.st_mode)) {
                        throw new IOException("HuxerUI clipboard requires an ordinary file");
                    }
                    size = stat.st_size;
                    file = ParcelFileDescriptor.dup(descriptor);
                } finally {
                    Os.close(descriptor);
                }
            }

            ParcelFileDescriptor open() throws FileNotFoundException {
                if (promise != 0) {
                    // The application thread drives the export Task. Only Binder callers may wait for it.
                    if (Looper.myLooper() == Looper.getMainLooper()) throw new FileNotFoundException("UI thread");
                    int fd = HuxerUIExternalDrop.nativeOpenPromise(promise, index);
                    if (fd < 0) throw new FileNotFoundException("HuxerUI file export failed");
                    return ParcelFileDescriptor.adoptFd(fd);
                }
                return duplicate();
            }

            private synchronized ParcelFileDescriptor duplicate() throws FileNotFoundException {
                if (file == null) throw new FileNotFoundException("HuxerUI clipboard entry expired");
                // Each reader gets an independent file offset while the publication pins the original file.
                return ParcelFileDescriptor.open(new File("/proc/self/fd/" + file.getFd()),
                        ParcelFileDescriptor.MODE_READ_ONLY);
            }

            synchronized void close() {
                if (file != null) {
                    try { file.close(); } catch (IOException ignored) {}
                    file = null;
                }
            }
        }

        private static void closeUnused(Map<Uri, Entry> old, Map<Uri, Entry> keep) {
            for (Map.Entry<Uri, Entry> entry : old.entrySet()) {
                if (!keep.containsKey(entry.getKey())) entry.getValue().close();
            }
        }

        @Override public boolean onCreate() { return true; }

        @Override public String getType(Uri uri) {
            Entry entry = lookup(uri);
            return entry == null ? null : entry.type;
        }

        @Override public Cursor query(Uri uri, String[] projection, String selection, String[] arguments, String sort) {
            String[] columns = projection == null
                    ? new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE} : projection;
            MatrixCursor cursor = new MatrixCursor(columns, 1);
            Entry entry = lookup(uri);
            if (entry != null) {
                Object[] row = new Object[columns.length];
                for (int index = 0; index < columns.length; ++index) {
                    if (OpenableColumns.DISPLAY_NAME.equals(columns[index])) row[index] = entry.name;
                    if (OpenableColumns.SIZE.equals(columns[index])) row[index] = entry.size;
                }
                cursor.addRow(row);
            }
            return cursor;
        }

        @Override public String[] getStreamTypes(Uri uri, String mimeTypeFilter) {
            Entry entry = lookup(uri);
            if (entry == null || entry.streams.isEmpty()) return null;
            ArrayList<String> matches = new ArrayList<>();
            for (String type : entry.streams.keySet()) {
                if (ClipDescription.compareMimeTypes(type, mimeTypeFilter)) matches.add(type);
            }
            return matches.isEmpty() ? null : matches.toArray(new String[0]);
        }

        @Override public AssetFileDescriptor openTypedAssetFile(Uri uri, String mimeTypeFilter, Bundle options)
                throws FileNotFoundException {
            Entry entry = lookup(uri);
            if (entry != null && !entry.streams.isEmpty()) {
                for (Map.Entry<String, byte[]> stream : entry.streams.entrySet()) {
                    if (ClipDescription.compareMimeTypes(stream.getKey(), mimeTypeFilter)) {
                        return new AssetFileDescriptor(openBytes(uri, stream.getKey(), stream.getValue()), 0,
                                AssetFileDescriptor.UNKNOWN_LENGTH);
                    }
                }
                throw new FileNotFoundException("HuxerUI clipboard representation is unavailable");
            }
            return super.openTypedAssetFile(uri, mimeTypeFilter, options);
        }

        @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
            Entry entry = lookup(uri);
            if (entry == null || !"r".equals(mode)) {
                throw new FileNotFoundException("HuxerUI clipboard entry is unavailable");
            }
            if (entry.streams.isEmpty()) return entry.open();
            return openBytes(uri, entry.type, entry.streams.get(entry.type));
        }

        private ParcelFileDescriptor openBytes(Uri uri, String type, byte[] bytes) throws FileNotFoundException {
            return openPipeHelper(uri, type, null, bytes, (output, item, mime, options, data) -> {
                try (ParcelFileDescriptor.AutoCloseOutputStream stream =
                        new ParcelFileDescriptor.AutoCloseOutputStream(output)) {
                    stream.write(data);
                } catch (IOException ignored) {}
            });
        }

        @Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException(); }
        @Override public int delete(Uri uri, String selection, String[] arguments) {
            throw new UnsupportedOperationException();
        }
        @Override public int update(Uri uri, ContentValues values, String selection, String[] arguments) {
            throw new UnsupportedOperationException();
        }
    }

    /** Serves short-lived read-only content URIs for local files opened with external Android apps. */
    public static final class ExternalFileProvider extends ContentProvider {
        private static final int MAX_ENTRIES = 16;
        private static final LinkedHashMap<Uri, ClipboardProvider.Entry> entries = new LinkedHashMap<>();
        // Keep each live drag separate from the bounded history of ACTION_VIEW publications.
        private static final Map<Uri, ClipboardProvider.Entry> dragged = new HashMap<>();

        private static synchronized Uri publish(String authority, File source) throws ErrnoException, IOException {
            ClipboardProvider.Entry entry = new ClipboardProvider.Entry(source);
            Uri uri = new Uri.Builder()
                    .scheme(ContentResolver.SCHEME_CONTENT)
                    .authority(authority)
                    .appendPath(UUID.randomUUID().toString())
                    .appendPath(source.getName())
                    .build();
            entries.put(uri, entry);
            while (entries.size() > MAX_ENTRIES) {
                Map.Entry<Uri, ClipboardProvider.Entry> oldest = entries.entrySet().iterator().next();
                entries.remove(oldest.getKey());
                oldest.getValue().close();
            }
            return uri;
        }

        static synchronized Uri publishDrag(Context context, long id, int index, String path, String name, String type)
                throws ErrnoException, IOException {
            ClipboardProvider.Entry entry = path == null ? new ClipboardProvider.Entry(id, index, name, type)
                    : new ClipboardProvider.Entry(new File(path));
            Uri uri = new Uri.Builder().scheme(ContentResolver.SCHEME_CONTENT)
                    .authority(context.getPackageName() + ".huxerui.files")
                    .appendPath(UUID.randomUUID().toString()).appendPath(entry.name).build();
            dragged.put(uri, entry);
            return uri;
        }

        static synchronized void releaseDrag(Uri uri) {
            ClipboardProvider.Entry entry = dragged.remove(uri);
            if (entry != null) entry.close();
        }

        private static synchronized ClipboardProvider.Entry lookup(Uri uri) {
            return dragged.containsKey(uri) ? dragged.get(uri) : entries.get(uri);
        }

        @Override public boolean onCreate() { return true; }

        @Override public String getType(Uri uri) {
            ClipboardProvider.Entry entry = lookup(uri);
            return entry == null ? null : entry.type;
        }

        @Override public Cursor query(Uri uri, String[] projection, String selection, String[] arguments, String sort) {
            String[] columns = projection == null
                    ? new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE} : projection;
            MatrixCursor cursor = new MatrixCursor(columns, 1);
            ClipboardProvider.Entry entry = lookup(uri);
            if (entry != null) {
                Object[] row = new Object[columns.length];
                for (int index = 0; index < columns.length; ++index) {
                    if (OpenableColumns.DISPLAY_NAME.equals(columns[index])) row[index] = entry.name;
                    if (OpenableColumns.SIZE.equals(columns[index]) && entry.size >= 0) row[index] = entry.size;
                }
                cursor.addRow(row);
            }
            return cursor;
        }

        @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
            if (!"r".equals(mode)) throw new SecurityException("HuxerUI external file access is read-only");
            ClipboardProvider.Entry entry = lookup(uri);
            if (entry == null) throw new FileNotFoundException("HuxerUI external file entry expired");
            return entry.open();
        }

        @Override public Uri insert(Uri uri, ContentValues values) {
            throw new UnsupportedOperationException();
        }
        @Override public int delete(Uri uri, String selection, String[] arguments) {
            throw new UnsupportedOperationException();
        }
        @Override public int update(Uri uri, ContentValues values, String selection, String[] arguments) {
            throw new UnsupportedOperationException();
        }
    }

    private String developmentRevision() {
        if ((context.getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) == 0) {
            return null;
        }
        String revision = System.getProperty("org.huxerui.watch.revision");
        return revision != null && revision.matches("[0-9]+") ? revision : null;
    }

    /**
     * Reads the resource package selected by the debugging shell before startup.
     * @return A UTF-8 filesystem path, or null when the APK owns resources.
     */
    private byte[] developmentResourceRoot() {
        String revision = developmentRevision();
        if (revision == null) return null;
        File resources = new File(context.getFilesDir(), "huxerui-watch/" + revision + "/resources");
        return resources.getAbsolutePath().getBytes(StandardCharsets.UTF_8);
    }

    private void confirmDevelopmentRevision() {
        String revision = developmentRevision();
        if (revision == null) return;
        File marker = new File(context.getFilesDir(), "huxerui-watch/loaded");
        try (FileWriter loaded = new FileWriter(marker)) {
            loaded.write(revision);
        } catch (IOException exception) {
            Log.w("HuxerUI", "Could not report the loaded development revision", exception);
        }
    }

    /**
     * Resolves the preferred process locale, falling back to Locale.getDefault when necessary.
     * @return A UTF-8 BCP 47 language tag for native resource selection.
     */
    private byte[] resourceLocale() {
        Configuration configuration = context.getResources().getConfiguration();
        Locale locale = Build.VERSION.SDK_INT >= Build.VERSION_CODES.N && !configuration.getLocales().isEmpty()
                ? configuration.getLocales().get(0)
                : configuration.locale;
        if (locale == null) {
            locale = Locale.getDefault();
        }
        return locale.toLanguageTag().getBytes(StandardCharsets.UTF_8);
    }

    /**
     * Reads application display density for resource selection without a View.
     * @return Android density, expressed as physical pixels per density-independent pixel.
     */
    private float resourceScale() {
        return context.getResources().getDisplayMetrics().density;
    }

    /**
     * Reads Android's current process proportional set size for Runtime metrics.
     * @return Proportional resident memory in bytes, converted from Debug.getPss kilobytes.
     */
    private long processPssBytes() {
        return Debug.getPss() * 1024L;
    }

    /**
     * Queries a permission without presenting a dialog.
     * @param permissionKind Framework Permission wire value.
     * @return Framework PermissionStatus wire value.
     */
    int checkPermission(int permissionKind) {
        return permission.check(permissionKind);
    }

    /**
     * Requests authorization through the original presentation endpoint on the main thread.
     * @param nativeHandle C++ completion token for this request.
     * @param permissionKind Framework Permission wire value.
     * @param source Original HuxerUIView, or null for the explicit application endpoint.
     */
    void requestPermission(long nativeHandle, int permissionKind, HuxerUIView source) {
        permission.request(nativeHandle, permissionKind, presentationLauncher(source));
    }

    /**
     * Opens the requested Settings page through the original Activity launcher.
     * @param permissionKind Framework Permission wire value.
     * @param target Framework PermissionSettingsTarget wire value.
     * @param source Original View, or null for the explicit application endpoint.
     * @return Whether the selected launcher requested settings successfully.
     */
    boolean openPermissionSettings(int permissionKind, int target, HuxerUIView source) {
        return permission.openSettings(permissionKind, target, presentationLauncher(source));
    }

    private Activity resolveLaunchActivity(HuxerUIView source) {
        if (source != null) {
            Context candidate = source.getContext();
            while (candidate instanceof ContextWrapper) {
                if (candidate instanceof Activity) {
                    Activity activity = (Activity) candidate;
                    return activity.isFinishing() ? null : activity;
                }
                candidate = ((ContextWrapper) candidate).getBaseContext();
            }
            return null;
        }
        Activity owner = presentationOwner.get();
        return owner != null && !owner.isFinishing() ? owner : null;
    }

    private boolean startExternalIntent(Intent intent, HuxerUIView source) {
        Activity activity = resolveLaunchActivity(source);
        Context host = activity != null ? activity : context;
        if (activity == null) {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        }
        try {
            host.startActivity(intent);
            return true;
        } catch (ActivityNotFoundException | SecurityException | IllegalArgumentException ignored) {
            return false;
        }
    }

    boolean openExternalUri(String uriText, HuxerUIView source) {
        if (uriText == null || uriText.isEmpty()) {
            return false;
        }
        Uri parsed = Uri.parse(uriText);
        if (parsed == null || parsed.getScheme() == null) {
            return false;
        }
        Intent intent = new Intent(Intent.ACTION_VIEW, parsed);
        return startExternalIntent(intent, source);
    }

    boolean openExternalFile(String localPath, String contentUriText, String mimeType, HuxerUIView source) {
        Uri targetUri;
        String resolvedMime = mimeType;
        if (localPath != null && !localPath.isEmpty()) {
            File file = new File(localPath);
            if (!file.isFile()) {
                return false;
            }
            try {
                String authority = context.getPackageName() + ".huxerui.files";
                targetUri = ExternalFileProvider.publish(authority, file);
            } catch (ErrnoException | IOException | RuntimeException ignored) {
                return false;
            }
            if (resolvedMime == null || resolvedMime.isEmpty()) {
                resolvedMime = ExternalFileProvider.lookup(targetUri).type;
            }
        } else if (contentUriText != null && !contentUriText.isEmpty()) {
            targetUri = Uri.parse(contentUriText);
            if (targetUri == null || !ContentResolver.SCHEME_CONTENT.equals(targetUri.getScheme())) {
                return false;
            }
            if (resolvedMime == null || resolvedMime.isEmpty()) {
                resolvedMime = context.getContentResolver().getType(targetUri);
            }
        } else {
            return false;
        }
        if (resolvedMime == null || resolvedMime.isEmpty()) {
            resolvedMime = "*/*";
        }
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setDataAndType(targetUri, resolvedMime);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        return startExternalIntent(intent, source);
    }

    /**
     * Queries notification support without a window.
     * @return Native LocalNotificationCapabilities bit flags.
     */
    int localNotificationCapabilities() {
        return localNotification.capabilities();
    }

    /**
     * Checks the current application's notification authorization without presenting UI.
     * @return Native PermissionStatus wire value.
     */
    int checkLocalNotificationAuthorization() {
        return localNotification.checkAuthorization();
    }

    /**
     * Requests notification authorization on the main thread using the original presentation endpoint.
     * @param nativeHandle Native completion token for this request, not the Runtime handle.
     * @param source Original View, or null for the explicit application endpoint.
     */
    void requestLocalNotificationAuthorization(long nativeHandle, HuxerUIView source) {
        localNotification.requestAuthorization(nativeHandle, permission, presentationLauncher(source));
    }

    /**
     * Publishes an immediate notification through the application Context.
     * @param identifier Stable application notification identifier used for replacement and cancellation.
     * @param title Resolved notification title.
     * @param body Resolved notification body.
     * @param templateIdentifier Configured Android notification channel/template identifier.
     * @param data Encoded activation data passed back when the notification is opened.
     * @return Native LocalNotificationOperationStatus wire value.
     */
    int showLocalNotification(String identifier, String title, String body, String templateIdentifier, byte[] data) {
        return localNotification.show(identifier, title, body, templateIdentifier, data);
    }

    /**
     * Schedules an application notification for a wall-clock delivery time.
     * @param identifier Stable application notification identifier used for replacement and cancellation.
     * @param title Resolved notification title.
     * @param body Resolved notification body.
     * @param templateIdentifier Configured Android notification channel/template identifier.
     * @param data Encoded activation data passed back when the notification is opened.
     * @param deliveryTimeMillis Delivery timestamp in milliseconds since the Unix epoch.
     * @return Native LocalNotificationOperationStatus wire value.
     */
    int scheduleLocalNotification(String identifier, String title, String body, String templateIdentifier,
                                  byte[] data, long deliveryTimeMillis) {
        return localNotification.schedule(identifier, title, body, templateIdentifier, data, deliveryTimeMillis);
    }

    /**
     * Cancels presentation and pending delivery for one application notification identifier.
     * @param identifier Stable identifier originally passed to show or schedule.
     * @return Native LocalNotificationOperationStatus wire value.
     */
    int cancelLocalNotification(String identifier) {
        return localNotification.cancel(identifier);
    }

    /**
     * Creates the C++ Runtime after the Java service host is ready, on the main thread.
     * @param host Java application host retained by native services.
     * @param foreground Whether to deliver startup activation; absent foreground input becomes LaunchActivation.
     * @param lifecycle Initial application lifecycle wire value.
     *
     * @param kind Activation wire value: absent (0), URL (1), file (2), or notification (3).
     * @param value URI or notification identifier, or null for no decoded activation.
     * @param name Optional file display name.
     * @param size File size in bytes, or -1 when unknown.
     * @param contentType Optional file MIME type.
     * @param writable Whether the file grant permits writing.
     * @param data Encoded notification activation data, or null.
     *
     * @return Native Runtime handle used only during this lifetime.
     */
    private static native long nativeInitialize(HuxerUIApplication host, boolean foreground, int lifecycle,
            int kind, String value, String name, long size, String contentType, boolean writable, byte[] data);
    /**
     * Delivers a subsequent activation on the main thread; JNI payloads are borrowed for this call.
     * @param handle Live native Runtime handle.
     *
     * @param kind Activation wire value: absent (0), URL (1), file (2), or notification (3).
     * @param value URI or notification identifier, or null for no decoded activation.
     * @param name Optional file display name.
     * @param size File size in bytes, or -1 when unknown.
     * @param contentType Optional file MIME type.
     * @param writable Whether the file grant permits writing.
     * @param data Encoded notification activation data, or null.
     */
    private static native void nativeHandleActivation(long handle, int kind, String value, String name, long size,
            String contentType, boolean writable, byte[] data);
    /**
     * Requests shutdown of the original native Runtime on the main thread.
     * @param handle Live native Runtime handle.
     */
    private static native void nativeRequestShutdown(long handle);
    private static native boolean nativeSystemTaskEvent(long handle, PlatformPayload event);
    /**
     * Drains the native application dispatcher on the main thread.
     * @param handle Live native Runtime handle.
     */
    private static native void nativeDrainTasks(long handle);
    /**
     * Publishes aggregated Android Activity state to the original Runtime.
     * @param handle Live native Runtime handle.
     * @param lifecycle Native value: active (0), inactive (1), or background (2).
     */
    private static native void nativeUpdateLifecycleState(long handle, int lifecycle);
    /**
     * Refreshes application resource configuration from the retained Context.
     * @param handle Live native Runtime handle.
     */
    private static native void nativeUpdateResources(long handle);
}

package org.huxerui;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.Point;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.provider.DocumentsContract;
import android.system.ErrnoException;
import android.view.DragEvent;
import android.view.View;

import java.io.IOException;
import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.concurrent.Future;
import java.util.concurrent.atomic.AtomicBoolean;

final class HuxerUIExternalDrop {
    private static final int ERROR_PERMISSION_DENIED = 1;
    private static final int ERROR_IO = 3;
    private static final int ERROR_UNSUPPORTED = 6;

    static final class Source {
        final long id;
        boolean droppedLocally;
        private final ArrayList<Uri> published = new ArrayList<>();

        Source(long id) {
            this.id = id;
        }

        boolean begin(View view, String[] values) {
            Context context = view.getContext();
            Uri[] uris = new Uri[values.length / 3];
            int flags = View.DRAG_FLAG_GLOBAL | View.DRAG_FLAG_GLOBAL_URI_READ;
            boolean documents = false;
            boolean trees = false;
            try {
                for (int i = 0; i < values.length; i += 3) {
                    String path = values[i];
                    String name = values[i + 1];
                    Uri uri;
                    if (path != null && path.startsWith("content://")) {
                        uri = Uri.parse(path);
                        if (name != null) {
                            // Prefix permission applies to the entire clip. Never broaden a child to its parent tree.
                            if (!DocumentsContract.isTreeUri(uri)) return false;
                            String root = DocumentsContract.getTreeDocumentId(uri);
                            if (uri.getPathSegments().size() != 2 &&
                                    !root.equals(DocumentsContract.getDocumentId(uri))) return false;
                            uri = DocumentsContract.buildTreeDocumentUri(uri.getAuthority(), root);
                            trees = true;
                            flags |= View.DRAG_FLAG_GLOBAL_PREFIX_URI_PERMISSION;
                        } else {
                            documents = true;
                        }
                        if (trees && documents) return false;
                    } else {
                        uri = HuxerUIApplication.ExternalFileProvider.publishDrag(
                                context, id, i / 3, path, name, values[i + 2]);
                        published.add(uri);
                    }
                    uris[i / 3] = uri;
                }
                ClipData clip = createClip(context.getContentResolver(), uris);
                return start(view, clip, flags);
            } catch (RuntimeException | ErrnoException | IOException failure) {
                return false;
            }
        }

        boolean beginContent(View view, byte[] text, byte[] html, String[] types, byte[][] bytes) {
            ClipData clip = HuxerUIApplication.dragClip(view.getContext(), text, html, types, bytes);
            if (clip == null) return false;
            Uri uri = clip.getItemAt(0).getUri();
            int flags = View.DRAG_FLAG_GLOBAL;
            if (uri != null && ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) {
                flags |= View.DRAG_FLAG_GLOBAL_URI_READ;
                published.add(uri);
            }
            try {
                return start(view, clip, flags);
            } catch (RuntimeException failure) {
                return false;
            }
        }

        private boolean start(View view, ClipData clip, int flags) {
            Context context = view.getContext();
            return view.startDragAndDrop(clip, new View.DragShadowBuilder(view) {
                @Override public void onProvideShadowMetrics(Point size, Point touch) {
                    int side = Math.round(36 * context.getResources().getDisplayMetrics().density);
                    size.set(side, side);
                    touch.set(side / 2, side / 2);
                }
                @Override public void onDrawShadow(Canvas canvas) {
                    Drawable icon = context.getDrawable(android.R.drawable.ic_menu_save);
                    icon.setBounds(0, 0, canvas.getWidth(), canvas.getHeight());
                    icon.draw(canvas);
                }
            }, this, flags);
        }

        static ClipData createClip(ContentResolver resolver, Uri[] uris) {
            if (uris.length == 1) return ClipData.newUri(resolver, "Files", uris[0]);

            // API 24 and 25 only have addItem(Item), which leaves the original MIME list unchanged.
            LinkedHashSet<String> types = new LinkedHashSet<>();
            for (Uri uri : uris) {
                ClipDescription description = ClipData.newUri(resolver, "Files", uri).getDescription();
                for (int i = 0; i < description.getMimeTypeCount(); ++i) {
                    types.add(description.getMimeType(i));
                }
            }
            ClipData clip = new ClipData("Files", types.toArray(new String[0]), new ClipData.Item(uris[0]));
            for (int i = 1; i < uris.length; ++i) clip.addItem(new ClipData.Item(uris[i]));
            return clip;
        }

        void finish(boolean accepted) {
            // Receivers frequently open the URI after ACTION_DRAG_ENDED. Already opened descriptors stay valid.
            Runnable release = () -> {
                for (Uri uri : published) {
                    HuxerUIApplication.ExternalFileProvider.releaseDrag(uri);
                    HuxerUIApplication.releaseDragClip(uri);
                }
                nativeReleasePromises(id);
            };
            if (accepted) new Handler(Looper.getMainLooper()).postDelayed(release, 300_000);
            else release.run();
        }
    }

    static native int nativeOpenPromise(long identity, int index);

    private static native void nativeReleasePromises(long identity);

    static final class Access implements AutoCloseable {
        private final AutoCloseable permission;
        private final AtomicBoolean closed = new AtomicBoolean();

        Access(AutoCloseable permission) {
            this.permission = permission;
        }

        @Override
        public void close() {
            if (closed.compareAndSet(false, true)) {
                try {
                    permission.close();
                } catch (Exception ignored) {
                }
            }
        }
    }

    /** Only valid during ACTION_DROP. The selected route captures its own data and grant before returning. */
    static final class Incoming {
        final Context context;
        final DragEvent event;
        final HuxerUIView.FileDropPermissionRequester requester;
        final String[][] formats;
        boolean files;
        boolean hasContentUri;
        Access access;

        Incoming(Context context, DragEvent event, HuxerUIView.FileDropPermissionRequester requester) {
            this.context = context;
            this.event = event;
            this.requester = requester;
            ClipData clip = event.getClipData();
            formats = new String[clip.getItemCount()][];
            files = requester != null;
            for (int i = 0; i < formats.length; ++i) {
                ClipData.Item item = clip.getItemAt(i);
                ArrayList<String> types = new ArrayList<>();
                if (item.getText() != null) types.add(ClipDescription.MIMETYPE_TEXT_PLAIN);
                if (item.getHtmlText() != null) types.add(ClipDescription.MIMETYPE_TEXT_HTML);
                Uri uri = item.getUri();
                if (uri != null && "content".equalsIgnoreCase(uri.getScheme())) {
                    hasContentUri = true;
                    ClipDescription description = clip.getDescription();
                    for (int j = 0; j < description.getMimeTypeCount(); ++j) {
                        String type = description.getMimeType(j);
                        if (!"text/plain".equals(type) && !"text/html".equals(type) &&
                                (!"text/uri-list".equals(type) || description.getMimeTypeCount() > 1)) types.add(type);
                    }
                } else {
                    files = false;
                    if (uri != null && !"file".equalsIgnoreCase(uri.getScheme())) types.add("text/uri-list");
                }
                formats[i] = types.toArray(new String[0]);
            }
        }

        Operation captureFiles() {
            AutoCloseable grant = requester.request(event);
            if (grant == null) return null;
            access = new Access(grant);
            return new Operation(context, event.getClipData(), access);
        }

        Object[] captureContent(String[] types, int textLimit, int imageLimit, int customLimit) {
            ClipData clip = event.getClipData();
            Object[] reads = new Object[formats.length];
            for (int i = 0; i < reads.length; ++i) {
                HuxerUIApplication.TransferItemRead read = new HuxerUIApplication.TransferItemRead(
                        context.getContentResolver(), types, textLimit, imageLimit, customLimit);
                read.captureDrop(clip, i);
                reads[i] = read;
            }
            if (hasContentUri && requester != null) {
                for (String type : types) {
                    if (!"text/plain".equals(type) && !"text/html".equals(type) &&
                            clip.getDescription().hasMimeType(type)) {
                        AutoCloseable grant = requester.request(event);
                        if (grant != null) access = new Access(grant);
                        break;
                    }
                }
            }
            return reads;
        }
    }

    static final class Operation {
        final Context context;
        final Access access;
        private final ArrayList<Uri> uris = new ArrayList<>();
        private final AtomicBoolean finished = new AtomicBoolean();
        private volatile Future<?> worker;
        private volatile long nativeHandle;

        Operation(Context context, ClipData data, Access access) {
            this.context = context.getApplicationContext();
            this.access = access;
            if (data == null || data.getItemCount() == 0) {
                throw new IllegalArgumentException("HuxerUI file drop has no files");
            }
            for (int index = 0; index < data.getItemCount(); ++index) {
                Uri uri = data.getItemAt(index).getUri();
                if (uri == null || !"content".equalsIgnoreCase(uri.getScheme())) {
                    throw new IllegalArgumentException("HuxerUI Android file drop requires content URIs");
                }
                uris.add(uri);
            }
        }

        void start() {
            try {
                worker = HuxerUIFileReference.submit(() -> {
                    HuxerUIFileReference.Metadata[] values = new HuxerUIFileReference.Metadata[uris.size()];
                    try {
                        for (int index = 0; index < uris.size(); ++index) {
                            if (finished.get()) {
                                return;
                            }
                            values[index] = describe(uris.get(index));
                        }
                        finish(values, ERROR_IO);
                    } catch (SecurityException exception) {
                        finish(null, ERROR_PERMISSION_DENIED);
                    } catch (UnsupportedOperationException exception) {
                        finish(null, ERROR_UNSUPPORTED);
                    } catch (RuntimeException exception) {
                        finish(null, ERROR_IO);
                    }
                });
                if (finished.get()) {
                    worker.cancel(true);
                }
            } catch (RuntimeException exception) {
                finish(null, ERROR_IO);
            }
        }

        private HuxerUIFileReference.Metadata describe(Uri uri) {
            boolean tree = Build.VERSION.SDK_INT >= 24 && DocumentsContract.isTreeUri(uri);
            boolean root = tree && uri.getPathSegments().size() == 2;
            Uri document = root ? DocumentsContract.buildDocumentUriUsingTree(
                    uri, DocumentsContract.getTreeDocumentId(uri)) : uri;
            if (root) {
                context.enforceCallingOrSelfUriPermission(document, Intent.FLAG_GRANT_READ_URI_PERMISSION,
                        "HuxerUI dropped tree requires read access to its root document");
            }
            HuxerUIFileReference.Metadata metadata = HuxerUIFileReference.describe(
                    context.getContentResolver(), document, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            boolean directory = DocumentsContract.Document.MIME_TYPE_DIR.equals(metadata.contentType);
            if (root && !directory || directory && !tree) {
                throw new UnsupportedOperationException("HuxerUI dropped directories require a document tree");
            }
            if (directory) {
                // A grant on a single document can cover its children query but omit the returned child URIs.
                Uri grant = DocumentsContract.buildTreeDocumentUri(uri.getAuthority(),
                        DocumentsContract.getTreeDocumentId(uri));
                context.enforceCallingOrSelfUriPermission(grant, Intent.FLAG_GRANT_READ_URI_PERMISSION,
                        "HuxerUI dropped directory requires tree access");
            }
            return metadata;
        }

        void cancel() {
            finish(null, ERROR_IO);
            Future<?> current = worker;
            if (current != null) {
                current.cancel(true);
            }
        }

        private void finish(HuxerUIFileReference.Metadata[] values, int errorCode) {
            if (nativeHandle != 0L && finished.compareAndSet(false, true)) {
                nativeComplete(nativeHandle, values, errorCode);
            }
        }
    }

    private static native void nativeComplete(
            long nativeHandle, HuxerUIFileReference.Metadata[] references, int errorCode);
}

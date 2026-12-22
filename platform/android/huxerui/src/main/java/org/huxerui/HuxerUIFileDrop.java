package org.huxerui;

import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.provider.DocumentsContract;

import java.util.ArrayList;
import java.util.concurrent.Future;
import java.util.concurrent.atomic.AtomicBoolean;

final class HuxerUIFileDrop {
    private static final int ERROR_PERMISSION_DENIED = 1;
    private static final int ERROR_IO = 3;
    private static final int ERROR_UNSUPPORTED = 6;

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

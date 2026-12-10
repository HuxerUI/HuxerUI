package org.huxerui;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.InetSocketAddress;
import java.net.ProtocolException;
import java.net.Proxy;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Map;
import java.util.concurrent.Future;
import java.util.concurrent.FutureTask;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

final class HuxerUIHttpRequest implements Runnable {
    private static final int RESULT_COMPLETE = 0;
    private static final int RESULT_TRANSPORT_ERROR = 1;
    private static final int RESULT_TIMEOUT = 2;
    private static final int RESULT_CANCELED = 3;
    private static final int RESULT_UNSUPPORTED = 4;
    private static final int PROXY_DIRECT = 1;
    private static final int PROXY_CUSTOM = 2;
    private static final int REDIRECT_FOLLOW = 0;
    private static final int REDIRECT_SAME_ORIGIN = 1;
    private static final int REDIRECT_MANUAL = 2;
    private static final int MAX_REDIRECTS = 20;
    private static final long NO_UPLOAD = -2L;
    private static final int WORKER_COUNT = 4;
    private static final int QUEUE_CAPACITY = 64;
    private static final int BUFFER_SIZE = 64 * 1024;

    private static final ThreadPoolExecutor executor = new ThreadPoolExecutor(
            WORKER_COUNT, WORKER_COUNT, 30L, TimeUnit.SECONDS, new LinkedBlockingQueue<>(QUEUE_CAPACITY));
    private static final ScheduledThreadPoolExecutor timeoutExecutor = new ScheduledThreadPoolExecutor(1);

    static {
        executor.allowCoreThreadTimeOut(true);
        timeoutExecutor.setKeepAliveTime(30L, TimeUnit.SECONDS);
        timeoutExecutor.allowCoreThreadTimeOut(true);
        timeoutExecutor.setRemoveOnCancelPolicy(true);
    }

    private final long nativeHandle;
    private final String url;
    private final String method;
    private final String[] headerNames;
    private final String[] headerValues;
    private final byte[] body;
    private final long timeoutMillis;
    private final int proxyMode;
    private final String proxyUrl;
    private final int redirectPolicy;
    private final long uploadLength;
    private final AtomicBoolean finished = new AtomicBoolean();
    private final Object workLock = new Object();
    private final Object callbackLock = new Object();

    private boolean readRequested;
    private HttpURLConnection connection;
    private InputStream input;
    private Future<?> worker;
    private ScheduledFuture<?> timeout;

    HuxerUIHttpRequest(long nativeHandle, String url, String method, String[] headerNames, String[] headerValues,
            byte[] body, long timeoutMillis, int proxyMode, String proxyUrl, int redirectPolicy, long uploadLength) {
        this.nativeHandle = nativeHandle;
        this.url = url;
        this.method = method;
        this.headerNames = headerNames;
        this.headerValues = headerValues;
        this.body = body;
        this.timeoutMillis = timeoutMillis;
        this.proxyMode = proxyMode;
        this.proxyUrl = proxyUrl;
        this.redirectPolicy = redirectPolicy;
        this.uploadLength = uploadLength;
    }

    void start() {
        try {
            synchronized (workLock) {
                if (finished.get()) {
                    return;
                }
                if (timeoutMillis > 0L) {
                    timeout = timeoutExecutor.schedule(this::finishTimeout, timeoutMillis, TimeUnit.MILLISECONDS);
                }
                submitWorkLocked(this);
            }
        } catch (RuntimeException exception) {
            finishStartError(exception);
        }
    }

    @Override
    public void run() {
        HttpURLConnection activeConnection = null;
        try {
            URL currentUrl = new URL(url);
            String currentMethod = method;
            boolean streaming = uploadLength != NO_UPLOAD;
            boolean hasBody = streaming || body.length != 0;
            boolean manageRedirects = redirectPolicy != REDIRECT_FOLLOW || streaming;
            for (String name : headerNames) {
                manageRedirects |= isCredentialHeader(name);
            }
            boolean stripCredentials = false;
            boolean dropBodyHeaders = false;
            int statusCode;
            for (int redirects = 0; ; ++redirects) {
                activeConnection = openConnection(currentUrl);
                synchronized (workLock) {
                    if (!finished.get()) {
                        connection = activeConnection;
                    }
                }
                if (finished.get()) {
                    return;
                }
                try {
                    activeConnection.setRequestMethod(currentMethod);
                } catch (ProtocolException exception) {
                    finish(RESULT_UNSUPPORTED, "HuxerUI Android HTTP method is unsupported: " + currentMethod, false);
                    return;
                }
                activeConnection.setInstanceFollowRedirects(!manageRedirects);
                if (timeoutMillis > 0L) {
                    int nativeTimeout = (int) Math.min(timeoutMillis, Integer.MAX_VALUE);
                    activeConnection.setConnectTimeout(nativeTimeout);
                    activeConnection.setReadTimeout(nativeTimeout);
                }
                for (int index = 0; index < headerNames.length; ++index) {
                    String name = headerNames[index];
                    if ((!stripCredentials || !isCredentialHeader(name)) &&
                            (!dropBodyHeaders || !isBodyHeader(name))) {
                        activeConnection.addRequestProperty(name, headerValues[index]);
                    }
                }
                if (hasBody) {
                    writeBody(activeConnection, streaming);
                }
                statusCode = activeConnection.getResponseCode();
                String location = activeConnection.getHeaderField("Location");
                if (!manageRedirects || redirectPolicy == REDIRECT_MANUAL || !isRedirect(statusCode) ||
                        location == null) {
                    break;
                }
                if (redirects >= MAX_REDIRECTS) {
                    throw new IOException("HuxerUI HTTP exceeded maximum redirects");
                }
                URL next = new URL(currentUrl, location);
                if (!next.getProtocol().equals("http") && !next.getProtocol().equals("https")) {
                    throw new IOException("HuxerUI HTTP redirect target must use HTTP or HTTPS");
                }
                boolean crossOrigin = !sameOrigin(currentUrl, next);
                if (crossOrigin && redirectPolicy == REDIRECT_SAME_ORIGIN) {
                    throw new IOException("HuxerUI HTTP blocked cross-origin redirect");
                }
                if (currentUrl.getProtocol().equals("https") && next.getProtocol().equals("http")) {
                    throw new IOException("HuxerUI HTTP blocked redirect from HTTPS to HTTP");
                }
                boolean toGet = (statusCode == 303 && !currentMethod.equals("HEAD")) ||
                        ((statusCode == 301 || statusCode == 302) && currentMethod.equals("POST"));
                if (streaming && !toGet) {
                    throw new IOException("HuxerUI HTTP redirect requires replaying the upload");
                }
                if (toGet) {
                    currentMethod = "GET";
                    dropBodyHeaders = true;
                    hasBody = false;
                    streaming = false;
                }
                stripCredentials |= crossOrigin;
                activeConnection.disconnect();
                currentUrl = next;
            }

            List<String> responseHeaderNames = new ArrayList<>();
            List<String> responseHeaderValues = new ArrayList<>();
            for (Map.Entry<String, List<String>> header : activeConnection.getHeaderFields().entrySet()) {
                if (header.getKey() == null || header.getValue() == null) {
                    continue;
                }
                for (String value : header.getValue()) {
                    if (value != null) {
                        responseHeaderNames.add(header.getKey());
                        responseHeaderValues.add(value);
                    }
                }
            }

            InputStream activeInput =
                    statusCode >= 400 ? activeConnection.getErrorStream() : activeConnection.getInputStream();
            boolean accepted;
            synchronized (workLock) {
                accepted = !finished.get();
                if (accepted) {
                    input = activeInput;
                }
            }
            if (!accepted) {
                closeInput(activeInput);
                return;
            }
            long bodySize = reliableBodySize(activeConnection, currentMethod, statusCode);
            publishResponse(activeConnection.getURL().toString(), statusCode,
                    responseHeaderNames.toArray(new String[0]), responseHeaderValues.toArray(new String[0]), bodySize);
        } catch (SocketTimeoutException ignored) {
            finishTimeout();
        } catch (Exception exception) {
            finishTransportError(exception);
        } finally {
            if (finished.get() && activeConnection != null) {
                activeConnection.disconnect();
            }
        }
    }

    private HttpURLConnection openConnection(URL target) throws IOException {
        if (proxyMode == PROXY_DIRECT) {
            return (HttpURLConnection) target.openConnection(Proxy.NO_PROXY);
        }
        if (proxyMode == PROXY_CUSTOM) {
            URL proxy = new URL(proxyUrl);
            InetSocketAddress address = InetSocketAddress.createUnresolved(proxy.getHost(), proxy.getPort());
            return (HttpURLConnection) target.openConnection(new Proxy(Proxy.Type.HTTP, address));
        }
        return (HttpURLConnection) target.openConnection();
    }

    private void writeBody(HttpURLConnection activeConnection, boolean streaming) throws IOException {
        activeConnection.setDoOutput(true);
        if (streaming) {
            if (uploadLength >= 0L) {
                activeConnection.setFixedLengthStreamingMode(uploadLength);
            } else {
                activeConnection.setChunkedStreamingMode(BUFFER_SIZE);
            }
        }
        try (OutputStream output = activeConnection.getOutputStream()) {
            if (!streaming) {
                output.write(body);
                publishUpload(body.length);
                return;
            }
            long sent = 0L;
            while (!finished.get()) {
                long reader;
                synchronized (callbackLock) {
                    if (finished.get()) {
                        return;
                    }
                    reader = nativeRetainUpload(nativeHandle);
                }
                // The worker holds its own reference while waiting for application-thread input.
                byte[] bytes = nativeReadUpload(reader, BUFFER_SIZE);
                if (bytes == null) {
                    throw new IOException("HuxerUI HTTP upload source failed");
                }
                if (bytes.length == 0) {
                    return;
                }
                output.write(bytes);
                sent += bytes.length;
                publishUpload(sent);
            }
        }
    }

    private static boolean sameOrigin(URL first, URL second) {
        int firstPort = first.getPort() < 0 ? first.getDefaultPort() : first.getPort();
        int secondPort = second.getPort() < 0 ? second.getDefaultPort() : second.getPort();
        return first.getProtocol().equals(second.getProtocol()) &&
                first.getHost().equalsIgnoreCase(second.getHost()) && firstPort == secondPort;
    }

    private static boolean isRedirect(int status) {
        return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
    }

    private static boolean isCredentialHeader(String name) {
        return name.equalsIgnoreCase("Authorization") || name.equalsIgnoreCase("Proxy-Authorization") ||
                name.equalsIgnoreCase("Cookie");
    }

    private static boolean isBodyHeader(String name) {
        return name.equalsIgnoreCase("Content-Length") || name.equalsIgnoreCase("Transfer-Encoding") ||
                name.equalsIgnoreCase("Content-Type") || name.equalsIgnoreCase("Content-Encoding") ||
                name.equalsIgnoreCase("Content-Language") || name.equalsIgnoreCase("Content-Location");
    }

    void read() {
        try {
            synchronized (workLock) {
                if (finished.get()) {
                    return;
                }
                readRequested = true;
                if (worker == null) {
                    readRequested = false;
                    submitWorkLocked(this::readChunk);
                }
            }
        } catch (RuntimeException exception) {
            finishStartError(exception);
        }
    }

    void cancel() {
        finish(RESULT_CANCELED, null, true);
    }

    private void submitWorkLocked(Runnable work) {
        FutureTask<Void> task = new FutureTask<Void>(work, null) {
            @Override
            public void run() {
                try {
                    super.run();
                } finally {
                    workFinished(this);
                }
            }
        };
        // Register before execution: callbacks may request more work before execute() returns.
        worker = task;
        executor.execute(task);
    }

    private void workFinished(Future<?> completed) {
        try {
            synchronized (workLock) {
                if (worker != completed) {
                    return;
                }
                worker = null;
                // Ownership includes callback publication, so the next read cannot overtake its predecessor.
                if (!finished.get() && readRequested) {
                    readRequested = false;
                    submitWorkLocked(this::readChunk);
                }
            }
        } catch (RuntimeException exception) {
            finishStartError(exception);
        }
    }

    private void readChunk() {
        try {
            InputStream source;
            synchronized (workLock) {
                if (finished.get()) {
                    return;
                }
                source = input;
            }
            if (source == null) {
                finishComplete();
                return;
            }
            byte[] buffer = new byte[BUFFER_SIZE];
            int count;
            do {
                count = source.read(buffer);
            } while (count == 0 && !finished.get());
            if (count < 0) {
                finishComplete();
                return;
            }
            if (finished.get()) {
                return;
            }
            publishBody(count == buffer.length ? buffer : Arrays.copyOf(buffer, count));
        } catch (SocketTimeoutException ignored) {
            finishTimeout();
        } catch (Exception exception) {
            finishTransportError(exception);
        }
    }

    private void publishUpload(long transferredBytes) {
        synchronized (callbackLock) {
            if (!finished.get()) {
                nativeUpload(nativeHandle, transferredBytes);
            }
        }
    }

    private void publishResponse(String responseUrl, int statusCode, String[] responseHeaderNames,
            String[] responseHeaderValues, long bodySize) {
        synchronized (callbackLock) {
            if (!finished.get()) {
                nativeResponse(nativeHandle, responseUrl, statusCode, responseHeaderNames, responseHeaderValues,
                        bodySize);
            }
        }
    }

    private void publishBody(byte[] bytes) {
        synchronized (callbackLock) {
            if (!finished.get()) {
                nativeBody(nativeHandle, bytes);
            }
        }
    }

    private void finishComplete() {
        finish(RESULT_COMPLETE, null, false);
    }

    private void finishTransportError(Exception exception) {
        finishError(exception, false);
    }

    private void finishStartError(Exception exception) {
        finishError(exception, true);
    }

    private void finishError(Exception exception, boolean interrupt) {
        String detail = exception.getLocalizedMessage();
        String message = detail == null || detail.isEmpty() ? "HuxerUI HTTP request failed"
                                                            : "HuxerUI HTTP request failed: " + detail;
        finish(RESULT_TRANSPORT_ERROR, message, interrupt);
    }

    private void finishTimeout() {
        finish(RESULT_TIMEOUT, "HuxerUI HTTP request timed out", true);
    }

    private void finish(int result, String message, boolean interrupt) {
        Future<?> activeWorker;
        ScheduledFuture<?> activeTimeout;
        InputStream activeInput;
        HttpURLConnection activeConnection;
        synchronized (workLock) {
            if (!finished.compareAndSet(false, true)) {
                return;
            }
            readRequested = false;
            activeWorker = worker;
            worker = null;
            activeTimeout = timeout;
            timeout = null;
            activeInput = input;
            input = null;
            activeConnection = connection;
            connection = null;
        }
        if (interrupt && activeWorker != null) {
            activeWorker.cancel(true);
        }
        if (activeTimeout != null) {
            activeTimeout.cancel(false);
        }
        boolean uploading = uploadLength != NO_UPLOAD && activeInput == null;
        if (uploading) {
            // Release a pending source read before disconnecting a connection that may still be writing the body.
            publishTerminal(result, message);
        }
        closeInput(activeInput);
        if (activeConnection != null) {
            activeConnection.disconnect();
        }
        if (!uploading) {
            publishTerminal(result, message);
        }
    }

    private void publishTerminal(int result, String message) {
        synchronized (callbackLock) {
            nativeTerminal(nativeHandle, result, message);
        }
    }

    private static void closeInput(InputStream activeInput) {
        if (activeInput != null) {
            try {
                activeInput.close();
            } catch (IOException ignored) {
            }
        }
    }

    private static long reliableBodySize(HttpURLConnection activeConnection, String method, int statusCode) {
        if (method.equals("HEAD") || (statusCode >= 100 && statusCode < 200) || statusCode == 204 ||
                statusCode == 304) {
            return 0L;
        }
        if (activeConnection.getContentEncoding() != null ||
                activeConnection.getHeaderField("Transfer-Encoding") != null) {
            return -1L;
        }
        String contentLength = activeConnection.getHeaderField("Content-Length");
        if (contentLength == null) {
            return -1L;
        }
        try {
            long parsed = Long.parseLong(contentLength);
            return parsed >= 0L ? parsed : -1L;
        } catch (NumberFormatException ignored) {
            return -1L;
        }
    }

    private static native void nativeUpload(long nativeHandle, long transferredBytes);

    private static native long nativeRetainUpload(long nativeHandle);

    private static native byte[] nativeReadUpload(long reader, int maximumBytes);

    private static native void nativeResponse(long nativeHandle, String url, int statusCode, String[] headerNames,
            String[] headerValues, long bodySize);

    private static native void nativeBody(long nativeHandle, byte[] body);

    private static native void nativeTerminal(long nativeHandle, int result, String message);
}

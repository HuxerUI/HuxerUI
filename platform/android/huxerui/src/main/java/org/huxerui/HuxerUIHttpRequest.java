package org.huxerui;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.InetSocketAddress;
import java.net.Proxy;
import java.net.ProxySelector;
import java.net.Socket;
import java.net.SocketAddress;
import java.net.SocketTimeoutException;
import java.net.URI;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.Future;
import java.util.concurrent.FutureTask;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import javax.net.ssl.HostnameVerifier;
import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SSLPeerUnverifiedException;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;

final class HuxerUIHttpRequest implements Runnable {
    private static final int RESULT_COMPLETE = 0;
    private static final int RESULT_TRANSPORT_ERROR = 1;
    private static final int RESULT_TIMEOUT = 2;
    private static final int RESULT_CANCELED = 3;
    private static final int RESULT_UNSUPPORTED = 4;

    static final int PROXY_MODE_SYSTEM = 0;
    static final int PROXY_MODE_DIRECT = 1;
    static final int PROXY_MODE_CUSTOM = 2;

    static final int REDIRECT_FOLLOW = 0;
    static final int REDIRECT_SAME_ORIGIN_ONLY = 1;
    static final int REDIRECT_MANUAL = 2;

    private static final int MAX_REDIRECTS = 5;
    private static final int MAX_HEADER_COUNT = 1024;
    private static final int MAX_HEADER_LINE_LENGTH = 64 * 1024;
    private static final int MAX_TOTAL_HEADER_BYTES = 256 * 1024;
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
    private final AtomicBoolean finished = new AtomicBoolean();
    private final Object workLock = new Object();
    private final Object callbackLock = new Object();

    private long deadlineNanos;
    private boolean readRequested;
    private HttpURLConnection connection;
    private Socket socket;
    private InputStream input;
    private Future<?> worker;
    private ScheduledFuture<?> timeout;

    HuxerUIHttpRequest(long nativeHandle, String url, String method, String[] headerNames, String[] headerValues,
            byte[] body, long timeoutMillis) {
        this(nativeHandle, url, method, headerNames, headerValues, body, timeoutMillis, PROXY_MODE_SYSTEM, "",
                REDIRECT_FOLLOW);
    }

    HuxerUIHttpRequest(long nativeHandle, String url, String method, String[] headerNames, String[] headerValues,
            byte[] body, long timeoutMillis, int proxyMode, String proxyUrl, int redirectPolicy) {
        this.nativeHandle = nativeHandle;
        this.url = url;
        this.method = method == null ? "GET" : method.toUpperCase(Locale.US);
        this.headerNames = headerNames;
        this.headerValues = headerValues;
        this.body = body;
        this.timeoutMillis = timeoutMillis;
        this.proxyMode = proxyMode;
        this.proxyUrl = proxyUrl == null ? "" : proxyUrl;
        this.redirectPolicy = redirectPolicy;
    }

    void start() {
        try {
            synchronized (workLock) {
                if (finished.get()) {
                    return;
                }
                if (timeoutMillis > 0L) {
                    deadlineNanos = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeoutMillis);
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
        try {
            Proxy customProxy = null;
            if (proxyMode == PROXY_MODE_CUSTOM) {
                customProxy = parseCustomProxy(proxyUrl);
                if (customProxy == null) {
                    finishUnsupported("HuxerUI Android HTTP proxy scheme is unsupported");
                    return;
                }
            } else if (proxyMode != PROXY_MODE_SYSTEM && proxyMode != PROXY_MODE_DIRECT) {
                finishUnsupported("HuxerUI Android HTTP proxy mode is unsupported");
                return;
            }
            if (redirectPolicy != REDIRECT_FOLLOW && redirectPolicy != REDIRECT_SAME_ORIGIN_ONLY &&
                    redirectPolicy != REDIRECT_MANUAL) {
                finishUnsupported("HuxerUI Android HTTP redirect policy is unsupported");
                return;
            }

            String currentUrl = this.url;
            String currentMethod = this.method;
            byte[] currentBody = this.body;
            List<String> currentHeaderNames = new ArrayList<>(Arrays.asList(this.headerNames));
            List<String> currentHeaderValues = new ArrayList<>(Arrays.asList(this.headerValues));
            boolean uploadReported = false;
            int redirectCount = 0;

            while (true) {
                if (finished.get()) {
                    return;
                }

                HopResponse hop;
                if (isHttpUrlConnectionMethod(currentMethod)) {
                    hop = executeHttpUrlConnectionHop(currentUrl, currentMethod, currentHeaderNames,
                            currentHeaderValues, currentBody, customProxy, !uploadReported);
                } else {
                    hop = executeRawHttpHop(currentUrl, currentMethod, currentHeaderNames, currentHeaderValues,
                            currentBody, customProxy, !uploadReported);
                }
                if (hop == null || finished.get()) {
                    if (hop != null) {
                        hop.closeAll();
                    }
                    return;
                }
                if (hop.uploaded) {
                    uploadReported = true;
                }

                if (redirectPolicy != REDIRECT_MANUAL && isRedirectStatus(hop.statusCode)) {
                    String location = findFirstHeaderValue(hop.headerNames, hop.headerValues, "Location");
                    if (location != null && !location.isEmpty()) {
                        if (redirectCount >= MAX_REDIRECTS) {
                            hop.closeAll();
                            finish(RESULT_TRANSPORT_ERROR, "HuxerUI Android HTTP exceeded maximum redirects", false);
                            return;
                        }
                        String nextUrl = resolveRedirectUrl(hop.finalUrl, location);
                        boolean crossOrigin = !sameOrigin(hop.finalUrl, nextUrl);
                        if (crossOrigin && redirectPolicy == REDIRECT_SAME_ORIGIN_ONLY) {
                            hop.closeAll();
                            finish(RESULT_TRANSPORT_ERROR, "HuxerUI HTTP blocked cross-origin redirect", false);
                            return;
                        }
                        boolean keepBody = redirectPreservesBody(hop.statusCode, currentMethod) &&
                                currentBody.length != 0;
                        if (crossOrigin && keepBody) {
                            hop.closeAll();
                            finish(RESULT_TRANSPORT_ERROR,
                                    "HuxerUI HTTP refuses to forward a request body across origins during redirect",
                                    false);
                            return;
                        }

                        clearHopResources(hop);
                        if (crossOrigin) {
                            stripHeaders(currentHeaderNames, currentHeaderValues, true);
                        }
                        if (!keepBody && currentBody.length != 0) {
                            currentBody = new byte[0];
                            stripHeaders(currentHeaderNames, currentHeaderValues, false);
                        }
                        currentMethod = redirectMethod(hop.statusCode, currentMethod);
                        currentUrl = nextUrl;
                        ++redirectCount;
                        continue;
                    }
                }

                if (hop.inputStream == null && hop.socket != null) {
                    clearTrackedSocket(hop.socket);
                    closeSocket(hop.socket);
                }

                boolean accepted;
                synchronized (workLock) {
                    accepted = !finished.get();
                    if (accepted) {
                        input = hop.inputStream;
                    }
                }
                if (!accepted) {
                    hop.closeAll();
                    return;
                }
                publishResponse(hop.finalUrl, hop.statusCode, hop.headerNames.toArray(new String[0]),
                        hop.headerValues.toArray(new String[0]), hop.bodySize);
                return;
            }
        } catch (SocketTimeoutException ignored) {
            finishTimeout();
        } catch (Exception exception) {
            finishTransportError(exception);
        } finally {
            if (finished.get()) {
                HttpURLConnection activeConnection;
                Socket activeSocket;
                synchronized (workLock) {
                    activeConnection = connection;
                    connection = null;
                    activeSocket = socket;
                    socket = null;
                }
                if (activeConnection != null) {
                    activeConnection.disconnect();
                }
                closeSocket(activeSocket);
            }
        }
    }

    private HopResponse executeHttpUrlConnectionHop(String requestUrl, String requestMethod,
            List<String> requestHeaderNames, List<String> requestHeaderValues, byte[] requestBody,
            Proxy customProxy, boolean reportUpload) throws Exception {
        URL parsedUrl = new URL(requestUrl);
        HttpURLConnection activeConnection;
        if (proxyMode == PROXY_MODE_DIRECT) {
            activeConnection = (HttpURLConnection) parsedUrl.openConnection(Proxy.NO_PROXY);
        } else if (proxyMode == PROXY_MODE_CUSTOM) {
            activeConnection = (HttpURLConnection) parsedUrl.openConnection(customProxy);
        } else {
            activeConnection = (HttpURLConnection) parsedUrl.openConnection();
        }

        boolean registered;
        synchronized (workLock) {
            registered = !finished.get();
            if (registered) {
                connection = activeConnection;
            }
        }
        if (!registered) {
            activeConnection.disconnect();
            return null;
        }

        try {
            activeConnection.setRequestMethod(requestMethod);
            activeConnection.setInstanceFollowRedirects(false);
            if (timeoutMillis > 0L) {
                int remaining = remainingTimeoutMillis();
                activeConnection.setConnectTimeout(remaining);
                activeConnection.setReadTimeout(remaining);
            }
            for (int index = 0; index < requestHeaderNames.size(); ++index) {
                activeConnection.addRequestProperty(requestHeaderNames.get(index), requestHeaderValues.get(index));
            }
            boolean uploaded = false;
            if (requestBody.length != 0) {
                activeConnection.setDoOutput(true);
                try (OutputStream output = activeConnection.getOutputStream()) {
                    output.write(requestBody);
                }
                uploaded = true;
                if (reportUpload) {
                    publishUpload(requestBody.length);
                }
            }

            int statusCode = activeConnection.getResponseCode();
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
            long bodySize = reliableBodySize(activeConnection, requestMethod, statusCode);
            URL responseUrl = activeConnection.getURL();
            String finalUrl = responseUrl != null ? responseUrl.toString() : requestUrl;
            return new HopResponse(finalUrl, statusCode, responseHeaderNames, responseHeaderValues, activeInput,
                    bodySize, activeConnection, null, uploaded);
        } catch (Exception exception) {
            clearTrackedConnection(activeConnection);
            activeConnection.disconnect();
            throw exception;
        }
    }

    private HopResponse executeRawHttpHop(String requestUrl, String requestMethod, List<String> requestHeaderNames,
            List<String> requestHeaderValues, byte[] requestBody, Proxy customProxy, boolean reportUpload)
            throws Exception {
        URL parsedUrl = new URL(requestUrl);
        String scheme = parsedUrl.getProtocol().toLowerCase(Locale.US);
        if (!"http".equals(scheme) && !"https".equals(scheme)) {
            throw new IOException("HuxerUI HTTP URL must use HTTP or HTTPS");
        }
        boolean isHttps = "https".equals(scheme);
        String rawHost = parsedUrl.getHost();
        if (rawHost == null || rawHost.isEmpty()) {
            throw new IOException("HuxerUI HTTP URL host is missing");
        }
        String connectHost = stripIpv6Brackets(rawHost);
        int port = parsedUrl.getPort() > 0 ? parsedUrl.getPort() : (isHttps ? 443 : 80);
        String hostHeader = formatHostHeader(connectHost, port, isHttps);

        Proxy effectiveProxy = resolveSocketProxy(parsedUrl, customProxy);
        boolean useAbsoluteUri = false;
        Socket activeSocket = null;

        try {
            if (effectiveProxy.type() == Proxy.Type.DIRECT) {
                Socket plain = new Socket();
                if (!registerSocket(plain)) {
                    closeSocket(plain);
                    return null;
                }
                plain.connect(new InetSocketAddress(connectHost, port), remainingTimeoutMillis());
                plain.setSoTimeout(remainingTimeoutMillis());
                activeSocket = plain;
            } else if (effectiveProxy.type() == Proxy.Type.SOCKS) {
                Socket plain = new Socket(effectiveProxy);
                if (!registerSocket(plain)) {
                    closeSocket(plain);
                    return null;
                }
                plain.connect(InetSocketAddress.createUnresolved(connectHost, port), remainingTimeoutMillis());
                plain.setSoTimeout(remainingTimeoutMillis());
                activeSocket = plain;
            } else if (effectiveProxy.type() == Proxy.Type.HTTP) {
                SocketAddress proxyAddress = effectiveProxy.address();
                if (!(proxyAddress instanceof InetSocketAddress)) {
                    throw new IOException("HuxerUI HTTP proxy address is invalid");
                }
                InetSocketAddress proxySocketAddress = (InetSocketAddress) proxyAddress;
                if (proxySocketAddress.isUnresolved()) {
                    proxySocketAddress = new InetSocketAddress(proxySocketAddress.getHostString(),
                            proxySocketAddress.getPort());
                }
                Socket plain = new Socket();
                if (!registerSocket(plain)) {
                    closeSocket(plain);
                    return null;
                }
                plain.connect(proxySocketAddress, remainingTimeoutMillis());
                plain.setSoTimeout(remainingTimeoutMillis());
                if (isHttps) {
                    performHttpConnectTunnel(plain, connectHost, port);
                } else {
                    useAbsoluteUri = true;
                }
                activeSocket = plain;
            } else {
                throw new IOException("HuxerUI HTTP proxy type is unsupported");
            }

            if (isHttps) {
                SSLSocketFactory sslFactory = HttpsURLConnection.getDefaultSSLSocketFactory();
                SSLSocket sslSocket = (SSLSocket) sslFactory.createSocket(activeSocket, connectHost, port, true);
                if (!registerSocket(sslSocket)) {
                    closeSocket(sslSocket);
                    return null;
                }
                activeSocket = sslSocket;
                sslSocket.setSoTimeout(remainingTimeoutMillis());
                sslSocket.startHandshake();
                HostnameVerifier verifier = HttpsURLConnection.getDefaultHostnameVerifier();
                if (!verifier.verify(connectHost, sslSocket.getSession())) {
                    throw new SSLPeerUnverifiedException(
                            "HuxerUI HTTP TLS hostname verification failed for " + connectHost);
                }
            }

            String path = parsedUrl.getPath();
            if (path == null || path.isEmpty()) {
                path = "/";
            }
            String pathAndQuery = parsedUrl.getQuery() == null ? path : path + "?" + parsedUrl.getQuery();
            String requestTarget = useAbsoluteUri ? ("http://" + hostHeader + pathAndQuery) : pathAndQuery;

            boolean hasHost = false;
            boolean hasConnection = false;
            boolean hasContentLength = false;
            for (String headerName : requestHeaderNames) {
                if ("Host".equalsIgnoreCase(headerName)) {
                    hasHost = true;
                } else if ("Connection".equalsIgnoreCase(headerName)) {
                    hasConnection = true;
                } else if ("Content-Length".equalsIgnoreCase(headerName)) {
                    hasContentLength = true;
                }
            }

            StringBuilder requestHead = new StringBuilder();
            requestHead.append(requestMethod).append(' ').append(requestTarget).append(" HTTP/1.1\r\n");
            if (!hasHost) {
                requestHead.append("Host: ").append(hostHeader).append("\r\n");
            }
            for (int index = 0; index < requestHeaderNames.size(); ++index) {
                requestHead.append(requestHeaderNames.get(index))
                        .append(": ")
                        .append(requestHeaderValues.get(index))
                        .append("\r\n");
            }
            if (!hasConnection) {
                requestHead.append("Connection: close\r\n");
            }
            if (!hasContentLength && (requestBody.length != 0 ||
                    (!"GET".equals(requestMethod) && !"HEAD".equals(requestMethod) &&
                            !"OPTIONS".equals(requestMethod)))) {
                requestHead.append("Content-Length: ").append(requestBody.length).append("\r\n");
            }
            requestHead.append("\r\n");

            OutputStream output = activeSocket.getOutputStream();
            output.write(requestHead.toString().getBytes(StandardCharsets.UTF_8));
            boolean uploaded = false;
            if (requestBody.length != 0) {
                output.write(requestBody);
                uploaded = true;
            }
            output.flush();
            if (uploaded && reportUpload) {
                publishUpload(requestBody.length);
            }

            BufferedInputStream buffered = new BufferedInputStream(activeSocket.getInputStream(), 8192);
            int statusCode;
            List<String> responseHeaderNames;
            List<String> responseHeaderValues;
            while (true) {
                activeSocket.setSoTimeout(remainingTimeoutMillis());
                String statusLine = readAsciiLine(buffered);
                if (statusLine == null) {
                    throw new IOException("HuxerUI HTTP server closed connection before status line");
                }
                statusCode = parseStatusCode(statusLine);
                responseHeaderNames = new ArrayList<>();
                responseHeaderValues = new ArrayList<>();
                readHeaders(buffered, responseHeaderNames, responseHeaderValues);
                if (statusCode >= 100 && statusCode < 200 && statusCode != 101) {
                    continue;
                }
                break;
            }

            boolean noBody = "HEAD".equals(requestMethod) || (statusCode >= 100 && statusCode < 200) ||
                    statusCode == 204 || statusCode == 304;
            boolean hasContentEncoding = false;
            boolean chunked = false;
            boolean otherTransferEncoding = false;
            long contentLength = -1L;
            for (int index = 0; index < responseHeaderNames.size(); ++index) {
                String name = responseHeaderNames.get(index);
                String value = responseHeaderValues.get(index);
                if ("Content-Encoding".equalsIgnoreCase(name) && !value.isEmpty()) {
                    hasContentEncoding = true;
                } else if ("Transfer-Encoding".equalsIgnoreCase(name) && !value.isEmpty()) {
                    for (String token : value.split(",")) {
                        String trimmed = token.trim().toLowerCase(Locale.US);
                        if (trimmed.isEmpty() || "identity".equals(trimmed)) {
                            continue;
                        }
                        if ("chunked".equals(trimmed)) {
                            chunked = true;
                        } else {
                            otherTransferEncoding = true;
                        }
                    }
                } else if ("Content-Length".equalsIgnoreCase(name)) {
                    long parsedLength = parseContentLengthValue(value);
                    if (contentLength >= 0L && contentLength != parsedLength) {
                        throw new IOException("HuxerUI HTTP conflicting Content-Length response headers");
                    }
                    contentLength = parsedLength;
                }
            }

            if (otherTransferEncoding && !chunked) {
                throw new IOException("HuxerUI HTTP unsupported Transfer-Encoding response header");
            }

            InputStream bodyStream;
            long reliableSize;
            if (noBody) {
                bodyStream = null;
                reliableSize = 0L;
            } else if (chunked) {
                bodyStream = new ChunkedInputStream(buffered);
                reliableSize = -1L;
            } else if (contentLength >= 0L) {
                bodyStream = contentLength == 0L ? null : new FixedLengthInputStream(buffered, contentLength);
                reliableSize = hasContentEncoding ? -1L : contentLength;
            } else {
                bodyStream = buffered;
                reliableSize = -1L;
            }

            return new HopResponse(requestUrl, statusCode, responseHeaderNames, responseHeaderValues, bodyStream,
                    reliableSize, null, activeSocket, uploaded);
        } catch (Exception exception) {
            if (activeSocket != null) {
                clearTrackedSocket(activeSocket);
                closeSocket(activeSocket);
            }
            throw exception;
        }
    }

    private void performHttpConnectTunnel(Socket plain, String connectHost, int port) throws IOException {
        String authority = formatAuthority(connectHost, port);
        String connectRequest = "CONNECT " + authority + " HTTP/1.1\r\n" +
                "Host: " + authority + "\r\n" +
                "Proxy-Connection: Keep-Alive\r\n\r\n";
        OutputStream output = plain.getOutputStream();
        output.write(connectRequest.getBytes(StandardCharsets.ISO_8859_1));
        output.flush();

        // Read directly from the unbuffered socket stream so no TLS record bytes are over-read.
        InputStream rawInput = plain.getInputStream();
        plain.setSoTimeout(remainingTimeoutMillis());
        String statusLine = readAsciiLineUnbuffered(rawInput);
        if (statusLine == null) {
            throw new IOException("HuxerUI HTTP proxy closed connection during CONNECT");
        }
        int connectStatus = parseStatusCode(statusLine);
        int headerCount = 0;
        int totalBytes = statusLine.length();
        while (true) {
            plain.setSoTimeout(remainingTimeoutMillis());
            String line = readAsciiLineUnbuffered(rawInput);
            if (line == null) {
                throw new IOException("HuxerUI HTTP proxy closed connection during CONNECT headers");
            }
            if (line.isEmpty()) {
                break;
            }
            totalBytes += line.length();
            if (++headerCount > MAX_HEADER_COUNT || totalBytes > MAX_TOTAL_HEADER_BYTES) {
                throw new IOException("HuxerUI HTTP proxy CONNECT headers exceeded size limit");
            }
        }
        if (connectStatus < 200 || connectStatus >= 300) {
            throw new IOException("HuxerUI HTTP proxy CONNECT failed with status " + connectStatus);
        }
    }

    private Proxy resolveSocketProxy(URL targetUrl, Proxy customProxy) {
        if (proxyMode == PROXY_MODE_DIRECT) {
            return Proxy.NO_PROXY;
        }
        if (proxyMode == PROXY_MODE_CUSTOM) {
            return customProxy;
        }
        ProxySelector selector = ProxySelector.getDefault();
        if (selector == null) {
            return Proxy.NO_PROXY;
        }
        try {
            URI uri = targetUrl.toURI();
            List<Proxy> proxies = selector.select(uri);
            if (proxies != null) {
                for (Proxy candidate : proxies) {
                    if (candidate != null) {
                        return candidate;
                    }
                }
            }
        } catch (Exception ignored) {
        }
        return Proxy.NO_PROXY;
    }

    private boolean registerSocket(Socket nextSocket) {
        synchronized (workLock) {
            if (finished.get()) {
                return false;
            }
            socket = nextSocket;
            return true;
        }
    }

    private void clearTrackedConnection(HttpURLConnection target) {
        synchronized (workLock) {
            if (connection == target) {
                connection = null;
            }
        }
    }

    private void clearTrackedSocket(Socket target) {
        synchronized (workLock) {
            if (socket == target) {
                socket = null;
            }
        }
    }

    private void clearHopResources(HopResponse hop) {
        synchronized (workLock) {
            if (hop.connection != null && connection == hop.connection) {
                connection = null;
            }
            if (hop.socket != null && socket == hop.socket) {
                socket = null;
            }
        }
        hop.closeAll();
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
            Socket activeSocket;
            synchronized (workLock) {
                if (finished.get()) {
                    return;
                }
                source = input;
                activeSocket = socket;
            }
            if (source == null) {
                finishComplete();
                return;
            }
            if (activeSocket != null && timeoutMillis > 0L) {
                activeSocket.setSoTimeout(remainingTimeoutMillis());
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

    private int remainingTimeoutMillis() throws SocketTimeoutException {
        if (timeoutMillis <= 0L) {
            return 0;
        }
        long remainingNanos = deadlineNanos - System.nanoTime();
        if (remainingNanos <= 0L) {
            throw new SocketTimeoutException("HuxerUI HTTP request timed out");
        }
        long remainingMs = (remainingNanos + 999_999L) / 1_000_000L;
        return (int) Math.min(Math.max(remainingMs, 1L), Integer.MAX_VALUE);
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

    private void finishUnsupported(String message) {
        finish(RESULT_UNSUPPORTED, message, false);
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
        Socket activeSocket;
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
            activeSocket = socket;
            socket = null;
        }
        if (interrupt && activeWorker != null) {
            activeWorker.cancel(true);
        }
        if (activeTimeout != null) {
            activeTimeout.cancel(false);
        }
        closeInput(activeInput);
        closeSocket(activeSocket);
        if (activeConnection != null) {
            activeConnection.disconnect();
        }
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

    private static void closeSocket(Socket activeSocket) {
        if (activeSocket != null) {
            try {
                activeSocket.close();
            } catch (IOException ignored) {
            }
        }
    }

    private static boolean isHttpUrlConnectionMethod(String method) {
        return "GET".equals(method) || "HEAD".equals(method) || "POST".equals(method) ||
                "PUT".equals(method) || "DELETE".equals(method) || "OPTIONS".equals(method);
    }

    private static boolean isRedirectStatus(int statusCode) {
        return statusCode == 301 || statusCode == 302 || statusCode == 303 || statusCode == 307 || statusCode == 308;
    }

    private static boolean redirectPreservesBody(int statusCode, String method) {
        if (statusCode == 303) {
            return false;
        }
        if (statusCode == 301 || statusCode == 302) {
            return !"POST".equals(method);
        }
        return statusCode == 307 || statusCode == 308;
    }

    private static String redirectMethod(int statusCode, String method) {
        if (statusCode == 303) {
            return "HEAD".equals(method) ? "HEAD" : "GET";
        }
        if ((statusCode == 301 || statusCode == 302) && "POST".equals(method)) {
            return "GET";
        }
        return method;
    }

    private static String findFirstHeaderValue(List<String> names, List<String> values, String target) {
        for (int index = 0; index < names.size(); ++index) {
            if (target.equalsIgnoreCase(names.get(index))) {
                return values.get(index);
            }
        }
        return null;
    }

    private static void stripHeaders(List<String> names, List<String> values, boolean credentials) {
        for (int index = names.size() - 1; index >= 0; --index) {
            String name = names.get(index);
            boolean remove = credentials ? isSensitiveHeader(name) : isBodyHeader(name);
            if (remove) {
                names.remove(index);
                values.remove(index);
            }
        }
    }

    private static boolean isSensitiveHeader(String name) {
        return "Authorization".equalsIgnoreCase(name) || "Proxy-Authorization".equalsIgnoreCase(name) ||
                "Cookie".equalsIgnoreCase(name);
    }

    private static boolean isBodyHeader(String name) {
        return "Content-Length".equalsIgnoreCase(name) || "Content-Type".equalsIgnoreCase(name) ||
                "Content-Encoding".equalsIgnoreCase(name) || "Content-Language".equalsIgnoreCase(name) ||
                "Content-Location".equalsIgnoreCase(name) || "Transfer-Encoding".equalsIgnoreCase(name);
    }

    private static String resolveRedirectUrl(String baseUrl, String location) throws IOException {
        URL resolved = new URL(new URL(baseUrl), location);
        String protocol = resolved.getProtocol().toLowerCase(Locale.US);
        if (!"http".equals(protocol) && !"https".equals(protocol)) {
            throw new IOException("HuxerUI HTTP redirect target must use HTTP or HTTPS");
        }
        String text = resolved.toString();
        int fragment = text.indexOf('#');
        return fragment >= 0 ? text.substring(0, fragment) : text;
    }

    private static boolean sameOrigin(String firstUrl, String secondUrl) {
        try {
            URL first = new URL(firstUrl);
            URL second = new URL(secondUrl);
            String firstScheme = first.getProtocol().toLowerCase(Locale.US);
            String secondScheme = second.getProtocol().toLowerCase(Locale.US);
            if (!firstScheme.equals(secondScheme)) {
                return false;
            }
            String firstHost = first.getHost().toLowerCase(Locale.US);
            String secondHost = second.getHost().toLowerCase(Locale.US);
            if (!firstHost.equals(secondHost)) {
                return false;
            }
            int firstPort = first.getPort() > 0 ? first.getPort() : ("https".equals(firstScheme) ? 443 : 80);
            int secondPort = second.getPort() > 0 ? second.getPort() : ("https".equals(secondScheme) ? 443 : 80);
            return firstPort == secondPort;
        } catch (Exception ignored) {
            return false;
        }
    }

    private static Proxy parseCustomProxy(String rawProxyUrl) throws IOException {
        if (rawProxyUrl == null || rawProxyUrl.isEmpty()) {
            throw new IOException("HuxerUI Android HTTP custom proxy URL is empty");
        }
        int schemeEnd = rawProxyUrl.indexOf("://");
        if (schemeEnd <= 0) {
            throw new IOException("HuxerUI Android HTTP custom proxy URL is missing a scheme");
        }
        String scheme = rawProxyUrl.substring(0, schemeEnd).toLowerCase(Locale.US);
        Proxy.Type type;
        if ("http".equals(scheme)) {
            type = Proxy.Type.HTTP;
        } else if ("socks".equals(scheme) || "socks5".equals(scheme) || "socks5h".equals(scheme)) {
            type = Proxy.Type.SOCKS;
        } else {
            return null;
        }
        String authority = rawProxyUrl.substring(schemeEnd + 3);
        if (authority.endsWith("/")) {
            authority = authority.substring(0, authority.length() - 1);
        }
        if (authority.isEmpty() || authority.indexOf('/') >= 0 || authority.indexOf('?') >= 0 ||
                authority.indexOf('#') >= 0 || authority.indexOf('@') >= 0) {
            throw new IOException("HuxerUI Android HTTP custom proxy URL is invalid");
        }
        String host;
        String portText;
        if (authority.startsWith("[")) {
            int close = authority.indexOf(']');
            if (close <= 1 || close + 2 >= authority.length() || authority.charAt(close + 1) != ':') {
                throw new IOException("HuxerUI Android HTTP custom proxy IPv6 host or port is invalid");
            }
            host = authority.substring(1, close);
            portText = authority.substring(close + 2);
        } else {
            int colon = authority.indexOf(':');
            if (colon <= 0 || authority.indexOf(':', colon + 1) >= 0) {
                throw new IOException("HuxerUI Android HTTP custom proxy host or port is invalid");
            }
            host = authority.substring(0, colon);
            portText = authority.substring(colon + 1);
        }
        int port;
        try {
            port = Integer.parseInt(portText);
        } catch (NumberFormatException exception) {
            throw new IOException("HuxerUI Android HTTP custom proxy port is invalid");
        }
        if (port < 1 || port > 65535) {
            throw new IOException("HuxerUI Android HTTP custom proxy port is out of range");
        }
        return new Proxy(type, new InetSocketAddress(host, port));
    }

    private static String stripIpv6Brackets(String host) {
        if (host.startsWith("[") && host.endsWith("]") && host.length() > 2) {
            return host.substring(1, host.length() - 1);
        }
        return host;
    }

    private static String formatAuthority(String host, int port) {
        if (host.indexOf(':') >= 0) {
            return "[" + host + "]:" + port;
        }
        return host + ":" + port;
    }

    private static String formatHostHeader(String host, int port, boolean isHttps) {
        String formattedHost = host.indexOf(':') >= 0 ? "[" + host + "]" : host;
        int defaultPort = isHttps ? 443 : 80;
        return port == defaultPort ? formattedHost : formattedHost + ":" + port;
    }

    private static String readAsciiLine(InputStream input) throws IOException {
        return readAsciiLineUnbuffered(input);
    }

    private static String readAsciiLineUnbuffered(InputStream input) throws IOException {
        ByteArrayOutputStream line = new ByteArrayOutputStream(128);
        boolean sawAny = false;
        while (true) {
            int value = input.read();
            if (value < 0) {
                if (!sawAny) {
                    return null;
                }
                break;
            }
            sawAny = true;
            if (value == '\n') {
                break;
            }
            if (line.size() >= MAX_HEADER_LINE_LENGTH) {
                throw new IOException("HuxerUI HTTP header line exceeded maximum length");
            }
            line.write(value);
        }
        byte[] bytes = line.toByteArray();
        int length = bytes.length;
        if (length > 0 && bytes[length - 1] == '\r') {
            --length;
        }
        return new String(bytes, 0, length, StandardCharsets.ISO_8859_1);
    }

    private static int parseStatusCode(String statusLine) throws IOException {
        if (!statusLine.startsWith("HTTP/1.") || statusLine.length() < 12 || statusLine.charAt(8) != ' ') {
            throw new IOException("HuxerUI HTTP invalid response status line");
        }
        int codeStart = 9;
        while (codeStart < statusLine.length() && statusLine.charAt(codeStart) == ' ') {
            ++codeStart;
        }
        if (codeStart + 3 > statusLine.length()) {
            throw new IOException("HuxerUI HTTP invalid response status code");
        }
        int code = 0;
        for (int index = 0; index < 3; ++index) {
            char digit = statusLine.charAt(codeStart + index);
            if (digit < '0' || digit > '9') {
                throw new IOException("HuxerUI HTTP invalid response status code");
            }
            code = code * 10 + (digit - '0');
        }
        if (codeStart + 3 < statusLine.length() && statusLine.charAt(codeStart + 3) != ' ') {
            throw new IOException("HuxerUI HTTP invalid response status line");
        }
        return code;
    }

    private static void readHeaders(InputStream input, List<String> names, List<String> values) throws IOException {
        int totalBytes = 0;
        while (true) {
            String line = readAsciiLine(input);
            if (line == null) {
                throw new IOException("HuxerUI HTTP server closed connection before end of headers");
            }
            if (line.isEmpty()) {
                return;
            }
            totalBytes += line.length();
            if (names.size() >= MAX_HEADER_COUNT || totalBytes > MAX_TOTAL_HEADER_BYTES) {
                throw new IOException("HuxerUI HTTP response headers exceeded size limit");
            }
            int colon = line.indexOf(':');
            if (colon <= 0) {
                throw new IOException("HuxerUI HTTP malformed response header");
            }
            String name = line.substring(0, colon).trim();
            String value = line.substring(colon + 1).trim();
            if (name.isEmpty()) {
                throw new IOException("HuxerUI HTTP malformed response header");
            }
            names.add(name);
            values.add(value);
        }
    }

    private static long parseContentLengthValue(String value) throws IOException {
        if (value == null || value.isEmpty()) {
            throw new IOException("HuxerUI HTTP invalid Content-Length header");
        }
        long parsed = 0L;
        for (int index = 0; index < value.length(); ++index) {
            char digit = value.charAt(index);
            if (digit < '0' || digit > '9') {
                throw new IOException("HuxerUI HTTP invalid Content-Length header");
            }
            int d = digit - '0';
            if (parsed > (Long.MAX_VALUE - d) / 10L) {
                throw new IOException("HuxerUI HTTP Content-Length header overflow");
            }
            parsed = parsed * 10L + d;
        }
        return parsed;
    }

    private static long reliableBodySize(HttpURLConnection activeConnection, String requestMethod, int statusCode) {
        if ("HEAD".equals(requestMethod) || (statusCode >= 100 && statusCode < 200) || statusCode == 204 ||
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

    private static final class HopResponse {
        final String finalUrl;
        final int statusCode;
        final List<String> headerNames;
        final List<String> headerValues;
        final InputStream inputStream;
        final long bodySize;
        final HttpURLConnection connection;
        final Socket socket;
        final boolean uploaded;

        HopResponse(String finalUrl, int statusCode, List<String> headerNames, List<String> headerValues,
                InputStream inputStream, long bodySize, HttpURLConnection connection, Socket socket, boolean uploaded) {
            this.finalUrl = finalUrl;
            this.statusCode = statusCode;
            this.headerNames = headerNames;
            this.headerValues = headerValues;
            this.inputStream = inputStream;
            this.bodySize = bodySize;
            this.connection = connection;
            this.socket = socket;
            this.uploaded = uploaded;
        }

        void closeAll() {
            closeInput(inputStream);
            closeSocket(socket);
            if (connection != null) {
                connection.disconnect();
            }
        }
    }

    private static final class FixedLengthInputStream extends InputStream {
        private final InputStream delegate;
        private long remaining;
        private boolean closed;

        FixedLengthInputStream(InputStream delegate, long contentLength) {
            this.delegate = delegate;
            this.remaining = contentLength;
        }

        @Override
        public int read() throws IOException {
            byte[] single = new byte[1];
            int count = read(single, 0, 1);
            return count < 0 ? -1 : (single[0] & 0xFF);
        }

        @Override
        public int read(byte[] buffer, int offset, int length) throws IOException {
            if (closed) {
                throw new IOException("HuxerUI HTTP stream is closed");
            }
            if (length == 0) {
                return 0;
            }
            if (remaining == 0L) {
                return -1;
            }
            int toRead = (int) Math.min(length, remaining);
            int count = delegate.read(buffer, offset, toRead);
            if (count < 0) {
                throw new IOException("HuxerUI HTTP truncated response body");
            }
            remaining -= count;
            return count;
        }

        @Override
        public void close() throws IOException {
            closed = true;
            delegate.close();
        }
    }

    private static final class ChunkedInputStream extends InputStream {
        private final InputStream delegate;
        private long remainingInChunk;
        private boolean needChunkCrlf;
        private boolean eof;
        private boolean closed;

        ChunkedInputStream(InputStream delegate) {
            this.delegate = delegate;
        }

        @Override
        public int read() throws IOException {
            byte[] single = new byte[1];
            int count = read(single, 0, 1);
            return count < 0 ? -1 : (single[0] & 0xFF);
        }

        @Override
        public int read(byte[] buffer, int offset, int length) throws IOException {
            if (closed) {
                throw new IOException("HuxerUI HTTP stream is closed");
            }
            if (length == 0) {
                return 0;
            }
            if (eof) {
                return -1;
            }
            while (remainingInChunk == 0L) {
                if (needChunkCrlf) {
                    String trailing = readAsciiLine(delegate);
                    if (trailing == null || !trailing.isEmpty()) {
                        throw new IOException("HuxerUI HTTP invalid chunk delimiter");
                    }
                    needChunkCrlf = false;
                }
                String sizeLine = readAsciiLine(delegate);
                if (sizeLine == null) {
                    throw new IOException("HuxerUI HTTP truncated chunked response body");
                }
                int extension = sizeLine.indexOf(';');
                String hexText = (extension >= 0 ? sizeLine.substring(0, extension) : sizeLine).trim();
                if (hexText.isEmpty()) {
                    throw new IOException("HuxerUI HTTP invalid chunk size");
                }
                long chunkSize = parseHexChunkSize(hexText);
                if (chunkSize == 0L) {
                    consumeTrailers();
                    eof = true;
                    return -1;
                }
                remainingInChunk = chunkSize;
            }

            int toRead = (int) Math.min(length, remainingInChunk);
            int count = delegate.read(buffer, offset, toRead);
            if (count < 0) {
                throw new IOException("HuxerUI HTTP truncated chunked response body");
            }
            remainingInChunk -= count;
            if (remainingInChunk == 0L) {
                needChunkCrlf = true;
            }
            return count;
        }

        private void consumeTrailers() throws IOException {
            int trailerLines = 0;
            int totalBytes = 0;
            while (true) {
                String line = readAsciiLine(delegate);
                if (line == null) {
                    throw new IOException("HuxerUI HTTP truncated chunked trailers");
                }
                if (line.isEmpty()) {
                    return;
                }
                totalBytes += line.length();
                if (++trailerLines > MAX_HEADER_COUNT || totalBytes > MAX_TOTAL_HEADER_BYTES) {
                    throw new IOException("HuxerUI HTTP chunked trailers exceeded size limit");
                }
            }
        }

        private static long parseHexChunkSize(String hexText) throws IOException {
            long value = 0L;
            for (int index = 0; index < hexText.length(); ++index) {
                int digit = Character.digit(hexText.charAt(index), 16);
                if (digit < 0) {
                    throw new IOException("HuxerUI HTTP invalid chunk size");
                }
                if (value > (Long.MAX_VALUE - digit) / 16L) {
                    throw new IOException("HuxerUI HTTP chunk size overflow");
                }
                value = value * 16L + digit;
            }
            return value;
        }

        @Override
        public void close() throws IOException {
            closed = true;
            delegate.close();
        }
    }

    private static native void nativeUpload(long nativeHandle, long transferredBytes);

    private static native void nativeResponse(long nativeHandle, String url, int statusCode, String[] headerNames,
            String[] headerValues, long bodySize);

    private static native void nativeBody(long nativeHandle, byte[] body);

    private static native void nativeTerminal(long nativeHandle, int result, String message);
}

package org.huxerui;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.reflect.Field;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Proxy;
import java.net.ProxySelector;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.SocketAddress;
import java.net.URI;
import java.net.URL;
import java.net.URLConnection;
import java.net.URLStreamHandler;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/** Exercises the production Java request and its JNI callbacks without an Android UI or a live network. */
public final class HuxerUIHttpRequestTest {
    private static final Map<Long, Fixture> fixtures = new ConcurrentHashMap<>();
    private static long nextHandle;

    private static final class Fixture {
        final long handle = ++nextHandle;
        final byte[] expected = new byte[256 * 1024];
        final ByteArrayOutputStream received = new ByteArrayOutputStream();
        final CountDownLatch headers = new CountDownLatch(1);
        final CountDownLatch terminal = new CountDownLatch(1);
        final CountDownLatch readEntered = new CountDownLatch(1);
        final CountDownLatch inputEntered = new CountDownLatch(1);
        final CountDownLatch bodyEntered = new CountDownLatch(1);
        final CountDownLatch closed = new CountDownLatch(1);
        final AtomicInteger callbackDepth = new AtomicInteger();
        final AtomicInteger reads = new AtomicInteger();
        final AtomicInteger bodyChunks = new AtomicInteger();
        final AtomicInteger terminals = new AtomicInteger();
        final AtomicLong uploadedBytes = new AtomicLong();
        final AtomicReference<String> failure = new AtomicReference<>();
        final HuxerUIHttpRequest request;
        volatile CountDownLatch readGate;
        volatile CountDownLatch inputGate;
        volatile CountDownLatch bodyGate;
        volatile boolean automatic;
        volatile boolean crossThread;
        volatile boolean disconnected;
        volatile String responseUrl;
        volatile int statusCode;
        volatile String[] responseHeaderNames = new String[0];
        volatile String[] responseHeaderValues = new String[0];
        volatile long responseBodySize = -1L;
        volatile int result = -1;
        volatile String terminalMessage;
        int offset;

        Fixture(long timeout) {
            for (int i = 0; i < expected.length; ++i) expected[i] = (byte) ((i / 4) >>> ((i % 4) * 8));
            fixtures.put(handle, this);
            request = new HuxerUIHttpRequest(handle, "http://fixture/" + handle, "GET", new String[0],
                    new String[0], new byte[0], timeout);
        }

        Fixture(String url, String method, String[] headerNames, String[] headerValues, byte[] body, long timeout,
                int proxyMode, String proxyUrl, int redirectPolicy) {
            fixtures.put(handle, this);
            request = new HuxerUIHttpRequest(handle, url, method, headerNames, headerValues, body, timeout,
                    proxyMode, proxyUrl, redirectPolicy);
        }

        String headerValue(String targetName) {
            for (int i = 0; i < responseHeaderNames.length; ++i) {
                if (targetName.equalsIgnoreCase(responseHeaderNames[i])) {
                    return responseHeaderValues[i];
                }
            }
            return null;
        }

        final InputStream input = new InputStream() {
            @Override public int read() { throw new AssertionError("Expected a bulk read"); }

            @Override public int read(byte[] buffer, int start, int length) throws IOException {
                reads.incrementAndGet();
                if (callbackDepth.get() != 0) failure.compareAndSet(null, "Read overtook the preceding callback");
                readEntered.countDown();
                awaitUninterruptibly(readGate);
                if (closed.getCount() == 0) throw new IOException("Closed test stream");
                if (offset == expected.length) return -1;
                int count = Math.min(Math.min(length, 1024), expected.length - offset);
                System.arraycopy(expected, offset, buffer, start, count);
                offset += count;
                return count;
            }

            @Override public void close() {
                closed.countDown();
                if (readGate != null) readGate.countDown();
            }
        };

        URLConnection connection(URL url) {
            return new HttpURLConnection(url) {
                @Override public void connect() {}
                @Override public boolean usingProxy() { return false; }
                @Override public void disconnect() { disconnected = true; }
                @Override public int getResponseCode() { return 200; }
                @Override public Map<String, List<String>> getHeaderFields() { return Collections.emptyMap(); }
                @Override public String getHeaderField(String name) {
                    return name.equals("Content-Length") ? Integer.toString(expected.length) : null;
                }
                @Override public InputStream getInputStream() {
                    inputEntered.countDown();
                    awaitUninterruptibly(inputGate);
                    return input;
                }
            };
        }

        void demand() {
            if (!automatic) return;
            if (!crossThread) {
                request.read();
                return;
            }
            CountDownLatch returned = new CountDownLatch(1);
            Thread caller = new Thread(() -> {
                request.read();
                returned.countDown();
            });
            caller.start();
            try {
                check(returned.await(2, TimeUnit.SECONDS), "Read demand blocked inside a callback");
            } catch (InterruptedException exception) {
                failure.compareAndSet(null, "Interrupted demand");
            }
        }
    }

    @FunctionalInterface
    private interface SocketHandler {
        void handle(Socket client, String request) throws Exception;
    }

    private static final class LoopbackServer implements AutoCloseable {
        final ServerSocket server;
        final List<String> requests = Collections.synchronizedList(new ArrayList<>());
        final Thread thread;
        volatile boolean stopping;

        LoopbackServer(List<SocketHandler> handlers) throws IOException {
            server = new ServerSocket(0, 16, InetAddress.getByName("127.0.0.1"));
            thread = new Thread(() -> {
                for (SocketHandler handler : handlers) {
                    try (Socket client = server.accept()) {
                        client.setSoTimeout(3000);
                        String rawRequest = readHttpRequest(client.getInputStream());
                        requests.add(rawRequest);
                        handler.handle(client, rawRequest);
                    } catch (Exception ignored) {
                        if (stopping) {
                            return;
                        }
                    }
                }
            });
            thread.setDaemon(true);
            thread.start();
        }

        int port() {
            return server.getLocalPort();
        }

        String url(String path) {
            return "http://127.0.0.1:" + port() + path;
        }

        @Override
        public void close() {
            stopping = true;
            try {
                server.close();
            } catch (IOException ignored) {
            }
            try {
                thread.join(2000);
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
            }
        }
    }

    private static final class LoopbackSocks5Server implements AutoCloseable {
        final ServerSocket server;
        final AtomicInteger handshakes = new AtomicInteger();
        final Thread thread;
        volatile boolean stopping;

        LoopbackSocks5Server() throws IOException {
            server = new ServerSocket(0, 8, InetAddress.getByName("127.0.0.1"));
            thread = new Thread(() -> {
                while (!stopping) {
                    try (Socket client = server.accept()) {
                        handleClient(client);
                    } catch (Exception ignored) {
                        if (stopping) {
                            return;
                        }
                    }
                }
            });
            thread.setDaemon(true);
            thread.start();
        }

        int port() {
            return server.getLocalPort();
        }

        private void handleClient(Socket client) throws IOException {
            client.setSoTimeout(3000);
            InputStream in = client.getInputStream();
            OutputStream out = client.getOutputStream();
            int version = in.read();
            int nMethods = in.read();
            if (version != 0x05 || nMethods < 0) return;
            readExact(in, nMethods);
            out.write(new byte[] {0x05, 0x00});
            out.flush();

            byte[] header = readExact(in, 4);
            if (header[0] != 0x05 || header[1] != 0x01) return;
            String host;
            if (header[3] == 0x01) {
                byte[] ip = readExact(in, 4);
                host = (ip[0] & 0xFF) + "." + (ip[1] & 0xFF) + "." + (ip[2] & 0xFF) + "." + (ip[3] & 0xFF);
            } else if (header[3] == 0x03) {
                int len = in.read();
                host = new String(readExact(in, len), StandardCharsets.US_ASCII);
            } else {
                return;
            }
            byte[] portBytes = readExact(in, 2);
            int targetPort = ((portBytes[0] & 0xFF) << 8) | (portBytes[1] & 0xFF);

            try (Socket upstream = new Socket(host, targetPort)) {
                handshakes.incrementAndGet();
                out.write(new byte[] {0x05, 0x00, 0x00, 0x01, 127, 0, 0, 1, portBytes[0], portBytes[1]});
                out.flush();
                Thread forward = new Thread(() -> relay(in, upstream));
                forward.setDaemon(true);
                forward.start();
                relay(upstream.getInputStream(), client);
                try {
                    forward.join(2000);
                } catch (InterruptedException ignored) {
                    Thread.currentThread().interrupt();
                }
            }
        }

        private static byte[] readExact(InputStream in, int length) throws IOException {
            byte[] data = new byte[length];
            int offset = 0;
            while (offset < length) {
                int count = in.read(data, offset, length - offset);
                if (count < 0) throw new IOException("Unexpected EOF");
                offset += count;
            }
            return data;
        }

        private static void relay(InputStream from, Socket to) {
            byte[] buf = new byte[4096];
            try {
                OutputStream out = to.getOutputStream();
                int count;
                while ((count = from.read(buf)) >= 0) {
                    out.write(buf, 0, count);
                    out.flush();
                }
                to.shutdownOutput();
            } catch (IOException ignored) {
            }
        }

        @Override
        public void close() {
            stopping = true;
            try {
                server.close();
            } catch (IOException ignored) {
            }
            try {
                thread.join(2000);
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
            }
        }
    }

    private static String readHttpRequest(InputStream in) throws IOException {
        ByteArrayOutputStream buffer = new ByteArrayOutputStream();
        byte[] chunk = new byte[4096];
        int headerEnd = -1;
        int contentLength = 0;
        while (true) {
            int count = in.read(chunk);
            if (count <= 0) break;
            buffer.write(chunk, 0, count);
            byte[] current = buffer.toByteArray();
            if (headerEnd < 0) {
                String text = new String(current, StandardCharsets.ISO_8859_1);
                int idx = text.indexOf("\r\n\r\n");
                if (idx >= 0) {
                    headerEnd = idx + 4;
                    String head = text.substring(0, idx);
                    for (String line : head.split("\r\n")) {
                        int colon = line.indexOf(':');
                        if (colon > 0 && "Content-Length".equalsIgnoreCase(line.substring(0, colon).trim())) {
                            contentLength = Integer.parseInt(line.substring(colon + 1).trim());
                        }
                    }
                }
            }
            if (headerEnd >= 0 && current.length >= headerEnd + contentLength) {
                break;
            }
        }
        return new String(buffer.toByteArray(), StandardCharsets.UTF_8);
    }

    private static void sendResponse(Socket client, int status, String phrase, String extraHeaders, String body)
            throws IOException {
        byte[] bodyBytes = body.getBytes(StandardCharsets.UTF_8);
        String response = "HTTP/1.1 " + status + " " + phrase + "\r\n" +
                extraHeaders +
                "Content-Length: " + bodyBytes.length + "\r\n" +
                "Connection: close\r\n\r\n";
        OutputStream out = client.getOutputStream();
        out.write(response.getBytes(StandardCharsets.ISO_8859_1));
        out.write(bodyBytes);
        out.flush();
    }

    public static void onUpload(long handle, long transferredBytes) {
        Fixture fixture = fixtures.get(handle);
        if (fixture != null) {
            fixture.uploadedBytes.set(transferredBytes);
        }
    }

    public static void onResponse(long handle, String url, int statusCode, String[] headerNames,
            String[] headerValues, long bodySize) {
        Fixture fixture = fixtures.get(handle);
        fixture.callbackDepth.incrementAndGet();
        try {
            fixture.responseUrl = url;
            fixture.statusCode = statusCode;
            fixture.responseHeaderNames = headerNames != null ? headerNames : new String[0];
            fixture.responseHeaderValues = headerValues != null ? headerValues : new String[0];
            fixture.responseBodySize = bodySize;
            fixture.headers.countDown();
            fixture.demand();
        } finally {
            fixture.callbackDepth.decrementAndGet();
        }
    }

    public static void onBody(long handle, byte[] bytes) {
        Fixture fixture = fixtures.get(handle);
        if (fixture.callbackDepth.incrementAndGet() != 1) fixture.failure.set("Overlapping callbacks");
        try {
            fixture.received.write(bytes, 0, bytes.length);
            fixture.bodyChunks.incrementAndGet();
            fixture.demand();
            fixture.bodyEntered.countDown();
            awaitUninterruptibly(fixture.bodyGate);
        } finally {
            fixture.callbackDepth.decrementAndGet();
        }
    }

    public static void onTerminal(long handle, int result, String message) {
        Fixture fixture = fixtures.get(handle);
        fixture.result = result;
        fixture.terminalMessage = message;
        fixture.terminals.incrementAndGet();
        fixture.terminal.countDown();
    }

    private static void awaitUninterruptibly(CountDownLatch gate) {
        if (gate == null) return;
        boolean interrupted = false;
        for (;;) {
            try {
                if (!gate.await(5, TimeUnit.SECONDS)) throw new AssertionError("Test gate timed out");
                break;
            } catch (InterruptedException ignored) {
                interrupted = true;
            }
        }
        if (interrupted) Thread.currentThread().interrupt();
    }

    private static void check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    private static void await(CountDownLatch latch, String message) throws InterruptedException {
        check(latch.await(3, TimeUnit.SECONDS), message);
    }

    private static void verifyWebDavPropfindAndMkcol() throws Exception {
        String xmlRequest = "<?xml version=\"1.0\"?><D:propfind xmlns:D=\"DAV:\"><D:allprop/></D:propfind>";
        String xmlResponse = "<?xml version=\"1.0\"?><D:multistatus xmlns:D=\"DAV:\"/>";
        String patchBody = "{\"op\":\"replace\"}";
        try (LoopbackServer server = new LoopbackServer(Arrays.asList(
                (client, req) -> sendResponse(client, 207, "Multi-Status", "Content-Type: application/xml\r\n",
                        xmlResponse),
                (client, req) -> sendResponse(client, 201, "Created", "", ""),
                (client, req) -> sendResponse(client, 200, "OK", "", "patched"),
                (client, req) -> sendResponse(client, 301, "Moved Permanently", "Location: /dav/\r\n", ""),
                (client, req) -> sendResponse(client, 207, "Multi-Status", "", xmlResponse)
        ))) {
            Fixture propfind = new Fixture(server.url("/dav/"), "PROPFIND",
                    new String[] {"Depth", "Content-Type"}, new String[] {"1", "application/xml"},
                    xmlRequest.getBytes(StandardCharsets.UTF_8), 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_FOLLOW);
            propfind.automatic = true;
            propfind.request.start();
            await(propfind.terminal, "PROPFIND did not complete");
            check(propfind.result == 0, "PROPFIND failed: " + propfind.terminalMessage);
            check(propfind.statusCode == 207, "Expected 207, got " + propfind.statusCode);
            check(propfind.uploadedBytes.get() == xmlRequest.length(), "Upload progress mismatch");
            check(xmlResponse.equals(new String(propfind.received.toByteArray(), StandardCharsets.UTF_8)),
                    "PROPFIND body mismatch");

            Fixture mkcol = new Fixture(server.url("/dav/sub"), "MKCOL",
                    new String[0], new String[0], new byte[0], 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_FOLLOW);
            mkcol.automatic = true;
            mkcol.request.start();
            await(mkcol.terminal, "MKCOL did not complete");
            check(mkcol.result == 0, "MKCOL failed: " + mkcol.terminalMessage);
            check(mkcol.statusCode == 201, "Expected 201, got " + mkcol.statusCode);
            check(mkcol.received.size() == 0, "MKCOL body should be empty");

            Fixture patch = new Fixture(server.url("/items/1"), "PATCH",
                    new String[] {"Content-Type"}, new String[] {"application/json"},
                    patchBody.getBytes(StandardCharsets.UTF_8), 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_FOLLOW);
            patch.automatic = true;
            patch.request.start();
            await(patch.terminal, "PATCH did not complete");
            check(patch.result == 0, "PATCH failed: " + patch.terminalMessage);
            check("patched".equals(new String(patch.received.toByteArray(), StandardCharsets.UTF_8)),
                    "PATCH body mismatch");

            Fixture sameOriginPropfind = new Fixture(server.url("/dav"), "PROPFIND",
                    new String[] {"Authorization", "Depth"}, new String[] {"Bearer same-secret", "1"},
                    xmlRequest.getBytes(StandardCharsets.UTF_8), 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_SAME_ORIGIN_ONLY);
            sameOriginPropfind.automatic = true;
            sameOriginPropfind.request.start();
            await(sameOriginPropfind.terminal, "Same-origin PROPFIND redirect did not complete");
            check(sameOriginPropfind.result == 0,
                    "Same-origin PROPFIND redirect failed: " + sameOriginPropfind.terminalMessage);
            check(sameOriginPropfind.statusCode == 207, "Expected 207 after same-origin redirect");

            check(server.requests.size() == 5, "Expected 5 requests");
            check(server.requests.get(0).startsWith("PROPFIND /dav/ HTTP/1.1\r\n"), "Wrong PROPFIND line");
            check(server.requests.get(0).contains("Depth: 1\r\n"), "Missing Depth header");
            check(server.requests.get(0).endsWith(xmlRequest), "Missing PROPFIND XML body");
            check(server.requests.get(1).startsWith("MKCOL /dav/sub HTTP/1.1\r\n"), "Wrong MKCOL line");
            check(server.requests.get(2).startsWith("PATCH /items/1 HTTP/1.1\r\n"), "Wrong PATCH line");
            check(server.requests.get(2).endsWith(patchBody), "Missing PATCH body");
            check(server.requests.get(4).startsWith("PROPFIND /dav/ HTTP/1.1\r\n"),
                    "Same-origin redirect lost PROPFIND verb");
            check(server.requests.get(4).contains("Authorization: Bearer same-secret"),
                    "Same-origin redirect should preserve Authorization");
            check(server.requests.get(4).endsWith(xmlRequest),
                    "Same-origin redirect lost PROPFIND body");
        }
    }

    private static void verifyChunkedAndBackpressure() throws Exception {
        byte[] part1 = new byte[40000];
        byte[] part2 = new byte[50000];
        byte[] part3 = "tail-chunk-data".getBytes(StandardCharsets.UTF_8);
        for (int i = 0; i < part1.length; ++i) part1[i] = (byte) (i & 0xFF);
        for (int i = 0; i < part2.length; ++i) part2[i] = (byte) ((i * 7) & 0xFF);
        ByteArrayOutputStream expected = new ByteArrayOutputStream();
        expected.write(part1);
        expected.write(part2);
        expected.write(part3);

        try (LoopbackServer server = new LoopbackServer(Collections.singletonList((client, req) -> {
            OutputStream out = client.getOutputStream();
            out.write(("HTTP/1.1 207 Multi-Status\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n")
                    .getBytes(StandardCharsets.ISO_8859_1));
            out.write((Integer.toHexString(part1.length) + ";ext=1\r\n").getBytes(StandardCharsets.ISO_8859_1));
            out.write(part1);
            out.write("\r\n".getBytes(StandardCharsets.ISO_8859_1));
            out.flush();
            out.write((Integer.toHexString(part2.length) + "\r\n").getBytes(StandardCharsets.ISO_8859_1));
            out.write(part2);
            out.write("\r\n".getBytes(StandardCharsets.ISO_8859_1));
            out.flush();
            out.write((Integer.toHexString(part3.length) + "\r\n").getBytes(StandardCharsets.ISO_8859_1));
            out.write(part3);
            out.write("\r\n0\r\nX-Trailer: done\r\n\r\n".getBytes(StandardCharsets.ISO_8859_1));
            out.flush();
        }))) {
            Fixture fixture = new Fixture(server.url("/chunked"), "PROPFIND",
                    new String[0], new String[0], new byte[0], 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_FOLLOW);
            fixture.request.start();
            await(fixture.headers, "Missing chunked headers");
            check(fixture.statusCode == 207, "Expected 207");
            check(fixture.responseBodySize == -1L, "Chunked response must omit bodySize");
            Thread.sleep(50);
            check(fixture.bodyChunks.get() == 0, "Chunked response delivered data without demand");

            while (fixture.terminal.getCount() > 0) {
                int before = fixture.bodyChunks.get();
                fixture.request.read();
                long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(3);
                while (fixture.bodyChunks.get() == before && fixture.terminal.getCount() > 0) {
                    check(System.nanoTime() < deadline, "Timed out waiting for chunked read");
                    Thread.sleep(5);
                }
            }
            check(fixture.result == 0, "Chunked stream failed: " + fixture.terminalMessage);
            check(Arrays.equals(expected.toByteArray(), fixture.received.toByteArray()),
                    "Decoded chunked payload mismatch");
        }
    }

    private static void verifyManualRedirectAndCrossOriginSecurity() throws Exception {
        try (LoopbackServer target = new LoopbackServer(Collections.singletonList(
                (client, req) -> sendResponse(client, 200, "OK", "", "target-ok")
        ));
             LoopbackServer origin = new LoopbackServer(Arrays.asList(
                (client, req) -> sendResponse(client, 302, "Found", "Location: /manual-next\r\n", "manual-302"),
                (client, req) -> sendResponse(client, 302, "Found",
                        "Location: " + target.url("/after-redirect") + "\r\n", ""),
                (client, req) -> sendResponse(client, 307, "Temporary Redirect",
                        "Location: " + target.url("/forbidden-body") + "\r\n", ""),
                (client, req) -> sendResponse(client, 302, "Found",
                        "Location: " + target.url("/blocked-cross") + "\r\n", "")
        ))) {
            Fixture manual = new Fixture(origin.url("/manual"), "GET",
                    new String[0], new String[0], new byte[0], 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_MANUAL);
            manual.automatic = true;
            manual.request.start();
            await(manual.terminal, "Manual redirect did not finish");
            check(manual.result == 0, "Manual redirect failed: " + manual.terminalMessage);
            check(manual.statusCode == 302, "Expected 302 for manual redirect, got " + manual.statusCode);
            check("/manual-next".equals(manual.headerValue("Location")), "Missing Location header");
            check("manual-302".equals(new String(manual.received.toByteArray(), StandardCharsets.UTF_8)),
                    "Manual 302 body mismatch");

            Fixture crossAuth = new Fixture(origin.url("/cross"), "GET",
                    new String[] {"Authorization", "Cookie", "X-Keep"},
                    new String[] {"Bearer secret-token", "sid=abc", "present"},
                    new byte[0], 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_FOLLOW);
            crossAuth.automatic = true;
            crossAuth.request.start();
            await(crossAuth.terminal, "Cross-origin redirect did not finish");
            check(crossAuth.result == 0, "Cross-origin redirect failed: " + crossAuth.terminalMessage);
            check(crossAuth.statusCode == 200, "Expected 200 after redirect");
            check(target.url("/after-redirect").equals(crossAuth.responseUrl), "Unexpected final URL");
            check(origin.requests.get(1).contains("Authorization: Bearer secret-token"),
                    "Origin should receive Authorization");
            check(!target.requests.get(0).toLowerCase(Locale.US).contains("authorization"),
                    "Cross-origin target leaked Authorization header");
            check(!target.requests.get(0).contains("secret-token"),
                    "Cross-origin target leaked token value");
            check(!target.requests.get(0).toLowerCase(Locale.US).contains("cookie:"),
                    "Cross-origin target leaked Cookie header");
            check(target.requests.get(0).contains("X-Keep: present"), "Non-sensitive header was dropped");

            Fixture crossBody = new Fixture(origin.url("/cross-body"), "PROPFIND",
                    new String[] {"Authorization"}, new String[] {"Bearer secret-token"},
                    "<D:propfind/>".getBytes(StandardCharsets.UTF_8), 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_FOLLOW);
            crossBody.automatic = true;
            crossBody.request.start();
            await(crossBody.terminal, "Cross-origin body redirect did not terminate");
            check(crossBody.result == 1, "Cross-origin body redirect should fail with transport error");

            Fixture sameOriginOnly = new Fixture(origin.url("/same-only"), "GET",
                    new String[0], new String[0], new byte[0], 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_SAME_ORIGIN_ONLY);
            sameOriginOnly.automatic = true;
            sameOriginOnly.request.start();
            await(sameOriginOnly.terminal, "FollowSameOriginOnly cross-origin redirect did not terminate");
            check(sameOriginOnly.result == 1, "FollowSameOriginOnly should reject cross-origin redirect");
            check(target.requests.size() == 1, "Rejected cross-origin hops must not contact target server");
        }
    }

    private static void verifyProxyModesAndSocketCancel() throws Exception {
        CountDownLatch slowHold = new CountDownLatch(1);
        CountDownLatch slowEntered = new CountDownLatch(1);
        ProxySelector previousSelector = ProxySelector.getDefault();
        try (LoopbackServer directTarget = new LoopbackServer(Arrays.asList(
                (client, req) -> sendResponse(client, 200, "OK", "", "direct-get"),
                (client, req) -> sendResponse(client, 207, "Multi-Status", "", "direct-propfind"),
                (client, req) -> sendResponse(client, 207, "Multi-Status", "", "socks5-propfind"),
                (client, req) -> {
                    slowEntered.countDown();
                    awaitUninterruptibly(slowHold);
                },
                (client, req) -> awaitUninterruptibly(slowHold)
        ));
             LoopbackServer httpProxy = new LoopbackServer(Arrays.asList(
                (client, req) -> sendResponse(client, 200, "OK", "", "http-proxy-get"),
                (client, req) -> sendResponse(client, 207, "Multi-Status", "", "http-proxy-propfind"),
                (client, req) -> sendResponse(client, 407, "Proxy Authentication Required", "", "")
        ));
             LoopbackSocks5Server socks5 = new LoopbackSocks5Server()) {

            ProxySelector.setDefault(new ProxySelector() {
                @Override
                public List<Proxy> select(URI uri) {
                    return Collections.singletonList(
                            new Proxy(Proxy.Type.HTTP, new InetSocketAddress("127.0.0.1", 1)));
                }

                @Override
                public void connectFailed(URI uri, SocketAddress sa, IOException ioe) {}
            });

            Fixture directGet = new Fixture(directTarget.url("/direct-get"), "GET",
                    new String[0], new String[0], new byte[0], 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_FOLLOW);
            directGet.automatic = true;
            directGet.request.start();
            await(directGet.terminal, "Direct GET did not finish");
            check(directGet.result == 0, "Direct GET should bypass ProxySelector: " + directGet.terminalMessage);
            check("direct-get".equals(new String(directGet.received.toByteArray(), StandardCharsets.UTF_8)),
                    "Direct GET body mismatch");

            Fixture directPropfind = new Fixture(directTarget.url("/direct-dav"), "PROPFIND",
                    new String[0], new String[0], new byte[0], 3000,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_FOLLOW);
            directPropfind.automatic = true;
            directPropfind.request.start();
            await(directPropfind.terminal, "Direct PROPFIND did not finish");
            check(directPropfind.result == 0, "Direct PROPFIND failed: " + directPropfind.terminalMessage);
            check("direct-propfind".equals(new String(directPropfind.received.toByteArray(), StandardCharsets.UTF_8)),
                    "Direct PROPFIND body mismatch");

            String httpProxyUrl = "http://127.0.0.1:" + httpProxy.port();
            Fixture proxiedGet = new Fixture("http://example.invalid/via-proxy", "GET",
                    new String[0], new String[0], new byte[0], 3000,
                    HuxerUIHttpRequest.PROXY_MODE_CUSTOM, httpProxyUrl, HuxerUIHttpRequest.REDIRECT_FOLLOW);
            proxiedGet.automatic = true;
            proxiedGet.request.start();
            await(proxiedGet.terminal, "HTTP proxied GET did not finish");
            check(proxiedGet.result == 0, "HTTP proxied GET failed: " + proxiedGet.terminalMessage);
            check("http-proxy-get".equals(new String(proxiedGet.received.toByteArray(), StandardCharsets.UTF_8)),
                    "HTTP proxied GET body mismatch");

            Fixture proxiedPropfind = new Fixture("http://example.invalid/dav-proxy", "PROPFIND",
                    new String[0], new String[0], "<D:propfind/>".getBytes(StandardCharsets.UTF_8), 3000,
                    HuxerUIHttpRequest.PROXY_MODE_CUSTOM, httpProxyUrl, HuxerUIHttpRequest.REDIRECT_FOLLOW);
            proxiedPropfind.automatic = true;
            proxiedPropfind.request.start();
            await(proxiedPropfind.terminal, "HTTP proxied PROPFIND did not finish");
            check(proxiedPropfind.result == 0, "HTTP proxied PROPFIND failed: " + proxiedPropfind.terminalMessage);
            check("http-proxy-propfind".equals(
                    new String(proxiedPropfind.received.toByteArray(), StandardCharsets.UTF_8)),
                    "HTTP proxied PROPFIND body mismatch");
            check(httpProxy.requests.get(1).startsWith("PROPFIND http://example.invalid/dav-proxy HTTP/1.1\r\n"),
                    "HTTP proxy PROPFIND must use absolute-form request target");

            Fixture socksPropfind = new Fixture(directTarget.url("/socks-dav"), "PROPFIND",
                    new String[0], new String[0], "<D:propfind/>".getBytes(StandardCharsets.UTF_8), 3000,
                    HuxerUIHttpRequest.PROXY_MODE_CUSTOM, "socks5://127.0.0.1:" + socks5.port(),
                    HuxerUIHttpRequest.REDIRECT_FOLLOW);
            socksPropfind.automatic = true;
            socksPropfind.request.start();
            await(socksPropfind.terminal, "SOCKS5 PROPFIND did not finish");
            check(socksPropfind.result == 0, "SOCKS5 PROPFIND failed: " + socksPropfind.terminalMessage);
            check(socks5.handshakes.get() == 1, "SOCKS5 proxy was not used");
            check("socks5-propfind".equals(new String(socksPropfind.received.toByteArray(), StandardCharsets.UTF_8)),
                    "SOCKS5 PROPFIND body mismatch");

            Fixture canceled = new Fixture(directTarget.url("/slow-cancel"), "PROPFIND",
                    new String[0], new String[0], new byte[0], 0,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_FOLLOW);
            canceled.request.start();
            await(slowEntered, "Slow PROPFIND request did not reach server");
            canceled.request.cancel();
            await(canceled.terminal, "Canceled raw socket request did not terminate");
            check(canceled.result == 3 && canceled.terminals.get() == 1, "Wrong raw socket cancel terminal");

            Fixture timedOut = new Fixture(directTarget.url("/slow-timeout"), "PROPFIND",
                    new String[0], new String[0], new byte[0], 150,
                    HuxerUIHttpRequest.PROXY_MODE_DIRECT, "", HuxerUIHttpRequest.REDIRECT_FOLLOW);
            timedOut.request.start();
            await(timedOut.terminal, "Timed-out raw socket request did not terminate");
            check(timedOut.result == 2 && timedOut.terminals.get() == 1, "Wrong raw socket timeout terminal");

            Fixture connectRejected = new Fixture("https://example.invalid/secure-dav", "PROPFIND",
                    new String[] {"Authorization"}, new String[] {"Bearer never-leak"},
                    "<D:propfind/>".getBytes(StandardCharsets.UTF_8), 3000,
                    HuxerUIHttpRequest.PROXY_MODE_CUSTOM, httpProxyUrl, HuxerUIHttpRequest.REDIRECT_FOLLOW);
            connectRejected.request.start();
            await(connectRejected.terminal, "Rejected CONNECT tunnel did not terminate");
            check(connectRejected.result == 1, "Expected transport error on 407 CONNECT");
            check(httpProxy.requests.get(2).startsWith("CONNECT example.invalid:443 HTTP/1.1\r\n"),
                    "HTTPS through HTTP proxy must issue CONNECT tunnel");
            check(!httpProxy.requests.get(2).contains("never-leak"),
                    "CONNECT request must not leak target Authorization header");
        } finally {
            slowHold.countDown();
            ProxySelector.setDefault(previousSelector);
        }
    }

    private static void verifyReads(boolean crossThread) throws Exception {
        Fixture fixture = new Fixture(0);
        fixture.automatic = true;
        fixture.crossThread = crossThread;
        try {
            fixture.request.start();
            await(fixture.terminal, "Read demand was lost before EOF");
            check(fixture.result == 0, "Unexpected terminal result");
            check(fixture.failure.get() == null, fixture.failure.get());
            check(Arrays.equals(fixture.expected, fixture.received.toByteArray()), "Bytes reordered or lost");
            check(fixture.terminals.get() == 1, "Duplicate terminal callback");
        } finally {
            fixture.request.cancel();
        }
    }

    private static void verifyIdleTermination(boolean timeout) throws Exception {
        Fixture fixture = new Fixture(timeout ? 100 : 0);
        fixture.request.start();
        await(fixture.headers, "Missing headers");
        if (!timeout) fixture.request.cancel();
        await(fixture.terminal, "Idle request did not terminate");
        fixture.request.read();
        fixture.request.cancel();
        check(fixture.result == (timeout ? 2 : 3), "Wrong idle terminal result");
        check(fixture.reads.get() == 0, "Idle request read without demand");
        check(fixture.closed.getCount() == 0 && fixture.disconnected, "Idle resources leaked");
        check(fixture.terminals.get() == 1, "Duplicate terminal callback");
    }

    private static void verifyCancelDuringRead() throws Exception {
        Fixture fixture = new Fixture(0);
        fixture.readGate = new CountDownLatch(1);
        fixture.request.start();
        await(fixture.headers, "Missing headers");
        fixture.request.read();
        await(fixture.readEntered, "Read did not start");
        fixture.request.cancel();
        await(fixture.terminal, "Active read did not cancel");
        check(fixture.result == 3 && fixture.closed.getCount() == 0, "Active read resources leaked");
        check(fixture.received.size() == 0, "Canceled read published data");
    }

    private static void verifyLateInput() throws Exception {
        Fixture fixture = new Fixture(0);
        fixture.inputGate = new CountDownLatch(1);
        fixture.request.start();
        await(fixture.inputEntered, "Input acquisition did not start");
        fixture.request.cancel();
        fixture.inputGate.countDown();
        await(fixture.closed, "Input acquired after cancellation leaked");
        check(fixture.result == 3 && fixture.terminals.get() == 1, "Cancellation was not terminal");
    }

    private static ThreadPoolExecutor executor() throws Exception {
        Field field = HuxerUIHttpRequest.class.getDeclaredField("executor");
        field.setAccessible(true);
        return (ThreadPoolExecutor) field.get(null);
    }

    private static void verifyCancelDuringPublication() throws Exception {
        Fixture fixture = new Fixture(0);
        fixture.automatic = true;
        fixture.bodyGate = new CountDownLatch(1);
        fixture.request.start();
        await(fixture.bodyEntered, "Body publication did not start");
        Thread cancel = new Thread(fixture.request::cancel);
        cancel.start();
        try {
            await(fixture.closed, "Cancel did not retire the active input");
        } finally {
            fixture.bodyGate.countDown();
            cancel.join(3000);
        }
        await(fixture.terminal, "Cancel did not finish after publication");
        check(fixture.reads.get() == 1, "Pending demand restarted after cancellation");
        check(fixture.result == 3 && fixture.terminals.get() == 1, "Wrong cancellation result");
    }

    private static void verifyRejectedRead() throws Exception {
        Fixture fixture = new Fixture(0);
        fixture.automatic = true;
        fixture.bodyGate = new CountDownLatch(1);
        CountDownLatch entered = new CountDownLatch(3);
        CountDownLatch release = new CountDownLatch(1);
        CountDownLatch drained = new CountDownLatch(64);
        ThreadPoolExecutor executor = executor();
        try {
            fixture.request.start();
            await(fixture.bodyEntered, "Body publication did not start");
            for (int i = 0; i < 3; ++i) executor.execute(() -> {
                entered.countDown();
                awaitUninterruptibly(release);
            });
            await(entered, "Workers did not start");
            for (int i = 0; i < 64; ++i) executor.execute(drained::countDown);
            fixture.bodyGate.countDown();
            await(fixture.terminal, "Rejected read handoff did not terminate");
            check(fixture.result == 1 && fixture.terminals.get() == 1, "Wrong read rejection result");
            check(fixture.reads.get() == 1 && fixture.closed.getCount() == 0, "Rejected read leaked resources");
        } finally {
            fixture.bodyGate.countDown();
            release.countDown();
            fixture.request.cancel();
            await(drained, "Queued work did not drain");
        }
    }

    private static void verifyRejectedStart() throws Exception {
        ThreadPoolExecutor executor = executor();
        CountDownLatch entered = new CountDownLatch(4);
        CountDownLatch release = new CountDownLatch(1);
        CountDownLatch drained = new CountDownLatch(64);
        try {
            for (int i = 0; i < 4; ++i) executor.execute(() -> {
                entered.countDown();
                awaitUninterruptibly(release);
            });
            await(entered, "Workers did not start");
            for (int i = 0; i < 64; ++i) executor.execute(drained::countDown);
            Fixture fixture = new Fixture(0);
            fixture.request.start();
            await(fixture.terminal, "Rejected request did not terminate");
            check(fixture.result == 1 && fixture.terminals.get() == 1, "Wrong rejection result");
        } finally {
            release.countDown();
            await(drained, "Queued work did not drain");
        }
    }

    public static void main(String[] args) throws Exception {
        System.load(args[0]);
        int failures = 0;
        try {
            // Run real loopback ServerSocket tests before installing the mock URLStreamHandlerFactory.
            for (String test : new String[] {
                    "webdav-propfind-mkcol",
                    "chunked-backpressure",
                    "manual-and-cross-origin",
                    "proxy-and-socket-cancel"
            }) {
                try {
                    switch (test) {
                        case "webdav-propfind-mkcol": verifyWebDavPropfindAndMkcol(); break;
                        case "chunked-backpressure": verifyChunkedAndBackpressure(); break;
                        case "manual-and-cross-origin": verifyManualRedirectAndCrossOriginSecurity(); break;
                        case "proxy-and-socket-cancel": verifyProxyModesAndSocketCancel(); break;
                        default: throw new AssertionError(test);
                    }
                    System.out.println("PASS " + test);
                } catch (Throwable error) {
                    ++failures;
                    System.err.println("FAIL " + test + ": " + error);
                }
            }

            URL.setURLStreamHandlerFactory(protocol -> protocol.equals("http") ? new URLStreamHandler() {
                @Override protected URLConnection openConnection(URL url) {
                    return fixtures.get(Long.parseLong(url.getPath().substring(1))).connection(url);
                }
            } : null);

            for (String test : new String[] {"reentrant", "cross-thread", "idle-cancel", "idle-timeout",
                    "active-cancel", "late-input", "publication-cancel", "rejected-read", "rejected-start"}) {
                try {
                    switch (test) {
                        case "reentrant": verifyReads(false); break;
                        case "cross-thread": verifyReads(true); break;
                        case "idle-cancel": verifyIdleTermination(false); break;
                        case "idle-timeout": verifyIdleTermination(true); break;
                        case "active-cancel": verifyCancelDuringRead(); break;
                        case "late-input": verifyLateInput(); break;
                        case "publication-cancel": verifyCancelDuringPublication(); break;
                        case "rejected-read": verifyRejectedRead(); break;
                        case "rejected-start": verifyRejectedStart(); break;
                        default: throw new AssertionError(test);
                    }
                    System.out.println("PASS " + test);
                } catch (Throwable error) {
                    ++failures;
                    System.err.println("FAIL " + test + ": " + error);
                }
            }
        } finally {
            for (Fixture fixture : fixtures.values()) fixture.request.cancel();
            executor().shutdownNow();
            Field field = HuxerUIHttpRequest.class.getDeclaredField("timeoutExecutor");
            field.setAccessible(true);
            ((ScheduledThreadPoolExecutor) field.get(null)).shutdownNow();
        }
        if (failures != 0) throw new AssertionError(failures + " HTTP regression checks failed");
    }
}

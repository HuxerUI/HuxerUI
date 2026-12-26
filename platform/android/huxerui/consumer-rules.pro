-keep class org.huxerui.HuxerUIApplication { *; }
-keep class org.huxerui.HuxerUIApplication$* { *; }
-keep class org.huxerui.HuxerUISystemTasks { *; }
-keep class org.huxerui.HuxerUIHttpRequest { *; }
-keep class org.huxerui.HuxerUIExternalDrop { *; }
-keep class org.huxerui.HuxerUIExternalDrop$* { *; }
-keep class org.huxerui.HuxerUIFilePicker { *; }
-keep class org.huxerui.HuxerUIFilePicker$* { *; }
-keep class org.huxerui.HuxerUIFileReference { *; }
-keep class org.huxerui.HuxerUIFileReference$* { *; }
-keep class org.huxerui.HuxerUIPlatformChannel { *; }
-keep class org.huxerui.HuxerUIPlatformChannel$* { *; }
-keep class org.huxerui.HuxerUIExternalTexture { *; }
-keep class org.huxerui.HuxerUIBufferReference { *; }
-keep class org.huxerui.HuxerUIBufferReference$* { *; }
-keep class org.huxerui.PlatformPayload { *; }
-keep class org.huxerui.PlatformPayload$* { *; }
-keep class org.huxerui.HuxerUIPlatformModule { *; }
-keep class org.huxerui.HuxerUIPlatformModule$* { *; }
-keep class * implements org.huxerui.HuxerUIPlatformModule$Factory { public <init>(); *; }
-keep class * implements org.huxerui.HuxerUIPlatformView$Factory { public <init>(); *; }
-keep class org.huxerui.HuxerUIActivityResultLauncher { *; }
-keep class org.huxerui.HuxerUIActivityResultLauncher$* { *; }
-keep class * implements org.huxerui.HuxerUIPlatformModule$WindowFactory { public <init>(); *; }
-keepnames class org.huxerui.HuxerUIView
-keepclassmembers class org.huxerui.HuxerUIView {
    public <init>(android.content.Context);
    private android.graphics.Bitmap prepareOffscreenBitmap(int, int, float);
    org.huxerui.HuxerUIFilePicker filePicker();
    private void requestTextInputKeyboard(long, boolean);
    private boolean beginFileDrag(long, java.lang.String[]);
    private boolean beginContentDrag(long, byte[], byte[], java.lang.String[], byte[][]);
    private void cancelExternalDrag();
    private static native boolean nativeLocalDrag(long, long, int, float, float, boolean);
    private java.lang.Object createTextLayout(byte[], float, float, int, byte[], int, int, int, int, int, int, byte[],
        byte[]);
    private void drawPreparedText(android.graphics.Canvas, java.lang.Object, float, float, float, float, float, float,
        int);
    private int windowClearColor;
    private float backdropDensity();
    private boolean beginHardwareBackdrop(android.graphics.Canvas, boolean);
    private android.graphics.Canvas beginBackdropPart(long, int, int, int, int);
    private void prepareBackdropBlur(int, int, int, int, float);
    private void drawBackdropBlur(android.graphics.Canvas);
    private void pushBackdropGroup(int, int, int, int, float);
    private void popBackdropGroup();
    private void finishHardwareBackdrop(android.graphics.Canvas);
    private android.graphics.Canvas beginBackdropCanvas(android.graphics.Canvas, int, int, int, int, int);
    private void finishBackdropCanvas(android.graphics.Canvas, android.graphics.Canvas, float);
    private java.nio.ByteBuffer backdropCropPixels(android.graphics.Canvas, int, int, int, int);
    private android.graphics.Bitmap makeBackdropBitmap(int, int, java.nio.ByteBuffer);
    private void drawBackdropBitmap(android.graphics.Canvas, android.graphics.Bitmap, float, float);
    private boolean reuseGpuBackdrop(android.graphics.Canvas, long);
    private int prepareGpuBackdrop(android.graphics.Canvas);
    private int useGpuBackdrop(long);
    private android.graphics.Canvas beginGpuBackdrop(int, int);
    private void pushGpuBackdropTile(android.graphics.Canvas, int, int, int, int, int, int);
    private int endGpuBackdrop(android.graphics.Canvas, long, boolean);
}
-keepclassmembers class org.huxerui.HuxerUITextLayout {
    float[] measure();
    double[] lineMetrics();
    long hitTest(float, float);
    float[] caret(long, boolean);
    float[] range(long, long);
    float[] inlineObjectPlacement(long);
    long previous(long);
    long next(long);
}

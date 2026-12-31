# Canvas, Paint, and Images

## Colors, fills, and image sources

- `Color` stores normalized RGBA (`Color::Rgb(...)`, `Transparent()`, `Black()`, `White()`, `Rgba32(0xRRGGBBAA)`, `Argb32(0xAARRGGBB)`). `color.WithAlpha(0.5F)` copies the RGB channels and replaces the previous alpha with 0.5. For a single-color fade, end at `color.WithAlpha(0.0F)` to avoid a dark fringe on renderers that interpolate RGB toward transparent black.
- `Brush` holds `Color`, `LinearGradient`, or `RadialGradient` (stops in `[0, 1]`, geometry normalized to painted bounds, optional `transform`). `VisualFill` wraps `Brush` or `ImageFill` (fit, alignment, sampling, optional tint, opacity).
- Place static icons/logos under `resources/images` (prefer SVG + `currentColor` for tint; never translate static SVGs into C++ paths) and pass generated `ImageResource` directly to `Image`, icons, or `VisualFill`. Use `UseVectorImage(...)` only when `VectorAsset` is required, `VectorAsset::Create(Size, [](VectorBuilder& builder) { ... })` (supporting `FillPath`, `StrokePath`, `PushClip`/`PopClip`, `PushTransform`/`PopTransform`; draw with `Color::White()` so component `IconTint` works) only for runtime-generated vectors, and `ExternalTexture` for live external frames.

## Canvas, paths, and text

Use `Canvas(painter)` only for dynamic, size-dependent, or interactive drawing (charts, signatures, generated geometry). Give it bounded constraints, draw in local coordinates, and never place `PlatformView` children through `Canvas`.

- `PaintContext` draws rects, paths (`FillPath`/`StrokePath` accept `Brush`; `Path::RoundedRect` builds rounded-rect paths), lines, arcs, borders, circles, shadows (`DrawPathShadow`), images (`DrawImage`/`DrawImageRect`), text (`DrawText`, `DrawTextRun`, `DrawTextRuns`), clips (`ClipShape::{Rectangle, RoundedRectangle, Circle, FromPath}`), and transforms (balance every push/pop). Gradient geometry normalizes to exact path bounds unless explicit brush bounds are supplied (defines coordinates without clipping; useful for continuous gradients across multiple paths).
- `StrokeStyle` is the single stroke config for `DrawLine`, `DrawArc`, `DrawBorder`, and `StrokePath` (dash arrays alternate paint/skip in logical units; odd lengths repeat to an even cycle; each contour restarts at `dash_offset`).
- `Path::ArcTo(Size{rx, ry}, rotation_rad, ArcSize, ArcDirection, end)` appends an elliptical arc (clockwise in downward-Y coords; zero radius = line; coincident end = no-op; use 2 arcs for a full ellipse). Use `PaintContext::DrawArc()` for standalone circular arcs.
- `Path::Contains(point, fill_rule)` hit-tests the filled interior + boundary (matching `FillPath`/`PushPathClip`, not stroke width).
- `UseTextMeasurer()` provides platform glyph metrics (pass shaping locale); `Canvas` text with an empty shaping locale inherits the node's `Locale` ([resources-files-network.md](resources-files-network.md#locale-and-text-shaping)).

```cpp
return Canvas([theme](PaintContext& paint, Size size) {
  Path area = Path{}.MoveTo({0.0F, size.height}).LineTo({size.width * 0.5F, 12.0F})
                    .LineTo({size.width, size.height}).Close();
  paint.FillPath(area, LinearGradient{.start = {0.0F, 0.0F}, .end = {0.0F, 1.0F},
                                      .stops = {{0.0F, theme.colors.primary}, {1.0F, theme.colors.primary.WithAlpha(0.0F)}}});
  paint.DrawLine({0.0F, size.height - 1.0F}, {size.width, size.height - 1.0F}, theme.colors.outline,
                 StrokeStyle{.width = 1.0F, .cap = StrokeCap::Round, .dash_pattern = {6.0F, 4.0F}});
}).With(Frame{.height = 180.0F});
```

## Backdrop filters

Attach `.With(Backdrop(BackdropFilter::GaussianBlur(sigma)))` (runs before background/content within corner shape) or call `PaintContext::DrawBackdrop(rect, filter, radii)` (`sigma` in logical px). Samples earlier paint in the current slice/opacity group (`PlatformView` and independent surfaces delimit capture; unreadable backdrops leave pixels unchanged; unsupported custom shaders fall back to Gaussian blur).

Custom shaders: compile once via `BackdropShader::FromSources()` and reuse with `BackdropFilter::FromShader()`. Define `huxerui_backdrop(HuxerUIBackdropInput data)` with identical parameter counts/order across variants:

- `data.position`, `data.size`, `data.corner_radii` (TL, TR, BR, BL) are logical pixels relative to destination top-left.
- `huxerui_sample_backdrop(data, pos)` and `huxerui_sample_blurred_backdrop(data, pos)` (blurred by `Sampling::blur_sigma`) clamp to destination expanded by `Sampling::outsets` and return premultiplied sRGB RGBA.
- `huxerui_parameter(data, index)` reads a per-draw float (constant index required in GLSL ES 1.00).

## Bitmaps, snapshots, and offscreen sessions

- **`Bitmap` (`<huxerui/bitmap.h>`)**: immutable straight-alpha sRGB RGBA8 pixel buffer with logical `Scale()` and `IntrinsicSize()` (pass directly wherever `ImageVariant` is accepted, including `Image(bitmap)` and `PaintContext::DrawImage`).
  - Create from raw pixels with `Bitmap::FromRgba8(w, h, Bytes, scale)` or `Bitmap::CopyPixels(w, h, span, bytes_per_row, Bitmap::PixelFormat::{Rgba8888, Bgra8888, Argb8888}, scale)`.
  - Rasterize drawings directly with `Bitmap::Render(Size[, scale], CanvasPainter)` or `Drawing::RenderBitmap(Size, scale)` → `Result<Bitmap, SnapshotError>` (Android/Web require the app thread).
  - Transform on CPU (offload large bitmaps to `RunWorker()`): `Crop(x, y, w, h)`, `Resize(w, h, ImageSampling::{Nearest, Linear})`, `Transform(Transform2D, w, h, sampling)`, `Pixels()` (`std::span<const std::byte>`).
  - Export asynchronously: `co_await bitmap.EncodeAsync(ImageEncodeOptions{.format = ImageFormat::Png|Jpeg, .jpeg_quality = 90, .jpeg_background = Color::White()})` → `Task<Bytes>`, or `co_await bitmap.SaveAsync(File, ImageEncodeOptions{...})` → `Task<bool>` (`SaveAsync` requires the explicit `options` argument).
  - Decode existing assets: `co_await image_asset.DecodeAsync()` → `Bitmap` (or `image_asset.SaveAsync(File)`).
- **Window and View capture (`<huxerui/window.h>`)**: `co_await window.SnapshotAsync()` (full client frame), `SnapshotAsync(Rect)` (logical crop), `SnapshotAsync(ViewHandle)` (window-cropped mounted view), or `window.RenderViewBitmap(view_handle, scale)` (isolated view rendered against transparency).
- **Headless offscreen rendering (`<huxerui/app.h>`)**: `application.CreateOffscreenSession(ViewFactory, Size[, ResourceConfiguration])` creates an `OffscreenSession` supporting `Resize`, `SetFrameCallback`, synthetic input (`SendPointerEvent`, `SendScrollInput`, `SendTransformInput`, `SendKeyEvent`, `SetPlatformTextInput`), `WithFrame`, and `RenderBitmap` for headless export, thumbnail generation, or remote frame streaming.

## External textures

Include `<huxerui/<platform>/external_texture.h>` and retain the concrete texture via `std::shared_ptr`. For display, `Image(texture)` updates automatically. Intrinsic DIP size is independent of frame pixels. `Finish()` ends production while keeping the last frame.

For offscreen filters or other frame consumers, use `SubscribeFrameAvailable()` to avoid polling `Revision()` on every display tick. See [frame subscriptions and snapshots](platform-interop.md#externaltexture-frames-and-snapshots) for callback lifetime, `AcquireFrame()` and bitmap readback with `SnapshotAsync()`.

| Source | Concrete texture |
| --- | --- |
| CPU RGBA/BGRA rows | `windows::PixelTexture`, `linux::PixelTexture` (copies rows; set `PixelFrame` dims/stride) |
| Windows D3D11 | `windows::D3D11Texture` |
| Linux GL_TEXTURE_2D / immutable GDK | `linux::GlTexture`, `linux::GdkTexture` |
| Android Bitmap / GL / Surface | `android::BitmapTexture`, `android::GlTexture`, `android::SurfaceStreamTexture` |
| Apple CVPixelBuffer / Metal | `ios::` / `macos::PixelBufferTexture`, `MetalTexture` |
| Web WebCodecs VideoFrame | `web::VideoFrameTexture` (`emscripten::val`) |

Platform publication rules (GPU publication has source-specific copy/sync costs—never assume universal zero-copy):

- **Windows `D3D11Texture::Publish`**: sync copies into a shared snapshot (source reusable after). Submit writes and serialize device/immediate context first. Requires single-sampled, 1-mip, 1-slice BGRA8 UNORM, `D3D11_USAGE_DEFAULT`, no CPU access, top-down, opaque/premultiplied alpha, same adapter. Unavailable on Windows 7 compat builds; republish from replacement device after device removal.
- **Linux `GlTexture::PublishCurrent`**: sync GPU snapshot of level-0 `GL_RGBA8` `GL_TEXTURE_2D` with current `GdkGLContext` (GL 3.2 or GLES 3.1; serialize per texture; keep same share group and context thread affinity through destruction; pass `Origin`/`Alpha`). **`GdkTexture::Publish`**: retains an already immutable `::GdkTexture` (e.g., `GdkDmabufTexture`) without copying; producer owns sync/immutability and thread-affine destroy dispatch.
- **Android `GlTexture::PublishCurrent`**: current EGL context, no overlapping publishes, sync copies `GL_TEXTURE_2D` (optional acquire-fence fd is borrowed/duped; pass `Origin`/`Alpha`). **`SurfaceStreamTexture::Create`**: Camera/MediaCodec producer via `Surface(env)` (JNI local ref). `SetDefaultBufferSize` sets physical pixel dimensions. Display requires hardware acceleration and keeps frames on the GPU. Use `SnapshotAsync()` for explicit CPU readback. `BitmapTexture` retains immutable Bitmaps while rendered.
- **Apple `MetalTexture`**: Objective-C++ `id<MTLTexture>` (non-framebuffer-only 2D BGRA8/RGBA8; finish command buffers first; sync copies level 0; pass `Origin`/`Alpha`). `PixelBufferTexture` retains immutable buffers. Objective-C/Swift expose both via `HuxerUIPlatform` and pass them directly in `PlatformPayload`.
- **Web `VideoFrameTexture::Publish`**: browser main thread only; clones open `VideoFrame` (close original afterward). Capture WebGL2 with `new VideoFrame(canvas, {timestamp})` inside the draw callback before buffer discard. Raw `WebGLTexture`/`GPUTexture` not accepted.

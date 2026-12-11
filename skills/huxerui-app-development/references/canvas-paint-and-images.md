# Canvas, Paint, and Images

## Colors, fills, and image sources

- `Color` stores normalized RGBA (`Color::Rgb(...)`, `Transparent()`, `Black()`, `White()`, `Rgba32(0xRRGGBBAA)`, `Argb32(0xAARRGGBB)`).
- `Brush` holds `Color`, `LinearGradient`, or `RadialGradient` (stops in `[0, 1]`, geometry normalized to painted bounds, optional `transform`). `VisualFill` wraps `Brush` or `ImageFill` (fit, alignment, sampling, optional tint, opacity).
- Place static icons/logos under `resources/images` (prefer SVG + `currentColor` for tint; never translate static SVGs into C++ paths) and pass generated `ImageResource` directly to `Image`, icons, or `VisualFill`. Use `UseVectorImage(...)` only when `VectorAsset` is required, `VectorAsset::Create(...)` only for runtime-generated vectors, and `ExternalTexture` for live external frames.

## Canvas, paths, and text

Use `Canvas(painter)` only for dynamic, size-dependent, or interactive drawing (charts, signatures, generated geometry). Give it bounded constraints, draw in local coordinates, and never place `PlatformView` children through `Canvas`.

- `PaintContext` draws rects, paths (`FillPath`/`StrokePath` accept `Brush`), lines, arcs, borders, circles, shadows, images, text, clips, and transforms (balance every push/pop). Gradient geometry normalizes to exact path bounds unless explicit brush bounds are supplied (defines coordinates without clipping; useful for continuous gradients across multiple paths).
- `StrokeStyle` is the single stroke config for `DrawLine`, `DrawArc`, `DrawBorder`, and `StrokePath` (dash arrays alternate paint/skip in logical units; odd lengths repeat to an even cycle; each contour restarts at `dash_offset`).
- `Path::ArcTo(Size{rx, ry}, rotation_rad, ArcSize, ArcDirection, end)` appends an elliptical arc (clockwise in downward-Y coords; zero radius = line; coincident end = no-op; use 2 arcs for a full ellipse). Use `PaintContext::DrawArc()` for standalone circular arcs.
- `Path::Contains(point, fill_rule)` hit-tests the filled interior + boundary (matching `FillPath`/`PushPathClip`, not stroke width).
- `UseTextMeasurer()` provides platform glyph metrics (pass shaping locale); `Canvas` text with an empty shaping locale inherits the node's `Locale` ([resources-files-network.md](resources-files-network.md#locale-and-text-shaping)).

```cpp
return Canvas([theme](PaintContext& paint, Size size) {
  Path area = Path{}.MoveTo({0.0F, size.height}).LineTo({size.width * 0.5F, 12.0F})
                    .LineTo({size.width, size.height}).Close();
  paint.FillPath(area, LinearGradient{.start = {0.0F, 0.0F}, .end = {0.0F, 1.0F},
                                      .stops = {{0.0F, theme.colors.primary}, {1.0F, Color::Transparent()}}});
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

## External textures

Include `<huxerui/<platform>/external_texture.h>`, retain a concrete `ExternalTexture` via `std::shared_ptr`, and display with `Image(texture)`. Intrinsic DIP size is independent of frame pixels. `Finish()` ends production while keeping the last frame. Where supported, `AcquireFrame()` returns the latest read-only frame (keep alive through GPU use; follow platform sync/device rules).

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
- **Android `GlTexture::PublishCurrent`**: current EGL context, no overlapping publishes, sync copies `GL_TEXTURE_2D` (optional acquire-fence fd is borrowed/duped; pass `Origin`/`Alpha`). **`SurfaceStreamTexture::Create`**: Camera/MediaCodec producer via `Surface(env)` (JNI local ref); `SetDefaultBufferSize` sets physical dims, not DIP size; requires HW acceleration (no CPU readback). `BitmapTexture` retains immutable Bitmaps while rendered.
- **Apple `MetalTexture`**: Objective-C++ `id<MTLTexture>` (non-framebuffer-only 2D BGRA8/RGBA8; finish command buffers first; sync copies level 0; pass `Origin`/`Alpha`). `PixelBufferTexture` retains immutable buffers. Objective-C/Swift expose both via `HuxerUIPlatform` and pass them directly in `PlatformPayload`.
- **Web `VideoFrameTexture::Publish`**: browser main thread only; clones open `VideoFrame` (close original afterward). Capture WebGL2 with `new VideoFrame(canvas, {timestamp})` inside the draw callback before buffer discard. Raw `WebGLTexture`/`GPUTexture` not accepted.

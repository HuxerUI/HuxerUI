# Resources and Images

## Package application resources

Register an application or library `resources` directory with `huxerui_add_resources(<target> ROOT resources NAMESPACE <ns>)` and organize static files as follows:

```text
resources/
  images/
    logo.png
    logo@2x.png
    mark.svg
  raw/
    about.txt
  strings/
    default.properties
    zh.properties
```

Include the generated `<app_resources.h>` for typed keys in `app::images`, `app::raw`, and `app::strings`. `Image(app::images::logo)` and `Text(app::strings::welcome)` resolve under the mounted `Environment`, while Apple asset catalogs, Android manifests, and other shell assets stay in their platform projects.

Call `huxerui_add_resources` as many times as needed on any application or library target in precedence order:

```cmake
huxerui_add_resources(my_app
        ROOT "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        NAMESPACE app
)
huxerui_add_resources(my_app
        ROOT "${CMAKE_CURRENT_SOURCE_DIR}/branding"
        NAMESPACE app
)
```

`NAMESPACE` names both the resource domain and generated C++ namespace. Later roots override matching variants while keeping others, roots on the same target must not overlap, and library resources flow into the application package automatically through `huxerui_use_library` or `target_link_libraries`.

PNG, JPEG, and SVG files under `images/` generate image keys. Name density variants with `@2x` or `@3x` using the same logical size at each declared scale; SVGs provide one scale-independent variant (see the [compiled SVG subset](../design/resources.md#rawresource-raster-and-vector-assets)).

## Localized strings

Define keys and positional placeholders in `strings/default.properties`, and add language or regional overrides such as `strings/zh.properties` or `strings/zh-TW.properties`:

```properties
welcome = Hello, {0}
file_count = "{0} has {1} files"
```

Translations may reorder, repeat, or omit arguments while callers pass the full default argument list (escape literal braces as `{{` and `}}`). `Text::Format(app::strings::file_count, user_name, count)` defers lookup until mount; call `UseString()` when composition needs the resolved string immediately.

Override a subtree's locale with `ProvideEnvironment(Locale::FromLanguageTag("zh-Hans-CN"), content)`. For application-thread callbacks outside composition, capture `UseService<Resources>()` and call `GetString()`, `GetImage()`, `GetVectorImage()`, or `GetRawResource()` without subscribing.

## Read raw assets and independent packages

`UseRawResource()` returns a lightweight handle without reading bytes. `ReadBytes(cache)` and `ReadString(cache)` return owned contents (`ReadString()` preserves BOMs and embedded nulls); pass `true` to cache the payload across copies (existing caches stay usable when passing `false`). For incremental reads without populating the whole-asset cache, call `OpenRead()` or `OpenReadAsync()`. Construct in-memory assets with `RawAsset::FromBytes()` (owned), `CopyBytes()` (borrowed), or `FromSharedBytes()` (shared immutable buffer).

`Resources::OpenPackage(File("path/to/package"))` opens an `hrc` output directory containing `huxerui/resources.bin` for thread-safe use outside `Runtime` (English and 1x by default; pass `ResourceConfiguration` to override). Keep the resolver alive during uncached raw reads and keep its directory intact; opened streams retain their own sources.

## Display and draw images

Pass an `ImageResource`, `ImageAsset`, `VectorAsset`, or `Bitmap` to `Image`, configuring placement with `Fit()` and `Align()`, raster filtering with `Sampling()`, and vector recoloring with `Tint()`. Live frames use `Image(std::shared_ptr<ExternalTexture>)`.

In custom `Canvas` drawing, resolve assets during composition with `UseImage()` or `UseVectorImage()` before capturing them:

```cpp
[[huxerui::composable]]
View LogoCanvas() {
  const auto logo = UseImage(app::images::logo);

  return Canvas([logo](PaintContext& paint, Size size) {
    paint.DrawImage(logo, {0.0F, 0.0F, size.width, size.height});
  });
}
```

## Load, edit, and save pixels

`ImageAsset` holds encoded PNG or JPEG bytes: load synchronously from disk with `ImageAsset::FromFile(file)`, or construct from bytes (e.g., an async read, network response, or [FileReference](files.md#external-files-and-directories)) with `ImageAsset::FromEncoded()` or `CopyEncoded()`.

Await `DecodeAsync()` to produce an upright RGBA8 `Bitmap` at the asset's scale (EXIF orientation may swap axes). `PixelWidth()` and `PixelHeight()` report the pixel grid, while `IntrinsicSize()` divides by `Scale()`. Edit bitmaps with `Crop()`, `Resize()`, and `Transform()` (preserving scale), or build one with `Bitmap::FromRgba8()` (owned tightly packed pixels) or `CopyPixels()` (borrowed RGBA/BGRA/ARGB rows with stride):

```cpp
Task<bool> SaveSquareThumbnail(ImageAsset image, File destination) {
  const Bitmap pixels = co_await image.DecodeAsync();
  const Bitmap thumbnail = pixels.Resize(160, 160);
  co_return co_await thumbnail.SaveAsync(std::move(destination), {.format = ImageFormat::Png});
}
```

`ImageAsset::SaveAsync()` writes the original encoded bytes, while `Bitmap::SaveAsync()` encodes first (PNG preserves alpha; JPEG composites onto `ImageEncodeOptions`'s opaque background) and `EncodeAsync()` returns encoded bytes in memory; see the [Bitmap example](../../examples/bitmap/main.cpp). Call `ExternalTexture::SnapshotAsync()` on the owning UI thread to capture the latest frame as a scale-1 `Bitmap` (or `std::nullopt` before the first frame). See [Resource and Image Design](../design/resources.md) for package resolution and caching details.

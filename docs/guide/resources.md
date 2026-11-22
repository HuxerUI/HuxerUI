# Resources and Images

## Package application resources

Register an application or library `resources` directory with `huxerui_add_resources(<target> ROOT resources NAMESPACE <ns>)` and organize static files as follows:

```text
resources/
  images/
    logo.png
    logo@2x.png
    mark.svg
  images-zh/
    logo.png
  raw/
    about.txt
  raw-zh-Hant/
    about.txt
  strings/
    common.properties
    account/settings.properties
  strings-zh/
    common.properties
  strings-zh-TW/
    menu.properties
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

## Localize resources

Append a language tag to `strings`, `images`, or `raw`. Use a lowercase language code, optional title-case script, and optional uppercase or numeric region, as in `strings-zh`, `raw-zh-Hant`, `images-zh-Hant-TW`, `strings-pt-BR`, and `strings-es-419`. Keep the default in the unsuffixed directory. An extra root can provide only translations if the merged package has a default for every key.

Lookup falls back per key. For example, `zh-TW` tries `zh-TW`, `zh-Hant-TW`, `zh-Hant`, `zh`, then the default. A missing menu translation has no effect on the other keys. Locale folders do not appear in C++ names or logical paths.

Use the same relative path for each localized raw file and the same relative stem for each localized image. For PNG and JPEG images, HuxerUI selects the locale first and then the density. A Chinese `images-zh/logo.png` wins over `images/logo@2x.png` on a 2x display. Densities within one locale must agree on logical size. Sizes may vary by locale. Keep each key either raster or [SVG](../design/resources.md#rawresource-raster-and-vector-assets), with one scale-independent SVG per locale.

`hrc` reports the input path when it cannot read PNG or JPEG metadata. JPEG files may contain trailing ASCII whitespace after the end marker. Packaging preserves the original bytes.

## Localized strings

Split UTF-8 `.properties` files by feature in any subdirectory. Only the key determines the generated name. Each key must be unique within a root and locale, and translations can group keys differently. Define the default messages and their positional placeholders in files such as `strings/common.properties`.

```properties
welcome = Hello, {0}
file_count = "{0} has {1} files"
```

Translations may reorder, repeat, or omit arguments while callers pass the full default argument list (escape literal braces as `{{` and `}}`). `Text::Format(app::strings::file_count, user_name, count)` defers lookup until mount; call `UseString()` when composition needs the resolved string immediately.

Override a subtree's locale with `ProvideEnvironment(Locale::FromLanguageTag("zh-Hans-CN"), content)`. For application-thread callbacks outside composition, capture `UseService<Resources>()` and call `GetString()`, `GetImage()`, `GetVectorImage()`, or `GetRawResource()` without subscribing.

## Read raw assets and independent packages

`UseRawResource()` observes the current locale and returns a lightweight handle without reading bytes. Previously returned handles keep their selected payload when the locale changes. `ReadBytes(cache)` and `ReadString(cache)` return owned contents (`ReadString()` preserves BOMs and embedded nulls); pass `true` to cache the payload across copies (existing caches stay usable when passing `false`). For incremental reads without populating the whole-asset cache, call `OpenRead()` or `OpenReadAsync()`. Construct in-memory assets with `RawAsset::FromBytes()` (owned), `CopyBytes()` (borrowed), or `FromSharedBytes()` (shared immutable buffer).

`Resources::OpenPackage(File("path/to/package"))` opens an `hrc` output directory containing `huxerui/resources.bin` for thread-safe use outside `Runtime` (English and 1x by default). Pass a `ResourceConfiguration` to override lookup, for example `package.GetRawResource(app::raw::about_txt, config)`. Keep the resolver alive during uncached raw reads and keep its directory intact; opened streams retain their own sources.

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

On HarmonyOS, include `<huxerui/ohos/external_texture.h>` and publish straight-alpha sRGB rows through `ohos::PixelTexture`. The texture copies the rows during publication and can receive frames from a producer thread. On API 22 or later, check `ohos::NativeBufferTexture::IsSupported()` to publish an immutable premultiplied sRGB RGBA8 buffer with the system's CPU read and write usage flags. Finish producer writes before publishing it. The texture retains the shared buffer as a system PixelMap, and the platform drawing backend controls pixel upload.

Use `ohos::GlTexture` to publish an existing premultiplied sRGB RGBA8 `GL_TEXTURE_2D` from a current OpenGL ES 3 context. Check `GlTexture::IsSupportedCurrent()` for the EGL buffer import path introduced in API 23. `PublishCurrent()` waits for its GPU copy on the calling thread. After success, the producer may immediately reuse or delete the source texture. If the producer renders directly into an `OH_NativeBuffer`, publish the completed buffer using `NativeBufferTexture::Publish()` and keep those pixels immutable.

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

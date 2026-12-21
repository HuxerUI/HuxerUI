#include <huxerui/huxerui.h>

#include <bitmap_example_resources.h>

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

using namespace huxerui;

[[huxerui::composable]]
View BitmapEditor() {
  const auto logo = UseImage(bitmap_example::images::logo);
  const auto mark = UseVectorImage(bitmap_example::images::mark);
  const auto about = UseRawResource(bitmap_example::raw::about_txt);
  const auto picker = UseService<FilePicker>();
  const auto tasks = UseTaskScope();
  const auto destination = UseApplication().Directories().temporary_directory.Child("bitmap-crop.png");
  auto bitmap = UseState(Bitmap{});
  auto busy = UseState(false);
  auto status = UseState(std::string{});
  const auto& theme = UseTheme();
  const Bitmap& preview = bitmap;

  return ScrollView {
    Column {
      Row {
        Image(mark).Tint(theme.colors.primary).With(Frame{32.0F, 32.0F}),
        Text("Bitmap editor", TextRole::Title),
      }.With(Spacing(10.0F), CrossAlign(CrossAxisAlignment::Center)),
      Flow {
        Button("Use logo").With(Enabled(!busy)).OnClick([=] {
          busy = true;
          tasks.Launch([=]() -> Task<void> {
            try {
              bitmap = co_await logo.DecodeAsync();
              status = "Using the packaged logo.";
            } catch (const std::exception& error) {
              status = std::string(error.what());
            }
            busy = false;
          });
        }),
        Button("Open image").With(Enabled(!busy && picker->CanOpenFiles())).OnClick([=] {
          busy = true;
          tasks.Launch([=]() -> Task<void> {
            try {
              FilePickerFilter filter{
                  .name = "Images",
                  .extensions = {"png", "jpg", "jpeg"},
                  .content_types = {"image/png", "image/jpeg"},
              };
              if (auto picked = co_await picker->OpenFileAsync(std::move(filter))) {
                auto result = co_await picked->ReadBytesAsync();
                if (result.Succeeded()) {
                  bitmap = co_await ImageAsset::FromEncoded(std::move(result).Value()).DecodeAsync();
                  status = picked->Name();
                } else {
                  status = result.Error().message;
                }
              }
            } catch (const std::exception& error) {
              status = std::string(error.what());
            }
            busy = false;
          });
        }),
        Button("Center crop").With(Enabled(!busy && bitmap->HasValue())).OnClick([=] {
          const auto width = bitmap->PixelWidth();
          const auto height = bitmap->PixelHeight();
          const auto side = std::min(width, height);
          bitmap = bitmap->Crop((width - side) / 2, (height - side) / 2, side, side);
          status = "Center crop";
        }),
        Button("Save PNG").With(Enabled(!busy && bitmap->HasValue())).OnClick([=] {
          busy = true;
          tasks.Launch([=]() -> Task<void> {
            try {
              const bool saved = co_await bitmap->SaveAsync(destination, {.format = ImageFormat::Png});
              status = saved ? "Saved to " + destination.Path() : std::string{"Could not save the image."};
            } catch (const std::exception& error) {
              status = std::string(error.what());
            }
            busy = false;
          });
        }),
      }.With(Spacing(theme.spacing.small)),
      bitmap->HasValue() ? View(Column {
        Image(preview).Fit(ImageFit::Contain).With(Frame{.height = 300.0F}),
        Text(std::to_string(bitmap->PixelWidth()) + " × " + std::to_string(bitmap->PixelHeight()) + " px"),
      }.With(
          Padding(theme.spacing.medium),
          Spacing(theme.spacing.small),
          CrossAlign(CrossAxisAlignment::Stretch),
          Background(theme.colors.surface_container_low),
          CornerRadius(theme.shapes.medium)
      )) : View(Column {
        Text(bitmap_example::strings::title, TextRole::Label),
        Image(logo).Fit(ImageFit::Contain).With(Frame{.height = 200.0F}),
        Text::Format(bitmap_example::strings::selected_variant, logo.Scale(), logo.PixelWidth(), logo.PixelHeight()),
        Text(about.ReadString(true)),
      }.With(Spacing(8.0F), CrossAlign(CrossAxisAlignment::Center))),
      Text(status),
    }.With(
        Padding(theme.spacing.large),
        Spacing(theme.spacing.medium),
        CrossAlign(CrossAxisAlignment::Stretch)
    ),
  };
}

View App() {
  return BitmapEditor();
}

const Application application{
    App,
    {
        .window = {
            .title = "HuxerUI Bitmap",
            .initial_size = {680.0F, 520.0F},
        },
    }
};

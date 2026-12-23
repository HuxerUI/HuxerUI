#pragma once

#include <memory>

#include <huxerui/external_drop.h>

namespace emscripten {
class val;
}

namespace huxerui::detail {

class FileAccessStore;
class FilePickerTransport;

ExternalDropOffer ReadWebExternalDropOffer(const emscripten::val& transfer, DropFormats& formats);

FileDropPreparation CaptureWebFileDrop(const emscripten::val& transfer);

AppDirectories CreateWebAppDirectories();

std::shared_ptr<FileAccessStore> CreateWebFileAccessStore(const AppDirectories& directories);

std::shared_ptr<FilePickerTransport> CreateWebFilePickerTransport();

} // namespace huxerui::detail

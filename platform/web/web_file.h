#pragma once

#include <memory>

#include <huxerui/file_drop.h>

namespace emscripten {
class val;
}

namespace huxerui::detail {

class FileAccessStore;
class FilePickerTransport;

FileDropOffer ReadWebFileDropOffer(const emscripten::val& transfer);

FileDropPreparation CaptureWebFileDrop(const emscripten::val& transfer);

AppDirectories CreateWebAppDirectories();

std::shared_ptr<FileAccessStore> CreateWebFileAccessStore(const AppDirectories& directories);

std::shared_ptr<FilePickerTransport> CreateWebFilePickerTransport();

} // namespace huxerui::detail

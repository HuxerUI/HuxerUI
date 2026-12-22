#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <huxerui/file.h>

namespace huxerui::detail {

class FilePickerTransport;

std::optional<FileReference>
MakeLinuxFileReference(const File& file, std::optional<FileType> entry_type = FileType::File, bool writable = true);

std::string LinuxPortalParentWindow(unsigned long window);

std::shared_ptr<FilePickerTransport> CreateLinuxFilePickerTransport(
    std::function<unsigned long()> window_provider, std::optional<std::string> bus_address = std::nullopt
);

} // namespace huxerui::detail

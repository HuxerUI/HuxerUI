#pragma once

#include <memory>
#include <vector>

#include <emscripten/val.h>

#include <huxerui/transfer.h>

namespace huxerui::detail {

class ExternalOpenTransport;
class PermissionTransport;

std::shared_ptr<ExternalOpenTransport> CreateWebExternalOpenTransport();

std::shared_ptr<PermissionTransport> CreateWebPermissionTransport();

Task<IoResult<std::vector<TransferItem>>> CaptureWebContent(const emscripten::val& transfer,
                                                            const TransferFormats& formats);

Task<bool> WriteWebClipboardAsync(const TransferItem& item);

Task<IoResult<TransferItem>> ReadWebClipboardAsync(const TransferFormats& options);

} // namespace huxerui::detail

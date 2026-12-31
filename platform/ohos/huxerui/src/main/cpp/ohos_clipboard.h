#pragma once

#include <database/udmf/udmf.h>

#include <memory>
#include <span>

#include <huxerui/external_drop.h>
#include <huxerui/transfer.h>

namespace huxerui::detail {

class OhosFileAccess;

using OhosUdmfData = std::unique_ptr<OH_UdmfData, decltype(&OH_UdmfData_Destroy)>;

// Clipboard and drag data use one UDMF record per item, with all its representations kept together.
bool AddOhosTransferItem(OH_UdmfData* data, const TransferItem& item);
bool AddOhosFileUri(OH_UdmfData* data, const std::string& uri);

DropFormats OhosDropFormats(std::span<const char* const> types, ExternalDropOffer& offer);
IoResult<std::vector<TransferItem>> ReadOhosDropItems(OH_UdmfData* data, const TransferFormats& formats);

class OhosClipboard final : public PlatformClipboard {
public:
  explicit OhosClipboard(std::weak_ptr<OhosFileAccess> file_access);

  std::optional<std::string> ReadText() override;
  bool WriteText(std::string_view text) override;

private:
  bool WriteItem(TransferItem item) override;
  Task<IoResult<TransferItem>> ReadItemAsync(TransferFormats options) override;
  bool WriteFiles(ClipboardFiles files) override;
  Task<IoResult<std::vector<FileReference>>> ReadFilesAsync() override;
  bool MayHaveText() const noexcept override;

  std::weak_ptr<OhosFileAccess> file_access_;
};

} // namespace huxerui::detail

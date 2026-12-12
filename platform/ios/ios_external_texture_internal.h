#pragma once

#include <huxerui/ios/external_texture.h>

@class CIContext;
@class CIImage;
@class HUXExternalTexture;

namespace huxerui::ios::detail {

HUXExternalTexture* WrapExternalTexture(std::shared_ptr<ExternalTexture> texture);

std::shared_ptr<ExternalTexture> UnwrapExternalTexture(HUXExternalTexture* texture);

CIImage* MakeMetalFrameImage(id<MTLTexture> frame, MetalTexture::Origin origin);

CGImageRef CreateMetalFrameCGImage(CIContext* context, CIImage* image) CF_RETURNS_RETAINED;

} // namespace huxerui::ios::detail

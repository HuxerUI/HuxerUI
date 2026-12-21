#pragma once

#include <huxerui/huxerui.h>

namespace visual_effects {

enum class Study { Taiji, Orbit, Path };

huxerui::View CanvasPreview(Study study);

huxerui::View GradientGlowSurface(huxerui::View content);

huxerui::View ShimmerSurface(huxerui::View content);

huxerui::View ParticleFieldSurface(huxerui::View content);

huxerui::View OrbitLoader();

huxerui::View LiquidAuroraSurface(huxerui::View content);

} // namespace visual_effects

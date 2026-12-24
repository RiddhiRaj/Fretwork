#pragma once
#include "core.h"
namespace fw {
void validateWarp(const Warp&, Frame output);
Warp warpSource(const Clip&);
std::shared_ptr<Sample> stretch(const Warp&, const std::function<bool(double)>& progress = {});
} // namespace fw

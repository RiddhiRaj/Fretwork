#pragma once
#include <array>
#include <functional>
#include <span>

namespace fw {
// A centered 64 ms frame at 16 kHz. Run exclusively on analysis workers.
std::array<float, 360> crepeTiny(std::span<const float, 1024> input);
struct VocalJob;
bool fullPitchInstalled();
void crepeFull(int count, VocalJob&, const std::function<const float*(int)>& input,
               const std::function<void(int, const std::array<float, 360>&)>& output);
} // namespace fw

#include "warp.h"
#include "vocal.h"
// Minimal C API declarations for distributions with the runtime package.
// https://github.com/breakfastquay/rubberband/blob/default/rubberband/rubberband-c.h
extern "C" {
struct RubberBandState_;
using RB = RubberBandState_*;
RB rubberband_new(unsigned, unsigned, int, double, double);
void rubberband_delete(RB);
int rubberband_get_engine_version(RB);
void rubberband_set_expected_input_duration(RB, unsigned);
void rubberband_set_max_process_size(RB, unsigned);
void rubberband_set_key_frame_map(RB, unsigned, unsigned*, unsigned*);
void rubberband_study(RB, const float* const*, unsigned, int);
void rubberband_process(RB, const float* const*, unsigned, int);
int rubberband_available(RB);
unsigned rubberband_retrieve(RB, float* const*, unsigned);
}
namespace fw {
void validateWarp(const Warp& edit, Frame output) {
    auto& m = edit.markers;
    if (!edit.source || edit.source->takes || m.size() < 2 || m.size() > 2048 || output < 1 ||
        output > maxSample || m.front().first != 0 || m.front().second != 0 ||
        m.back().first != edit.source->frames() || m.back().second != output)
        fail("Invalid warp endpoints");
    for (size_t i = 1; i < m.size(); ++i) {
        auto a = m[i].first - m[i - 1].first, b = m[i].second - m[i - 1].second;
        if (a <= 0 || b <= 0 || b * 8 < a || a * 8 < b)
            fail("Keep markers in order and each section between 1/8 and 8 times its source length.");
    }
}
Warp warpSource(const Clip& clip) {
    if (!clip.sample)
        fail("Select an audio clip first.");
    if (clip.warp && !clip.vocal && !clip.offset && clip.length == clip.sample->frames())
        return *clip.warp;
    auto src = clip.sample;
    if (clip.vocal || clip.offset || clip.length != src->frames() || src->takes) {
        auto dry = std::make_shared<Sample>();
        std::vector<Stereo> storage;
        auto region = src->region(clip.offset, clip.length, storage);
        dry->audio.assign(region.begin(), region.end());
        if (clip.vocal) {
            auto& v = *clip.vocal;
            for (Frame i = std::max(clip.offset, v.edit.offset);
                 i < std::min(clip.offset + clip.length, v.edit.offset + v.edit.length); ++i)
                dry->audio[i - clip.offset] = v.audio[i - v.edit.offset];
        }
        dry->index();
        src = dry;
    }
    return {src, {{0, 0}, {clip.length, clip.length}}};
}
std::shared_ptr<Sample> stretch(const Warp& edit, const std::function<bool(double)>& progress) {
    if (edit.markers.empty())
        fail("Missing warp markers");
    const Frame length = edit.markers.back().second;
    validateWarp(edit, length);
    auto frames = edit.source->frames();
    constexpr unsigned chunk = 4096;
    constexpr int finer = 0x20000000, together = 0x10000000, single = 0x00010000;
    std::unique_ptr<RubberBandState_, decltype(&rubberband_delete)> state(
        rubberband_new(rate, 2, finer | together | single, double(length) / frames, 1.),
        rubberband_delete);
    auto rb = state.get();
    if (!rb || rubberband_get_engine_version(rb) != 3)
        fail("Rubber Band R3 is required for warp.");
    rubberband_set_expected_input_duration(rb, frames);
    rubberband_set_max_process_size(rb, chunk);
    std::vector<unsigned> from, to;
    for (auto [a, b] : edit.markers) {
        from.push_back(unsigned(a));
        to.push_back(unsigned(b));
    }
    if (from.size() > 2)
        rubberband_set_key_frame_map(rb, from.size() - 1, from.data() + 1, to.data() + 1);
    auto result = std::make_shared<Sample>();
    result->audio.resize(length);
    Frame written = 0;
    float left[chunk], right[chunk];
    float* channels[]{left, right};
    for (int pass = 0; pass < 2; ++pass)
        for (Frame start = 0; start < frames; start += chunk) {
            if (progress && !progress((pass + double(start) / frames) * .5))
                return {};
            int n = int(std::min<Frame>(chunk, frames - start));
            for (int i = 0; i < n; ++i) {
                auto v = edit.source->audio[start + i];
                left[i] = v.l;
                right[i] = v.r;
            }
            bool last = start + n == frames;
            if (!pass) {
                rubberband_study(rb, channels, n, last);
                continue;
            }
            rubberband_process(rb, channels, n, last);
            while (rubberband_available(rb) > 0) {
                auto count = rubberband_retrieve(rb, channels,
                                                 std::min(chunk, unsigned(rubberband_available(rb))));
                if (!count)
                    fail("Warp processing stalled");
                for (unsigned i = 0; i < count && written < length; ++i)
                    result->audio[written++] = {left[i], right[i]};
            }
        }
    if (written != length)
        fail(QString("Warp produced %1 of %2 frames. Try a different duration.")
                 .arg(written)
                 .arg(length));
    result->index();
    return result;
}
} // namespace fw

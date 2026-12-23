#include "crepe.h"
#include "vocal.h"
#include <mutex>
#include <samplerate.h>
#include <thread>

namespace fw {
namespace {
constexpr int detectorRate = 16000, hop = detectorRate / 100;
struct Estimate {
    float hz = 0;
    float confidence = 0;
};
float median(std::vector<float>& values) {
    if (values.empty())
        return 0;
    auto middle = values.begin() + values.size() / 2;
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}
std::vector<float> prepare(std::span<const Stereo> source, VocalJob& job) {
    // Select a single side for signals whose channels cancel in a mono fold-down.
    double sum = 0, left = 0, right = 0;
    for (size_t i = 0; i < source.size(); i += 8) {
        auto [l, r] = source[i];
        left += l * l;
        right += r * r;
        sum += (l + r) * (l + r);
    }
    bool useSide = sum < .25 * (left + right);
    std::vector<float> mono((source.size() + 2) / 3 + 1024, 0.f);
    int err = 0;
    std::unique_ptr<SRC_STATE, decltype(&src_delete)> resampler(src_new(SRC_SINC_FASTEST, 1, &err),
                                                                src_delete);
    if (!resampler)
        fail(src_strerror(err));
    std::array<float, 8192> buffer{};
    size_t read = 0, written = 512;
    float dc = 0;
    while (read < source.size() && !job.cancelled) {
        size_t n = std::min(buffer.size(), source.size() - read);
        for (size_t i = 0; i < n; ++i) {
            auto [l, r] = source[read + i];
            float v = useSide ? (left >= right ? l : r) : .5f * (l + r);
            dc += .004f * (v - dc);
            buffer[i] = v - dc;
        }
        SRC_DATA io{};
        io.src_ratio = double(detectorRate) / rate;
        io.data_in = buffer.data();
        io.input_frames = long(n);
        io.data_out = mono.data() + written;
        io.output_frames = long(mono.size() - written);
        io.end_of_input = read + n == source.size();
        if (auto code = src_process(resampler.get(), &io))
            fail(src_strerror(code));
        if (!io.input_frames_used)
            fail("Vocal analysis resampler stalled");
        read += io.input_frames_used;
        written += io.output_frames_gen;
    }
    return mono;
}
Estimate decode(const std::array<float, 360>& scores) {
    int peak = int(std::max_element(scores.begin(), scores.end()) - scores.begin());
    if (!(scores[peak] >= .16f))
        return {};
    double total = 0, weighted = 0;
    for (int i = std::max(peak - 4, 0); i <= std::min(peak + 4, 359); ++i) {
        total += scores[i];
        weighted += i * scores[i];
    }
    float f = float(10 * std::exp2((1997.3794084376191 + 20 * weighted / total) / 1200));
    if (!(f >= 48 && f <= 1250))
        return {};
    return {f, scores[peak]};
}
// Refine the model's coarse bins using local waveform periods. Center the two
// windows around the same instant, even for low voices with long periods.
float refine(const float* center, Estimate estimate) {
    if (!estimate.hz)
        return 0;
    int width = std::clamp(int(2.5f * detectorRate / estimate.hz), 168, 520);
    float period = detectorRate / estimate.hz;
    auto similarity = [&](int lag) {
        const float* a = center - (width + lag) / 2;
        float dot = 0, energy = 0;
        for (int k = 0; k < width; ++k) {
            float l = a[k], r = a[k + lag];
            dot += l * r;
            energy += l * l + r * r;
        }
        return energy > width * 2e-7f ? 2 * dot / energy : 0.f;
    };
    int best = std::lround(period);
    float match = similarity(best);
    for (int lag = int(std::floor(period * .955f)); lag <= int(std::ceil(period * 1.045f)); ++lag) {
        float s = similarity(lag);
        if (s > match) {
            best = lag;
            match = s;
        }
    }
    if (match < .48f || (match < .74f && estimate.confidence < .35f))
        return 0;
    float lo = similarity(best - 1), hi = similarity(best + 1);
    float denom = 2 * (2 * match - lo - hi);
    float lag = best + (denom > 1e-6f ? std::clamp((hi - lo) / denom, -.5f, .5f) : 0);
    float base = 69 + 12 * std::log2(estimate.hz / 440);
    float fine = 69 + 12 * std::log2(detectorRate / (440.f * lag));
    if (std::abs(fine - base) > .65f)
        return match > .8f ? base : 0;
    return base + (fine - base) * std::clamp((match - .55f) * 2.5f, 0.f, 1.f);
}
void segment(VocalEdit& e) {
    auto& f = e.midi;
    int n = int(f.size());
    // Only bridge brief holes bounded by nearly the same pitch.
    for (int i = 0; i < n;) {
        if (f[i] != 0) {
            ++i;
            continue;
        }
        int a = i;
        while (i < n && !f[i])
            ++i;
        if (a > 0 && i < n && i - a <= 2 && std::abs(f[a - 1] - f[i]) < .8f)
            for (int k = a; k < i; ++k)
                f[k] = std::lerp(f[a - 1], f[i], float(k - a + 1) / (i - a + 1));
    }
    auto raw = f;
    for (int i = 1; i + 1 < n; ++i)
        if (raw[i - 1] && raw[i] && raw[i + 1])
            f[i] =
                std::clamp(raw[i], std::min(raw[i - 1], raw[i + 1]), std::max(raw[i - 1], raw[i + 1]));
    // Use exactly the same contour during preview and after a session reload.
    for (auto& pitch : f)
        pitch = std::round(pitch * 1000.f) / 1000.f;
    std::vector<float> history, future;
    auto add = [&](int from, int to) { e.notes.push_back({from, to, noteCenter(f, from, to)}); };
    for (int i = 0; i < n;) {
        if (!f[i]) {
            ++i;
            continue;
        }
        int a = i;
        while (i < n && f[i])
            ++i;
        if (i - a < 5) {
            std::fill(f.begin() + a, f.begin() + i, 0);
            continue;
        }
        // Require a stable step, so vibrato and brief scoops remain inside a note.
        for (int j = a + 6; j + 6 <= i; ++j) {
            history.assign(f.begin() + std::max(a, j - 24), f.begin() + j);
            future.assign(f.begin() + j, f.begin() + std::min(i, j + 8));
            float prev = median(history), next = median(future);
            if (std::abs(prev - next) < .78f || std::abs(f[j] - prev) < std::abs(f[j] - next))
                continue;
            int held = 0;
            for (float v : future)
                if (std::abs(v - next) < std::abs(v - prev))
                    ++held;
            if (held * 4 < int(future.size()) * 3)
                continue;
            add(a, j);
            a = j;
            j += 5;
        }
        add(a, i);
    }
}
} // namespace

float noteCenter(const std::vector<float>& midi, int begin, int end) {
    std::vector<float> pitches;
    for (int i = begin; i < end; ++i)
        if (midi[i] > 0)
            pitches.push_back(midi[i]);
    auto mid = median(pitches);
    double sum = 0;
    int n = 0;
    for (auto p : pitches)
        if (std::abs(p - mid) < .65f) {
            sum += p;
            ++n;
        }
    return n ? float(sum / n) : 0;
}
VocalEdit detectVoice(const Sample& sample, Frame offset, Frame length, VocalJob& job,
                      PitchModel model) {
    if (offset < 0 || length < 1 || offset > sample.frames() - length)
        fail("Invalid vocal clip region");
    if (job.cancelled)
        return {};
    VocalEdit e;
    e.model = model;
    e.offset = offset;
    e.length = length;
    std::vector<Stereo> storage;
    auto mono = prepare(sample.region(offset, length, storage), job);
    if (job.cancelled)
        return {};
    int count = int((length + pitchHop - 1) / pitchHop);
    e.midi.resize(count);
    // The 512-sample padding centers the network on each analysis point.
    auto pos = [&](int i) { return std::min<size_t>(i * hop + hop / 2, mono.size() - 1024); };
    const int stride = model == PitchModel::Full ? 1 : 2;
    int windows = (count + stride - 1) / stride;
    std::vector<Estimate> coarse(windows);
    if (model == PitchModel::Full) {
        crepeFull(
            count, job, [&](int i) { return mono.data() + pos(i); },
            [&](int i, const auto& scores) { coarse[i] = decode(scores); });
    } else {
        job.device = PitchDevice::CPU;
        std::atomic<int> next{0}, complete{0};
        const int workers = std::clamp(int(std::thread::hardware_concurrency() / 2), 1, 6);
        std::exception_ptr failure;
        std::mutex lock;
        {
            std::vector<std::jthread> pool;
            for (int j = 0; j < workers; ++j)
                pool.emplace_back([&] {
                    try {
                        while (!job.cancelled) {
                            int i = next.fetch_add(1);
                            if (i >= windows)
                                break;
                            coarse[i] = decode(crepeTiny(
                                std::span<const float, 1024>(mono.data() + pos(i * stride), 1024)));
                            job.progress = 90 * (++complete) / windows;
                        }
                    } catch (...) {
                        std::lock_guard guard(lock);
                        failure = std::current_exception();
                        job.cancelled = true;
                    }
                });
        }
        if (failure)
            std::rethrow_exception(failure);
    }
    if (job.cancelled)
        return {};
    for (int i = 0; i < count; ++i) {
        if (i % 100 == 0) {
            if (job.cancelled)
                return {};
            job.progress = 90 + 9 * i / count;
        }
        auto guess = coarse[i / stride];
        if (stride == 2 && i % 2 && i / 2 + 1 < windows) {
            auto right = coarse[i / 2 + 1];
            if (std::abs(guess.hz - right.hz) < .08f * guess.hz)
                guess.hz = .5f * (guess.hz + right.hz);
            else if (right.confidence > guess.confidence)
                guess = right;
        }
        e.midi[i] = refine(mono.data() + pos(i) + 512, guess);
    }
    segment(e);
    job.progress = 100;
    return e;
}
} // namespace fw

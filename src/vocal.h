#pragma once

#include "core.h"
#include <QJsonObject>

namespace fw {
constexpr int pitchHop = rate / 100;
enum class Scale { Chromatic, Major, Minor, MajorPentatonic, MinorPentatonic };
enum class PitchModel { Tiny, Full };
enum class PitchDevice { Starting, CPU, GPU };
struct VocalNote {
    int begin = 0, end = 0; // Half-open range of pitch frames, relative to the analyzed region.
    float center = 0;       // Detected MIDI note, including fractional semitones.
    float manual = 0;       // Zero follows the global key and scale.
    bool bypass = false;
};
struct VocalEdit {
    Frame offset = 0, length = 0;
    std::vector<float> midi; // Zero marks unvoiced frames.
    std::vector<VocalNote> notes;
    int key = 0;
    Scale scale = Scale::Chromatic;
    int strength = 90, expression = 70, glide = 45, formant = 0;
    PitchModel model = PitchModel::Tiny;
};
struct VocalLayer {
    VocalEdit edit;
    std::vector<Stereo> audio;
};
struct VocalJob {
    std::atomic<bool> cancelled{false};
    std::atomic<int> progress{0};
    std::atomic<PitchDevice> device{PitchDevice::Starting};
};
QString pitchLabel(int midi);
bool inScale(const VocalEdit&, int pitch);
float vocalTarget(const VocalEdit&, const VocalNote&);
float noteCenter(const std::vector<float>& midi, int begin, int end);
bool splitVocalNote(VocalEdit&, int index, int at);
bool mergeVocalNote(VocalEdit&, int index);
void retainVocalEdits(VocalEdit& fresh, const VocalEdit& previous);
VocalEdit detectVoice(const Sample&, Frame offset, Frame length, VocalJob&,
                      PitchModel model = PitchModel::Tiny);
std::vector<float> vocalCurve(const VocalEdit&);
std::shared_ptr<const VocalLayer> renderVoice(const Sample&, const VocalEdit&, VocalJob* job = nullptr);
QJsonObject writeVocal(const VocalEdit&);
VocalEdit readVocal(const QJsonObject&, Frame sourceFrames);
} // namespace fw

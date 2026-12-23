#pragma once
#include "core.h"
namespace fw {
struct TakeLane {
    QString name;
    std::shared_ptr<const Sample> source;
    Frame offset = 0, begin = 0, end = 0;
    Frame sourceAt(Frame at) const { return offset + at - begin; }
};
struct CompPart {
    Frame begin, end;
    int lane;
    bool operator==(const CompPart&) const = default;
};
struct CompEdit {
    Frame length = 0;
    int fadeMs = 8;
    std::vector<TakeLane> lanes;
    std::vector<CompPart> parts;
};
// The editor owns CompEdit. Publishing prepares a new read-only playback plan.
struct TakeStack {
    struct Span {
        Frame begin, end;
        int lane, blend;
    };
    CompEdit edit;
    std::vector<Span> spans;
    void read(Frame from, std::span<Stereo> dst) const;
    float peak(Frame from, Frame to) const;
};
bool chooseTake(CompEdit&, int lane, Frame from, Frame to);
std::shared_ptr<const Sample> compSample(CompEdit);
CompEdit clipTakes(const Clip&);
CompEdit loopTakes(std::shared_ptr<const Sample> recording, Frame cycle, Frame correction,
                   CompEdit previous = {}, Frame offset = 0);
} // namespace fw

#pragma once
#include "core.h"
namespace fw {
struct AudioConfig {
    QString driver, input, output;
    int channels = 0, buffer = 256, offset = 0;
};
class Device {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit Device(Engine&);
    ~Device();
    QStringList drivers() const;
    void select(const QString& driver);
    QStringList names(bool capture) const;
    void open(AudioConfig);
    void close();
    bool active() const;
    bool captureActive() const;
    QString driver() const;
    int buffer() const;
    int dropouts() const;
};
} // namespace fw

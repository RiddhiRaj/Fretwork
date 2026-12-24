#pragma once
#include "core.h"
#include <QFile>
#include <cstring>
#include <dlfcn.h>
namespace fw {
struct Library {
    void* handle;
    explicit Library(const QString& path) {
        handle = dlopen(QFile::encodeName(path).constData(), RTLD_NOW | RTLD_LOCAL);
        if (!handle)
            fail(QString::fromLocal8Bit(dlerror()));
    }
    Library(const Library&) = delete;
    ~Library() { dlclose(handle); }
    template <class T> T symbol(const char* name) const {
        return reinterpret_cast<T>(dlsym(handle, name));
    }
};
struct Ports {
    int inputs = 0, outputs = 0, auxiliary = 0;
    alignas(64) float sources[4][block]{}, dest[2][block]{};
    float* in[4]{sources[0], sources[1], sources[2], sources[3]};
    float* out[2]{dest[0], dest[1]};
    void validate() {
        if (inputs < 0 || inputs > 2 || outputs < 1 || outputs > 2 || auxiliary < 0 || auxiliary > 2 ||
            (auxiliary && !inputs))
            fail("Only mono and stereo layouts are supported");
    }
    void prepare(const float* l, const float* r, int n, std::span<const Stereo> key) {
        if (inputs == 1)
            for (int i = 0; i < n; ++i)
                in[0][i] = (l[i] + r[i]) * .5f;
        else if (inputs == 2) {
            std::copy_n(l, n, in[0]);
            std::copy_n(r, n, in[1]);
        }
        if (auxiliary && key.empty()) {
            for (int i = 0; i < auxiliary; ++i)
                std::fill_n(in[2 + i], n, 0);
        } else if (auxiliary == 1) {
            for (int i = 0; i < n; ++i)
                in[2][i] = (key[i].l + key[i].r) * .5f;
        } else if (auxiliary == 2) {
            for (int i = 0; i < n; ++i) {
                in[2][i] = key[i].l;
                in[3][i] = key[i].r;
            }
        }
        std::fill_n(out[0], n, 0);
        std::fill_n(out[1], n, 0);
    }
    void finish(float* l, float* r, int n) {
        std::copy_n(out[0], n, l);
        std::copy_n(out[outputs - 1], n, r);
    }
};
} // namespace fw

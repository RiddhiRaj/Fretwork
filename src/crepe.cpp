#include "crepe.h"
#include <Eigen/Core>
#include <QFile>
#include <QtEndian>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>

// This symbol also pulls the Qt resource out of the static library.
static void initWeights() {
    Q_INIT_RESOURCE(crepe);
}

namespace fw {
namespace {
using Matrix = Eigen::MatrixXf;
using Vector = Eigen::VectorXf;
struct Conv {
    Matrix weights;
    Vector bias, scale, offset;
    int kernel, stride, pad;
};

struct Model {
    std::array<Conv, 6> layers;
    Matrix classifier;
    Vector bias;
    Model() {
        initWeights();
        QFile file(":/pitch/tiny.f32");
        if (!file.open(QIODevice::ReadOnly))
            throw std::runtime_error("Missing CREPE Tiny weights");
        auto tensor = [&](int count) {
            Vector data(count);
            auto bytes = qint64(count) * sizeof(float);
            if (file.read(reinterpret_cast<char*>(data.data()), bytes) != qint64(bytes))
                throw std::runtime_error("Incomplete CREPE Tiny weights");
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
            qFromLittleEndian<quint32>(data.data(), count, data.data());
#endif
            return data;
        };
        int channels = 1;
        for (int i = 0; i < int(layers.size()); ++i) {
            int outputs = std::array{128, 16, 16, 16, 32, 64}[i];
            auto& layer = layers[i];
            layer.kernel = i ? 64 : 512;
            layer.stride = i ? 1 : 4;
            layer.pad = i ? 31 : 254;
            int columns = channels * layer.kernel;
            auto raw = tensor(columns * outputs);
            layer.weights.resize(outputs, columns);
            // Flatten each input window as [time, channel] for contiguous sliding views.
            for (int o = 0; o < outputs; ++o)
                for (int c = 0; c < channels; ++c)
                    for (int k = 0; k < layer.kernel; ++k)
                        layer.weights(o, k * channels + c) = raw[(o * channels + c) * layer.kernel + k];
            layer.bias = tensor(outputs);
            auto gamma = tensor(outputs);
            auto beta = tensor(outputs);
            auto mean = tensor(outputs);
            auto variance = tensor(outputs);
            layer.scale = gamma.array() / (variance.array() + .001f).sqrt();
            layer.offset = beta.array() - mean.array() * layer.scale.array();
            channels = outputs;
        }
        auto raw = tensor(360 * 256);
        classifier = Eigen::Map<const Matrix>(raw.data(), 256, 360).transpose();
        bias = tensor(360);
        if (!file.atEnd())
            throw std::runtime_error("Unexpected CREPE Tiny format");
    }
};
} // namespace

std::array<float, 360> crepeTiny(std::span<const float, 1024> input) {
    static const Model model;
    std::array<float, 360> result{};
    Matrix x = Eigen::Map<const Matrix>(input.data(), 1, 1024);
    x.array() -= x.mean();
    float rms = std::sqrt(x.squaredNorm() / 1023.f);
    if (!(rms > 1e-6f) || !std::isfinite(rms))
        return result;
    x /= rms;
    Matrix padded, conv;
    for (const auto& layer : model.layers) {
        int width = int(x.cols()) / layer.stride;
        int rows = x.rows();
        padded.setZero(rows, (width - 1) * layer.stride + layer.kernel);
        padded.middleCols(layer.pad, x.cols()) = x;
        // Overlapping columns reference the same padded signal. No im2col copy.
        using WindowMap = Eigen::Map<const Matrix, 0, Eigen::OuterStride<>>;
        WindowMap windows(padded.data(), rows * layer.kernel, width,
                          Eigen::OuterStride<>(rows * layer.stride));
        conv.noalias() = layer.weights * windows;
        conv.colwise() += layer.bias;
        conv = conv.cwiseMax(0.f);
        conv.array().colwise() *= layer.scale.array();
        conv.colwise() += layer.offset;
        x.resize(conv.rows(), width / 2);
        for (int j = 0; j < width; j += 2)
            x.col(j / 2) = conv.col(j).cwiseMax(conv.col(j + 1));
    }
    Vector logits = model.classifier * Eigen::Map<const Vector>(x.data(), 256) + model.bias;
    for (int i = 0; i < 360; ++i)
        result[i] = 1.f / (1.f + std::exp(-logits[i]));
    return result;
}
} // namespace fw

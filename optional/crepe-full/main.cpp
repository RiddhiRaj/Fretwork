// Optional inference worker. Only fixed-size floating-point tensors are read.
// Audio crosses an anonymous pipe in bounded batches and is never written to disk.
#include <ATen/ATen.h>
#include <ATen/Parallel.h>
#include <algorithm>
#include <array>
#include <bit>
#include <c10/core/InferenceMode.h>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <thread>
#include <torch/cuda.h>

namespace {
struct Block {
    at::Tensor filter, bias, scale, offset;
};
class Network {
    std::array<Block, 6> blocks;
    at::Tensor classifier, bias;
    const at::Device device;

  public:
    Network(const char* path, at::Device device) : device(device) {
        static_assert(std::endian::native == std::endian::little);
        std::ifstream file(path, std::ios::binary);
        auto read = [&](at::IntArrayRef shape) {
            auto data = at::empty(shape, at::kFloat);
            if (!file.read(reinterpret_cast<char*>(data.data_ptr<float>()), data.nbytes()))
                throw std::runtime_error("Incomplete CREPE Full weights");
            return data.to(device);
        };
        int in = 1;
        for (size_t i = 0; i < blocks.size(); ++i) {
            int out = std::array{1024, 128, 128, 128, 256, 512}[i];
            auto& b = blocks[i];
            b.filter = read({out, in, i ? 64 : 512});
            b.bias = read({out});
            auto gamma = read({out}), beta = read({out});
            auto mean = read({out}), variance = read({out});
            b.scale = (gamma / at::sqrt(variance + .001)).view({1, out, 1});
            b.offset = beta.view({1, out, 1}) - mean.view({1, out, 1}) * b.scale;
            in = out;
        }
        classifier = read({360, 2048});
        bias = read({360});
        if (file.peek() != EOF)
            throw std::runtime_error("Unexpected CREPE Full weight size");
    }

    at::Tensor predict(const at::Tensor& frames) const {
        auto x = frames.to(device);
        x = x - x.mean(1, true);
        auto rms = (x.square().sum(1, true) / 1023.).sqrt();
        auto valid = rms.gt(1e-6);
        x = (x / rms.clamp_min(1e-6)).unsqueeze(1);
        for (size_t i = 0; i < blocks.size(); ++i) {
            auto& b = blocks[i];
            x = i ? at::constant_pad_nd(x, {31, 32}) : at::constant_pad_nd(x, {254, 254});
            x = at::conv1d(x, b.filter, b.bias, i ? 1 : 4);
            x = at::max_pool1d(x.relu_() * b.scale + b.offset, {2}, {2});
        }
        x = x.transpose(1, 2).reshape({frames.size(0), 2048});
        auto scores = at::linear(x, classifier, bias).sigmoid();
        return (scores * valid).cpu().contiguous();
    }
};
} // namespace

int main(int argc, char** argv) {
    if (argc != 3 || (std::string_view(argv[2]) != "auto" && std::string_view(argv[2]) != "cpu"))
        return 2;
    try {
        c10::InferenceMode guard;
        at::set_num_threads(std::clamp(int(std::thread::hardware_concurrency() / 2), 1, 6));
        bool gpu = std::string_view(argv[2]) == "auto" && torch::cuda::is_available();
        Network net(argv[1], gpu ? at::kCUDA : at::kCPU);
        // Protocol version, device, then one response for each count-prefixed
        // batch of N x 1024 samples. An input count of zero ends the worker.
        std::fputs(gpu ? "FW1G" : "FW1C", stdout);
        std::fflush(stdout);
        while (true) {
            int n = std::fgetc(stdin);
            if (n == 0 || n == EOF)
                return 0;
            if (n > 64)
                return 2;
            auto batch = at::empty({n, 1024}, at::kFloat);
            if (std::fread(batch.data_ptr<float>(), sizeof(float), batch.numel(), stdin) !=
                size_t(batch.numel()))
                return 2;
            auto result = net.predict(batch);
            if (std::fwrite(result.data_ptr<float>(), sizeof(float), result.numel(), stdout) !=
                    size_t(result.numel()) ||
                std::fflush(stdout))
                return 2;
        }
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}

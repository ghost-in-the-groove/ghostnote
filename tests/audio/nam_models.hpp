// SPDX-License-Identifier: AGPL-3.0-or-later
// Small Neural Amp Modeler captures with fixed pseudo-random weights, written
// as tools/nam-bench/make_models.py writes its "A1" WaveNets, for the tests:
// they cost and behave as captures of their size, and do not sound like an
// amp.
#pragma once

#include <ghostnote/core/asset.hpp>

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::testing {

inline std::string weightsText(int count, std::uint32_t seed);

// A WaveNet of two layer arrays: `channels` and `head` in the first, over
// `first` dilations, then `channels / 2` over `second`.
inline std::string waveNetCapture(int channels, std::vector<int> first, std::vector<int> second,
                                  std::uint32_t seed, std::optional<double> loudness = {}) {
    const auto arrayCount = [](int input, int ch, int head, std::size_t layers, bool headBias) {
        int count = input * ch;
        for (std::size_t l = 0; l < layers; ++l) {
            count += (3 * ch * ch) + ch + ch + (ch * ch) + ch;
        }
        return count + (ch * head) + (headBias ? head : 0);
    };
    const int c2 = std::max(1, channels / 2);
    const int head = std::max(1, channels / 2);
    const int count = arrayCount(1, channels, head, first.size(), false) +
                      arrayCount(channels, c2, 1, second.size(), true) + 1;
    const auto list = [](const std::vector<int>& values) {
        std::string text;
        for (const int v : values) {
            text += std::format("{}{}", text.empty() ? "" : ",", v);
        }
        return text;
    };
    const std::string metadata =
        loudness
            ? std::format(
                  R"({{"name":"Test amp","modeled_by":"Tests","gear_type":"amp","loudness":{}}})",
                  *loudness)
            : std::string(R"({"name":"Test amp","modeled_by":"Tests","gear_type":"amp"})");
    return std::format(
        R"({{"version":"0.5.0","architecture":"WaveNet","metadata":{},"config":{{"layers":[)"
        R"({{"input_size":1,"condition_size":1,"head_size":{},"channels":{},"kernel_size":3,)"
        R"("dilations":[{}],"activation":"Tanh","gated":false,"head_bias":false}},)"
        R"({{"input_size":{},"condition_size":1,"head_size":1,"channels":{},"kernel_size":3,)"
        R"("dilations":[{}],"activation":"Tanh","gated":false,"head_bias":true}}],)"
        R"("head":null,"head_scale":0.02}},"weights":[{}],"sample_rate":48000}})",
        metadata, head, channels, list(first), channels, c2, list(second),
        weightsText(count, seed));
}

// Weights as text, a pseudo-random sequence from `seed`.
inline std::string weightsText(int count, std::uint32_t seed) {
    std::string text;
    text.reserve(static_cast<std::size_t>(count) * 10);
    std::uint32_t state = seed;
    for (int i = 0; i < count; ++i) {
        state = (state * 1664525u) + 1013904223u;
        const double w = ((static_cast<double>(state >> 8) / 16777216.0) - 0.5) * 0.4;
        text += std::format("{}{:.6f}", i == 0 ? "" : ",", w);
    }
    return text;
}

// An "A2" WaveNet of `channels`, as trainer v0.13.0 packs its two sizes
// (tools/nam-bench/make_models.py): 3 channels for Lite, 8 for Full.
inline std::string a2Capture(int channels, std::uint32_t seed) {
    const std::vector<int> kernels = {6, 6, 6,  6,  6, 6, 6, 6, 6, 6, 6, 6,
                                      6, 6, 15, 15, 6, 6, 6, 6, 6, 6, 6};
    const std::vector<int> dilations = {1,   3,   7, 17, 41, 101, 239, 1,  3,  7,   17, 41,
                                        101, 239, 1, 13, 1,  3,   7,   17, 41, 101, 239};
    constexpr int kHeadKernel = 16;
    int count = channels;
    for (const int k : kernels) {
        count += (k * channels * channels) + channels + channels + (channels * channels) + channels;
    }
    count += (kHeadKernel * channels) + 1 + 1;
    const auto list = [](const std::vector<int>& values) {
        std::string text;
        for (const int v : values) {
            text += std::format("{}{}", text.empty() ? "" : ",", v);
        }
        return text;
    };
    const auto repeated = [&](const std::string& item) {
        std::string text;
        for (std::size_t i = 0; i < kernels.size(); ++i) {
            text += (i == 0 ? "" : ",") + item;
        }
        return text;
    };
    const std::string film = R"({"active":false,"shift":true,"groups":1})";
    std::string films;
    for (const char* key : {"conv_pre_film", "conv_post_film", "input_mixin_pre_film",
                            "input_mixin_post_film", "activation_pre_film", "activation_post_film",
                            "layer1x1_post_film", "head1x1_post_film"}) {
        films += std::format(R"("{}":{},)", key, film);
    }
    return std::format(
        R"({{"version":"0.7.0","architecture":"WaveNet","metadata":{{}},"config":{{"layers":[{{)"
        R"("input_size":1,"condition_size":1,)"
        R"("head":{{"out_channels":1,"kernel_size":{},"bias":true}},"channels":{},)"
        R"("kernel_sizes":[{}],"dilations":[{}],"activation":[{}],"bottleneck":{},)"
        R"("head1x1":{{"active":false,"out_channels":1,"groups":1}},)"
        R"("layer1x1":{{"active":true,"groups":1}},"groups_input":1,"groups_input_mixin":1,)"
        R"({}"gating_mode":[{}],"secondary_activation":[{}],"slimmable":null}}],)"
        R"("head":null,"head_scale":0.01}},"weights":[{}],"sample_rate":48000}})",
        kHeadKernel, channels, list(kernels), list(dilations),
        repeated(R"({"type":"LeakyReLU","negative_slope":0.01})"), channels, films,
        repeated(R"("none")"), repeated("null"), weightsText(count, seed));
}

// A small capture: about 130 frames of reach.
inline std::string smallCapture(std::uint32_t seed = 7, std::optional<double> loudness = {}) {
    return waveNetCapture(4, {1, 2, 4, 8}, {16, 32}, seed, loudness);
}

// Two sizes in one file, as the trainer writes an A2 capture: the smaller
// up to size 0.5.
inline std::string twoSizeCapture() {
    return std::format(
        R"({{"version":"0.7.0","architecture":"SlimmableContainer","metadata":{{}},"config":{{)"
        R"("submodels":[{{"max_value":0.5,"model":{}}},{{"max_value":1.0,"model":{}}}]}},)"
        R"("weights":[],"sample_rate":48000}})",
        waveNetCapture(2, {1, 2, 4}, {8}, 11), waveNetCapture(6, {1, 2, 4, 8}, {16}, 12));
}

inline core::AssetRef captureFile(const std::string& text, std::string name = "Test amp") {
    return core::Asset::make(std::vector<std::uint8_t>(text.begin(), text.end()),
                             {.kind = core::AssetKind::Capture,
                              .extension = "nam",
                              .name = std::move(name),
                              .author = {},
                              .licence = {}});
}

} // namespace ghostnote::testing

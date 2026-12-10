// SPDX-License-Identifier: AGPL-3.0-or-later
// The partitioned convolution (ADR-0410) against direct convolution, at every
// partition and many block sizes.
#include "convolution.hpp"
#include "fft.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <vector>

namespace {

using ghostnote::audio::detail::AlignedFloats;
using ghostnote::audio::detail::Convolution;
using ghostnote::audio::detail::ConvolutionResponse;
using ghostnote::audio::detail::Fft;

// Frames of noise in [-1, 1], the same for a seed.
std::vector<float> noise(std::size_t frames, unsigned seed) {
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> uniform(-1.0f, 1.0f);
    std::vector<float> out(frames);
    for (float& x : out) {
        x = uniform(random);
    }
    return out;
}

// A response of `frames`: noise falling away, as a room's or a cabinet's.
std::vector<float> response(std::size_t frames, unsigned seed) {
    std::vector<float> out = noise(frames, seed);
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] *= std::exp(-3.0f * static_cast<float>(i) / static_cast<float>(frames));
    }
    return out;
}

// `in` convolved with `h` directly, in doubles: the exact reference.
std::vector<double> directly(std::span<const float> in, std::span<const float> h) {
    std::vector<double> out(in.size(), 0.0);
    for (std::size_t n = 0; n < in.size(); ++n) {
        const std::size_t most = std::min(h.size(), n + 1);
        double sum = 0.0;
        for (std::size_t k = 0; k < most; ++k) {
            sum += static_cast<double>(h[k]) * static_cast<double>(in[n - k]);
        }
        out[n] = sum;
    }
    return out;
}

// `in` through `convolution` in blocks of `block` frames.
std::vector<float> inBlocks(Convolution& convolution, std::span<const float> in,
                            std::size_t block) {
    std::vector<float> out(in.size());
    for (std::size_t at = 0; at < in.size(); at += block) {
        const std::size_t n = std::min(block, in.size() - at);
        convolution.process(in.subspan(at, n), std::span<float>(out).subspan(at, n));
    }
    return out;
}

// The largest difference between `out` and `reference`.
double largestError(std::span<const float> out, std::span<const double> reference) {
    double largest = 0.0;
    for (std::size_t i = 0; i < out.size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(out[i]) - reference[i]));
    }
    return largest;
}

// What float transforms may miss by: a few parts in a million of the
// response's whole weight.
double tolerance(std::span<const float> h) {
    double weight = 0.0;
    for (const float x : h) {
        weight += std::abs(static_cast<double>(x));
    }
    return (4e-6 * weight) + 1e-6;
}

} // namespace

TEST_CASE("Fft: forward then inverse gives the frames back, size times as loud",
          "[audio][convolution]") {
    for (const std::size_t size : {std::size_t{128}, std::size_t{256}, std::size_t{512}}) {
        const Fft fft(size);
        AlignedFloats in(size);
        AlignedFloats spectrum(size);
        AlignedFloats back(size);
        AlignedFloats work(size);
        const std::vector<float> frames = noise(size, 7);
        std::ranges::copy(frames, in.data());
        fft.forward(in.data(), spectrum.data(), work.data());
        fft.inverse(spectrum.data(), back.data(), work.data());
        for (std::size_t i = 0; i < size; ++i) {
            REQUIRE(std::abs((back.data()[i] / static_cast<float>(size)) - frames[i]) < 1e-5f);
        }
    }
}

TEST_CASE("Convolution: matches direct convolution at every partition and block size",
          "[audio][convolution]") {
    const std::size_t partition = GENERATE(std::size_t{64}, std::size_t{128}, std::size_t{256});
    const std::size_t length =
        GENERATE_COPY(std::size_t{1}, std::size_t{3}, std::size_t{37}, partition - 1, partition,
                      partition + 1, (3 * partition) + 5, std::size_t{2400});
    const std::vector<float> h = response(length, 11);
    const std::vector<float> in = noise(3000 + length, 23);
    const std::vector<double> reference = directly(in, h);
    const auto shared = ConvolutionResponse::make(h, partition);
    CHECK(shared->partition() == partition);
    CHECK(shared->length() == length);
    Convolution convolution(shared);
    CHECK(convolution.tail() == static_cast<std::int64_t>(length));
    for (const std::size_t block :
         {std::size_t{1}, std::size_t{7}, std::size_t{63}, std::size_t{64}, std::size_t{100},
          std::size_t{129}, std::size_t{256}, std::size_t{300}, std::size_t{512},
          std::size_t{1031}}) {
        convolution.reset();
        const std::vector<float> out = inBlocks(convolution, in, block);
        INFO("partition " << partition << ", response " << length << ", block " << block);
        CHECK(largestError(out, reference) <= tolerance(h));
    }
}

TEST_CASE("Convolution: the output does not depend on how the frames are split",
          "[audio][convolution]") {
    const std::size_t partition = GENERATE(std::size_t{64}, std::size_t{128}, std::size_t{256});
    const std::vector<float> h = response(1500, 5);
    const std::vector<float> in = noise(6000, 9);
    Convolution convolution(ConvolutionResponse::make(h, partition));
    const std::vector<float> oneByOne = inBlocks(convolution, in, 1);

    for (const std::size_t block :
         {std::size_t{5}, std::size_t{64}, std::size_t{128}, std::size_t{333}, std::size_t{512}}) {
        convolution.reset();
        INFO("partition " << partition << ", block " << block);
        CHECK(inBlocks(convolution, in, block) == oneByOne);
    }

    // Blocks of every size from 1 to 700 frames, mixed.
    convolution.reset();
    std::mt19937 random(3);
    std::uniform_int_distribution<std::size_t> sizes(1, 700);
    std::vector<float> mixed(in.size());
    for (std::size_t at = 0; at < in.size();) {
        const std::size_t n = std::min(sizes(random), in.size() - at);
        convolution.process(std::span<const float>(in).subspan(at, n),
                            std::span<float>(mixed).subspan(at, n));
        at += n;
    }
    CHECK(mixed == oneByOne);

    // In place, the same.
    convolution.reset();
    std::vector<float> inPlace = in;
    for (std::size_t at = 0; at < inPlace.size(); at += 200) {
        convolution.process(
            std::span<float>(inPlace).subspan(at, std::min<std::size_t>(200, in.size() - at)));
    }
    CHECK(inPlace == oneByOne);
}

TEST_CASE("Convolution: silence in from a reset is silence out", "[audio][convolution]") {
    const std::vector<float> h = response(5000, 2);
    Convolution convolution(ConvolutionResponse::make(h));
    std::vector<float> frames(9000, 0.0f);
    convolution.process(frames);
    CHECK(std::ranges::all_of(frames, [](float x) { return x == 0.0f; }));

    // After sound, a reset forgets it.
    std::vector<float> sound = noise(700, 4);
    convolution.process(sound);
    convolution.reset();
    std::ranges::fill(frames, 0.0f);
    convolution.process(frames);
    CHECK(std::ranges::all_of(frames, [](float x) { return x == 0.0f; }));
}

TEST_CASE("Convolution: an impulse gives the response, then a tail as long as it",
          "[audio][convolution]") {
    const std::size_t partition = ConvolutionResponse::kDefaultPartition;
    const std::vector<float> h = response(1000, 8);
    Convolution convolution(ConvolutionResponse::make(h));
    std::vector<float> frames(1000 + (4 * partition), 0.0f);
    frames[0] = 1.0f;
    convolution.process(frames);
    for (std::size_t i = 0; i < h.size(); ++i) {
        REQUIRE(std::abs(frames[i] - h[i]) < 1e-5f);
    }
    // Past the tail, nothing but the transforms' rounding, and from two
    // partitions on, the impulse having left every spectrum, nothing at all.
    const auto tail = static_cast<std::size_t>(convolution.tail());
    for (std::size_t i = tail; i < frames.size(); ++i) {
        REQUIRE(std::abs(frames[i]) < 1e-6f);
    }
    for (std::size_t i = tail + (2 * partition); i < frames.size(); ++i) {
        REQUIRE(frames[i] == 0.0f);
    }
}

TEST_CASE("Convolution: several share one prepared response", "[audio][convolution]") {
    const auto shared = ConvolutionResponse::make(response(900, 6));
    Convolution first(shared);
    Convolution second(shared);
    CHECK(shared.use_count() == 3);
    const std::vector<float> in = noise(2000, 1);
    std::vector<float> a = in;
    std::vector<float> b = in;
    first.process(a);
    // The other convolution's work in between changes nothing.
    std::vector<float> other = noise(333, 2);
    second.process(other);
    second.reset();
    second.process(b);
    CHECK(a == b);
}

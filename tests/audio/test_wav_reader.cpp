// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/audio/wav_writer.hpp>

#include "audio_budgets.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::decodeWav;
using ghostnote::audio::encodeWavPcm16;
using ghostnote::audio::WavAudio;
using ghostnote::audio::WavFormat;

namespace {

void put(std::vector<std::byte>& out, std::string_view id) {
    for (const char c : id) {
        out.push_back(static_cast<std::byte>(c));
    }
}

void putLE(std::vector<std::byte>& out, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out.push_back(static_cast<std::byte>((value >> (8U * static_cast<unsigned>(i))) & 0xFFU));
    }
}

struct Layout {
    std::uint16_t encoding = 1;
    std::uint16_t channels = 1;
    std::uint32_t rate = 44100;
    std::uint16_t bits = 16;
    bool extensible = false;
    bool listChunk = false; // an odd-sized chunk before the data
};

// A WAV file as a recorder might write it, around raw sample bytes.
std::vector<std::byte> wav(const Layout& layout, const std::vector<std::byte>& data) {
    std::vector<std::byte> body;
    put(body, "WAVE");
    put(body, "fmt ");
    putLE(body, layout.extensible ? 40 : 16, 4);
    putLE(body, layout.extensible ? 0xFFFE : layout.encoding, 2);
    putLE(body, layout.channels, 2);
    putLE(body, layout.rate, 4);
    putLE(body, std::uint64_t{layout.rate} * layout.channels * layout.bits / 8U, 4);
    putLE(body, std::uint64_t{layout.channels} * layout.bits / 8U, 2);
    putLE(body, layout.bits, 2);
    if (layout.extensible) {
        putLE(body, 22, 2);              // extension size
        putLE(body, layout.bits, 2);     // valid bits
        putLE(body, 0, 4);               // channel mask
        putLE(body, layout.encoding, 2); // sub-format GUID: the format, then a fixed tail
        for (int i = 0; i < 14; ++i) {
            body.push_back(std::byte{0});
        }
    }
    if (layout.listChunk) {
        put(body, "LIST");
        putLE(body, 3, 4);
        put(body, "abc");
        body.push_back(std::byte{0}); // padding
    }
    put(body, "data");
    putLE(body, data.size(), 4);
    body.insert(body.end(), data.begin(), data.end());
    std::vector<std::byte> file;
    put(file, "RIFF");
    putLE(file, body.size(), 4);
    file.insert(file.end(), body.begin(), body.end());
    return file;
}

} // namespace

TEST_CASE("A WAV file written by Ghostnote reads back", "[audio][wav]") {
    const std::vector<float> samples{0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 0.25f};
    const auto decoded =
        decodeWav(encodeWavPcm16(samples, WavFormat{.sampleRate = 48000, .channels = 2}));
    REQUIRE(decoded);
    CHECK(decoded->format.sampleRate == 48000);
    CHECK(decoded->format.channels == 2);
    CHECK(decoded->frames() == 3);
    REQUIRE(decoded->samples.size() == samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        CHECK_THAT(decoded->samples[i], WithinAbs(static_cast<double>(samples[i]), 1.0 / 32767.0));
    }
    CHECK(decoded->mono().size() == 3);
    CHECK_THAT(decoded->mono()[2], WithinAbs(-0.375, 1e-4)); // (-1 + 0.25) / 2
}

TEST_CASE("A WAV file's channels averaged in place keep no room for the others", "[audio][wav]") {
    const std::vector<float> samples{0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 0.25f};
    auto stereo = decodeWav(encodeWavPcm16(samples, WavFormat{.sampleRate = 48000, .channels = 2}));
    REQUIRE(stereo);
    const std::vector<float> averaged = stereo->mono();
    const std::vector<float> inPlace = std::move(*stereo).intoMono();
    CHECK(inPlace == averaged);
    CHECK(inPlace.capacity() == inPlace.size());

    auto mono = decodeWav(encodeWavPcm16(samples, WavFormat{.sampleRate = 48000, .channels = 1}));
    REQUIRE(mono);
    const std::vector<float> read = mono->samples;
    CHECK(std::move(*mono).intoMono() == read);
}

TEST_CASE("WAV sample formats decode to the same scale", "[audio][wav]") {
    SECTION("24-bit PCM, past a chunk of another kind") {
        // -0.5 and the largest positive 24-bit value.
        const auto decoded = decodeWav(wav({.bits = 24, .listChunk = true},
                                           {std::byte{0x00}, std::byte{0x00}, std::byte{0xC0},
                                            std::byte{0xFF}, std::byte{0xFF}, std::byte{0x7F}}));
        REQUIRE(decoded);
        REQUIRE(decoded->samples.size() == 2);
        CHECK_THAT(decoded->samples[0], WithinAbs(-0.5, 1e-6));
        CHECK_THAT(decoded->samples[1], WithinAbs(1.0, 1e-6));
    }
    SECTION("8-bit PCM is unsigned") {
        const auto decoded =
            decodeWav(wav({.bits = 8}, {std::byte{128}, std::byte{0}, std::byte{192}}));
        REQUIRE(decoded);
        CHECK(decoded->samples == std::vector<float>{0.0f, -1.0f, 0.5f});
    }
    SECTION("32-bit float inside WAVE_FORMAT_EXTENSIBLE") {
        std::vector<std::byte> data;
        putLE(data, std::bit_cast<std::uint32_t>(0.75f), 4);
        putLE(data, std::bit_cast<std::uint32_t>(-0.125f), 4);
        const auto decoded = decodeWav(wav({.encoding = 3, .bits = 32, .extensible = true}, data));
        REQUIRE(decoded);
        CHECK(decoded->samples == std::vector<float>{0.75f, -0.125f});
    }
    SECTION("32-bit PCM and 64-bit float") {
        std::vector<std::byte> pcm;
        putLE(pcm, 0x40000000U, 4); // 0.5
        const auto decodedPcm = decodeWav(wav({.bits = 32}, pcm));
        REQUIRE(decodedPcm);
        CHECK(decodedPcm->samples == std::vector<float>{0.5f});
        std::vector<std::byte> wide;
        putLE(wide, std::bit_cast<std::uint64_t>(-0.25), 8);
        const auto decodedWide = decodeWav(wav({.encoding = 3, .bits = 64}, wide));
        REQUIRE(decodedWide);
        CHECK(decodedWide->samples == std::vector<float>{-0.25f});
    }
}

TEST_CASE("What is not a WAV file Ghostnote can read is refused", "[audio][wav]") {
    CHECK_FALSE(decodeWav({}));
    std::vector<std::byte> notRiff(44, std::byte{0});
    CHECK_FALSE(decodeWav(notRiff));
    CHECK_FALSE(decodeWav(wav({.encoding = 2, .bits = 4}, {std::byte{0}}))); // ADPCM
    std::vector<std::byte> truncated = wav({}, {std::byte{0}, std::byte{0}});
    truncated.resize(truncated.size() - 1);
    CHECK_FALSE(decodeWav(truncated));
    CHECK_FALSE(ghostnote::audio::readWav("no/such/file.wav"));
}

TEST_CASE("WAV reader validates sample rates, rejects non-finite floats and enforces sample cap",
          "[audio][wav]") {
    using ghostnote::audio::detail::decodeWavBounded;

    const std::vector<std::byte> onePcm16{std::byte{0}, std::byte{0}};
    CHECK_FALSE(decodeWav(wav({.rate = 0}, onePcm16)).has_value());
    CHECK_FALSE(decodeWav(wav({.rate = 999}, onePcm16)).has_value());
    CHECK_FALSE(decodeWav(wav({.rate = 384001}, onePcm16)).has_value());
    CHECK_FALSE(decodeWav(wav({.rate = 0xFFFFFFFFU}, onePcm16)).has_value());
    CHECK(decodeWav(wav({.rate = 1000}, onePcm16)).has_value());
    CHECK(decodeWav(wav({.rate = 384000}, onePcm16)).has_value());

    for (const float bad :
         {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
          -std::numeric_limits<float>::infinity()}) {
        std::vector<std::byte> floatData;
        putLE(floatData, std::bit_cast<std::uint32_t>(bad), 4);
        CHECK_FALSE(decodeWav(wav({.encoding = 3, .bits = 32}, floatData)).has_value());
    }
    // 64-bit float whose finite value overflows 32-bit float to infinity is refused too.
    std::vector<std::byte> hugeDouble;
    putLE(hugeDouble, std::bit_cast<std::uint64_t>(1e100), 8);
    CHECK_FALSE(decodeWav(wav({.encoding = 3, .bits = 64}, hugeDouble)).has_value());

    const std::vector<std::byte> fourPcm16(8, std::byte{0});
    const auto fourSamples = wav({.rate = 44100}, fourPcm16);
    CHECK(decodeWavBounded(fourSamples, 4).has_value());
    CHECK_FALSE(decodeWavBounded(fourSamples, 3).has_value());
}

TEST_CASE("A WAV file is described from its header as it is decoded", "[audio][wav]") {
    using ghostnote::audio::wavInfo;
    const std::vector<std::byte> data(24, std::byte{0});
    for (const Layout& layout :
         {Layout{}, Layout{.encoding = 3, .channels = 2, .rate = 96000, .bits = 32},
          Layout{.channels = 2, .rate = 48000, .bits = 24, .extensible = true, .listChunk = true},
          Layout{.channels = 3, .bits = 8}}) {
        const std::vector<std::byte> file = wav(layout, data);
        const auto info = wavInfo(file);
        const auto decoded = decodeWav(file);
        REQUIRE(info.has_value());
        REQUIRE(decoded.has_value());
        CHECK(info->frames == decoded->frames());
        CHECK(info->sampleRate == layout.rate);
        CHECK(info->channels == layout.channels);
        CHECK(info->bits == layout.bits);
        CHECK(info->floating == (layout.encoding == 3));
        CHECK_THAT(info->seconds(),
                   WithinAbs(static_cast<double>(decoded->frames()) / layout.rate, 1e-12));
    }
    // Refused for what decoding refuses, in the same words.
    std::vector<std::byte> cut = wav(Layout{}, data);
    cut.resize(cut.size() - 1);
    CHECK(wavInfo(cut).error() == decodeWav(cut).error());
    CHECK(wavInfo({}).error() == "not a RIFF/WAVE file");
    CHECK(wavInfo(wav(Layout{.channels = 0}, data)).error() == "no channels");
    CHECK(wavInfo(wav(Layout{.rate = 1}, data)).error() ==
          decodeWav(wav(Layout{.rate = 1}, data)).error());
}

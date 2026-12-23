// SPDX-License-Identifier: AGPL-3.0-or-later
// Guitar Pro sound banks made by the tests: a map of recordings and one Ogg
// Vorbis recording, in the archive the banks come in.
#pragma once

#include <ghostnote/audio/audio_files.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <string>

namespace ghostnote::audio::test {

inline void appendNumber(std::string& data, std::size_t n, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) {
        data.push_back(static_cast<char>(n & 255U));
        n >>= 8U;
    }
}

/// The bytes of a bank whose map is `xml` and whose "note.ogg" is `audioData`.
inline std::string archive(const std::string& xml, const std::string& audioData) {
    std::string header = "AMARCHIVE";
    const std::string mapName = "Samples.xml";
    const std::string sample = "note.ogg";
    const auto indexBytes = 26 + mapName.size() + sample.size();
    appendNumber(header, 1, 4);
    appendNumber(header, 2, 4);
    appendNumber(header, indexBytes, 4);
    appendNumber(header, 25, 4);
    appendNumber(header, 25 + indexBytes, 8);
    appendNumber(header, xml.size(), 4);
    header += mapName + '\0';
    appendNumber(header, 25 + indexBytes + xml.size(), 8);
    appendNumber(header, audioData.size(), 4);
    return header + sample + '\0' + xml + audioData;
}

/// The map of a fretted instrument that plays "note.ogg" at every pitch.
inline const std::string kMap = R"(<SoundBank tuning="40 45"><SamplesTree>
<Node class="pick"><Node class="sustain"><Node class="down"><Samples>
<Sample midi="45" string="2" dynamic="p"><Wave file="note.ogg" pickup="bridge" gain="-3"/></Sample>
<Sample midi="45" string="2" dynamic="f"><Wave file="note.ogg" pickup="bridge" gain="-1"/></Sample>
<Sample midi="40" string="1" dynamic="f"><Wave file="note.ogg" pickup="bridge"/></Sample>
</Samples></Node></Node></Node></SamplesTree></SoundBank>)";

/// The bytes of an Ogg Vorbis recording of a tenth of a second, made in
/// `folder`, where nothing is left of it.
inline std::string recordedNote(const std::filesystem::path& folder) {
    const auto ogg = folder / "generated.ogg";
    {
        auto sink = createAudioFile(
            ogg, {.format = AudioFileFormat::OggVorbis, .sampleRate = 44100, .channels = 1}, 4410);
        REQUIRE(sink);
        std::array<float, 4410> wave{};
        for (std::size_t i = 0; i < wave.size(); ++i) {
            wave[i] = static_cast<float>(std::sin(static_cast<double>(i) * 0.07) * 0.25);
        }
        REQUIRE((*sink)->write(wave));
        REQUIRE((*sink)->finish());
    }
    std::string recording;
    {
        std::ifstream in(ogg, std::ios::binary);
        recording.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>{});
    }
    std::filesystem::remove(ogg);
    return recording;
}

inline void put(const std::filesystem::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    REQUIRE(out.good());
}

} // namespace ghostnote::audio::test

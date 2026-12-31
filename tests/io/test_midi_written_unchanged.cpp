// SPDX-License-Identifier: AGPL-3.0-or-later
// The export as written (ADR-0009) is what it was: every byte, whatever else the
// writer learns (ADR-0440). The hashes are of the files the writer made before
// the export as it sounds was added; change one only when the written export
// itself is meant to change. The same for the export as it sounds without a
// channel a string, whose hashes are of the files made before the strings'
// bends were added (ADR-0443).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace {

namespace core = ghostnote::core;

std::uint64_t fnv1a(std::string_view bytes) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : bytes) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
    }
    return hash;
}

struct Golden {
    const char* file;
    bool stringChannels;
    std::uint64_t hash;
};

core::Song load(const char* name) {
    auto result = ghostnote::io::importGuitarProFile(std::filesystem::path(GHOSTNOTE_CORPUS_DIR) /
                                                     "gp" / name);
    if (!result) {
        FAIL(result.error().message);
    }
    return std::move(result->song);
}

} // namespace

TEST_CASE("The MIDI file written as the score is written does not change", "[io][midi]") {
    // Songs with repeats and jumps, fermatas, ornaments, strums, tremolo, played
    // timing, hairpins and many tracks; also a channel a string. The two of those
    // with vibrato were made again when it came in late (ADR-0498): only their
    // pitch bends changed.
    const Golden goldens[] = {
        {"band.gp", false, 610714000331971715ULL},
        {"band.gp", true, 943754395364387000ULL},
        {"guitar-techniques.gp", false, 3059630150380489587ULL},
        {"guitar-techniques.gp", true, 12564431151330513007ULL},
        {"techniques.gp5", false, 13690668613233151284ULL},
        {"rasgueado.gp", false, 9428476836252828314ULL},
        {"fermatas.gp", false, 17714982237302542164ULL},
        {"dal-segno.gp5", false, 16437325633211564400ULL},
        {"double-coda.gp", false, 12422685519106116311ULL},
        {"swell.gp5", false, 4542858948293818205ULL},
        {"simile.gp", false, 14609626400709616345ULL},
        {"slurs.gp", false, 10229600967435405378ULL},
        {"whammy-bar.gp", true, 1294188006662710456ULL},
        {"piano.gp5", false, 15601629172210406462ULL},
        {"quartet.gp4", false, 10509549555948053216ULL},
        {"sound-change.gp", false, 18132270438670115044ULL},
    };
    for (const Golden& golden : goldens) {
        CAPTURE(golden.file, golden.stringChannels);
        const core::Song song = load(golden.file);
        const auto result = ghostnote::io::exportMidi(
            song, {.threads = 1, .stringChannels = golden.stringChannels});
        const std::uint64_t hash = fnv1a(result.data);
        INFO("hash " << hash << "ULL");
        CHECK(hash == golden.hash);
    }
}

TEST_CASE("The MIDI file written as it sounds does not change without a channel a string",
          "[io][midi][played]") {
    // Made before ADR-0445 (techniques as General MIDI programs), except the
    // three files that have palm mutes, harmonics or dead notes, which gained the
    // program changes (and nothing else) and were made again.
    // The four with strums were made again when strums took the time their file
    // says (ADR-0478).
    const Golden goldens[] = {
        {"band.gp", false, 110940445240381265ULL},
        {"guitar-techniques.gp", false, 779071120523666695ULL},
        {"techniques.gp5", false, 5875387647136169367ULL},
        {"rasgueado.gp", false, 18036147199430831992ULL},
        {"fermatas.gp", false, 17714982237302542164ULL},
        {"dal-segno.gp5", false, 16437325633211564400ULL},
        {"double-coda.gp", false, 12422685519106116311ULL},
        {"swell.gp5", false, 4542858948293818205ULL},
        {"simile.gp", false, 14609626400709616345ULL},
        {"slurs.gp", false, 10229600967435405378ULL},
        {"whammy-bar.gp", false, 9976518392767987050ULL},
        {"piano.gp5", false, 12004919216558222695ULL},
        {"quartet.gp4", false, 10614423260279818505ULL},
        {"sound-change.gp", false, 18132270438670115044ULL},
    };
    for (const Golden& golden : goldens) {
        CAPTURE(golden.file);
        const core::Song song = load(golden.file);
        const ghostnote::audio::Sequence sequence(song);
        const auto result =
            ghostnote::io::exportMidiAsPlayed(song, sequence.performance(), {.threads = 1});
        const std::uint64_t hash = fnv1a(result.data);
        INFO("hash " << hash << "ULL");
        CHECK(hash == golden.hash);
    }
}

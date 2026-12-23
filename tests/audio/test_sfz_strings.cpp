// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include "playback.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <utility>

namespace {
namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

core::Song twoStrings(bool capo) {
    core::Song song;
    song.addTrack(
        core::Track("Guitar", {.kind = core::InstrumentKind::Fretted},
                    {core::Staff(core::Clef::Treble8vb, core::Tuning::preset("guitar"))}));
    song.appendMeasures(1);
    auto& staff = song.track(0).staff(0);
    if (capo) {
        staff.setTuning(core::Tuning{core::Pitch::fromMidi(62), core::Pitch::fromMidi(57)}, 2);
    }
    auto& beats = staff.measure(0).voices.at(0).beats;
    beats.push_back(
        {.duration = core::Duration(core::NoteValue::Half), .notes = {staff.frettedNote(1, 0)}});
    beats.push_back(
        {.duration = core::Duration(core::NoteValue::Half), .notes = {staff.frettedNote(2, 5)}});
    return song;
}

TEST_CASE("SFZ: played and rendered events keep the tab string of identical pitches",
          "[audio][sfz]") {
    const auto song = twoStrings(false);
    const audio::Sequence sequence(song);
    const auto frames = audio::detail::eventsByTrack(sequence, 1, 48000);
    REQUIRE(frames[0].size() == 4);
    CHECK(frames[0][0].note.key == 64);
    CHECK(frames[0][0].note.key == frames[0][2].note.key);
    CHECK(frames[0][0].note.string == 1);
    CHECK(frames[0][2].note.string == 2);
}

TEST_CASE("SFZ: open E and the same E on the second string can use different takes",
          "[audio][sfz]") {
    auto program = audio::parseSfz("<control> label_cc71=StringNumber set_cc71=1\n"
                                   "<region> sample=*sine key=64 locc71=1 hicc71=1\n"
                                   "<region> sample=*silence key=64 locc71=2 hicc71=2\n",
                                   [](std::string_view) -> std::expected<std::string, std::string> {
                                       return std::unexpected(std::string("no includes"));
                                   });
    REQUIRE(program);
    const auto bank = audio::SfzBank::load(*std::move(program), {}, "two strings");
    REQUIRE(bank);
    const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
    const auto sound = (*bank)->sound(guitar, 48000);
    auto audible = [&](int string) {
        sound->reset();
        sound->noteOn({64, 96, audio::Touch::Normal, string});
        std::array<float, 512> frames{};
        sound->render(frames);
        return std::ranges::any_of(frames, [](float sample) { return sample != 0; });
    };
    CHECK(audible(1));
    CHECK_FALSE(audible(2));
    CHECK(audible(0));
    CHECK(audible(3));

    // Both positions still sound E4 when tuned down a whole step with capo 2.
    const auto song = twoStrings(true);
    const audio::Sequence sequence(song);
    audio::OfflineRenderer renderer(
        song, sequence, {.sampleRate = 48000, .tail = 0, .bank = *bank, .master = false});
    const auto stereo = renderer.renderRest();
    REQUIRE(stereo.size() == 192000);
    const auto attack = std::span(stereo).subspan(4800, 4800);
    const auto second = std::span(stereo).subspan(144000, 4800);
    CHECK(std::ranges::any_of(attack, [](float v) { return v != 0; }));
    CHECK(std::ranges::all_of(second, [](float v) { return v > -0.00001f && v < 0.00001f; }));

    audio::detail::HeldNotes held;
    held.follow({.note = {64, 96, audio::Touch::Normal, 2}});
    sound->reset();
    held.strike(*sound, false);
    std::array<float, 512> frames{};
    sound->render(frames);
    CHECK(std::ranges::all_of(frames, [](float sample) { return sample == 0; }));
    STATIC_REQUIRE(sizeof(audio::NoteEvent) == 32);
    STATIC_REQUIRE(sizeof(audio::detail::FrameEvent) == 24);
}
} // namespace

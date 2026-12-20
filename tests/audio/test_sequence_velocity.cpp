// SPDX-License-Identifier: AGPL-3.0-or-later
// A played note's velocity is the one core's writtenNoteVelocity() gives its
// effects: the sequence does not carry a rule of its own for dynamics, accents,
// ghost notes and a note's own velocity.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace core = ghostnote::core;

namespace {

// Every dynamic, accent and ghosting with each kind of own velocity.
std::vector<core::NoteEffects> effectsTable() {
    constexpr std::array<core::NoteVelocity, 9> kOwn{{
        {},
        {.mode = core::VelocityMode::Offset, .value = -127},
        {.mode = core::VelocityMode::Offset, .value = -10},
        {.mode = core::VelocityMode::Offset, .value = 0},
        {.mode = core::VelocityMode::Offset, .value = 10},
        {.mode = core::VelocityMode::Offset, .value = 127},
        {.mode = core::VelocityMode::Value, .value = 1},
        {.mode = core::VelocityMode::Value, .value = 64},
        {.mode = core::VelocityMode::Value, .value = 127},
    }};
    std::vector<core::NoteEffects> table;
    for (int d = 0; d <= static_cast<int>(core::Dynamic::FFF); ++d) {
        for (const core::Accent accent :
             {core::Accent::None, core::Accent::Accent, core::Accent::Marcato}) {
            for (const bool ghost : {false, true}) {
                for (const core::NoteVelocity& own : kOwn) {
                    core::NoteEffects fx;
                    fx.dynamic = static_cast<core::Dynamic>(d);
                    fx.accent = accent;
                    fx.ghost = ghost;
                    fx.velocity = own;
                    table.push_back(fx);
                }
            }
        }
    }
    return table;
}

core::Song songOf(const std::vector<core::NoteEffects>& table) {
    core::Song song;
    song.addTrack(core::Track(
        "Piano", core::Instrument{.name = "Piano", .kind = core::InstrumentKind::Keyboard},
        {core::Staff{}}));
    song.appendMeasures(table.size());
    for (std::size_t m = 0; m < table.size(); ++m) {
        core::Note note{.pitch = core::Pitch::fromMidi(60)};
        note.effects = table[m];
        song.track(0).staff(0).measure(m).voices[0].beats = {core::Beat{
            .duration = core::Duration(core::NoteValue::Whole), .notes = {std::move(note)}}};
    }
    return song;
}

} // namespace

TEST_CASE("Sequence: a note's velocity is core's written velocity of its effects",
          "[audio][sequence][velocity]") {
    const std::vector<core::NoteEffects> table = effectsTable();
    const ghostnote::audio::Sequence sequence(songOf(table));
    REQUIRE(sequence.notes().size() == table.size());
    for (std::size_t i = 0; i < table.size(); ++i) {
        const core::NoteEffects& fx = table[i];
        INFO("note " << i);
        CHECK(sequence.notes()[i].velocity ==
              core::writtenNoteVelocity(core::dynamicVelocity(fx.dynamic), fx));
    }
}

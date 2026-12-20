// SPDX-License-Identifier: AGPL-3.0-or-later
// MIDI reads a written note's velocity from the rule core owns
// (writtenNoteVelocity(), applyNoteVelocity(), accentedVelocity()): the export
// as written applies the note's own velocity to its dynamic's, and the import
// writes a played velocity back as a dynamic, an accent or a ghost note that
// core reads as the same velocity.
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/midi.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using ghostnote::io::exportMidi;
using ghostnote::io::importMidi;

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

// A song of one track, a whole note in each measure carrying one entry of `table`.
core::Song songOf(const std::vector<core::NoteEffects>& table, bool fretted) {
    core::Song song;
    if (fretted) {
        song.addTrack(core::Track(
            "Guitar", core::Instrument{.name = "Guitar", .kind = core::InstrumentKind::Fretted},
            {core::Staff(core::Clef::Treble8vb, core::Tuning::preset("guitar"))}));
    } else {
        song.addTrack(core::Track(
            "Piano", core::Instrument{.name = "Piano", .kind = core::InstrumentKind::Keyboard},
            {core::Staff{}}));
    }
    song.appendMeasures(table.size());
    for (std::size_t m = 0; m < table.size(); ++m) {
        core::Note note = fretted ? song.track(0).staff(0).frettedNote(3, 2)
                                  : core::Note{.pitch = core::Pitch::fromMidi(60)};
        note.effects = table[m];
        song.track(0).staff(0).measure(m).voices[0].beats = {core::Beat{
            .duration = core::Duration(core::NoteValue::Whole), .notes = {std::move(note)}}};
    }
    return song;
}

// The velocities of the file's note-ons, in time order.
std::vector<int> noteOnVelocities(const std::string& data) {
    struct On {
        std::int64_t tick;
        int velocity;
    };
    std::vector<On> ons;
    std::size_t at = 14; // after the header chunk
    const auto byteAt = [&](std::size_t i) {
        return static_cast<unsigned char>(data[i]);
    };
    while (at + 8 <= data.size()) {
        const std::size_t size = (std::size_t{byteAt(at + 4)} << 24) |
                                 (std::size_t{byteAt(at + 5)} << 16) |
                                 (std::size_t{byteAt(at + 6)} << 8) | byteAt(at + 7);
        std::size_t i = at + 8;
        const std::size_t end = i + size;
        at = end;
        std::int64_t tick = 0;
        int status = 0;
        while (i < end) {
            std::int64_t delta = 0;
            while ((byteAt(i) & 0x80) != 0) {
                delta = (delta << 7) | (byteAt(i++) & 0x7F);
            }
            delta = (delta << 7) | byteAt(i++);
            tick += delta;
            if (byteAt(i) >= 0x80) {
                status = byteAt(i++);
            }
            if (status == 0xFF) {
                ++i; // meta type
                std::size_t length = 0;
                while ((byteAt(i) & 0x80) != 0) {
                    length = (length << 7) | (byteAt(i++) & 0x7F);
                }
                length = (length << 7) | byteAt(i++);
                i += length;
            } else if (status == 0xF0 || status == 0xF7) {
                std::size_t length = 0;
                while ((byteAt(i) & 0x80) != 0) {
                    length = (length << 7) | (byteAt(i++) & 0x7F);
                }
                length = (length << 7) | byteAt(i++);
                i += length;
            } else {
                const int kind = status & 0xF0;
                const int velocity = byteAt(i + 1);
                i += (kind == 0xC0 || kind == 0xD0) ? 1 : 2;
                if (kind == 0x90 && velocity > 0) {
                    ons.push_back({tick, velocity});
                }
            }
        }
    }
    std::ranges::stable_sort(ons, {}, &On::tick);
    std::vector<int> result;
    for (const On& on : ons) {
        result.push_back(on.velocity);
    }
    return result;
}

struct Event {
    std::int64_t tick;
    std::vector<int> data;
};

// A format 0 file of one track, 480 ticks to the quarter note.
std::string smf(const std::vector<Event>& events) {
    std::string out{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 1, '\xE0'};
    std::string body;
    std::int64_t tick = 0;
    for (const Event& event : events) {
        auto delta = static_cast<std::uint32_t>(event.tick - tick);
        tick = event.tick;
        std::string groups{static_cast<char>(delta & 0x7F)};
        while ((delta >>= 7) != 0) {
            groups.insert(groups.begin(), static_cast<char>((delta & 0x7F) | 0x80));
        }
        body += groups;
        for (const int byte : event.data) {
            body.push_back(static_cast<char>(byte));
        }
    }
    body += std::string{0, '\xFF', 0x2F, 0};
    const auto size = static_cast<std::uint32_t>(body.size());
    out += std::string{'M',
                       'T',
                       'r',
                       'k',
                       static_cast<char>(size >> 24),
                       static_cast<char>(size >> 16),
                       static_cast<char>(size >> 8),
                       static_cast<char>(size)};
    return out + body;
}

std::vector<std::uint8_t> bytesOf(const std::string& data) {
    return {data.begin(), data.end()};
}

// The notes of track 0, staff 0, in the order they are written.
std::vector<core::NoteEffects> writtenEffects(const core::Song& song) {
    std::vector<core::NoteEffects> result;
    const core::Staff& staff = song.track(0).staff(0);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        for (const core::Voice& voice : staff.measure(m).voices) {
            for (const core::Beat& beat : voice.beats) {
                for (const core::Note& note : beat.notes) {
                    result.push_back(note.effects);
                }
            }
        }
    }
    return result;
}

} // namespace

TEST_CASE("MIDI export as written gives each note its dynamic's velocity and its own",
          "[io][midi][velocity]") {
    const std::vector<core::NoteEffects> table = effectsTable();
    for (const bool fretted : {false, true}) {
        CAPTURE(fretted);
        const core::Song song = songOf(table, fretted);
        const auto velocities =
            noteOnVelocities(exportMidi(song, {.threads = 1, .stringChannels = fretted}).data);
        REQUIRE(velocities.size() == table.size());
        for (std::size_t i = 0; i < table.size(); ++i) {
            // As written ignores accents and ghosting: the note's own velocity
            // moves the dynamic's, brought into range.
            const int expected =
                core::applyNoteVelocity(core::dynamicVelocity(table[i].dynamic), table[i].velocity);
            INFO("note " << i);
            CHECK(velocities[i] == expected);
        }
    }
}

TEST_CASE("MIDI import writes every velocity back so that core reads it again",
          "[io][midi][velocity]") {
    // One quarter note in each measure at each velocity, played: the
    // measure's dynamic, accent or ghosting and, when those cannot say it, the
    // note's own velocity make core read what was played.
    std::vector<Event> events;
    constexpr int kVelocities = 127;
    for (int v = 1; v <= kVelocities; ++v) {
        const std::int64_t start = static_cast<std::int64_t>(v - 1) * 1920;
        events.push_back({start, {0x90, 60, v}});
        events.push_back({start + 480, {0x80, 60, 0}});
    }
    const auto imported = importMidi(bytesOf(smf(events)));
    REQUIRE(imported.has_value());
    const std::vector<core::NoteEffects> written = writtenEffects(imported->song);
    REQUIRE(written.size() == static_cast<std::size_t>(kVelocities));
    for (int v = 1; v <= kVelocities; ++v) {
        const core::NoteEffects& fx = written[static_cast<std::size_t>(v - 1)];
        INFO("velocity " << v);
        CHECK(core::writtenNoteVelocity(core::dynamicVelocity(fx.dynamic), fx) == v);
    }
}

TEST_CASE("MIDI import reads velocities of the dynamics as those dynamics",
          "[io][midi][velocity]") {
    // Written from dynamics (by Ghostnote or another program): each note its
    // dynamic, no accent, no ghosting, no velocity of its own.
    std::vector<Event> events;
    for (int d = 0; d <= static_cast<int>(core::Dynamic::FFF); ++d) {
        const std::int64_t start = static_cast<std::int64_t>(d) * 1920;
        events.push_back({start, {0x90, 60, core::dynamicVelocity(static_cast<core::Dynamic>(d))}});
        events.push_back({start + 480, {0x80, 60, 0}});
    }
    const auto imported = importMidi(bytesOf(smf(events)));
    REQUIRE(imported.has_value());
    const std::vector<core::NoteEffects> written = writtenEffects(imported->song);
    REQUIRE(written.size() == 8);
    for (std::size_t d = 0; d < written.size(); ++d) {
        CHECK(written[d].dynamic == static_cast<core::Dynamic>(d));
        CHECK(written[d].accent == core::Accent::None);
        CHECK_FALSE(written[d].ghost);
        CHECK_FALSE(written[d].velocity.isCustom());
    }
}

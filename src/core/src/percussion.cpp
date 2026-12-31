// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/percussion_edit.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
namespace ghostnote::core {
namespace {
using enum DrumGroup;
using enum DrumHead;

/// Where a stroke is written, in half staff spaces below the top line (the
/// top line is 0, the middle line 4), and how.
struct Place {
    int step = 4;
    DrumHead head = Normal;
    bool foot = false;
};
constexpr std::optional<Place> at(int step, DrumHead head = Normal, bool foot = false) {
    return Place{step, head, foot};
}

struct Row {
    int id;
    std::string_view name;
    DrumGroup group;
    int output;
    int piece;
    std::optional<Place> place; ///< none: a variant takes its piece's place
    int cuts;                   ///< the output key it stops while it rings; 0 for none
    bool silent;                ///< a choke: it stops a sound and plays none
    DrumMark mark;              ///< written over the note
    constexpr Row(int id_, std::string_view name_, DrumGroup group_, int output_, int piece_,
                  std::optional<Place> place_ = std::nullopt, int cuts_ = 0, bool silent_ = false,
                  DrumMark mark_ = DrumMark::None)
        : id(id_), name(name_), group(group_), output(output_), piece(piece_), place(place_),
          cuts(cuts_), silent(silent_), mark(mark_) {}
};

// One row for each stroke, in order of id (ADR-0470). A new stroke is one row.
constexpr auto kRows = std::to_array<Row>({
    {27, "High Q", DrumGroup::Other, 27, 27},
    {28, "Slap", DrumGroup::Other, 28, 28},
    {30, "Reverse cymbal", DrumGroup::Auxiliary, 49, 30},
    {31, "Side stick (alternate)", DrumGroup::Snare, 37, 38, at(3, CircleX)},
    {33, "Metronome", DrumGroup::Other, 76, 33},
    {34, "Metronome bell", DrumGroup::Other, 77, 34},
    {35, "Acoustic kick", DrumGroup::Kick, 35, 35, at(7, Normal, true)},
    {36, "Kick", DrumGroup::Kick, 36, 36, at(7, Normal, true)},
    {37, "Side stick", DrumGroup::Snare, 37, 38, at(3, CircleX)},
    {38, "Snare", DrumGroup::Snare, 38, 38, at(3)},
    {39, "Hand clap", DrumGroup::Auxiliary, 39, 39},
    {40, "Electric snare", DrumGroup::Snare, 40, 40, at(3)},
    {41, "Low floor tom", DrumGroup::Toms, 41, 41, at(5)},
    {42, "Closed hi-hat", DrumGroup::Hats, 42, 42, at(-1, X), 46},
    {43, "Floor tom", DrumGroup::Toms, 43, 43, at(5)},
    {44, "Hi-hat pedal", DrumGroup::Hats, 44, 44, at(9, X, true), 46},
    {45, "Low tom", DrumGroup::Toms, 45, 45, at(2)},
    {46, "Open hi-hat", DrumGroup::Hats, 46, 42, at(-1, X), 46, false, DrumMark::Open},
    {47, "Mid tom", DrumGroup::Toms, 47, 47, at(2)},
    {48, "High-mid tom", DrumGroup::Toms, 48, 48, at(1)},
    {49, "High crash", DrumGroup::Crashes, 49, 49, at(-2, X)},
    {50, "High tom", DrumGroup::Toms, 50, 50, at(1)},
    {51, "Ride", DrumGroup::Ride, 51, 51, at(0, X)},
    {52, "China", DrumGroup::China, 52, 52, at(-3, X)},
    {53, "Ride bell", DrumGroup::Ride, 53, 51, at(0, Diamond)},
    {54, "Tambourine", DrumGroup::Shakers, 54, 54},
    {55, "Splash", DrumGroup::Splash, 55, 55, at(-3, X)},
    {56, "Cowbell", DrumGroup::Bells, 56, 56, at(1, Diamond)},
    {57, "Medium crash", DrumGroup::Crashes, 57, 57, at(-2, X)},
    {58, "Vibraslap", DrumGroup::Auxiliary, 58, 58},
    {59, "Second ride", DrumGroup::Ride, 59, 59, at(0, X)},
    {60, "High bongo", DrumGroup::Bongos, 60, 60, at(2)},
    {61, "Low bongo", DrumGroup::Bongos, 61, 61, at(4)},
    {62, "Muted high conga", DrumGroup::Congas, 62, 63, at(2, X)},
    {63, "Open high conga", DrumGroup::Congas, 63, 63, at(2)},
    {64, "Low conga", DrumGroup::Congas, 64, 64, at(4)},
    {65, "High timbale", DrumGroup::Timbales, 65, 65},
    {66, "Low timbale", DrumGroup::Timbales, 66, 66},
    {67, "High agogo", DrumGroup::Bells, 67, 67},
    {68, "Low agogo", DrumGroup::Bells, 68, 68},
    {69, "Cabasa", DrumGroup::Shakers, 69, 69},
    {70, "Maracas", DrumGroup::Shakers, 70, 70},
    {71, "Short whistle", DrumGroup::Auxiliary, 71, 71},
    {72, "Long whistle", DrumGroup::Auxiliary, 72, 72},
    {73, "Short guiro", DrumGroup::Auxiliary, 73, 73},
    {74, "Long guiro", DrumGroup::Auxiliary, 74, 74},
    {75, "Claves", DrumGroup::Auxiliary, 75, 75},
    {76, "High woodblock", DrumGroup::Auxiliary, 76, 76},
    {77, "Low woodblock", DrumGroup::Auxiliary, 77, 77},
    {78, "Muted cuica", DrumGroup::Auxiliary, 78, 79, std::nullopt, 0, false, DrumMark::Closed},
    {79, "Open cuica", DrumGroup::Auxiliary, 79, 79},
    {80, "Muted triangle", DrumGroup::Triangle, 80, 81, std::nullopt, 81, false, DrumMark::Closed},
    {81, "Open triangle", DrumGroup::Triangle, 81, 81},
    {82, "Shaker", DrumGroup::Shakers, 70, 82},
    {83, "Jingle bell", DrumGroup::Bells, 56, 83},
    {84, "Bell tree", DrumGroup::Bells, 56, 84},
    {85, "Castanets", DrumGroup::Auxiliary, 75, 85},
    {86, "Surdo", DrumGroup::Auxiliary, 41, 86},
    {87, "Muted surdo", DrumGroup::Auxiliary, 43, 86, std::nullopt, 0, false, DrumMark::Closed},
    {91, "Rimshot", DrumGroup::Snare, 40, 38, at(3, Diamond)},
    {92, "Half-open hi-hat", DrumGroup::Hats, 46, 42, at(-1, Diamond), 46},
    {93, "Ride edge", DrumGroup::Ride, 51, 51, at(0, X)},
    {94, "Ride choke", DrumGroup::Ride, 51, 51, at(0, Diamond), 51, true},
    {95, "Splash choke", DrumGroup::Splash, 55, 55, at(-3, Diamond), 55, true},
    {96, "China choke", DrumGroup::China, 52, 52, at(-3, Diamond), 52, true},
    {97, "High crash choke", DrumGroup::Crashes, 49, 49, at(-2, Diamond), 49, true},
    {98, "Medium crash choke", DrumGroup::Crashes, 57, 57, at(-2, Diamond), 57, true},
    {99, "Low cowbell", DrumGroup::Bells, 56, 99, at(1, Diamond)},
    {100, "Low cowbell tip", DrumGroup::Bells, 56, 99},
    {101, "Cowbell tip", DrumGroup::Bells, 56, 56},
    {102, "High cowbell", DrumGroup::Bells, 56, 102, at(1, Diamond)},
    {103, "High cowbell tip", DrumGroup::Bells, 56, 102},
    {104, "Muted high bongo", DrumGroup::Bongos, 60, 60, at(2, X)},
    {105, "High bongo slap", DrumGroup::Bongos, 60, 60, at(2, Diamond)},
    {106, "Muted low bongo", DrumGroup::Bongos, 61, 61, at(4, X)},
    {107, "Low bongo slap", DrumGroup::Bongos, 61, 61, at(4, Diamond)},
    {108, "Low conga slap", DrumGroup::Congas, 64, 64, at(4, Diamond)},
    {109, "Muted low conga", DrumGroup::Congas, 64, 64, at(4, X)},
    {110, "High conga slap", DrumGroup::Congas, 63, 63, at(2, Diamond)},
    {111, "Tambourine return", DrumGroup::Shakers, 54, 54},
    {112, "Tambourine roll", DrumGroup::Shakers, 54, 54},
    {113, "Tambourine hand", DrumGroup::Shakers, 54, 54},
    {114, "Gran cassa", DrumGroup::Auxiliary, 36, 114},
    {115, "Piatti", DrumGroup::Auxiliary, 49, 115},
    {116, "Piatti hand", DrumGroup::Auxiliary, 49, 115},
    {117, "Cabasa return", DrumGroup::Shakers, 69, 69},
    {118, "Left maraca return", DrumGroup::Shakers, 70, 70},
    {119, "Right maraca", DrumGroup::Shakers, 70, 119},
    {120, "Right maraca return", DrumGroup::Shakers, 70, 119},
    {122, "Shaker return", DrumGroup::Shakers, 70, 82},
    {123, "Bell tree return", DrumGroup::Bells, 56, 84},
    {124, "Thumb tap", DrumGroup::Auxiliary, 75, 124},
    {125, "Finger tap", DrumGroup::Auxiliary, 75, 125},
    {126, "Alternate ride", DrumGroup::Ride, 59, 59, at(0, X)},
    {127, "Alternate ride bell", DrumGroup::Ride, 53, 59, at(0, Diamond)},
});

constexpr std::array<std::uint8_t, 128> kRowOf = [] {
    std::array<std::uint8_t, 128> index{};
    for (std::size_t i = 0; i < kRows.size(); ++i) {
        index[static_cast<std::size_t>(kRows[i].id)] = static_cast<std::uint8_t>(i + 1);
    }
    return index;
}();

constexpr bool rowsInOrder() {
    for (std::size_t i = 0; i < kRows.size(); ++i) {
        const Row& row = kRows[i];
        if (row.id < 0 || row.id > 127 || (i > 0 && kRows[i - 1].id >= row.id)) {
            return false;
        }
        if (row.piece < 0 || row.piece > 127 || row.output < 0 || row.output > 127) {
            return false;
        }
    }
    return true;
}
static_assert(rowsInOrder(), "the rows of kRows run in order of id, each id once");

/// The place of every id: its own, else its piece's, else the middle line.
constexpr std::array<Place, 128> kPlaces = [] {
    std::array<Place, 128> places{};
    for (const Row& row : kRows) {
        if (row.place) {
            places[static_cast<std::size_t>(row.id)] = *row.place;
        }
    }
    for (const Row& row : kRows) {
        if (!row.place && row.piece != row.id) {
            const auto piece = kRowOf[static_cast<std::size_t>(row.piece)];
            if (piece != 0 && kRows[piece - 1].place) {
                places[static_cast<std::size_t>(row.id)] = *kRows[piece - 1].place;
            }
        }
    }
    return places;
}();
} // namespace

DrumSound drumSound(int id) noexcept {
    if (id < 0 || id > 127 || kRowOf[static_cast<std::size_t>(id)] == 0) {
        return {"Unmapped", DrumGroup::Other, id, id, Place{}.step, DrumHead::Normal, false, 0,
                false,      DrumMark::None};
    }
    const Row& row = kRows[kRowOf[static_cast<std::size_t>(id)] - 1u];
    const Place& place = kPlaces[static_cast<std::size_t>(id)];
    return {row.name,   row.group,  row.output, row.piece,  place.step,
            place.head, place.foot, row.cuts,   row.silent, row.mark};
}
bool drumKnown(int id) noexcept {
    return id >= 0 && id <= 127 && kRowOf[static_cast<std::size_t>(id)] != 0;
}
int drumNamed(std::string_view name) noexcept {
    for (const Row& row : kRows) {
        if (row.name == name) {
            return row.id;
        }
    }
    return 0;
}
Note drumNote(int id) {
    const DrumSound sound = drumSound(id);
    Note note;
    note.pitch = Pitch::fromMidi(sound.output);
    if (id != sound.output) {
        note.drumArticulation = static_cast<std::uint8_t>(id);
    }
    return note;
}
Note drumNoteOfKey(int key) {
    if (!drumKitKey(key) && drumKnown(key)) {
        return drumNote(key);
    }
    Note note;
    note.pitch = Pitch::fromMidi(key);
    return note;
}
int hatPedalOf(const Note& note) noexcept {
    const int stroke = drumId(note);
    if (!drumOnPedal(stroke)) {
        return -1;
    }
    return note.effects.hatPedal.isSet() ? note.effects.hatPedal.value : hatPedalOf(stroke);
}
void setHatPedal(Note& note, HatPedal pedal) {
    if (!drumOnPedal(drumId(note))) {
        return;
    }
    const int stroke = pedal.isSet() ? hatStrokeAt(pedal.value) : drumId(note);
    if (!pedal.isSet() && !drumKitKey(note.pitch.midiNumber())) {
        note.pitch = drumNote(stroke).pitch;
    }
    note.drumArticulation =
        static_cast<std::uint8_t>(stroke == note.pitch.midiNumber() ? 0 : stroke);
    note.effects.hatPedal = pedal;
}
bool tellsHatPedal(const Track& track) {
    const auto tells = [](const Note& note) {
        return note.effects.hatPedal.isSet() && drumOnPedal(drumId(note));
    };
    if (track.instrument().kind != InstrumentKind::Percussion) {
        return false;
    }
    for (std::size_t s = 0; s < track.staffCount(); ++s) {
        const Staff& staff = track.staff(s);
        for (std::size_t m = 0; m < staff.measureCount(); ++m) {
            for (const Voice& voice : staff.measure(m).voices) {
                for (const Beat& beat : voice.beats) {
                    if (std::ranges::any_of(beat.notes, tells) ||
                        std::ranges::any_of(beat.graces, [&](const Grace& grace) {
                            return std::ranges::any_of(grace.notes, tells);
                        })) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}
void strikeDrumKey(Note& note, int key, int stroke) {
    const int pedal = hatPedalOf(note);
    const std::int8_t to = note.effects.hatPedal.to;
    note.pitch = Pitch::fromMidi(key);
    note.drumSource = 0;
    note.effects.hatPedal = {};
    if (stroke != kDrumByPedal) {
        note.drumArticulation = static_cast<std::uint8_t>(stroke);
        return;
    }
    note.drumArticulation = 42;
    setHatPedal(note, {static_cast<std::int8_t>(pedal >= 0 ? pedal : hatPedalOf(42)), to});
}
int drumExchangeKey(int id) noexcept {
    return !drumKitKey(id) && drumKnown(id) ? id : drumSound(id).output;
}
int drumExchangeKey(const Note& note) noexcept {
    return note.drumArticulation ? drumExchangeKey(static_cast<int>(note.drumArticulation))
                                 : note.pitch.midiNumber();
}
std::uint8_t impliedDrumSource(const DrumKit* kit, const Note& note) noexcept {
    if (!kit || note.drumArticulation) {
        return 0;
    }
    const int pitch = note.pitch.midiNumber();
    std::uint8_t found = 0;
    for (std::size_t i = 0; i < kit->sources.size(); ++i) {
        const auto& item = kit->sources[i];
        if (item.midi != pitch || item.id != pitch) {
            continue;
        }
        if (found || i >= 255) {
            return 0;
        }
        found = static_cast<std::uint8_t>(i + 1);
    }
    return found;
}
int drumIdAt(int step, DrumHead head) noexcept {
    int sameStep = -1;
    for (int id = 35; id <= 81; ++id) {
        if (kRowOf[static_cast<std::size_t>(id)] == 0 ||
            kPlaces[static_cast<std::size_t>(id)].step != step) {
            continue;
        }
        if (kPlaces[static_cast<std::size_t>(id)].head == head) {
            return id;
        }
        if (sameStep < 0) {
            sameStep = id;
        }
    }
    return sameStep;
}
bool drumChoke(int id) noexcept {
    return drumSound(id).silent;
}
std::string_view drumGroupName(DrumGroup group) noexcept {
    constexpr std::array<std::string_view, kDrumGroups> names{
        "Kick",  "Snare",  "Hi-hat", "Toms",     "Ride",    "Crash",    "Splash",    "China",
        "Bells", "Congas", "Bongos", "Timbales", "Shakers", "Triangle", "Auxiliary", "Other"};
    return group < DrumGroup::Count ? names[static_cast<std::size_t>(group)] : std::string_view{};
}
int drumId(const Note& note) noexcept {
    return note.drumArticulation ? note.drumArticulation : note.pitch.midiNumber();
}
int drumLaneKey(const Note& note) noexcept {
    const int id = drumId(note);
    return id == 46 || id == 53 || id == 37 ? id : drumSound(id).piece;
}
int drumLaneOf(int laneKey) noexcept {
    const auto pieces = drumPieces();
    const auto found = std::ranges::find(pieces, laneKey, &DrumPiece::key);
    return found == pieces.end() ? 0 : static_cast<int>(found - pieces.begin()) + 1;
}
int drumLaneKeyAt(int lane) noexcept {
    const auto pieces = drumPieces();
    return lane < 1 || static_cast<std::size_t>(lane) > pieces.size()
               ? 0
               : pieces[static_cast<std::size_t>(lane) - 1].key;
}
int drumLane(const Note& note) noexcept {
    return drumLaneOf(drumLaneKey(note));
}
std::size_t drumLaneOrder(const Note& note) noexcept {
    const int lane = drumLane(note);
    return lane == 0 ? drumPieces().size() : static_cast<std::size_t>(lane) - 1;
}
int drumChoice(int laneKey, int digit) noexcept {
    if (digit < 1 || digit > 4) {
        return -1;
    }
    const int piece = drumSound(laneKey).piece;
    constexpr std::array<std::array<int, 4>, 16> choices{{{42, 92, 46, -1},
                                                          {38, 37, 91, -1},
                                                          {51, 93, 53, 94},
                                                          {49, 97, -1, -1},
                                                          {57, 98, -1, -1},
                                                          {52, 96, -1, -1},
                                                          {55, 95, -1, -1},
                                                          {63, 62, 110, -1},
                                                          {64, 109, 108, -1},
                                                          {60, 104, 105, -1},
                                                          {61, 106, 107, -1},
                                                          {81, 80, -1, -1},
                                                          {56, 101, -1, -1},
                                                          {99, 100, -1, -1},
                                                          {102, 103, -1, -1},
                                                          {54, 111, 112, 113}}};
    for (const auto& row : choices) {
        if (row.front() == piece) {
            return row[static_cast<std::size_t>(digit - 1)];
        }
    }
    return digit == 1 ? piece : -1;
}
std::span<const DrumMicrophone> drumMicrophones(const Instrument& instrument) noexcept {
    if (!instrument.kit) {
        return {};
    }
    return instrument.kit->microphones;
}
bool sameDrumsButMicrophones(const Instrument& a, const Instrument& b) noexcept {
    static const DrumKit kNothingSet;
    const DrumKit& one = a.kit ? *a.kit : kNothingSet;
    const DrumKit& other = b.kit ? *b.kit : kNothingSet;
    return one.sources == other.sources && one.levels == other.levels &&
           one.brushes == other.brushes;
}
DrumLevel drumMix(const Instrument& instrument, int id) noexcept {
    if (!instrument.kit) {
        return {};
    }
    const auto& levels = instrument.kit->levels;
    auto level = levels[static_cast<std::size_t>(drumSound(id).group)];
    if (!level.solo && std::ranges::any_of(levels, &DrumLevel::solo)) {
        level.mute = true;
    }
    return level;
}

namespace {
template <class GetMeasure>
void countMeasure(DrumUsage& usage, std::size_t staves, GetMeasure get, bool add) {
    std::array<bool, kDrumGroups> counted{};
    const auto adjust = [add](std::size_t& value) {
        if (add) {
            ++value;
        } else {
            --value;
        }
    };
    static_assert(Measure::kMaxVoices == 4);
    std::size_t voiceIndex = 0;
    const auto record = [&](const Note& note) {
        const int id = drumId(note);
        if (!isMidi(id)) {
            return;
        }
        adjust(usage.used[static_cast<std::size_t>(id)]);
        const auto i = static_cast<std::size_t>(drumSound(id).group);
        adjust(usage.hits[i]);
        adjust(usage.voices[i][voiceIndex]);
        if (!counted[i]) {
            adjust(usage.measures[i]);
            counted[i] = true;
        }
    };
    for (std::size_t s = 0; s < staves; ++s) {
        for (voiceIndex = 0; voiceIndex < Measure::kMaxVoices; ++voiceIndex) {
            const auto& voice = get(s).voices[voiceIndex];
            for (const auto& beat : voice.beats) {
                for (const auto& note : beat.notes) {
                    record(note);
                }
                for (const auto& grace : beat.graces) {
                    for (const auto& note : grace.notes) {
                        record(note);
                    }
                }
            }
        }
    }
}
void classify(DrumUsage& usage) {
    usage.kit = false;
    usage.pads = false;
    for (std::size_t i = 0; i < kDrumGroups; ++i) {
        if (usage.hits[i] == 0) {
            continue;
        }
        if (i <= static_cast<std::size_t>(DrumGroup::China)) {
            usage.kit = true;
        } else {
            usage.pads = true;
        }
    }
}
} // namespace
DrumUsage inspectDrums(const Track& track) {
    DrumUsage usage;
    if (track.instrument().kind != InstrumentKind::Percussion || !track.staffCount()) {
        return usage;
    }
    for (std::size_t m = 0; m < track.staff(0).measureCount(); ++m) {
        countMeasure(
            usage, track.staffCount(),
            [&](std::size_t s) -> const Measure& { return track.staff(s).measure(m); }, true);
    }
    classify(usage);
    return usage;
}

const DrumUsage& DrumIndex::update(const Track& track) {
    const auto staves =
        track.instrument().kind == InstrumentKind::Percussion ? track.staffCount() : 0;
    const auto measures = staves ? track.staff(0).measureCount() : 0;
    if (staves_ != staves || previous_.size() != staves * measures) {
        previous_.clear();
        previous_.reserve(staves * measures);
        staves_ = staves;
        usage_ = inspectDrums(track);
        for (std::size_t m = 0; m < measures; ++m) {
            for (std::size_t s = 0; s < staves; ++s) {
                previous_.push_back(track.staff(s).sharedMeasure(m));
            }
        }
        return usage_;
    }
    for (std::size_t m = 0; m < measures; ++m) {
        const auto offset = m * staves;
        bool same = true;
        for (std::size_t s = 0; s < staves; ++s) {
            if (&previous_[offset + s].get() != &track.staff(s).measure(m)) {
                same = false;
                break;
            }
        }
        if (same) {
            continue;
        }
        const auto get = [&](std::size_t s) -> const Measure& {
            return previous_[offset + s].get();
        };
        countMeasure(usage_, staves, get, false);
        for (std::size_t s = 0; s < staves; ++s) {
            previous_[offset + s] = track.staff(s).sharedMeasure(m);
        }
        countMeasure(usage_, staves, get, true);
    }
    classify(usage_);
    return usage_;
}
} // namespace ghostnote::core

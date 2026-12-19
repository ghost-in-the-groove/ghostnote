// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/percussion_edit.hpp>

#include <algorithm>
namespace ghostnote::core {
DrumSound drumSound(int id) noexcept {
    switch (id) {
    case 27:
        return {"High Q", DrumGroup::Other, 27, 27};
    case 28:
        return {"Slap", DrumGroup::Other, 28, 28};
    case 30:
        return {"Reverse cymbal", DrumGroup::Auxiliary, 49, 30};
    case 31:
        return {"Side stick (alternate)", DrumGroup::Snare, 37, 38};
    case 33:
        return {"Metronome", DrumGroup::Other, 76, 33};
    case 34:
        return {"Metronome bell", DrumGroup::Other, 77, 34};
    case 35:
        return {"Acoustic kick", DrumGroup::Kick, 35, 35};
    case 36:
        return {"Kick", DrumGroup::Kick, 36, 36};
    case 37:
        return {"Side stick", DrumGroup::Snare, 37, 38};
    case 38:
        return {"Snare", DrumGroup::Snare, 38, 38};
    case 39:
        return {"Hand clap", DrumGroup::Auxiliary, 39, 39};
    case 40:
        return {"Electric snare", DrumGroup::Snare, 40, 40};
    case 41:
        return {"Low floor tom", DrumGroup::Toms, 41, 41};
    case 42:
        return {"Closed hi-hat", DrumGroup::Hats, 42, 42};
    case 43:
        return {"Floor tom", DrumGroup::Toms, 43, 43};
    case 44:
        return {"Hi-hat pedal", DrumGroup::Hats, 44, 44};
    case 45:
        return {"Low tom", DrumGroup::Toms, 45, 45};
    case 46:
        return {"Open hi-hat", DrumGroup::Hats, 46, 42};
    case 47:
        return {"Mid tom", DrumGroup::Toms, 47, 47};
    case 48:
        return {"High-mid tom", DrumGroup::Toms, 48, 48};
    case 49:
        return {"High crash", DrumGroup::Crashes, 49, 49};
    case 50:
        return {"High tom", DrumGroup::Toms, 50, 50};
    case 51:
        return {"Ride", DrumGroup::Ride, 51, 51};
    case 52:
        return {"China", DrumGroup::China, 52, 52};
    case 53:
        return {"Ride bell", DrumGroup::Ride, 53, 51};
    case 54:
        return {"Tambourine", DrumGroup::Shakers, 54, 54};
    case 55:
        return {"Splash", DrumGroup::Splash, 55, 55};
    case 56:
        return {"Cowbell", DrumGroup::Bells, 56, 56};
    case 57:
        return {"Medium crash", DrumGroup::Crashes, 57, 57};
    case 58:
        return {"Vibraslap", DrumGroup::Auxiliary, 58, 58};
    case 59:
        return {"Second ride", DrumGroup::Ride, 59, 59};
    case 60:
        return {"High bongo", DrumGroup::Bongos, 60, 60};
    case 61:
        return {"Low bongo", DrumGroup::Bongos, 61, 61};
    case 62:
        return {"Muted high conga", DrumGroup::Congas, 62, 63};
    case 63:
        return {"Open high conga", DrumGroup::Congas, 63, 63};
    case 64:
        return {"Low conga", DrumGroup::Congas, 64, 64};
    case 65:
        return {"High timbale", DrumGroup::Timbales, 65, 65};
    case 66:
        return {"Low timbale", DrumGroup::Timbales, 66, 66};
    case 67:
        return {"High agogo", DrumGroup::Bells, 67, 67};
    case 68:
        return {"Low agogo", DrumGroup::Bells, 68, 68};
    case 69:
        return {"Cabasa", DrumGroup::Shakers, 69, 69};
    case 70:
        return {"Maracas", DrumGroup::Shakers, 70, 70};
    case 71:
        return {"Short whistle", DrumGroup::Auxiliary, 71, 71};
    case 72:
        return {"Long whistle", DrumGroup::Auxiliary, 72, 72};
    case 73:
        return {"Short guiro", DrumGroup::Auxiliary, 73, 73};
    case 74:
        return {"Long guiro", DrumGroup::Auxiliary, 74, 74};
    case 75:
        return {"Claves", DrumGroup::Auxiliary, 75, 75};
    case 76:
        return {"High woodblock", DrumGroup::Auxiliary, 76, 76};
    case 77:
        return {"Low woodblock", DrumGroup::Auxiliary, 77, 77};
    case 78:
        return {"Muted cuica", DrumGroup::Auxiliary, 78, 79};
    case 79:
        return {"Open cuica", DrumGroup::Auxiliary, 79, 79};
    case 80:
        return {"Muted triangle", DrumGroup::Triangle, 80, 81};
    case 81:
        return {"Open triangle", DrumGroup::Triangle, 81, 81};
    case 82:
        return {"Shaker", DrumGroup::Shakers, 70, 82};
    case 83:
        return {"Jingle bell", DrumGroup::Bells, 56, 83};
    case 84:
        return {"Bell tree", DrumGroup::Bells, 56, 84};
    case 85:
        return {"Castanets", DrumGroup::Auxiliary, 75, 85};
    case 86:
        return {"Surdo", DrumGroup::Auxiliary, 41, 86};
    case 87:
        return {"Muted surdo", DrumGroup::Auxiliary, 43, 86};
    case 91:
        return {"Rimshot", DrumGroup::Snare, 40, 38};
    case 92:
        return {"Half-open hi-hat", DrumGroup::Hats, 46, 42};
    case 93:
        return {"Ride edge", DrumGroup::Ride, 51, 51};
    case 94:
        return {"Ride choke", DrumGroup::Ride, 51, 51};
    case 95:
        return {"Splash choke", DrumGroup::Splash, 55, 55};
    case 96:
        return {"China choke", DrumGroup::China, 52, 52};
    case 97:
        return {"High crash choke", DrumGroup::Crashes, 49, 49};
    case 98:
        return {"Medium crash choke", DrumGroup::Crashes, 57, 57};
    case 99:
        return {"Low cowbell", DrumGroup::Bells, 56, 99};
    case 100:
        return {"Low cowbell tip", DrumGroup::Bells, 56, 99};
    case 101:
        return {"Cowbell tip", DrumGroup::Bells, 56, 56};
    case 102:
        return {"High cowbell", DrumGroup::Bells, 56, 102};
    case 103:
        return {"High cowbell tip", DrumGroup::Bells, 56, 102};
    case 104:
        return {"Muted high bongo", DrumGroup::Bongos, 60, 60};
    case 105:
        return {"High bongo slap", DrumGroup::Bongos, 60, 60};
    case 106:
        return {"Muted low bongo", DrumGroup::Bongos, 61, 61};
    case 107:
        return {"Low bongo slap", DrumGroup::Bongos, 61, 61};
    case 108:
        return {"Low conga slap", DrumGroup::Congas, 64, 64};
    case 109:
        return {"Muted low conga", DrumGroup::Congas, 64, 64};
    case 110:
        return {"High conga slap", DrumGroup::Congas, 63, 63};
    case 111:
        return {"Tambourine return", DrumGroup::Shakers, 54, 54};
    case 112:
        return {"Tambourine roll", DrumGroup::Shakers, 54, 54};
    case 113:
        return {"Tambourine hand", DrumGroup::Shakers, 54, 54};
    case 114:
        return {"Gran cassa", DrumGroup::Auxiliary, 36, 114};
    case 115:
        return {"Piatti", DrumGroup::Auxiliary, 49, 115};
    case 116:
        return {"Piatti hand", DrumGroup::Auxiliary, 49, 115};
    case 117:
        return {"Cabasa return", DrumGroup::Shakers, 69, 69};
    case 118:
        return {"Left maraca return", DrumGroup::Shakers, 70, 70};
    case 119:
        return {"Right maraca", DrumGroup::Shakers, 70, 119};
    case 120:
        return {"Right maraca return", DrumGroup::Shakers, 70, 119};
    case 122:
        return {"Shaker return", DrumGroup::Shakers, 70, 82};
    case 123:
        return {"Bell tree return", DrumGroup::Bells, 56, 84};
    case 124:
        return {"Thumb tap", DrumGroup::Auxiliary, 75, 124};
    case 125:
        return {"Finger tap", DrumGroup::Auxiliary, 75, 125};
    case 126:
        return {"Alternate ride", DrumGroup::Ride, 59, 59};
    case 127:
        return {"Alternate ride bell", DrumGroup::Ride, 53, 59};
    default:
        return {"Unmapped", DrumGroup::Other, id, id};
    }
}
bool drumChoke(int id) noexcept {
    return id >= 94 && id <= 98;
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

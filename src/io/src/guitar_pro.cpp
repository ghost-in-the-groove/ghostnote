// SPDX-License-Identifier: AGPL-3.0-or-later
// Guitar Pro import (ADR-0010). Guitar Pro 7 and 8 keep the score as GPIF XML
// inside a zip archive; this reader follows the structure of files saved by
// Guitar Pro (the format has no public specification). Guitar Pro 3-5 files go
// to guitar_pro_binary.cpp.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_parameter_facts.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/gp_recording.hpp>
#include <ghostnote/io/guitar_pro.hpp>

#include "archive.hpp"
#include "gp_directions.hpp"
#include "gp_recording_reader.hpp"
#include "gp_rig.hpp"
#include "gpx_container.hpp"
#include "guitar_pro_binary.hpp"
#include "import_budget.hpp"
#include "import_finish.hpp"
#include "key_index.hpp"
#include "midi_shared.hpp"
#include "mix_settling.hpp"
#include "parallel.hpp"
#include "read_colours.hpp"
#include "tempo_settling.hpp"
#include "warnings.hpp"
#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ghostnote::io {

namespace {

// What an error of this reader is named after (import_finish.hpp).
constexpr std::string_view kFormat = "Guitar Pro";

using core::Accent;
using core::Beat;
using core::BendCurve;
using core::BendPoint;
using core::ChordDiagram;
using core::ChordSymbol;
using core::Clef;
using core::Duration;
using core::Dynamic;
using core::Fermata;
using core::Finger;
using core::Fraction;
using core::HarmonicKind;
using core::Instrument;
using core::InstrumentKind;
using core::KeyMode;
using core::KeySignature;
using core::Measure;
using core::MeasureHeader;
using core::MeasureRepeat;
using core::Note;
using core::NoteValue;
using core::Pitch;
using core::SlideIn;
using core::SlideOut;
using core::Song;
using core::Staff;
using core::Step;
using core::TimeSignature;
using core::TripletFeel;
using core::Tuning;
using core::Tuplet;
using core::Vibrato;
using core::Voice;
using detail::Warnings;

// ---- XML helpers ---------------------------------------------------------------

std::string_view textOf(pugi::xml_node node) {
    return node.text().get();
}

std::string trimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return std::string(text.substr(first, last - first + 1));
}

/// The syllables Guitar Pro dispatched to a beat, one <Line> per verse; a
/// hyphen after one joins it to the next (ADR-0084).
core::SharedOptional<std::vector<core::Syllable>>
lyricsOf(pugi::xml_node lyrics, Warnings& warnings, const std::string& who, std::size_t m) {
    std::vector<core::Syllable> verses;
    for (const pugi::xml_node line : lyrics.children("Line")) {
        std::string text = trimmed(textOf(line));
        if (verses.size() >= core::kMaxVerses) {
            if (!text.empty()) {
                warnings.add(who, "verses after the 16th dropped", m);
                break;
            }
            continue;
        }
        const bool hyphen = text.size() > 1 && text.back() == '-';
        if (hyphen) {
            text.pop_back();
        }
        verses.push_back(core::Syllable{.text = std::move(text), .hyphen = hyphen});
    }
    while (!verses.empty() && verses.back().text.empty()) {
        verses.pop_back();
    }
    return verses.empty() ? core::SharedOptional<std::vector<core::Syllable>>{}
                          : core::SharedOptional(std::move(verses));
}

std::optional<int> intOf(std::string_view text) {
    const std::string clean = trimmed(text);
    int value = 0;
    const auto [end, error] = std::from_chars(clean.data(), clean.data() + clean.size(), value);
    if (error != std::errc{} || end != clean.data() + clean.size() || clean.empty()) {
        return std::nullopt;
    }
    return value;
}

int intOf(pugi::xml_node node, int fallback) {
    return intOf(textOf(node)).value_or(fallback);
}

/// Space-separated decimals ("0.5 0.61 1"), NaN where one does not read, so
/// that each keeps its place.
std::vector<double> decimalsOf(std::string_view text) {
    std::vector<double> values;
    std::size_t at = 0;
    while (at < text.size()) {
        const auto start = text.find_first_not_of(" \t\r\n", at);
        if (start == std::string_view::npos) {
            break;
        }
        auto end = text.find_first_of(" \t\r\n", start);
        end = end == std::string_view::npos ? text.size() : end;
        const std::string token(text.substr(start, end - start));
        char* stop = nullptr;
        const double value = std::strtod(token.c_str(), &stop);
        values.push_back(stop == token.c_str() + token.size() && std::isfinite(value)
                             ? value
                             : std::numeric_limits<double>::quiet_NaN());
        at = end;
    }
    return values;
}

/// Visits space-separated integers ("0 1 -1 -1") without allocating; stops
/// early when `fn` returns false (for void callbacks, reads every integer).
template <typename Fn>
void forEachInt(std::string_view text, Fn&& fn) {
    std::size_t at = 0;
    while (at < text.size()) {
        const auto start = text.find_first_not_of(" \t\r\n", at);
        if (start == std::string_view::npos) {
            break;
        }
        auto end = text.find_first_of(" \t\r\n", start);
        end = end == std::string_view::npos ? text.size() : end;
        if (const auto value = intOf(text.substr(start, end - start))) {
            if constexpr (std::is_same_v<std::invoke_result_t<Fn&, int>, bool>) {
                if (!fn(*value)) {
                    return;
                }
            } else {
                fn(*value);
            }
        }
        at = end;
    }
}

/// Space-separated integers ("0 1 -1 -1").
std::vector<int> intsOf(std::string_view text) {
    std::vector<int> values;
    forEachInt(text, [&values](int value) { values.push_back(value); });
    return values;
}

/// The `<Property name="...">` of a node's `<Properties>`.
pugi::xml_node property(pugi::xml_node owner, std::string_view name) {
    for (const pugi::xml_node node : owner.child("Properties").children("Property")) {
        if (name == node.attribute("name").value()) {
            return node;
        }
    }
    return {};
}

// ---- Instruments ---------------------------------------------------------------

/// GPIF clef names: the sign and the staff line it sits on.
Clef clefFor(std::string_view name, int octave) {
    if (name == "F4") {
        return octave == -1 ? Clef::Bass8vb : Clef::Bass;
    }
    if (name == "C3") {
        return Clef::Alto;
    }
    if (name == "C4") {
        return Clef::Tenor;
    }
    if (name == "Neutral") {
        return Clef::Percussion;
    }
    return octave == -1 ? Clef::Treble8vb : Clef::Treble;
}

/// GPIF simile marks (ADR-0102); none for a name it does not know.
MeasureRepeat repeatFor(std::string_view simile) {
    if (simile == "Simple") {
        return MeasureRepeat::One;
    }
    if (simile == "FirstOfDouble") {
        return MeasureRepeat::TwoFirst;
    }
    if (simile == "SecondOfDouble") {
        return MeasureRepeat::TwoSecond;
    }
    return MeasureRepeat::None;
}

// The most times a repeat can say its section is played.
constexpr std::uint8_t kMaxRepeatTimes = 255;

// The PartConfiguration flag of a track the full score shows as tablature.
constexpr std::uint8_t kTablaturePart = 2;

/// A staff's chord symbols by the id its beats refer to them by (ADR-0080).
struct ChordsById {
    std::vector<std::pair<int, core::SharedOptional<ChordSymbol>>> entries;
    detail::KeyIndex index;

    void add(int id, core::SharedOptional<ChordSymbol> symbol) {
        const std::size_t found = index.find(
            entries.size(), [id] { return detail::mixHash(static_cast<std::size_t>(id)); },
            [&](std::size_t i) { return entries[i].first == id; });
        if (found != detail::KeyIndex::kNotFound) {
            return;
        }
        entries.emplace_back(id, std::move(symbol));
        index.record(entries.size(), [&](std::size_t i) {
            return detail::mixHash(static_cast<std::size_t>(entries[i].first));
        });
    }

    [[nodiscard]] std::optional<core::SharedOptional<ChordSymbol>> find(int id) const {
        const std::size_t found = index.find(
            entries.size(), [id] { return detail::mixHash(static_cast<std::size_t>(id)); },
            [&](std::size_t i) { return entries[i].first == id; });
        if (found == detail::KeyIndex::kNotFound) {
            return std::nullopt;
        }
        return entries[found].second;
    }
};

struct TrackLayout {
    std::string name;
    Instrument instrument;
    core::TrackMix mix;
    std::vector<Staff> staves;
    std::vector<std::vector<int>> lowToHigh; // per staff: open strings, lowest first
    std::vector<ChordsById> chords;          // per staff
    std::vector<int> drumKeys;               // per instrument articulation
    bool percussion = false;
};

/// The General MIDI key of a Guitar Pro 6 drum note, which names an element of
/// the program's own kit and one of its variations (ADR-0177); nothing for an
/// element or a variation the kit does not have.
std::optional<int> kitElementKey(std::optional<int> element, std::optional<int> variation) {
    // Per element, in the order Guitar Pro 6 lists its kit, the keys of its
    // variations. General MIDI has one cowbell, and no half-open hi-hat, ride
    // edge or choked cymbal: those sound as the piece's plain hit or open.
    constexpr std::array<std::array<int, 3>, 17> kKit{{
        {36, 36, 36}, // kick
        {38, 40, 37}, // snare: hit, rim shot, side stick
        {56, 56, 56}, // cowbell low: hit, tip
        {56, 56, 56}, // cowbell medium
        {56, 56, 56}, // cowbell high
        {41, 41, 41}, // tom very low
        {43, 43, 43}, // tom low
        {45, 45, 45}, // tom medium
        {48, 48, 48}, // tom high
        {50, 50, 50}, // tom very high
        {42, 46, 46}, // hi-hat: closed, half open, open
        {44, 44, 44}, // pedal hi-hat
        {49, 49, 49}, // crash medium: hit, choke
        {57, 57, 57}, // crash high: hit, choke
        {55, 55, 55}, // splash: hit, choke
        {51, 51, 53}, // ride: middle, edge, bell
        {52, 52, 52}, // china: hit, choke
    }};
    const int which = variation.value_or(0);
    if (!element || *element < 0 || std::cmp_greater_equal(*element, kKit.size()) || which < 0 ||
        std::cmp_greater_equal(which, kKit[0].size())) {
        return std::nullopt;
    }
    return kKit[static_cast<std::size_t>(*element)][static_cast<std::size_t>(which)];
}

/// The chord symbols of a `DiagramCollection` (ADR-0080). A diagram counts
/// its strings from the lowest; its frets go from string 1, the highest, down,
/// over the staff's `strings` or, on a staff without a tuning (0), over as many
/// as the diagram has. Drum staves keep the names only.
ChordsById chordsOf(pugi::xml_node collection, std::size_t strings, bool drums) {
    ChordsById chords;
    for (const pugi::xml_node item : collection.child("Items").children("Item")) {
        const int id = item.attribute("id").as_int(-1);
        if (id < 0) {
            continue;
        }
        ChordSymbol symbol{.name = trimmed(item.attribute("name").value()), .diagram = {}};
        const pugi::xml_node diagram = item.child("Diagram");
        if (diagram && !drums) {
            const int count =
                std::clamp(diagram.attribute("stringCount").as_int(6), 1, Tuning::kMaxStrings);
            const std::size_t width = strings > 0 ? strings : static_cast<std::size_t>(count);
            const int base =
                std::clamp(diagram.attribute("baseFret").as_int(0), 0, Tuning::kMaxFret - 1);
            ChordDiagram grid{
                .firstFret = static_cast<std::uint8_t>(std::clamp(base + 1, 1, Tuning::kMaxFret)),
                .frets = std::vector<std::int8_t>(width, ChordDiagram::kMuted)};
            bool played = false;
            for (const pugi::xml_node fret : diagram.children("Fret")) {
                const int fromLowest = fret.attribute("string").as_int(-1);
                const int value = fret.attribute("fret").as_int(-1);
                if (fromLowest < 0 || fromLowest >= count) {
                    continue;
                }
                const int index = count - 1 - fromLowest;
                if (std::cmp_less(index, width) && value >= 0 && value <= Tuning::kMaxFret) {
                    grid.frets[static_cast<std::size_t>(index)] = static_cast<std::int8_t>(value);
                    played = true;
                }
            }
            if (played) {
                symbol.diagram = std::move(grid);
            }
        }
        if (!symbol.name.empty() || symbol.diagram) {
            chords.add(id, core::SharedOptional(std::move(symbol)));
        }
    }
    return chords;
}

std::optional<std::vector<int>> tuningOf(pugi::xml_node staff) {
    const pugi::xml_node tuning = property(staff, "Tuning");
    std::vector<int> pitches = intsOf(textOf(tuning.child("Pitches")));
    if (pitches.empty() || pitches.size() > static_cast<std::size_t>(Tuning::kMaxStrings) ||
        std::ranges::all_of(pitches, [](int pitch) { return pitch == 0; }) ||
        std::ranges::any_of(pitches, [](int pitch) { return !core::isMidi(pitch); })) {
        return std::nullopt;
    }
    return pitches;
}

// A track's channel strip: under RSE in Guitar Pro 6, on its own in 7 and 8.
pugi::xml_node channelStrip(pugi::xml_node track) {
    const pugi::xml_node strip = track.child("RSE").child("ChannelStrip");
    return strip ? strip : track.child("ChannelStrip");
}

// What a channel strip's automation sets: the pan (parameter 11) or the
// volume (parameter 12); nothing for another one, or one the strip bypasses.
struct BypassedMix {
    bool pan = false;
    bool volume = false;

    explicit BypassedMix(std::string_view bypassed) noexcept
        : pan(bypassed.find("DSPParam_11") != std::string_view::npos),
          volume(bypassed.find("DSPParam_12") != std::string_view::npos) {}
};

std::optional<core::MixParameter> mixParameterOf(pugi::xml_node automation, BypassedMix bypassed) {
    const std::string type = trimmed(textOf(automation.child("Type")));
    if (type == "DSPParam_11") {
        return bypassed.pan ? std::nullopt : std::optional(core::MixParameter::Pan);
    }
    if (type == "DSPParam_12") {
        return bypassed.volume ? std::nullopt : std::optional(core::MixParameter::Volume);
    }
    return std::nullopt;
}

// A channel strip's value, from 0 to 1, as TrackMix holds it.
double mixValueOf(core::MixParameter parameter, double value) {
    if (!std::isfinite(value)) {
        return parameter == core::MixParameter::Volume ? core::TrackMix::kDefaultVolume : 0.0;
    }
    const core::MixParameterFacts& row = core::mixParameterFacts(parameter);
    return row.low + (std::clamp(value, 0.0, 1.0) * (row.high - row.low));
}

// Whether an automation stands at the very start of the song.
bool atStart(pugi::xml_node automation) {
    const double pos = automation.child("Position").text().as_double(0.0);
    return intOf(automation.child("Bar"), 0) == 0 && std::isfinite(pos) && pos == 0.0;
}

// The mixer at the start of the song: the channel strip's pan and volume, both
// from 0 to 1, unless an automation sets them at the very start; later ones
// are its mix changes (GpifReader::readMixChanges()). The playback state says
// whether the track is muted or soloed.
core::TrackMix mixOf(pugi::xml_node track) {
    core::TrackMix mix;
    const std::string_view state = textOf(track.child("PlaybackState"));
    mix.mute = state == std::string_view("Mute");
    mix.solo = state == std::string_view("Solo");
    const pugi::xml_node strip = channelStrip(track);
    if (!strip) {
        return mix;
    }
    constexpr std::size_t kPan = 11;
    constexpr std::size_t kVolume = 12;
    const std::vector<double> parameters = decimalsOf(textOf(strip.child("Parameters")));
    double pan = parameters.size() > kVolume ? parameters[kPan] : 0.5;
    double volume = parameters.size() > kVolume ? parameters[kVolume] : mix.volume;
    const BypassedMix bypassed(textOf(strip.child("ByPassedAutomations")));
    for (const pugi::xml_node automation : strip.child("Automations").children("Automation")) {
        const std::optional<core::MixParameter> parameter = mixParameterOf(automation, bypassed);
        if (parameter && atStart(automation)) {
            (*parameter == core::MixParameter::Pan ? pan : volume) =
                automation.child("Value").text().as_double(std::nan(""));
        }
    }
    if (std::isfinite(volume)) {
        mix.volume = mixValueOf(core::MixParameter::Volume, volume);
    }
    if (std::isfinite(pan)) {
        mix.pan = mixValueOf(core::MixParameter::Pan, pan);
    }
    return mix;
}

// `tablatureShown` is false when the full score shows the track without
// tablature.
// A named technique can share its output key with another strike.
int kitTechnique(std::string_view piece, std::string_view technique, int output) {
    std::string label = std::format("{} {}", piece, technique);
    std::ranges::transform(label, label.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto has = [&](std::string_view word) {
        return label.contains(word);
    };
    if (has("hat")) {
        if (has("pedal")) {
            return 44;
        }
        if (has("half") || has("semi")) {
            return 92;
        }
        if (has("closed")) {
            return 42;
        }
        if (has("open")) {
            return 46;
        }
    }
    if (has("snare") && has("rim")) {
        return 91;
    }
    if (has("snare") && has("side")) {
        return 37;
    }
    if (has("ride")) {
        if (has("choke")) {
            return 94;
        }
        if (has("edge")) {
            return 93;
        }
        if (has("bell")) {
            return 53;
        }
        if (has("middle")) {
            return 51;
        }
    }
    if (has("choke")) {
        if (has("crash")) {
            return has("medium") || output == 57 ? 98 : 97;
        }
        if (has("splash")) {
            return 95;
        }
        if (has("china")) {
            return 96;
        }
    }
    if (has("cowbell")) {
        const bool tip = has("tip");
        if (has("low")) {
            return tip ? 100 : 99;
        }
        if (has("high")) {
            return tip ? 103 : 102;
        }
        if (has("medium") || tip) {
            return tip ? 101 : 56;
        }
    }
    if (has("bongo")) {
        const bool low = has("low") || output == 61 || output == 106 || output == 107;
        if (has("slap")) {
            return low ? 107 : 105;
        }
        if (has("mute")) {
            return low ? 106 : 104;
        }
        if (has("hit") || has("open")) {
            return low ? 61 : 60;
        }
    }
    if (has("tambourine")) {
        if (has("return")) {
            return 111;
        }
        if (has("roll")) {
            return 112;
        }
        if (has("hand")) {
            return 113;
        }
    }
    if (has("maraca")) {
        if (has("right")) {
            return has("return") ? 120 : 119;
        }
        if (has("return")) {
            return 118;
        }
    }
    if (has("return")) {
        if (has("shaker")) {
            return 122;
        }
        if (has("cabasa")) {
            return 117;
        }
        if (has("bell")) {
            return 123;
        }
    }
    if (has("conga")) {
        const bool low = has("low") || output == 64 || output == 108 || output == 109;
        if (has("slap")) {
            return low ? 108 : 110;
        }
        if (has("mute")) {
            return low ? 109 : 62;
        }
        if (has("open") || has("hit")) {
            return low ? 64 : 63;
        }
    }
    return output;
}
TrackLayout readTrack(pugi::xml_node track, std::size_t index,
                      const std::vector<std::string>& clefs, bool tablatureShown,
                      Warnings& warnings) {
    TrackLayout layout;
    const pugi::xml_node set = track.child("InstrumentSet");
    const std::string setName = trimmed(textOf(set.child("Name")));
    layout.name = trimmed(textOf(track.child("Name")));
    if (layout.name.empty()) {
        layout.name = setName.empty() ? std::format("Track {}", index + 1) : setName;
    }
    // Guitar Pro 6 has no instrument set: its General MIDI table says drums.
    layout.percussion =
        textOf(set.child("Type")) == std::string_view("drumKit") ||
        track.child("GeneralMidi").attribute("table").value() == std::string_view("Percussion");

    core::DrumKit kit;
    // Drum notes name an articulation of the kit, counted across its elements.
    for (const pugi::xml_node element : set.child("Elements").children("Element")) {
        for (const pugi::xml_node articulation :
             element.child("Articulations").children("Articulation")) {
            if (!layout.percussion) {
                continue;
            }
            const int midi = core::clampMidi(intOf(articulation.child("OutputMidiNumber"), 38));
            layout.drumKeys.push_back(midi);
            if (kit.sources.size() < 255) {
                const auto piece = trimmed(
                    textOf(element.child("Name") ? element.child("Name") : element.child("Type"))
                        .substr(0, 256));
                const auto technique = trimmed(textOf(articulation.child("Name")).substr(0, 256));
                kit.sources.push_back(
                    {.piece = piece,
                     .technique = technique,
                     .midi = midi,
                     .line = std::clamp(intOf(articulation.child("StaffLine"), 0), -128, 127),
                     .id = kitTechnique(piece, technique, midi)});
            } else if (layout.drumKeys.size() == 256) {
                warnings.add(layout.name,
                             "only the first 255 percussion articulations retain their names");
            }
        }
    }

    // Sound automations refer to a factory path, display name and role.
    // Match that tuple in memory only. Never treat it as a file name.
    std::string initial;
    for (const auto event : track.child("Automations").children("Automation")) {
        if (atStart(event) && trimmed(textOf(event.child("Type"))) == "Sound") {
            initial = trimmed(textOf(event.child("Value")));
        }
    }
    core::GpSounds references;
    pugi::xml_node first = track.child("Sounds").child("Sound");
    for (const auto sound : track.child("Sounds").children("Sound")) {
        const auto label = trimmed(textOf(sound.child("Name")));
        const bool selected =
            !initial.empty() &&
            initial == std::format("{};{};{}", trimmed(textOf(sound.child("Path"))), label,
                                   trimmed(textOf(sound.child("Role"))));
        if (selected) {
            first = sound;
        }
        if (!selected && references.size() >= core::kMaxRigs) {
            continue;
        }
        const auto rse = sound.child("RSE");
        auto patch = trimmed(textOf(rse.child("SoundbankPatch")));
        if (patch.empty()) {
            patch = trimmed(textOf(rse.child("SoundbankSet")));
        }
        if (patch.empty()) {
            patch = trimmed(textOf(rse.child("Soundbank")));
        }
        if (patch.size() > 512 || label.size() > 256) {
            continue;
        }
        core::GpSound ref{core::clampMidi(intOf(sound.child("MIDI").child("Program"), 0)),
                          std::move(patch),
                          sound.child("Label") && textOf(sound.child("Label")).size() <= 256
                              ? detail::rigNameOf(sound)
                              : label};
        if (selected) {
            if (references.size() == core::kMaxRigs) {
                references.pop_back();
            }
            references.insert(references.begin(), std::move(ref));
        } else {
            references.push_back(std::move(ref));
        }
    }
    int program = 0;
    if (first) {
        program = intOf(first.child("MIDI").child("Program"), 0);
    } else if (const pugi::xml_node midi = track.child("GeneralMidi")) {
        program = intOf(midi.child("Program"), 0);
    }
    program = core::clampMidi(program);

    std::vector<pugi::xml_node> staffNodes;
    for (const pugi::xml_node staff : track.child("Staves").children("Staff")) {
        staffNodes.push_back(staff);
    }
    if (staffNodes.empty()) {
        staffNodes.emplace_back(); // no <Staves>: one plain staff
    }
    // Guitar Pro 6 keeps the tuning and capo on the track, not the staff.
    const auto ownerOf = [&](std::size_t s) {
        return property(staffNodes[s], "Tuning") || staffNodes.size() > 1 ? staffNodes[s] : track;
    };
    // Guitar Pro gives every track a tuning, a flute's or a piano's too. A
    // tuning the score never shows as tablature is the track's own only on a
    // fretted instrument.
    const bool tuned =
        !layout.percussion &&
        (tablatureShown || detail::kindForProgram(program, false) == InstrumentKind::Fretted);
    const auto tuningAt = [&](std::size_t s) {
        return tuned ? tuningOf(ownerOf(s)) : std::nullopt;
    };

    const int chromatic = std::clamp(intOf(track.child("Transpose").child("Chromatic"), 0),
                                     -core::kMidiMax, core::kMidiMax);
    int octave = std::clamp(intOf(track.child("Transpose").child("Octave"), 0), -10, 10);
    // Guitar Pro 6 writes no transposition: guitars and basses sound an octave
    // below their notes, as in every other version.
    if (!track.child("Transpose") && !layout.percussion &&
        std::ranges::any_of(std::views::iota(std::size_t{0}, staffNodes.size()),
                            [&](std::size_t s) { return tuningAt(s).has_value(); })) {
        octave = -1;
    }

    bool fretted = false;
    for (std::size_t s = 0; s < staffNodes.size(); ++s) {
        const std::string_view clefName = s < clefs.size() ? clefs[s] : std::string_view("G2");
        const Clef clef = layout.percussion ? Clef::Percussion : clefFor(clefName, octave);
        const pugi::xml_node owner = ownerOf(s);
        const auto pitches = tuningAt(s);
        // Guitar Pro 7 and 8 keep a staff's chords on the staff, 6 on the track.
        pugi::xml_node diagrams = property(staffNodes[s], "DiagramCollection");
        if (!diagrams.child("Items").child("Item")) {
            diagrams = property(track, "DiagramCollection");
        }
        layout.chords.push_back(
            chordsOf(diagrams, pitches ? pitches->size() : 0, layout.percussion));
        if (!pitches) {
            layout.staves.emplace_back(clef);
            layout.lowToHigh.emplace_back();
            continue;
        }
        fretted = true;
        const auto preference = property(owner, "TuningFlat") ? core::SpellingPreference::Flats
                                                              : core::SpellingPreference::Sharps;
        std::vector<Pitch> strings; // string 1 (highest) first
        for (auto it = pitches->rbegin(); it != pitches->rend(); ++it) {
            strings.push_back(Pitch::fromMidi(*it, preference));
        }
        int capo = intOf(property(owner, "CapoFret").child("Fret"), 0);
        if (capo < 0 || capo > Tuning::kMaxFret) {
            warnings.add(layout.name, "capo outside the neck dropped");
            capo = 0;
        }
        layout.staves.emplace_back(clef, Tuning(strings), capo);
        layout.lowToHigh.push_back(*pitches);
    }

    InstrumentKind kind = InstrumentKind::Pitched;
    if (layout.percussion) {
        kind = InstrumentKind::Percussion;
    } else if (fretted) {
        kind = InstrumentKind::Fretted;
    } else if (layout.staves.size() >= 2 ||
               detail::kindForProgram(program, false) == InstrumentKind::Keyboard) {
        kind = InstrumentKind::Keyboard;
    }
    // Without an instrument set (Guitar Pro 6) the General MIDI program names it.
    std::string instrumentName = setName;
    if (instrumentName.empty() && track.child("GeneralMidi")) {
        instrumentName = layout.percussion
                             ? "Drums"
                             : std::string(core::generalMidiName(core::clampMidi(program)));
    }
    const int writtenOffset = layout.percussion
                                  ? 0
                                  : std::clamp(-(chromatic + core::kSemitonesPerOctave * octave),
                                               -core::kMidiMax, core::kMidiMax);
    layout.instrument = Instrument{
        .name = instrumentName.empty() ? layout.name : instrumentName,
        .kind = kind,
        .midiProgram = layout.percussion ? 0 : program,
        .writtenOffset = writtenOffset,
    };
    if (!kit.sources.empty()) {
        layout.instrument.kit = core::SharedOptional<core::DrumKit>(std::move(kit));
    }
    if (!first) {
        const auto rse = track.child("RSE");
        auto patch = trimmed(textOf(rse.child("SoundbankPatch")));
        if (patch.empty()) {
            patch = trimmed(textOf(rse.child("Soundbank")));
        }
        if (patch.empty()) {
            patch = track.child("Instrument").attribute("ref").value();
        }
        if (!patch.empty() && patch.size() <= 512) {
            references.push_back({program, std::move(patch), {}});
        }
    }
    if (!references.empty() && std::ranges::any_of(references, [](const auto& ref) {
            return !ref.patch.empty() || !ref.name.empty();
        })) {
        if (layout.percussion) {
            for (auto& ref : references) {
                ref.program = 0;
            }
        }
        layout.instrument.gpSounds = core::SharedOptional<core::GpSounds>(std::move(references));
    }
    layout.mix = mixOf(track);
    return layout;
}

// ---- Rhythms and notes -----------------------------------------------------------

std::optional<NoteValue> noteValueFor(std::string_view name) {
    static constexpr std::array<std::pair<std::string_view, NoteValue>, 9> kValues{{
        {"DoubleWhole", NoteValue::DoubleWhole},
        {"Whole", NoteValue::Whole},
        {"Half", NoteValue::Half},
        {"Quarter", NoteValue::Quarter},
        {"Eighth", NoteValue::Eighth},
        {"16th", NoteValue::Sixteenth},
        {"32nd", NoteValue::ThirtySecond},
        {"64th", NoteValue::SixtyFourth},
        {"128th", NoteValue::HundredTwentyEighth},
    }};
    for (const auto& [text, value] : kValues) {
        if (text == name) {
            return value;
        }
    }
    return std::nullopt;
}

std::optional<Dynamic> dynamicFor(std::string_view name) {
    static constexpr std::array<std::pair<std::string_view, Dynamic>, 8> kDynamics{{
        {"PPP", Dynamic::PPP},
        {"PP", Dynamic::PP},
        {"P", Dynamic::P},
        {"MP", Dynamic::MP},
        {"MF", Dynamic::MF},
        {"F", Dynamic::F},
        {"FF", Dynamic::FF},
        {"FFF", Dynamic::FFF},
    }};
    for (const auto& [text, value] : kDynamics) {
        if (text == name) {
            return value;
        }
    }
    return std::nullopt;
}

std::optional<std::int8_t> noteVelocityValue(std::string_view text) {
    if (const auto whole = intOf(text)) {
        if (*whole <= 0) {
            return std::nullopt;
        }
        return static_cast<std::int8_t>(core::clampVelocity(*whole));
    }
    const std::string clean = trimmed(text);
    if (clean.empty()) {
        return std::nullopt;
    }
    char* end = nullptr;
    const double value = std::strtod(clean.c_str(), &end);
    if (end != clean.c_str() + clean.size() || !std::isfinite(value) || value <= 0.0) {
        return std::nullopt;
    }
    const long rounded = std::lround(std::clamp(value, 0.0, 128.0));
    if (rounded <= 0) {
        return std::nullopt;
    }
    return static_cast<std::int8_t>(core::clampVelocity(static_cast<int>(rounded)));
}

/// GPIF pitches: a step, an accidental ("#", "b", "##", "bb" or nothing) and an
/// octave counted from MIDI 0 (C0 is MIDI 0, so middle C is C5).
std::optional<Pitch> pitchOf(pugi::xml_node pitch) {
    const std::string step = trimmed(textOf(pitch.child("Step")));
    static constexpr std::string_view kSteps = "CDEFGAB";
    const auto index = step.size() == 1 ? kSteps.find(step[0]) : std::string_view::npos;
    const auto octave = intOf(textOf(pitch.child("Octave")));
    if (index == std::string_view::npos || !octave || *octave < -1 || *octave > 12) {
        return std::nullopt;
    }
    const std::string accidental = trimmed(textOf(pitch.child("Accidental")));
    if (accidental.size() > 8) {
        return std::nullopt;
    }
    int alter = 0;
    for (const char c : accidental) {
        alter += c == '#' ? 1 : c == 'b' ? -1 : 0;
    }
    alter += accidental == "x" ? 2 : 0;
    try {
        return Pitch(static_cast<Step>(index), alter, *octave - 1);
    } catch (const std::invalid_argument&) {
        return std::nullopt;
    }
}

/// The seven numbers of a curve as Guitar Pro 6-8 write them, for a note's
/// bend or a beat's whammy bar (ADR-0275): values in hundredths of a tone (100
/// = a full step), offsets in percent of the note or beat.
struct CurveNumbers {
    std::optional<double> originValue, originOffset, middleValue, middleOffset1, middleOffset2,
        destinationValue, destinationOffset;

    /// Keeps the number a property holds when its name is `prefix` and one of
    /// the seven ("BendOriginValue", "WhammyBarMiddleOffset1"); false for any
    /// other name.
    bool read(std::string_view prefix, std::string_view name, pugi::xml_node property) {
        if (!name.starts_with(prefix)) {
            return false;
        }
        name.remove_prefix(prefix.size());
        const std::array<std::pair<std::string_view, std::optional<double>*>, 7> numbers{{
            {"OriginValue", &originValue},
            {"OriginOffset", &originOffset},
            {"MiddleValue", &middleValue},
            {"MiddleOffset1", &middleOffset1},
            {"MiddleOffset2", &middleOffset2},
            {"DestinationValue", &destinationValue},
            {"DestinationOffset", &destinationOffset},
        }};
        for (const auto& [suffix, number] : numbers) {
            if (suffix == name) {
                const double value = property.child("Float").text().as_double(0.0);
                *number = std::isfinite(value) ? std::optional(value) : std::nullopt;
                return true;
            }
        }
        return false;
    }

    /// The curve through them. An offset left out is at its default: the
    /// origin at 0, the middle half-way, the destination at 100. A point that
    /// does not come after the one before is skipped, and a curve that never
    /// leaves 0 is none.
    [[nodiscard]] BendCurve curve() const {
        std::vector<BendPoint> points;
        points.reserve(4);
        const auto add = [&](double offset, double value) {
            if (!std::isfinite(offset) || !std::isfinite(value)) {
                return;
            }
            const int position = static_cast<int>(std::lround(std::clamp(offset, 0.0, 100.0)));
            const double halfCents = static_cast<double>(BendCurve::kMaxCents) / 2.0;
            const int cents = std::clamp(
                static_cast<int>(std::lround(std::clamp(value, -halfCents, halfCents) * 2.0)),
                -BendCurve::kMaxCents, BendCurve::kMaxCents);
            if (points.empty() || position > points.back().position) {
                points.push_back(BendPoint{.position = position, .cents = cents});
            }
        };
        add(originOffset.value_or(0.0), originValue.value_or(0.0));
        if (middleValue) {
            if (!middleOffset1 && !middleOffset2) {
                add(50.0, *middleValue);
            }
            for (const std::optional<double>& offset : {middleOffset1, middleOffset2}) {
                if (offset) {
                    add(*offset, *middleValue);
                }
            }
        }
        add(destinationOffset.value_or(100.0), destinationValue.value_or(0.0));
        if (std::ranges::all_of(points, [](const BendPoint& point) { return point.cents == 0; })) {
            return {};
        }
        return BendCurve(std::move(points));
    }
};

/// A Guitar Pro 7-8 <Whammy>: the seven numbers as its attributes (ADR-0275).
CurveNumbers whammyOf(pugi::xml_node whammy) {
    const auto number = [&](const char* name) -> std::optional<double> {
        const pugi::xml_attribute attribute = whammy.attribute(name);
        if (!attribute) {
            return std::nullopt;
        }
        const double value = attribute.as_double(0.0);
        return std::isfinite(value) ? std::optional(value) : std::nullopt;
    };
    return CurveNumbers{
        .originValue = number("originValue"),
        .originOffset = number("originOffset"),
        .middleValue = number("middleValue"),
        .middleOffset1 = number("middleOffset1"),
        .middleOffset2 = number("middleOffset2"),
        .destinationValue = number("destinationValue"),
        .destinationOffset = number("destinationOffset"),
    };
}

/// The finger a <LeftFingering> or <RightFingering> names (ADR-0093): P, I, M,
/// A or C from the thumb to the little finger. "Open", an open string, names
/// none; nullopt for anything else.
std::optional<Finger> fingerOf(std::string_view text) {
    if (text.empty() || text == "Open") {
        return Finger::None;
    }
    static constexpr std::array<std::pair<std::string_view, Finger>, 5> kFingers{{
        {"P", Finger::Thumb},
        {"I", Finger::Index},
        {"M", Finger::Middle},
        {"A", Finger::Ring},
        {"C", Finger::Little},
    }};
    const auto found =
        std::ranges::find(kFingers, text, &std::pair<std::string_view, Finger>::first);
    if (found == kFingers.end()) {
        return std::nullopt;
    }
    return found->second;
}

/// Whether two names have the same letters, in whatever case.
bool sameLetters(std::string_view text, std::string_view name) noexcept {
    return std::ranges::equal(text, name, [](unsigned char a, unsigned char b) {
        return std::tolower(a) == std::tolower(b);
    });
}

/// The harmonic a note's <HType> names, in whatever case; nullopt for none
/// the model has.
std::optional<HarmonicKind> harmonicNamed(std::string_view kind) noexcept {
    static constexpr std::array<std::pair<std::string_view, HarmonicKind>, 5> kKinds{{
        {"Natural", HarmonicKind::Natural},
        {"Artificial", HarmonicKind::Artificial},
        {"Pinch", HarmonicKind::Pinch},
        {"Tap", HarmonicKind::Tapped},
        {"Semi", HarmonicKind::Semi},
    }};
    for (const auto& [name, value] : kKinds) {
        if (sameLetters(kind, name)) {
            return value;
        }
    }
    return std::nullopt;
}

/// The pitch of a Guitar Pro 6 note without strings, which names its pitch
/// class (`Tone`, 0 to 11 from C) and its octave (`Octave`, counted from MIDI
/// 0) rather than a MIDI number. It is spelled with the accidental the note is
/// written with, "Flat", "Sharp" or "Natural" to a white key; else, or for a
/// natural that is not one, in the key. Nullopt for a pitch it does not name.
std::optional<Pitch> tonePitchOf(pugi::xml_node tone, pugi::xml_node octave,
                                 std::string_view accidental, const KeySignature& key) {
    const auto pitchClass = intOf(textOf(tone.child("Step")));
    const auto number = intOf(textOf(octave.child("Number")));
    if (!pitchClass || !number || *pitchClass < 0 || *pitchClass > 11 || *number < -1 ||
        *number > 12) {
        return std::nullopt;
    }
    const int midi = core::kSemitonesPerOctave * *number + *pitchClass;
    if (!core::isMidi(midi)) {
        return std::nullopt;
    }
    static constexpr std::array<std::pair<std::string_view, int>, 5> kAlters{{
        {"DoubleFlat", -2},
        {"Flat", -1},
        {"Natural", 0},
        {"Sharp", 1},
        {"DoubleSharp", 2},
    }};
    // The white key each pitch class is, as a step from C; -1 for a black key.
    static constexpr std::array<int, 12> kSteps{0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6};
    const auto found =
        std::ranges::find(kAlters, accidental, &std::pair<std::string_view, int>::first);
    if (found != kAlters.end()) {
        const int natural = midi - found->second; // the white key it alters
        if (natural >= 0 &&
            kSteps[static_cast<std::size_t>(natural % core::kSemitonesPerOctave)] >= 0) {
            return Pitch(static_cast<Step>(
                             kSteps[static_cast<std::size_t>(natural % core::kSemitonesPerOctave)]),
                         found->second, natural / core::kSemitonesPerOctave - 1);
        }
    }
    return key.spell(midi);
}

/// The fermata a Guitar Pro 7-8 <Fermata> names by its <Type> (ADR-0276).
std::optional<Fermata> fermataNamed(std::string_view type) {
    if (type == "Short") {
        return Fermata::Short;
    }
    if (type == "Medium") {
        return Fermata::Normal;
    }
    if (type == "Long") {
        return Fermata::Long;
    }
    return std::nullopt;
}

/// An offset in quarter notes written as a fraction ("3/1", "1/2"), in whole
/// notes; nullopt for anything else and for a negative one.
std::optional<Fraction> quartersOf(std::string_view text) {
    const std::size_t slash = text.find('/');
    const auto numerator = intOf(text.substr(0, slash));
    const auto denominator =
        slash == std::string_view::npos ? std::optional(1) : intOf(text.substr(slash + 1));
    if (!numerator || !denominator || *numerator < 0 || *denominator <= 0) {
        return std::nullopt;
    }
    return Fraction(*numerator, 4 * static_cast<std::int64_t>(*denominator));
}

// ---- The score -----------------------------------------------------------------

/// What the reader uses of a <Beat>, found in one pass over its children and
/// one over its properties rather than a search for each.
struct BeatFields {
    pugi::xml_node graceNotes, rhythm, dynamic, notes, tremolo, pickStroke, brush, arpeggio,
        hairpin, chord, freeText, lyrics, ottava, legato, whammy, barVibrato, wah, fade,
        strumTicks;
    CurveNumbers whammyBarNumbers; // Guitar Pro 6's, behind a WhammyBar property
    bool whammyBar = false, slapped = false, popped = false, rasgueado = false, golpe = false;

    explicit BeatFields(pugi::xml_node beat) {
        for (const pugi::xml_node child : beat.children()) {
            const std::string_view name = child.name();
            if (name == "Rhythm") {
                rhythm = child;
            } else if (name == "Notes") {
                notes = child;
            } else if (name == "Dynamic") {
                dynamic = child;
            } else if (name == "Properties") {
                readProperties(child);
            } else if (name == "GraceNotes") {
                graceNotes = child;
            } else if (name == "Tremolo") {
                tremolo = child;
            } else if (name == "Arpeggio") {
                arpeggio = child;
            } else if (name == "Hairpin") {
                hairpin = child;
            } else if (name == "Chord") {
                chord = child;
            } else if (name == "FreeText") {
                freeText = child;
            } else if (name == "Lyrics") {
                lyrics = child;
            } else if (name == "Ottavia") {
                ottava = child;
            } else if (name == "Legato") {
                legato = child;
            } else if (name == "Whammy") {
                whammy = child;
            } else if (name == "Wah") {
                wah = child;
            } else if (name == "Fadding") { // so spelled
                fade = child;
            } else if (name == "XProperties") {
                strumTicks = child.find_child_by_attribute("XProperty", "id", kStrumTicksId)
                                 .child("Int");
            } else {
                golpe = golpe || name == "Golpe"; // with the finger or the thumb
            }
        }
    }

private:
    /// The property of a beat that says how long its brush or arpeggio takes.
    static constexpr const char* kStrumTicksId = "687935489";

    void readProperties(pugi::xml_node properties) {
        for (const pugi::xml_node node : properties.children("Property")) {
            const std::string_view name = node.attribute("name").value();
            if (name == "PickStroke") {
                pickStroke = node;
            } else if (name == "Brush") {
                brush = node;
            } else if (name == "VibratoWTremBar") {
                barVibrato = node;
            } else if (!whammyBarNumbers.read("WhammyBar", name, node)) {
                whammyBar = whammyBar || name == "WhammyBar";
                slapped = slapped || name == "Slapped";
                popped = popped || name == "Popped";
                rasgueado = rasgueado || name == "Rasgueado";
            }
        }
    }
};

/// What the reader uses of a <Note>, found in one pass over its children and
/// one over its properties rather than a search for each.
struct NoteFields {
    pugi::xml_node tie, vibrato, accent, articulation;
    pugi::xml_node string, fret, midi, concertPitch, slide, harmonicType, harmonicFret;
    pugi::xml_node trill, ornament, element, variation, leftFingering, rightFingering;
    pugi::xml_node tone, octave, accidental;
    pugi::xml_node velocity{};
    pugi::xml_node velocityProperty{};
    CurveNumbers bend;
    bool letRing = false, ghost = false;
    bool palmMuted = false, muted = false, hopoDestination = false, bended = false, tapped = false,
         leftTapped = false;

    explicit NoteFields(pugi::xml_node note) {
        for (const pugi::xml_node child : note.children()) {
            const std::string_view name = child.name();
            if (name == "Properties") {
                readProperties(child);
            } else if (name == "Tie") {
                tie = child;
            } else if (name == "Vibrato") {
                vibrato = child;
            } else if (name == "Accent") {
                accent = child;
            } else if (name == "InstrumentArticulation") {
                articulation = child;
            } else if (name == "Trill") {
                trill = child;
            } else if (name == "Ornament") {
                ornament = child;
            } else if (name == "LeftFingering") {
                leftFingering = child;
            } else if (name == "RightFingering") {
                rightFingering = child;
            } else if (name == "Accidental") {
                accidental = child;
            } else if (name == "Velocity") {
                velocity = child;
            } else {
                letRing = letRing || name == "LetRing";
                ghost = ghost || name == "AntiAccent";
            }
        }
    }

private:
    void readProperties(pugi::xml_node properties) {
        for (const pugi::xml_node node : properties.children("Property")) {
            const std::string_view name = node.attribute("name").value();
            if (name == "Fret") {
                fret = node;
            } else if (name == "String") {
                string = node;
            } else if (name == "Midi") {
                midi = node;
            } else if (name == "ConcertPitch") {
                concertPitch = node;
            } else if (name == "Slide") {
                slide = node;
            } else if (name == "HarmonicType") {
                harmonicType = node;
            } else if (name == "HarmonicFret") {
                harmonicFret = node;
            } else if (name == "Element") {
                element = node;
            } else if (name == "Variation") {
                variation = node;
            } else if (name == "Tone") {
                tone = node;
            } else if (name == "Octave") {
                octave = node;
            } else if (name == "Velocity") {
                velocityProperty = node;
            } else if (!bend.read("Bend", name, node)) {
                palmMuted = palmMuted || name == "PalmMuted";
                muted = muted || name == "Muted";
                hopoDestination = hopoDestination || name == "HopoDestination";
                bended = bended || name == "Bended";
                tapped = tapped || name == "Tapped";
                leftTapped = leftTapped || name == "LeftHandTapped";
            }
        }
    }
};

/// Elements by id, for one GPIF collection (<Bars>, <Voices>...).
class ById {
public:
    ById(pugi::xml_node collection, const char* element) {
        std::vector<std::pair<int, pugi::xml_node>> found;
        bool dense = true;
        int largest = -1;
        for (const pugi::xml_node node : collection.children(element)) {
            if (const auto id = intOf(node.attribute("id").value())) {
                found.emplace_back(*id, node);
                dense = dense && *id >= 0;
                largest = std::max(largest, *id);
            }
        }
        // Guitar Pro numbers each collection from 0: a table indexed by id then,
        // a map for anything sparser. The first element with an id wins.
        const auto tableSize = static_cast<std::int64_t>(largest) + 1;
        if (dense && tableSize >= 0 &&
            static_cast<std::size_t>(tableSize) <= 2 * found.size() + 1024) {
            table_.resize(static_cast<std::size_t>(tableSize));
            for (const auto& [id, node] : found) {
                pugi::xml_node& slot = table_[static_cast<std::size_t>(id)];
                slot = slot ? slot : node;
            }
            return;
        }
        for (const auto& [id, node] : found) {
            map_.emplace(id, node);
        }
    }

    [[nodiscard]] pugi::xml_node find(int id) const {
        if (map_.empty()) {
            return id >= 0 && static_cast<std::size_t>(id) < table_.size()
                       ? table_[static_cast<std::size_t>(id)]
                       : pugi::xml_node{};
        }
        const auto it = map_.find(id);
        return it == map_.end() ? pugi::xml_node{} : it->second;
    }

    [[nodiscard]] std::size_t size() const noexcept {
        return map_.empty() ? table_.size() : map_.size();
    }

private:
    std::vector<pugi::xml_node> table_;
    std::unordered_map<int, pugi::xml_node> map_;
};

/// Reads the bars of one staff, measure by measure. It touches only its staff,
/// its own warnings and its own rhythm cache, so staves can be read on several
/// threads; the GPIF collections are only looked up.
class StaffReader {
public:
    StaffReader(const ById& voices, const ById& beats, const ById& notes, const ById& rhythms,
                const TrackLayout& layout, std::size_t staffIndex, Staff& staff,
                detail::SharedBudget& budget)
        : voices_(voices), beats_(beats), notes_(notes), rhythms_(rhythms), layout_(layout),
          staffIndex_(staffIndex), staff_(staff), clef_(staff.clef()), budget_(budget) {}

    /// Flushes remaining locally batched beat and note counts to the shared budget.
    void finish() { budget_.flush(); }

    /// Reads `bar` into measure `m` of the staff; bars come in order.
    void readBar(pugi::xml_node bar, std::size_t m, const KeySignature& key,
                 const TimeSignature& time) {
        const TrackLayout& layout = layout_;
        Staff& staff = staff_;
        Measure& measure = staff.measure(m);
        if (m > 0 && !layout.percussion) {
            // A clef unlike the bar before's changes it (ADR-0087), keeping the
            // staff's octave: it is in the instrument's written offset.
            const std::string name = trimmed(textOf(bar.child("Clef")));
            const bool octave = staff.clef() == Clef::Treble8vb || staff.clef() == Clef::Bass8vb;
            const Clef clef = name.empty() ? clef_ : clefFor(name, octave ? -1 : 0);
            if (clef == Clef::Percussion) {
                warnings_.add(layout.name, "clef changes dropped", m);
            } else if (clef != clef_) {
                measure.clef = clef;
                clef_ = clef;
            }
        }
        // A simile mark repeats the bar or two bars before (ADR-0102); the
        // bar's own beats, a rest Guitar Pro keeps there, are not played.
        if (const std::string simile = trimmed(textOf(bar.child("SimileMark"))); !simile.empty()) {
            measure.repeat = repeatFor(simile);
            if (measure.repeat != MeasureRepeat::None) {
                return;
            }
            warnings_.add(layout.name, "simile marks dropped", m);
        }
        std::size_t v = 0;
        forEachInt(textOf(bar.child("Voices")), [&](int voiceId) {
            if (v >= Measure::kMaxVoices) {
                warnings_.add(layout.name, "voices beyond the fourth dropped", m);
                return false;
            }
            const std::size_t slot = v++;
            if (voiceId < 0) {
                return true;
            }
            const pugi::xml_node voiceNode = voices_.find(voiceId);
            if (!voiceNode) {
                throw FormatError{std::format("Guitar Pro: measure {} refers to missing voice {}",
                                              m + 1, voiceId)};
            }
            Voice& voice = measure.voices[slot];
            // Grace beats lead into the next beat of the voice (ADR-0079).
            std::vector<core::Grace> graces;
            std::size_t voiceBeats = 0;
            forEachInt(textOf(voiceNode.child("Beats")), [&](int beatId) {
                budget_.shared().checkBeatsPerVoice(++voiceBeats);
                budget_.addBeats(1);
                auto read = readBeat(beatId, layout, staffIndex_, staff, key, m);
                if (!read) {
                    return;
                }
                if (read->graceOnBeat) {
                    if (!read->beat.notes.empty()) {
                        budget_.shared().checkGracesPerBeat(graces.size() + 1);
                        graces.push_back(core::Grace{.duration = read->beat.duration,
                                                     .notes = std::move(read->beat.notes),
                                                     .onBeat = *read->graceOnBeat});
                    }
                    return;
                }
                read->beat.graces = std::move(graces);
                graces.clear();
                voice.beats.push_back(std::move(read->beat));
            });
            if (!graces.empty()) {
                warnings_.add(layout.name, "grace notes after the last beat of a voice dropped", m);
            }
            const core::VoiceFill fill = core::voiceFill(voice, time);
            if (fill == core::VoiceFill::Incomplete && !voice.isEmpty()) {
                (void)core::fillWithRests(voice, time);
                warnings_.add(layout.name, "short voices filled with rests", m);
            } else if (fill == core::VoiceFill::Overfull) {
                warnings_.add(layout.name, "voices longer than their measure kept as written", m);
            }
            return true;
        });
    }

    [[nodiscard]] Warnings takeWarnings() { return std::move(warnings_); }
    [[nodiscard]] bool hasDispatchedLyrics() const noexcept { return hasDispatchedLyrics_; }

private:
    Duration durationOf(int rhythmId, const std::string& who, std::size_t m) {
        if (const auto known = durations_.find(rhythmId); known != durations_.end()) {
            return known->second;
        }
        const pugi::xml_node rhythm = rhythms_.find(rhythmId);
        if (!rhythm) {
            throw FormatError{
                std::format("Guitar Pro: measure {} refers to missing rhythm {}", m + 1, rhythmId)};
        }
        const auto value = noteValueFor(trimmed(textOf(rhythm.child("NoteValue"))));
        if (!value) {
            warnings_.add(who, "note values shorter than a 128th written as 128ths", m);
        }
        const int dots = std::clamp(rhythm.child("AugmentationDot").attribute("count").as_int(0), 0,
                                    Duration::kMaxDots);
        Tuplet tuplet;
        if (const pugi::xml_node primary = rhythm.child("PrimaryTuplet")) {
            const int actual = primary.attribute("num").as_int(1);
            const int normal = primary.attribute("den").as_int(1);
            if (actual >= 1 && normal >= 1 && actual <= Tuplet::kMaxCount &&
                normal <= Tuplet::kMaxCount) {
                tuplet = Tuplet(actual, normal);
            }
        }
        if (rhythm.child("SecondaryTuplet")) {
            warnings_.add(who, "nested tuplets written as their outer tuplet", m);
        }
        const Duration duration(value.value_or(NoteValue::HundredTwentyEighth), dots, tuplet);
        durations_.emplace(rhythmId, duration);
        return duration;
    }

    /// A beat as the file holds it; a grace beat (`graceOnBeat` set) leads into
    /// the next beat of its voice.
    struct ReadBeat {
        Beat beat;
        std::optional<bool> graceOnBeat;
    };

    std::optional<ReadBeat> readBeat(int beatId, const TrackLayout& layout, std::size_t staffIndex,
                                     const Staff& staff, const KeySignature& key, std::size_t m) {
        const pugi::xml_node node = beats_.find(beatId);
        if (!node) {
            throw FormatError{
                std::format("Guitar Pro: measure {} refers to missing beat {}", m + 1, beatId)};
        }
        const std::string& who = layout.name;
        const BeatFields fields(node);
        std::optional<bool> graceOnBeat;
        if (fields.graceNotes) {
            graceOnBeat = trimmed(textOf(fields.graceNotes)) == "OnBeat";
        }
        Beat beat{.duration = durationOf(fields.rhythm.attribute("ref").as_int(-1), who, m)};
        if (fields.chord) {
            beat.chord = chordOf(fields.chord, who, m);
        }
        if (const std::string_view text = textOf(fields.freeText); !text.empty()) {
            beat.text = core::SharedOptional(std::string(text)); // ADR-0081
        }
        if (fields.lyrics) {
            beat.lyrics = lyricsOf(fields.lyrics, warnings_, who, m);
            hasDispatchedLyrics_ = hasDispatchedLyrics_ || beat.lyrics.hasValue();
        }
        readBeatEffects(fields, beat.effects, who, m);
        const Dynamic dynamic = dynamicFor(trimmed(textOf(fields.dynamic))).value_or(Dynamic::MF);
        BeatMarks marks;
        std::size_t beatNotes = 0;
        forEachInt(textOf(fields.notes), [&](int noteId) {
            budget_.shared().checkNotesPerBeat(++beatNotes);
            budget_.addNotes(1);
            const pugi::xml_node noteNode = notes_.find(noteId);
            if (!noteNode) {
                throw FormatError{
                    std::format("Guitar Pro: measure {} refers to missing note {}", m + 1, noteId)};
            }
            if (auto note = readNote(noteNode, layout, staffIndex, staff, key, m, marks)) {
                note->effects.dynamic = dynamic;
                beat.notes.push_back(std::move(*note));
            }
        });
        if (beat.notes.empty()) {
            return ReadBeat{.beat = std::move(beat), .graceOnBeat = graceOnBeat};
        }
        // Guitar Pro taps notes and scrapes the pick on them, the model does
        // it on beats (ADR-0060, ADR-0478): one note does it for its beat,
        // unless the beat is slapped or popped.
        if (beat.effects.bassTechnique == core::BassTechnique::None) {
            beat.effects.bassTechnique = marks.tapped ? core::BassTechnique::Tap
                                         : marks.leftTapped ? core::BassTechnique::LeftTap
                                                            : core::BassTechnique::None;
        }
        beat.effects.pickScrape = marks.scrape;
        return ReadBeat{.beat = std::move(beat), .graceOnBeat = graceOnBeat};
    }

    /// The chord symbol a beat refers to by its id in the staff's diagram
    /// collection (ADR-0080).
    core::SharedOptional<ChordSymbol> chordOf(pugi::xml_node chord, const std::string& who,
                                              std::size_t m) {
        const std::optional<int> id = intOf(textOf(chord));
        const auto found = id ? layout_.chords[staffIndex_].find(*id) : std::nullopt;
        if (!found) {
            warnings_.add(who, "chords missing from the diagram collection dropped", m);
            return {};
        }
        return *found;
    }

    void readBeatEffects(const BeatFields& fields, core::BeatEffects& effects,
                         const std::string& who, std::size_t m) {
        if (const std::string_view pick = textOf(fields.pickStroke.child("Direction"));
            !pick.empty()) {
            effects.pickStroke = pick == "Up" ? core::PickStroke::Up : core::PickStroke::Down;
        }
        // The wah pedal put open or closed (ADR-0429); any other word leaves it.
        if (const std::string_view wah = textOf(fields.wah); wah == "Open" || wah == "Closed") {
            effects.wah = wah == "Open" ? core::Wah::Open : core::Wah::Closed;
        }
        if (const std::string_view brush = textOf(fields.brush.child("Direction"));
            !brush.empty()) {
            effects.strum = brush == "Up" ? core::Strum::Up : core::Strum::Down;
        } else if (fields.arpeggio) {
            // A chord rolled upwards sounds from its lowest note, as a downstroke
            // does (ADR-0025); Guitar Pro writes "Up" or "Down".
            effects.strum = textOf(fields.arpeggio) == "Down" ? core::Strum::Up : core::Strum::Down;
            effects.strumStyle = core::StrumStyle::Arpeggio;
        }
        if (fields.rasgueado) { // whichever fingers (ADR-0478)
            effects.strumStyle = core::StrumStyle::Rasgueado;
            if (effects.strum == core::Strum::None) {
                effects.strum = core::Strum::Down;
            }
        }
        if (const auto ticks = intOf(textOf(fields.strumTicks));
            ticks && *ticks > 0 && effects.strum != core::Strum::None) {
            // In 960ths of a quarter note, twice the model's.
            effects.strumTiming.ticks = static_cast<std::uint16_t>(
                std::clamp((*ticks + 1) / 2, 1, core::StrumTiming::kMaxTicks));
        }
        if (const std::string_view fade = textOf(fields.fade); fade == "FadeIn") {
            effects.fade = core::Fade::In;
        } else if (fade == "FadeOut") {
            effects.fade = core::Fade::Out;
        } else if (fade == "VolumeSwell") {
            effects.fade = core::Fade::Swell;
        } else if (!fade.empty()) {
            warnings_.add(who, "unknown fades dropped", m);
        }
        effects.golpe = fields.golpe;
        if (fields.barVibrato) { // with the whammy bar (ADR-0478)
            effects.barVibrato = trimmed(textOf(fields.barVibrato.child("Strength"))) == "Wide"
                                     ? Vibrato::Wide
                                     : Vibrato::Slight;
        }
        if (const std::string_view hairpin = textOf(fields.hairpin); hairpin == "Crescendo") {
            effects.hairpin = core::Hairpin::Crescendo;
        } else if (hairpin == "Decrescendo" || hairpin == "Diminuendo") {
            effects.hairpin = core::Hairpin::Diminuendo;
        } else if (!hairpin.empty()) {
            warnings_.add(who, "unknown hairpins dropped", m);
        }
        // The octave line over the beat (ADR-0089).
        if (const std::string ottava = trimmed(textOf(fields.ottava)); ottava == "8va") {
            effects.ottava = core::Ottava::Alta;
        } else if (ottava == "8vb") {
            effects.ottava = core::Ottava::Bassa;
        } else if (ottava == "15ma") {
            effects.ottava = core::Ottava::QuindicesimaAlta;
        } else if (ottava == "15mb") {
            effects.ottava = core::Ottava::QuindicesimaBassa;
        } else if (!ottava.empty()) {
            warnings_.add(who, "unknown octave lines dropped", m);
        }
        // The whammy bar (ADR-0275): Guitar Pro 7-8 write a <Whammy>, 6 its
        // numbers as properties behind a WhammyBar one.
        if (fields.whammy) {
            effects.whammyBar = whammyOf(fields.whammy).curve();
        } else if (fields.whammyBar) {
            effects.whammyBar = fields.whammyBarNumbers.curve();
        }
        // <Legato origin="true" destination="false"/>: a slur starts or goes
        // on from the beat (origin) or ends on it (destination). The model
        // slurs a beat to the next one (ADR-0086).
        effects.slur = fields.legato.attribute("origin").as_bool(false);
        if (fields.slapped) {
            effects.bassTechnique = core::BassTechnique::Slap;
        } else if (fields.popped) {
            effects.bassTechnique = core::BassTechnique::Pop;
        }
        if (const pugi::xml_node tremolo = fields.tremolo) {
            const std::string speed = trimmed(textOf(tremolo));
            if (speed == "1/2") {
                effects.tremoloPicking = NoteValue::Eighth;
            } else if (speed == "1/4") {
                effects.tremoloPicking = NoteValue::Sixteenth;
            } else if (speed == "1/8") {
                effects.tremoloPicking = NoteValue::ThirtySecond;
            } else {
                warnings_.add(who, "unknown tremolo picking speeds dropped", m);
            }
        }
    }

    /// What the notes of a beat give it: Guitar Pro writes it on them, the
    /// model on beats.
    struct BeatMarks {
        bool tapped = false;
        bool leftTapped = false;
        core::PickScrape scrape = core::PickScrape::None;
    };

    /// The note `node` describes; what it says of its beat goes in `marks`.
    std::optional<Note> readNote(pugi::xml_node node, const TrackLayout& layout,
                                 std::size_t staffIndex, const Staff& staff,
                                 const KeySignature& key, std::size_t m, BeatMarks& marks) {
        const std::string& who = layout.name;
        const NoteFields fields(node);
        marks.tapped = marks.tapped || fields.tapped;
        marks.leftTapped = marks.leftTapped || fields.leftTapped;
        if (const int slide = intOf(fields.slide.child("Flags"), 0); (slide & 0xC0) != 0) {
            marks.scrape = (slide & 0x40) != 0 ? core::PickScrape::Down : core::PickScrape::Up;
        }
        const auto midiProperty = [&fields]() -> std::optional<int> {
            if (fields.midi) {
                return intOf(textOf(fields.midi.child("Number")));
            }
            return std::nullopt;
        };
        Note note;
        if (layout.percussion) {
            std::optional<int> drum = midiProperty();
            const auto source = intOf(textOf(fields.articulation));
            if (layout.instrument.kit && source && *source >= 0 &&
                static_cast<std::size_t>(*source) < layout.instrument.kit->sources.size()) {
                const auto& item =
                    layout.instrument.kit->sources[static_cast<std::size_t>(*source)];
                note.drumSource = static_cast<std::uint8_t>(*source + 1);
                if (item.id != drum.value_or(item.midi)) {
                    note.drumArticulation = static_cast<std::uint8_t>(item.id);
                }
            }
            if (!drum) {
                const auto articulation = intOf(textOf(fields.articulation));
                if (articulation && *articulation >= 0 &&
                    static_cast<std::size_t>(*articulation) < layout.drumKeys.size()) {
                    drum = layout.drumKeys[static_cast<std::size_t>(*articulation)];
                }
            }
            if (!drum && fields.element) {
                // Guitar Pro 6 names an element of its own kit instead.
                const auto element = intOf(textOf(fields.element.child("Element")));
                const auto variation = intOf(textOf(fields.variation.child("Variation")));
                drum = kitElementKey(element, variation);
                if (drum && element) {
                    const int v = variation.value_or(0);
                    int id = *drum;
                    switch (*element) {
                    case 1:
                        if (v == 1) {
                            id = 91;
                        }
                        break;
                    case 2:
                        id = v == 1 ? 100 : 99;
                        break;
                    case 3:
                        if (v == 1) {
                            id = 101;
                        }
                        break;
                    case 4:
                        id = v == 1 ? 103 : 102;
                        break;
                    case 10:
                        if (v == 1) {
                            id = 92;
                        }
                        break;
                    case 12:
                        id = v == 1 ? 98 : 57;
                        break;
                    case 13:
                        id = v == 1 ? 97 : 49;
                        break;
                    case 14:
                        if (v == 1) {
                            id = 95;
                        }
                        break;
                    case 15:
                        if (v == 1) {
                            id = 93;
                        }
                        break;
                    case 16:
                        if (v == 1) {
                            id = 96;
                        }
                        break;
                    default:
                        break;
                    }
                    if (id != *drum) {
                        note.drumArticulation = static_cast<std::uint8_t>(id);
                    }
                }
                if (!drum) {
                    warnings_.add(who, "drum notes of unknown kit elements dropped", m);
                    return std::nullopt;
                }
            }
            if (!drum || !core::isMidi(*drum)) {
                warnings_.add(who, "drum notes without a MIDI key dropped", m);
                return std::nullopt;
            }
            note.pitch = Pitch::fromMidi(*drum);
        } else {
            const std::vector<int>& strings = layout.lowToHigh[staffIndex];
            // Strings count from 0, the lowest; frets from the capo.
            const auto stringIndex = intOf(textOf(fields.string.child("String")));
            const auto fret = intOf(textOf(fields.fret.child("Fret")));
            std::optional<int> midi = midiProperty();
            std::optional<core::FretPosition> position;
            if (!strings.empty() && stringIndex && fret && *stringIndex >= 0 &&
                static_cast<std::size_t>(*stringIndex) < strings.size()) {
                const std::int64_t open = strings[static_cast<std::size_t>(*stringIndex)];
                std::int64_t relative = *fret;
                // Frets count from the capo; a sounding pitch that says
                // otherwise wins.
                if (midi && open + staff.capo() + relative != *midi && open + relative == *midi) {
                    relative -= staff.capo();
                }
                if (relative >= 0 && staff.capo() + relative <= Tuning::kMaxFret) {
                    position =
                        core::FretPosition{.string = static_cast<std::int8_t>(
                                               static_cast<int>(strings.size()) - *stringIndex),
                                           .fret = static_cast<std::int8_t>(relative)};
                    midi = midi.value_or(static_cast<int>(open + staff.capo() + relative));
                    if (*midi != open + staff.capo() + relative) {
                        position.reset(); // inconsistent: keep the sound
                        warnings_.add(who, "fret positions that disagree with the pitch dropped",
                                      m);
                    }
                }
            }
            auto written = pitchOf(fields.concertPitch.child("Pitch"));
            if (!midi && !written && fields.tone) {
                // Guitar Pro 6 names a note without strings by its pitch class.
                written = tonePitchOf(fields.tone, fields.octave,
                                      trimmed(textOf(fields.accidental)), key);
            }
            if (!midi && written) {
                midi = written->midiNumber();
            }
            if (!midi || !core::isMidi(*midi)) {
                warnings_.add(who, "notes without a pitch dropped", m);
                return std::nullopt;
            }
            note.pitch = written && written->midiNumber() == *midi ? *written : key.spell(*midi);
            note.position = position;
        }
        readNoteEffects(fields, note.effects, who, m);
        // A trill names the MIDI key of its other note; Guitar Pro plays it
        // in sixteenths (ADR-0090).
        if (fields.trill) {
            const auto other = intOf(textOf(fields.trill));
            const int semitones =
                (other && core::isMidi(*other)) ? *other - note.pitch.midiNumber() : 0;
            if (semitones != 0 && core::Trill::inRange(semitones)) {
                note.effects.trill = core::Trill{.semitones = static_cast<std::int8_t>(semitones),
                                                 .speed = core::NoteValue::Sixteenth};
            } else {
                warnings_.add(who, "trills to an unusual note dropped", m);
            }
        }
        return note;
    }

    void readNoteEffects(const NoteFields& fields, core::NoteEffects& effects,
                         const std::string& who, std::size_t m) {
        effects.tiedFromPrevious = fields.tie.attribute("destination").as_bool(false);
        effects.letRing = fields.letRing;
        if (const pugi::xml_node vibrato = fields.vibrato) {
            effects.vibrato =
                textOf(vibrato) == std::string_view("Wide") ? Vibrato::Wide : Vibrato::Slight;
        }
        if (const pugi::xml_node accent = fields.accent) {
            const int flags = intOf(accent, 0);
            effects.staccato = (flags & 1) != 0;
            if ((flags & 4) != 0) {
                effects.accent = Accent::Marcato;
            } else if ((flags & 8) != 0) {
                effects.accent = Accent::Accent;
            }
            effects.tenuto = (flags & 16) != 0; // with the staccato, portato (ADR-0088)
        }
        effects.ghost = fields.ghost;
        effects.palmMute = fields.palmMuted;
        effects.deadNote = fields.muted;
        effects.legatoFromPrevious = fields.hopoDestination;
        if (fields.velocity || fields.velocityProperty) {
            std::optional<std::int8_t> velocity;
            if (fields.velocity) {
                velocity = noteVelocityValue(textOf(fields.velocity));
            }
            if (!velocity && fields.velocityProperty) {
                for (const char* tag : {"Int", "Float"}) {
                    if (const pugi::xml_node child = fields.velocityProperty.child(tag)) {
                        velocity = noteVelocityValue(textOf(child));
                        if (velocity) {
                            break;
                        }
                    }
                }
            }
            if (velocity) {
                effects.velocity = {.mode = core::VelocityMode::Value, .value = *velocity};
            }
        }
        if (const pugi::xml_node slide = fields.slide) {
            const int flags = intOf(slide.child("Flags"), 0);
            if ((flags & 1) != 0) {
                effects.slideOut = SlideOut::Shift;
            } else if ((flags & 2) != 0) {
                effects.slideOut = SlideOut::Legato;
            } else if ((flags & 4) != 0) {
                effects.slideOut = SlideOut::Downwards;
            } else if ((flags & 8) != 0) {
                effects.slideOut = SlideOut::Upwards;
            }
            if ((flags & 16) != 0) {
                effects.slideIn = SlideIn::FromBelow;
            } else if ((flags & 32) != 0) {
                effects.slideIn = SlideIn::FromAbove;
            }
        }
        if (fields.bended) {
            effects.bend = fields.bend.curve();
        }
        if (const pugi::xml_node type = fields.harmonicType) {
            const std::string kind = trimmed(textOf(type.child("HType")));
            const double rawFret = fields.harmonicFret.child("HFret").text().as_double(12.0);
            const double fret = std::isfinite(rawFret) ? std::clamp(rawFret, 0.0, 30.0) : 12.0;
            const auto tenths = static_cast<std::int16_t>(std::lround(fret * 10.0));
            // Guitar Pro writes the kind capitalised, but files from other
            // programs write it in lower case.
            if (const auto known = harmonicNamed(kind)) {
                effects.harmonic = {.kind = *known, .fretTenths = tenths};
            } else if (sameLetters(kind, "Feedback")) {
                warnings_.add(who, "feedback harmonics dropped", m);
            } else if (!kind.empty() && !sameLetters(kind, "NoHarmonic")) {
                warnings_.add(who, "unknown harmonics dropped", m);
            }
        }
        // The fingers of the fretting and the plucking hand (ADR-0093).
        for (const auto& [hand, finger] : {std::pair{fields.leftFingering, &effects.fingering},
                                           std::pair{fields.rightFingering, &effects.pluck}}) {
            if (const auto read = fingerOf(trimmed(textOf(hand)))) {
                *finger = *read;
            } else {
                warnings_.add(who, "unknown fingerings dropped", m);
            }
        }
        // Mordents and turns (ADR-0091).
        if (fields.ornament) {
            const std::string_view kind = textOf(fields.ornament);
            if (kind == "LowerMordent") {
                effects.ornament = core::Ornament::Mordent;
            } else if (kind == "UpperMordent") {
                effects.ornament = core::Ornament::UpperMordent;
            } else if (kind == "Turn") {
                effects.ornament = core::Ornament::Turn;
            } else if (kind == "InvertedTurn") {
                effects.ornament = core::Ornament::InvertedTurn;
            } else {
                warnings_.add(who, "ornaments dropped", m);
            }
        }
    }

    const ById& voices_;
    const ById& beats_;
    const ById& notes_;
    const ById& rhythms_;
    const TrackLayout& layout_;
    std::size_t staffIndex_;
    Staff& staff_;
    Clef clef_; // in force at the bar read last
    detail::SharedBudget::Local budget_;
    Warnings warnings_;
    bool hasDispatchedLyrics_ = false;
    std::unordered_map<int, Duration> durations_;
};

class GpifReader {
public:
    GpifReader(pugi::xml_node root, std::vector<std::uint8_t> parts, Warnings& warnings,
               const detail::ImportBudget& budget = detail::kDefaultImportBudget)
        : root_(root), bars_(root.child("Bars"), "Bar"), voices_(root.child("Voices"), "Voice"),
          beats_(root.child("Beats"), "Beat"), notes_(root.child("Notes"), "Note"),
          rhythms_(root.child("Rhythms"), "Rhythm"), warnings_(warnings),
          budget_(budget, "Guitar Pro"), parts_(std::move(parts)) {}

    Song read(unsigned threads) {
        Song song;
        readInfo(song);
        for (const pugi::xml_node masterBar : root_.child("MasterBars").children("MasterBar")) {
            budget_.checkMeasures(masterBars_.size() + 1);
            masterBars_.push_back(masterBar);
        }
        readTracks(song);
        song.appendMeasures(masterBars_.size());
        readHeaders(song);
        readTempos(song);
        readMixChanges(song);
        readRigs(song);
        readMasterEffects(song);
        readStaves(song, threads);
        placeFermatas(song);
        placeVerses(song);
        return song;
    }

private:
    void readInfo(Song& song) const {
        const pugi::xml_node score = root_.child("Score");
        core::SongInfo& info = song.info();
        const auto field = [&](const char* name) {
            return trimmed(textOf(score.child(name)));
        };
        info.title = field("Title");
        info.subtitle = field("SubTitle");
        info.artist = field("Artist");
        info.album = field("Album");
        info.words = field("Words");
        info.music = field("Music");
        if (const std::string both = field("WordsAndMusic"); !both.empty()) {
            info.words = info.words.empty() ? both : info.words;
            info.music = info.music.empty() ? both : info.music;
        }
        info.copyright = field("Copyright");
        info.transcriber = field("Tabber");
        info.notes = field("Notices");
    }

    void readTracks(Song& song) {
        const auto tracks = root_.child("Tracks").children("Track");
        std::size_t trackCount = 0;
        for ([[maybe_unused]] const pugi::xml_node track : tracks) {
            budget_.checkTracks(++trackCount);
        }
        // Part configurations that do not fit the score are ignored.
        if (parts_.size() != trackCount) {
            parts_.clear();
        }
        std::size_t index = 0;
        std::vector<std::optional<core::Colour>> colours;
        colours.reserve(trackCount);
        for (const pugi::xml_node track : tracks) {
            colours.push_back(colourOf(track.child("Color")));
            // Each staff's clef comes from its first bar.
            std::size_t rawStaves = 0;
            for ([[maybe_unused]] const pugi::xml_node staff :
                 track.child("Staves").children("Staff")) {
                budget_.checkStavesPerTrack(++rawStaves);
            }
            const std::size_t staffCount = std::max<std::size_t>(1, rawStaves);
            std::vector<std::string> clefs;
            for (std::size_t s = 0; s < staffCount; ++s) {
                clefs.push_back(trimmed(textOf(firstBar(staffOffset_ + s).child("Clef"))));
            }
            const bool tablatureShown = parts_.empty() || (parts_[index] & kTablaturePart) != 0;
            TrackLayout layout = readTrack(track, index, clefs, tablatureShown, warnings_);
            budget_.checkStavesPerTrack(layout.staves.size());
            budget_.addStaves(layout.staves.size(), masterBars_.size());
            readTrackLyrics(track, index, layout.name);
            song.track(song.addTrack(core::Track(layout.name, layout.instrument, layout.staves)))
                .setMix(layout.mix);
            for (std::size_t s = 0; s < layout.staves.size(); ++s) {
                staves_.push_back(StaffRef{.track = index, .staff = s});
            }
            staffOffset_ += layout.staves.size();
            layouts_.push_back(std::move(layout));
            ++index;
        }
        detail::giveReadColours(song, colours);
    }

    // A track's colour as Guitar Pro writes it, "red green blue" from 0 to
    // 255 (ADR-0419); none when it is missing or not three such numbers.
    [[nodiscard]] static std::optional<core::Colour> colourOf(pugi::xml_node node) {
        std::array<int, 3> parts{};
        std::size_t count = 0;
        bool fits = true;
        forEachInt(textOf(node), [&](int value) {
            if (count < parts.size() && value >= 0 && value <= 255) {
                parts[count] = value;
            } else {
                fits = false;
            }
            ++count;
            return fits;
        });
        if (!fits || count != parts.size()) {
            return std::nullopt;
        }
        return core::Colour{.red = static_cast<std::uint8_t>(parts[0]),
                            .green = static_cast<std::uint8_t>(parts[1]),
                            .blue = static_cast<std::uint8_t>(parts[2])};
    }

    [[nodiscard]] pugi::xml_node firstBar(std::size_t flatStaff) const {
        if (masterBars_.empty()) {
            return {};
        }
        pugi::xml_node found;
        std::size_t index = 0;
        forEachInt(textOf(masterBars_.front().child("Bars")), [&](int id) {
            if (index == flatStaff) {
                found = bars_.find(id);
                return false;
            }
            ++index;
            return true;
        });
        return found;
    }

    // A track's lyrics (ADR-0084): five lines of text, each from its bar
    // (Offset, 0 for the first). Once Guitar Pro has dispatched them, its beats
    // hold the syllables, read with them; otherwise they go on the track's
    // first staff when its beats are read.
    void readTrackLyrics(pugi::xml_node track, std::size_t index, std::string_view trackName) {
        const pugi::xml_node lyrics = track.child("Lyrics");
        if (std::string_view(lyrics.attribute("dispatched").as_string()) == "true") {
            return;
        }
        std::size_t verse = 0;
        for (const pugi::xml_node line : lyrics.children("Line")) {
            const std::string_view text = textOf(line.child("Text"));
            if (trimmed(text).empty()) {
                ++verse;
                continue;
            }
            if (verse >= core::kMaxVerses) {
                warnings_.add(trackName, "verses after the 16th dropped");
                break;
            }
            verses_.push_back(PendingVerse{.track = index,
                                           .verse = verse,
                                           .first = static_cast<std::size_t>(
                                               std::max(0, line.child("Offset").text().as_int())),
                                           .text = std::string(text)});
            ++verse;
        }
    }

    void placeVerses(Song& song) {
        std::size_t start = 0;
        while (start < verses_.size()) {
            const std::size_t trackIndex = verses_[start].track;
            std::size_t end = start + 1;
            while (end < verses_.size() && verses_[end].track == trackIndex) {
                ++end;
            }
            struct TrackVerse {
                std::size_t verse = 0;
                std::size_t first = 0;
                std::vector<std::optional<core::Syllable>> syllables{};
                std::size_t next = 0;
            };
            std::vector<TrackVerse> active;
            active.reserve(end - start);
            std::size_t minFirst = SIZE_MAX;
            std::size_t withSyllables = 0;
            for (std::size_t k = start; k < end; ++k) {
                auto syllables = core::syllablesOf(verses_[k].text);
                minFirst = std::min(minFirst, verses_[k].first);
                if (!syllables.empty()) {
                    ++withSyllables;
                }
                active.push_back(TrackVerse{.verse = verses_[k].verse,
                                            .first = verses_[k].first,
                                            .syllables = std::move(syllables),
                                            .next = 0});
            }
            core::Staff& staff = song.track(trackIndex).staff(0);
            const bool hadDispatched =
                trackIndex < staffHasLyrics_.size() && staffHasLyrics_[trackIndex];
            std::vector<core::SharedOptional<std::vector<core::Syllable>>> placed;
            for (std::size_t m = minFirst; m < staff.measureCount(); ++m) {
                if (withSyllables == 0 && !hadDispatched) {
                    break;
                }
                const std::vector<Beat>& beats = std::as_const(staff).measure(m).voices[0].beats;
                if (beats.empty()) {
                    continue;
                }
                placed.clear();
                bool changed = false;
                for (const Beat& beat : beats) {
                    const bool sings = std::ranges::any_of(beat.notes, [](const Note& note) {
                        return !note.effects.tiedFromPrevious;
                    });
                    if (!beat.lyrics && (!sings || withSyllables == 0)) {
                        placed.push_back(beat.lyrics);
                        continue;
                    }
                    std::vector<core::Syllable> updated =
                        beat.lyrics ? *beat.lyrics : std::vector<core::Syllable>{};
                    for (TrackVerse& tv : active) {
                        if (m < tv.first) {
                            continue;
                        }
                        core::Syllable syllable;
                        if (sings && tv.next < tv.syllables.size()) {
                            syllable = tv.syllables[tv.next].value_or(core::Syllable{});
                            ++tv.next;
                            if (tv.next == tv.syllables.size()) {
                                --withSyllables;
                            }
                        }
                        if (syllable.text.empty()) {
                            if (tv.verse < updated.size()) {
                                updated[tv.verse] = core::Syllable{};
                            }
                        } else {
                            if (tv.verse >= updated.size()) {
                                updated.resize(tv.verse + 1);
                            }
                            updated[tv.verse] = std::move(syllable);
                        }
                    }
                    while (!updated.empty() && updated.back().text.empty()) {
                        updated.pop_back();
                    }
                    core::SharedOptional<std::vector<core::Syllable>> nextLyrics =
                        updated.empty() ? core::SharedOptional<std::vector<core::Syllable>>{}
                                        : core::SharedOptional(std::move(updated));
                    changed = changed || nextLyrics != beat.lyrics;
                    placed.push_back(std::move(nextLyrics));
                }
                if (changed) {
                    std::vector<Beat>& written = staff.measure(m).voices[0].beats;
                    for (std::size_t b = 0; b < written.size(); ++b) {
                        written[b].lyrics = std::move(placed[b]);
                    }
                }
            }
            std::size_t left = 0;
            for (const TrackVerse& tv : active) {
                left += static_cast<std::size_t>(std::count_if(
                    tv.syllables.begin() + static_cast<std::ptrdiff_t>(tv.next), tv.syllables.end(),
                    [](const std::optional<core::Syllable>& s) { return s.has_value(); }));
            }
            if (left > 0) {
                warnings_.add(song.track(trackIndex).name(), "lyrics after the last note dropped");
            }
            start = end;
        }
    }

    void readHeaders(Song& song) {
        TimeSignature time;
        KeySignature key;
        for (std::size_t m = 0; m < masterBars_.size(); ++m) {
            const pugi::xml_node bar = masterBars_[m];
            if (const pugi::xml_node node = bar.child("Time")) {
                if (const auto parsed = TimeSignature::parse(trimmed(textOf(node)))) {
                    time = *parsed;
                } else {
                    warnings_.add({}, "unsupported time signatures replaced by the previous one",
                                  m);
                }
            }
            if (const pugi::xml_node node = bar.child("Key")) {
                const int fifths = intOf(node.child("AccidentalCount"), 0);
                const KeyMode mode = textOf(node.child("Mode")) == std::string_view("Minor")
                                         ? KeyMode::Minor
                                         : KeyMode::Major;
                if (fifths >= -KeySignature::kMaxFifths && fifths <= KeySignature::kMaxFifths) {
                    key = KeySignature(fifths, mode);
                }
            }
            song.measureHeader(m).timeSignature = time;
            song.measureHeader(m).keySignature = key;
            readRepeats(bar, song.measureHeader(m), m);
            // <DoubleBar/>: a double barline closes the bar (ADR-0103).
            song.measureHeader(m).doubleBar = static_cast<bool>(bar.child("DoubleBar"));
            song.measureHeader(m).tripletFeel = tripletFeel(bar, m);
            readDirections(bar, song.measureHeader(m), m);
            readSection(bar, song.measureHeader(m));
            if (const pugi::xml_node fermatas = bar.child("Fermatas")) {
                fermatas_.emplace_back(m, fermatas);
            }
        }
    }

    // <Repeat start="true" end="true" count="2"/>: barlines at the start and
    // the end of the bar, and how many times the section is played.
    // <AlternateEndings>1 2</AlternateEndings>: the times through the repeat
    // that play the bar.
    void readRepeats(pugi::xml_node bar, MeasureHeader& header, std::size_t m) {
        if (const pugi::xml_node repeat = bar.child("Repeat")) {
            header.repeatStart = repeat.attribute("start").as_bool(false);
            if (repeat.attribute("end").as_bool(false)) {
                header.repeatTimes = static_cast<std::uint8_t>(std::clamp(
                    repeat.attribute("count").as_int(2), 2, static_cast<int>(kMaxRepeatTimes)));
            }
        }
        for (const int time : intsOf(textOf(bar.child("AlternateEndings")))) {
            if (time >= 1 && time <= MeasureHeader::kMaxEnding) {
                header.alternateEndings =
                    static_cast<std::uint8_t>(header.alternateEndings | (1U << (time - 1)));
            } else {
                warnings_.add({}, "alternate endings after the eighth time dropped", m);
            }
        }
    }

    // <Directions><Target>Segno</Target><Jump>DaCoda</Jump></Directions>: the
    // signs on the bar and the jumps at its end.
    void readDirections(pugi::xml_node bar, MeasureHeader& header, std::size_t m) {
        for (const pugi::xml_node item : bar.child("Directions").children()) {
            const std::string_view kind = item.name();
            const auto found = std::ranges::find(detail::kGpDirectionNames, textOf(item));
            const auto index = static_cast<std::size_t>(found - detail::kGpDirectionNames.begin());
            const bool known = found != detail::kGpDirectionNames.end() &&
                               (kind == "Target") == (index < detail::kGpSigns) &&
                               (kind == "Target" || kind == "Jump");
            if (!known) {
                warnings_.add({}, "unknown signs and jumps dropped", m);
            } else if (!detail::applyDirection(header, static_cast<detail::GpDirection>(index))) {
                warnings_.add({}, "two jumps in one measure: the last one kept", m);
            }
        }
    }

    // <Section><Letter>A</Letter><Text>Intro</Text></Section>: the section that
    // starts at the bar, named by its text, or by its letter without one
    // (ADR-0062).
    static void readSection(pugi::xml_node bar, MeasureHeader& header) {
        const pugi::xml_node section = bar.child("Section");
        header.section = trimmed(textOf(section.child("Text")));
        if (header.section.empty()) {
            header.section = trimmed(textOf(section.child("Letter")));
        }
    }

    // <Fermatas> (ADR-0276): fermatas on the master bar, standing over every
    // track, each at an offset in quarter notes. They go on the beats that
    // start there or, when none does, on the beats that hold the offset.
    void placeFermatas(Song& song) {
        struct Target {
            Fraction at{};
            Fermata kind = Fermata::Short;
            std::size_t count = 0;
            std::size_t firstOrder = 0;
            bool matchedStart = false;
            bool matchedWithin = false;
        };
        for (const auto& [m, fermatas] : fermatas_) {
            std::vector<Target> targets;
            detail::KeyIndex index;
            std::size_t order = 0;
            std::size_t unknownCount = 0;
            std::size_t firstUnknownOrder = SIZE_MAX;
            for (const pugi::xml_node item : fermatas.children("Fermata")) {
                const std::size_t currentOrder = order++;
                const auto kind = fermataNamed(trimmed(textOf(item.child("Type"))));
                const auto at = quartersOf(trimmed(textOf(item.child("Offset"))));
                if (!kind || !at) {
                    if (unknownCount == 0) {
                        firstUnknownOrder = currentOrder;
                    }
                    ++unknownCount;
                    continue;
                }
                const std::size_t found = index.find(
                    targets.size(), [&] { return detail::hashFraction(*at); },
                    [&](std::size_t i) { return targets[i].at == *at; });
                if (found != detail::KeyIndex::kNotFound) {
                    targets[found].kind = std::max(targets[found].kind, *kind);
                    ++targets[found].count;
                } else {
                    targets.push_back(Target{.at = *at,
                                             .kind = *kind,
                                             .count = 1,
                                             .firstOrder = currentOrder,
                                             .matchedStart = false,
                                             .matchedWithin = false});
                    index.record(targets.size(), [&](std::size_t i) {
                        return detail::hashFraction(targets[i].at);
                    });
                }
            }
            if (!targets.empty()) {
                if (targets.size() > 1) {
                    std::ranges::sort(targets, {}, &Target::at);
                }
                for (std::size_t t = 0; t < song.trackCount(); ++t) {
                    core::Track& track = song.track(t);
                    for (std::size_t s = 0; s < track.staffCount(); ++s) {
                        for (Voice& voice : track.staff(s).measure(m).voices) {
                            if (voice.beats.empty()) {
                                continue;
                            }
                            Fraction start;
                            std::size_t ti = 0;
                            for (Beat& beat : voice.beats) {
                                while (ti < targets.size() && targets[ti].at < start) {
                                    ++ti;
                                }
                                if (ti == targets.size()) {
                                    break;
                                }
                                if (targets[ti].at == start) {
                                    beat.effects.fermata =
                                        std::max(beat.effects.fermata, targets[ti].kind);
                                    targets[ti].matchedStart = true;
                                    ++ti;
                                }
                                start += beat.duration.length();
                            }
                        }
                    }
                }
                std::vector<Target*> remaining;
                for (Target& target : targets) {
                    if (!target.matchedStart) {
                        remaining.push_back(&target);
                    }
                }
                if (!remaining.empty()) {
                    for (std::size_t t = 0; t < song.trackCount(); ++t) {
                        core::Track& track = song.track(t);
                        for (std::size_t s = 0; s < track.staffCount(); ++s) {
                            for (Voice& voice : track.staff(s).measure(m).voices) {
                                if (voice.beats.empty()) {
                                    continue;
                                }
                                Fraction start;
                                std::size_t ti = 0;
                                for (Beat& beat : voice.beats) {
                                    const Fraction end = start + beat.duration.length();
                                    while (ti < remaining.size() && remaining[ti]->at <= start) {
                                        ++ti;
                                    }
                                    if (ti == remaining.size()) {
                                        break;
                                    }
                                    while (ti < remaining.size() && remaining[ti]->at < end) {
                                        beat.effects.fermata =
                                            std::max(beat.effects.fermata, remaining[ti]->kind);
                                        remaining[ti]->matchedWithin = true;
                                        ++ti;
                                    }
                                    start = end;
                                }
                            }
                        }
                    }
                }
            }
            std::size_t missedCount = 0;
            std::size_t firstMissOrder = SIZE_MAX;
            for (const Target& target : targets) {
                if (!target.matchedStart && !target.matchedWithin) {
                    missedCount += target.count;
                    firstMissOrder = std::min(firstMissOrder, target.firstOrder);
                }
            }
            const auto addUnknown = [&] {
                warnings_.addMany({}, "unknown fermatas dropped", Warnings::Location::atMeasure(m),
                                  unknownCount);
            };
            const auto addMissed = [&] {
                warnings_.addMany({}, "fermatas on no beat dropped",
                                  Warnings::Location::atMeasure(m), missedCount);
            };
            if (unknownCount > 0 && missedCount > 0) {
                if (firstUnknownOrder < firstMissOrder) {
                    addUnknown();
                    addMissed();
                } else {
                    addMissed();
                    addUnknown();
                }
            } else if (unknownCount > 0) {
                addUnknown();
            } else if (missedCount > 0) {
                addMissed();
            }
        }
    }

    // <TripletFeel> (ADR-0104): how the bar plays its pairs of eighths or
    // sixteenths.
    TripletFeel tripletFeel(pugi::xml_node bar, std::size_t m) {
        static constexpr std::array<std::pair<std::string_view, TripletFeel>, 7> kFeels{{
            {"NoTripletFeel", TripletFeel::None},
            {"Triplet8th", TripletFeel::Eighth},
            {"Triplet16th", TripletFeel::Sixteenth},
            {"Dotted8th", TripletFeel::DottedEighth},
            {"Dotted16th", TripletFeel::DottedSixteenth},
            {"Scottish8th", TripletFeel::ScottishEighth},
            {"Scottish16th", TripletFeel::ScottishSixteenth},
        }};
        const pugi::xml_node feel = bar.child("TripletFeel");
        if (!feel) {
            return TripletFeel::None;
        }
        const std::string_view text = textOf(feel);
        for (const auto& [name, value] : kFeels) {
            if (text == name) {
                return value;
            }
        }
        warnings_.add({}, "triplet feel dropped", m);
        return TripletFeel::None;
    }

    static void applyStudio(Song& song, core::ChainPlace place, core::Rig& rig) {
        std::vector<core::Effect> effects;
        effects.reserve(rig.blocks.size());
        for (auto& block : rig.blocks) {
            effects.push_back(std::move(block.effect));
        }
        song.setEffects(place, std::move(effects));
    }

    void readMasterEffects(Song& song) {
        auto studio = detail::masterChain(root_.child("MasterTrack").child("RSE").child("Master"));
        for (const auto& id : studio.dropped) {
            warnings_.add({}, std::format("master effect {} dropped", id));
        }
        if (studio.rig) {
            applyStudio(song, core::ChainPlace::ofBus(core::Bus::Master), *studio.rig);
        }
    }

    /// Tempo automations: "bpm unit" at a bar and a position inside it (a share
    /// of the bar). Core settles them (detail::settleTempos()).
    void readTempos(Song& song) {
        std::vector<core::ReadTempo> read;
        for (const pugi::xml_node automation :
             root_.child("MasterTrack").child("Automations").children("Automation")) {
            if (textOf(automation.child("Type")) != std::string_view("Tempo")) {
                continue;
            }
            // "120 2": the bpm (it may have decimals), then the beat unit.
            const std::string value = trimmed(textOf(automation.child("Value")));
            const auto space = value.find_first_of(" \t");
            const int unit = space == std::string::npos
                                 ? 2
                                 : intOf(std::string_view(value).substr(space)).value_or(2);
            const int bar = intOf(automation.child("Bar"), 0);
            const double position = automation.child("Position").text().as_double(0.0);
            if (bar < 0 || !std::isfinite(position)) {
                continue;
            }
            const auto m = static_cast<std::size_t>(bar);
            Fraction offset;
            if (m < song.measureCount()) {
                offset = offsetInBar(song.measureHeader(m), position);
            } else if (position != 0.0) {
                continue; // past the last bar
            }
            // A linear point moves to the next one's tempo (ADR-0082).
            read.push_back({.measure = m,
                            .offset = offset,
                            .bpm = automation.child("Value").text().as_double(0.0),
                            .beatUnit = beatUnitFor(unit),
                            .gradual = automation.child("Linear").text().as_bool(false)});
        }
        detail::settleTempos(song, read, warnings_);
    }

    /// Where an automation's position, a share of its bar, falls in the bar:
    /// rounded to 960ths of it.
    static Fraction offsetInBar(const core::MeasureHeader& header, double position) {
        constexpr std::int64_t kSteps = 960;
        const double clamped = std::isfinite(position) ? std::clamp(position, 0.0, 1.0) : 0.0;
        return header.timeSignature.measureLength() *
               Fraction(static_cast<std::int64_t>(std::llround(clamped * kSteps)), kSteps);
    }

    /// Each track's volume and pan automations (ADR-0191), at a bar and a
    /// position inside it as tempo automations are; a linear one moves to the
    /// next one's value, as a linear tempo does (ADR-0082). One at the very
    /// start sets the fader, and is a gradual change there as well when it is
    /// linear. Core settles the track's list (detail::settleMix()).
    void readMixChanges(Song& song) {
        std::size_t index = 0;
        for (const pugi::xml_node track : root_.child("Tracks").children("Track")) {
            const pugi::xml_node strip = channelStrip(track);
            const BypassedMix bypassed(textOf(strip.child("ByPassedAutomations")));
            std::vector<core::MixChange> changes;
            for (const pugi::xml_node automation :
                 strip.child("Automations").children("Automation")) {
                const std::optional<core::MixParameter> parameter =
                    mixParameterOf(automation, bypassed);
                const double value = automation.child("Value").text().as_double(std::nan(""));
                const bool gradual = automation.child("Linear").text().as_bool(false);
                if (!parameter || !std::isfinite(value)) {
                    continue;
                }
                const std::optional<Place> place = placeOf(automation, song);
                if (!place) {
                    continue;
                }
                changes.push_back({.measure = place->measure,
                                   .offset = place->offset,
                                   .parameter = *parameter,
                                   .value = mixValueOf(*parameter, value),
                                   .gradual = gradual});
            }
            // A kit changes its recorded strokes via preset automation.
            // A melodic Program event would reinterpret its drum keys.
            const auto& instrument = song.track(index).instrument();
            if (instrument.kind != InstrumentKind::Percussion || !instrument.gpSounds ||
                instrument.gpSounds->size() < 2) {
                addSoundChanges(track, song, changes);
            }
            // Of several at a place the last written counts; a volume or pan
            // that repeats the one in force stays (ADR-0194).
            detail::settleMix(song, index++, changes, warnings_,
                              core::MixSettling{.keepRepeatedLevels = true});
        }
    }

    /// Each track's rigs (ADR-0433, ADR-0435): the effect chain of each sound the
    /// track plays, in the chain's order, an amp with its cabinet. The sound it
    /// starts with (the one a `Sound` automation at the very start names, else
    /// its first) is its first rig; each sound a later `Sound` automation
    /// switches to is a rig, changed to at that place. A sound with no pedal or
    /// amp is a rig with no block, so the plain sound returns. A track none of
    /// whose sounds holds a pedal or an amp gets no rig, so plain tracks are
    /// unchanged. What has no counterpart, and the rigs beyond the track's most,
    /// are warnings.
    void readRigs(Song& song) {
        std::size_t index = 0;
        for (const pugi::xml_node track : root_.child("Tracks").children("Track")) {
            if (index >= song.trackCount()) {
                break;
            }
            readTrackRigs(track, song, index++);
        }
    }

    void readTrackRigs(pugi::xml_node track, Song& song, std::size_t index) {
        const auto keyOf = [](pugi::xml_node sound) {
            return std::format("{};{};{}", trimmed(textOf(sound.child("Path"))),
                               trimmed(textOf(sound.child("Name"))),
                               trimmed(textOf(sound.child("Role"))));
        };
        // The track's sounds by key, built once: a score may hold thousands of
        // switches (the first of a key counts).
        std::unordered_map<std::string, pugi::xml_node> soundsByKey;
        for (const pugi::xml_node sound : track.child("Sounds").children("Sound")) {
            soundsByKey.emplace(keyOf(sound), sound);
        }
        const auto soundNamed = [&](const std::string& key) {
            const auto found = soundsByKey.find(key);
            return found == soundsByKey.end() ? pugi::xml_node() : found->second;
        };
        // The sound it starts with, then the switches, in order.
        pugi::xml_node start;
        struct Switch {
            Place place;
            pugi::xml_node sound;
        };
        std::vector<Switch> switches;
        for (const pugi::xml_node automation : track.child("Automations").children("Automation")) {
            if (trimmed(textOf(automation.child("Type"))) != "Sound") {
                continue;
            }
            const pugi::xml_node named = soundNamed(trimmed(textOf(automation.child("Value"))));
            if (!named) {
                continue;
            }
            if (atStart(automation)) {
                start = named;
            } else if (const std::optional<Place> place = placeOf(automation, song)) {
                switches.push_back({.place = *place, .sound = named});
            }
        }
        if (!start) {
            start = track.child("Sounds").child("Sound");
            // GP6 stores its single chain on the track itself.
            if (!start && track.child("RSE").child("EffectChain")) {
                start = track;
                soundsByKey.emplace(keyOf(track), track);
            }
        }
        std::ranges::stable_sort(switches, [](const Switch& a, const Switch& b) {
            return a.place.measure != b.place.measure ? a.place.measure < b.place.measure
                                                      : a.place.offset < b.place.offset;
        });
        // A rig for each distinct sound, the start's first.
        std::vector<std::pair<std::string, detail::SoundRig>> sounds;
        const auto rigOf = [&](pugi::xml_node sound) -> std::optional<std::size_t> {
            const std::string key = keyOf(sound);
            for (std::size_t i = 0; i < sounds.size(); ++i) {
                if (sounds[i].first == key) {
                    return i;
                }
            }
            if (sounds.size() >= core::kMaxRigs) {
                return std::nullopt;
            }
            sounds.emplace_back(key, detail::rigOfSound(sound));
            return sounds.size() - 1;
        };
        const std::optional<std::size_t> first = start ? rigOf(start) : std::nullopt;
        std::vector<std::pair<Place, std::optional<std::size_t>>> changes;
        bool beyond = false;
        for (const Switch& each : switches) {
            const std::optional<std::size_t> rig = rigOf(each.sound);
            beyond = beyond || !rig;
            if (rig) {
                changes.emplace_back(each.place, rig);
            }
        }
        const bool any = std::ranges::any_of(
            sounds, [](const auto& sound) { return sound.second.rig.has_value(); });
        std::vector<std::string> told;
        for (const auto& [key, sound] : sounds) {
            for (const std::string& id : sound.dropped) {
                if (std::ranges::find(told, id) == told.end()) {
                    told.push_back(id);
                    warnings_.add(song.track(index).name(), std::format("effect {} dropped", id));
                }
            }
        }
        if (beyond) {
            warnings_.add(song.track(index).name(),
                          std::format("sounds beyond the {}th rig dropped", core::kMaxRigs));
        }
        if (sounds.size() == 1 && sounds.front().second.studioOnly) {
            applyStudio(song, core::ChainPlace::ofTrack(index), *sounds.front().second.rig);
            return;
        }
        // Dry presets can also change the recorded instrument without a
        // MIDI program change. Give them the same timing as the wet rigs.
        bool switchesBank = false;
        if (const auto& refs = song.track(index).instrument().gpSounds; refs && !changes.empty()) {
            for (const auto& a : *refs) {
                for (const auto& b : *refs) {
                    if (a.program == b.program && (a.patch != b.patch || a.name != b.name)) {
                        switchesBank = true;
                    }
                }
            }
        }
        if ((!any && !switchesBank) || !first) {
            return;
        }
        std::vector<core::Rig> rigs;
        for (std::size_t i = 0; i < sounds.size(); ++i) {
            core::Rig rig;
            if (sounds[i].second.rig) {
                rig = std::move(*sounds[i].second.rig);
            } else {
                // The plain sound: a rig that passes the sound on as it comes.
                rig.name = detail::rigNameOf(soundNamed(sounds[i].first));
            }
            rig.id = static_cast<core::RigId>(i + 1);
            rigs.push_back(std::move(rig));
        }
        // Rig i + 1 is the i-th sound read, the start's first.
        std::vector<core::RigChange> made;
        std::size_t inForce = *first;
        for (const auto& [place, rig] : changes) {
            if (!made.empty() && made.back().measure == place.measure &&
                made.back().offset == place.offset) {
                made.pop_back(); // of two at a place the last written counts
                inForce = made.empty() ? *first : static_cast<std::size_t>(made.back().rig - 1);
            }
            if (*rig == inForce) {
                continue;
            }
            made.push_back(
                {.measure = place.measure, .offset = place.offset, .rig = rigs[*rig].id});
            inForce = *rig;
        }
        song.setRigs(index, std::move(rigs));
        if (!made.empty()) {
            song.setRigChanges(index, std::move(made));
        }
    }

    /// A measure of the song and whole notes into it.
    struct Place {
        std::size_t measure = 0;
        Fraction offset;
    };

    /// Where an automation stands: its bar, and its position inside it as a
    /// share of the bar; the very end of a measure is the start of the next.
    /// Nothing outside the song.
    std::optional<Place> placeOf(pugi::xml_node automation, const Song& song) const {
        const int bar = intOf(automation.child("Bar"), 0);
        if (bar < 0 || static_cast<std::size_t>(bar) >= song.measureCount()) {
            return std::nullopt;
        }
        auto m = static_cast<std::size_t>(bar);
        const core::MeasureHeader& header = song.measureHeader(m);
        const double rawPosition = automation.child("Position").text().as_double(0.0);
        if (!std::isfinite(rawPosition)) {
            return std::nullopt;
        }
        const Fraction offset = offsetInBar(header, std::clamp(rawPosition, 0.0, 1.0));
        if (offset < header.timeSignature.measureLength()) {
            return Place{.measure = m, .offset = offset};
        }
        if (++m == song.measureCount()) {
            return std::nullopt;
        }
        return Place{.measure = m, .offset = Fraction()};
    }

    /// A track's sound changes (ADR-0208), added to `changes` as written: a
    /// Sound automation after the start names one of the track's sounds by
    /// "path;name;role", and the track plays that sound's MIDI program from
    /// there.
    void addSoundChanges(pugi::xml_node track, const Song& song,
                         std::vector<core::MixChange>& changes) {
        std::vector<std::pair<std::string, int>> sounds; // by "path;name;role"
        detail::KeyIndex soundIndex;
        for (const pugi::xml_node sound : track.child("Sounds").children("Sound")) {
            std::string key = std::format("{};{};{}", trimmed(textOf(sound.child("Path"))),
                                          trimmed(textOf(sound.child("Name"))),
                                          trimmed(textOf(sound.child("Role"))));
            const std::size_t existing = soundIndex.find(
                sounds.size(), [&] { return detail::hashText(key); },
                [&](std::size_t i) { return sounds[i].first == key; });
            if (existing == detail::KeyIndex::kNotFound) {
                sounds.emplace_back(std::move(key), core::clampMidi(intOf(
                                                        sound.child("MIDI").child("Program"), 0)));
                soundIndex.record(sounds.size(),
                                  [&](std::size_t i) { return detail::hashText(sounds[i].first); });
            }
        }
        for (const pugi::xml_node automation : track.child("Automations").children("Automation")) {
            if (trimmed(textOf(automation.child("Type"))) != "Sound" || atStart(automation)) {
                continue;
            }
            const std::string named = trimmed(textOf(automation.child("Value")));
            const std::size_t sound = soundIndex.find(
                sounds.size(), [&] { return detail::hashText(named); },
                [&](std::size_t i) { return sounds[i].first == named; });
            const std::optional<Place> place = placeOf(automation, song);
            if (sound == detail::KeyIndex::kNotFound || !place) {
                continue;
            }
            changes.push_back({.measure = place->measure,
                               .offset = place->offset,
                               .parameter = core::MixParameter::Program,
                               .value = static_cast<double>(sounds[sound].second),
                               .gradual = false});
        }
    }

    /// The beat unit of a tempo automation's second number.
    static Duration beatUnitFor(int code) {
        switch (code) {
        case 1:
            return Duration(NoteValue::Eighth);
        case 3:
            return Duration(NoteValue::Quarter, 1);
        case 4:
            return Duration(NoteValue::Half);
        case 5:
            return Duration(NoteValue::Half, 1);
        default:
            return Duration(NoteValue::Quarter);
        }
    }

    /// Every staff is read on its own, on several threads for large scores. The
    /// warnings are merged in the order a reading measure by measure gives them,
    /// and of several damaged bars the first in that order is reported, so the
    /// result never depends on the number of threads.
    void readStaves(Song& song, unsigned threads) {
        std::vector<std::vector<int>> barIds;
        barIds.reserve(masterBars_.size());
        std::vector<Warnings> parts(staves_.size() + 1); // the score's, then each staff's
        for (std::size_t m = 0; m < masterBars_.size(); ++m) {
            std::vector<int> ids;
            ids.reserve(staves_.size());
            if (!staves_.empty()) {
                forEachInt(textOf(masterBars_[m].child("Bars")), [&](int id) {
                    ids.push_back(id);
                    return ids.size() < staves_.size();
                });
            }
            barIds.push_back(std::move(ids));
            if (barIds.back().size() < staves_.size()) {
                parts[0].add({}, "bars missing from the score left empty", m);
            }
        }
        struct Damage {
            std::size_t measure = 0;
            std::optional<FormatError> error;
        };
        std::vector<Damage> damage(staves_.size());
        staffHasLyrics_.assign(layouts_.size(), 0);
        const auto readStaff = [&](std::size_t flat) {
            const StaffRef ref = staves_[flat];
            StaffReader reader(voices_, beats_, notes_, rhythms_, layouts_[ref.track], ref.staff,
                               song.track(ref.track).staff(ref.staff), budget_);
            std::size_t m = 0;
            const auto fail = [&](std::string message) {
                damage[flat] = Damage{.measure = m, .error = FormatError{std::move(message)}};
            };
            try {
                for (; m < barIds.size(); ++m) {
                    if (flat >= barIds[m].size()) {
                        continue;
                    }
                    const pugi::xml_node bar = bars_.find(barIds[m][flat]);
                    if (!bar) {
                        throw FormatError{
                            std::format("Guitar Pro: measure {} refers to missing bar {}", m + 1,
                                        barIds[m][flat])};
                    }
                    const core::MeasureHeader& header = song.measureHeader(m);
                    reader.readBar(bar, m, header.keySignature, header.timeSignature);
                }
                reader.finish();
            } catch (...) {
                fail(detail::caughtFormatError(kFormat).message);
            }
            parts[flat + 1] = reader.takeWarnings();
            if (ref.staff == 0 && reader.hasDispatchedLyrics()) {
                staffHasLyrics_[ref.track] = 1;
            }
        };
        constexpr std::size_t kParallelNotes = 20'000; // measured on the benchmark song
        detail::forEachIndex(
            0, staves_.size(),
            detail::threadsFor(threads, notes_.size(), kParallelNotes, staves_.size()), readStaff);
        const auto first = std::ranges::min_element(
            damage, {}, [](const Damage& d) { return d.error ? d.measure : SIZE_MAX; });
        if (first != damage.end() && first->error) {
            throw *first->error;
        }
        warnings_.appendByMeasure(parts);
    }

    struct StaffRef {
        std::size_t track = 0;
        std::size_t staff = 0;
    };

    pugi::xml_node root_;
    ById bars_;
    ById voices_;
    ById beats_;
    ById notes_;
    ById rhythms_;
    Warnings& warnings_;
    detail::SharedBudget budget_;
    std::vector<std::uint8_t> parts_; // per track, what the full score shows
    std::vector<pugi::xml_node> masterBars_;
    // The master bars' <Fermatas>, placed once the staves are read.
    std::vector<std::pair<std::size_t, pugi::xml_node>> fermatas_;
    std::vector<TrackLayout> layouts_;
    std::vector<StaffRef> staves_; // every staff of every track, in score order
    std::size_t staffOffset_ = 0;
    // Lines of lyrics Guitar Pro has not dispatched to beats yet.
    struct PendingVerse {
        std::size_t track = 0;
        std::size_t verse = 0;
        std::size_t first = 0;
        std::string text{};
    };
    std::vector<PendingVerse> verses_;
    std::vector<std::uint8_t> staffHasLyrics_;
};

// What the full score shows of each track, read from Guitar Pro's
// PartConfiguration: the number of score views, then for each view a byte
// (multi-measure rests), its number of tracks and a byte of flags per track
// (kTablaturePart and others); numbers are big-endian and the full score comes
// first. Empty when the bytes do not hold that.
std::vector<std::uint8_t> fullScoreParts(std::string_view bytes) {
    const auto number = [bytes](std::size_t at) -> std::optional<std::size_t> {
        if (bytes.size() < at + 4) {
            return std::nullopt;
        }
        std::size_t value = 0;
        for (std::size_t i = at; i < at + 4; ++i) {
            value = (value << 8U) | static_cast<std::size_t>(static_cast<unsigned char>(bytes[i]));
        }
        return value;
    };
    constexpr std::size_t kFlagsAt = 9;
    const auto views = number(0);
    const auto tracks = number(5);
    if (!views || *views == 0 || !tracks || bytes.size() - kFlagsAt < *tracks) {
        return {};
    }
    const std::string_view flags = bytes.substr(kFlagsAt, *tracks);
    return {flags.begin(), flags.end()};
}

// Reads the GPIF document `xml` with the PartConfiguration bytes beside it
// (empty when there are none). `xml` is a buffer the caller owns: it is
// parsed in place, so the document holds no copy of the text. The buffer
// changes and must outlive the import.
std::expected<ImportResult, FormatError> importScore(std::span<char> xml, std::string_view parts,
                                                     const GuitarProOptions& options,
                                                     const std::filesystem::path* path = nullptr,
                                                     detail::ZipReader* zip = nullptr);

bool startsWith(std::span<const std::uint8_t> bytes, std::string_view prefix, std::size_t at = 0) {
    if (bytes.size() < at + prefix.size()) {
        return false;
    }
    return std::equal(prefix.begin(), prefix.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at),
                      [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; });
}

} // namespace

std::expected<ImportResult, FormatError> importGpif(std::string_view xml,
                                                    const GuitarProOptions& options) {
    std::string text(xml);
    return detail::finishImport(
        kFormat, [&] { return importScore(std::span(text.data(), text.size()), {}, options); });
}

namespace {

std::string linkedRecordingPath(const std::filesystem::path& score, const GpRecordingInfo& info) {
    if (info.originalFilePath.empty()) {
        return {};
    }
    const auto original = files::pathFromUtf8(info.originalFilePath);
    std::error_code error;
    if (std::filesystem::is_regular_file(original, error)) {
        return files::utf8(std::filesystem::absolute(original));
    }
    const auto slash = info.originalFilePath.find_last_of("/\\");
    const auto name =
        std::string_view(info.originalFilePath).substr(slash == std::string::npos ? 0 : slash + 1);
    for (const auto candidate : {name, std::string_view(info.suggestedFilename)}) {
        if (candidate.empty() || candidate == "recording.audio") {
            continue;
        }
        const auto beside = score.parent_path() / files::pathFromUtf8(candidate);
        if (std::filesystem::is_regular_file(beside, error)) {
            return files::utf8(beside);
        }
    }
    return info.originalFilePath;
}

void attachRecording(core::Song& song, const std::filesystem::path& source,
                     const GpRecordingInfo& info) {
    const auto score = std::filesystem::absolute(source);
    core::RecordingAttachment recording{
        .path = info.embeddedArchivePath.empty() ? linkedRecordingPath(score, info)
                                                 : files::utf8(score),
        .volume = info.volume,
        .muted = info.muted,
    };
    if (recording.path.empty()) {
        return;
    }
    for (const auto& point : info.syncPoints) {
        if (point.position != 0.0 || point.measure > song.measureCount()) {
            continue;
        }
        const core::RecordingSyncAnchor anchor{.measure = point.measure,
                                               .recordingSeconds = point.recordingSeconds};
        if (!recording.syncPoints.empty() && recording.syncPoints.back().measure == point.measure) {
            recording.syncPoints.back() = anchor;
        } else {
            recording.syncPoints.push_back(anchor);
        }
    }
    std::size_t kept = 0;
    for (const auto point : recording.syncPoints) {
        if (kept == 0 || point.recordingSeconds > recording.syncPoints[kept - 1].recordingSeconds) {
            recording.syncPoints[kept++] = point;
        }
    }
    recording.syncPoints.resize(kept);
    if (recording.syncPoints.empty() && info.framePaddingSeconds > 0.0) {
        recording.syncPoints.push_back(
            {.measure = 0, .recordingSeconds = info.framePaddingSeconds});
    }
    song.setRecording(std::move(recording));
}

std::expected<ImportResult, FormatError> importScore(std::span<char> xml, std::string_view parts,
                                                     const GuitarProOptions& options,
                                                     const std::filesystem::path* path,
                                                     detail::ZipReader* zip) {
    pugi::xml_document document;
    // Each element's text kept in the element (see musicxml.cpp): about half
    // the nodes for a score whose elements nearly all hold one value.
    const pugi::xml_parse_result parsed = document.load_buffer_inplace(
        xml.data(), xml.size(), pugi::parse_default | pugi::parse_embed_pcdata);
    if (!parsed) {
        return std::unexpected(FormatError{std::format("Guitar Pro: damaged score: {} at byte {}",
                                                       parsed.description(), parsed.offset)});
    }
    const pugi::xml_node root = document.child("GPIF");
    if (!root) {
        return std::unexpected(FormatError{"Guitar Pro: the score has no <GPIF> element"});
    }
    Warnings warnings;
    ImportResult result;
    result.song = GpifReader(root, fullScoreParts(parts), warnings).read(options.threads);
    result.warnings = warnings.lines();
    if (path && zip &&
        (root.child("BackingTrack") || root.child("MasterTrack").child("BackingTrack") ||
         root.child("Assets"))) {
        const auto recording = detail::readGpRecordingMetadata(root, *zip);
        if (recording && *recording && (*recording)->enabled) {
            attachRecording(result.song, *path, **recording);
        }
    }
    return result;
}

// The PartConfiguration file of an archive or container, or nothing: it only
// says how tracks are shown, so a damaged one is ignored.
template <typename Read>
std::string partsOf(Read read) {
    try {
        return read().value_or(std::string());
    } catch (const FormatError&) {
        return {};
    }
}

} // namespace

namespace {

// A Guitar Pro file of any version, by what its bytes start with.
std::expected<ImportResult, FormatError>
readAnyVersion(std::span<const std::uint8_t> bytes, const GuitarProOptions& options,
               const std::filesystem::path* path = nullptr) {
    const detail::ImportBudget& budget = detail::kDefaultImportBudget;
    if (detail::looksLikeZip(bytes)) {
        detail::ZipReader zip(bytes, budget.maxArchiveBytes);
        if (!zip.ok()) {
            return std::unexpected(FormatError{"Guitar Pro: damaged zip archive"});
        }
        std::optional<std::string> score = zip.entry("Content/score.gpif", budget.maxEntryBytes);
        if (!score) {
            return std::unexpected(
                FormatError{"Guitar Pro: no Content/score.gpif in the archive (not a Guitar Pro 7 "
                            "or 8 file)"});
        }
        const std::string parts = partsOf([&zip] {
            return zip.entry("Content/PartConfiguration",
                             detail::kDefaultImportBudget.maxEntryBytes);
        });
        return importScore(std::span(score->data(), score->size()), parts, options, path, &zip);
    }
    if (startsWith(bytes, "BCFZ") || startsWith(bytes, "BCFS")) {
        // Unpacked once for both files: unpacking is most of what opening a
        // compressed container costs.
        detail::GpxContainer container(bytes, budget);
        std::optional<std::string> score = container.entry("score.gpif", budget.maxEntryBytes);
        if (!score) {
            return std::unexpected(FormatError{
                "Guitar Pro: no score.gpif in the container (not a Guitar Pro 6 file)"});
        }
        const std::string parts = partsOf([&container] {
            return container.entry("PartConfiguration", detail::kDefaultImportBudget.maxEntryBytes);
        });
        return importScore(std::span(score->data(), score->size()), parts, options);
    }
    if (startsWith(bytes, "FICHIER GUITAR PRO", 1) || startsWith(bytes, "FICHIER GUITARE PRO", 1)) {
        return detail::readGuitarProBinary(bytes, budget);
    }
    return std::unexpected(FormatError{"Guitar Pro: not a Guitar Pro file"});
}

} // namespace

std::expected<ImportResult, FormatError> importGuitarPro(std::span<const std::uint8_t> bytes,
                                                         const GuitarProOptions& options) {
    return detail::finishImport(kFormat, [&] { return readAnyVersion(bytes, options); });
}

std::expected<ImportResult, FormatError> importGuitarProFile(const std::filesystem::path& path,
                                                             const GuitarProOptions& options) {
    return detail::readFile(path, detail::kDefaultImportBudget.maxFileBytes)
        .and_then([&options, &path](const std::vector<std::uint8_t>& bytes) {
            return detail::finishImport(kFormat,
                                        [&] { return readAnyVersion(bytes, options, &path); });
        });
}

} // namespace ghostnote::io

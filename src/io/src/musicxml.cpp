// SPDX-License-Identifier: AGPL-3.0-or-later
// MusicXML import (ADR-0007), written from the MusicXML 4.0 specification.
#include <ghostnote/core/duration_split.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/musicxml.hpp>

#include "archive.hpp"
#include "chord_pool.hpp"
#include "import_budget.hpp"
#include "import_finish.hpp"
#include "mix_settling.hpp"
#include "musicxml_parts.hpp"
#include "musicxml_shared.hpp"
#include "parallel.hpp"
#include "pedal_marks.hpp"
#include "tempo_settling.hpp"
#include "warnings.hpp"
#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace ghostnote::io {

namespace {

using namespace core;
using namespace std::string_view_literals;
using detail::kTypeNames;
using detail::transposedFifths;
using detail::Warnings;

// ---- Small helpers ------------------------------------------------------------

// A score is parsed with each element's text kept in the element instead of a
// node of its own (pugixml's parse_embed_pcdata): nearly every element of a
// note holds one value, so the document needs about half the nodes. Texts are
// read through child_value() and text(), which find them either way.
constexpr unsigned kParseOptions = pugi::parse_default | pugi::parse_embed_pcdata;

// What an error of this reader is named after (import_finish.hpp).
constexpr std::string_view kFormat = "MusicXML";

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

/// The element's text, trimmed; a view into the document.
std::string_view textView(pugi::xml_node node) {
    return trim(node.child_value());
}

std::string textOf(pugi::xml_node node) {
    return std::string(textView(node));
}

// Numbers are clamped where they are read, so a damaged file cannot overflow
// the arithmetic that follows.

int intIn(pugi::xml_node node, int fallback, int low, int high) {
    return std::clamp(node.text().as_int(fallback), low, high);
}

double numberIn(pugi::xml_node node, double low, double high) {
    const double value = node.text().as_double(0.0);
    return std::isfinite(value) ? std::clamp(value, low, high) : std::clamp(0.0, low, high);
}

/// A decimal from `low` to `high`, or nullopt if the text is not one.
std::optional<double> decimalIn(pugi::xml_node node, double low, double high) {
    const char* text = node.text().get();
    char* end = nullptr;
    const double value = std::strtod(text, &end);
    if (end == text) {
        return std::nullopt;
    }
    while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r') {
        ++end;
    }
    if (*end != '\0' || !(value >= low && value <= high)) {
        return std::nullopt;
    }
    return value;
}

int roundedIn(pugi::xml_node node, int low, int high) {
    return static_cast<int>(std::lround(numberIn(node, low, high)));
}

std::optional<double> parseFiniteDouble(const char* text) {
    if (text == nullptr || *text == '\0') {
        return std::nullopt;
    }
    char* end = nullptr;
    const double value = std::strtod(text, &end);
    if (end == text) {
        return std::nullopt;
    }
    while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r') {
        ++end;
    }
    if (*end != '\0' || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

/// Per-note <note dynamics="..."> percentage of forte (MIDI 90 -> 100%).
std::optional<std::int8_t> noteDynamicsVelocity(const char* text) {
    const std::optional<double> pct = parseFiniteDouble(text);
    if (!pct || *pct <= 0.0) {
        return std::nullopt;
    }
    const double clamped = std::clamp(*pct, 0.0, 200.0) * 90.0 / 100.0;
    return static_cast<std::int8_t>(core::clampVelocity(static_cast<int>(std::lround(clamped))));
}

/// Per-note <note attack="..."> / <note release="..."> delta in score divisions.
std::optional<double> noteTimingDivisions(const char* text) {
    return parseFiniteDouble(text);
}

std::int64_t ticksOf(const Fraction& wholes) noexcept {
    const double ticks =
        (static_cast<double>(wholes.numerator()) * core::NoteTiming::kTicksPerWhole) /
        static_cast<double>(wholes.denominator());
    constexpr double kMaxTicks = 1e9;
    if (!std::isfinite(ticks)) {
        return ticks < 0.0 ? -static_cast<std::int64_t>(kMaxTicks)
                           : static_cast<std::int64_t>(kMaxTicks);
    }
    return static_cast<std::int64_t>(std::llround(std::clamp(ticks, -kMaxTicks, kMaxTicks)));
}

std::int64_t musicXmlTimingDeltaTicks(double divisionsValue, std::int64_t divisions) noexcept {
    const double safeDivisions = static_cast<double>(std::max<std::int64_t>(1, divisions));
    const double scaled =
        (std::abs(divisionsValue) <= 1e12)
            ? (divisionsValue * static_cast<double>(core::NoteTiming::kTicksPerQuarter)) /
                  safeDivisions
            : divisionsValue *
                  (static_cast<double>(core::NoteTiming::kTicksPerQuarter) / safeDivisions);
    constexpr double kMaxDeltaTicks = 1e9;
    if (!std::isfinite(scaled)) {
        return divisionsValue < 0.0 ? -static_cast<std::int64_t>(kMaxDeltaTicks)
                                    : static_cast<std::int64_t>(kMaxDeltaTicks);
    }
    return static_cast<std::int64_t>(
        std::llround(std::clamp(scaled, -kMaxDeltaTicks, kMaxDeltaTicks)));
}

std::uint16_t playedLengthTicks(std::int64_t writtenTicks, std::int64_t startOffset,
                                std::int64_t releaseTicks) noexcept {
    const std::int64_t playedTicks = writtenTicks + releaseTicks - startOffset;
    if (playedTicks == writtenTicks) {
        return 0;
    }
    return static_cast<std::uint16_t>(
        std::clamp<std::int64_t>(playedTicks, 1, core::NoteTiming::kMaxLength));
}

bool isType(pugi::xml_node node, std::string_view type) {
    return node.attribute("type").value() == type;
}

std::optional<Step> stepOf(std::string_view text) {
    if (text.size() != 1) {
        return std::nullopt;
    }
    switch (text[0]) {
    case 'C':
        return Step::C;
    case 'D':
        return Step::D;
    case 'E':
        return Step::E;
    case 'F':
        return Step::F;
    case 'G':
        return Step::G;
    case 'A':
        return Step::A;
    case 'B':
        return Step::B;
    default:
        return std::nullopt;
    }
}

int midiOf(Step step, int alter, int octave) {
    return detail::midiOf(static_cast<int>(step), alter, octave);
}

std::optional<NoteValue> noteValueOf(std::string_view type) {
    const auto found = std::ranges::find(kTypeNames, type);
    if (found == kTypeNames.end()) {
        return std::nullopt;
    }
    return static_cast<NoteValue>(std::distance(kTypeNames.begin(), found));
}

/// `length` as core spells it without tuplets (a note or rest outside a tuplet
/// has none). Empty when `length` is not above zero, is off the 1/128 grid or
/// is longer than 64 double wholes, which no score holds in one note.
std::vector<Duration> plainParts(const Fraction& length) {
    constexpr int kMaxWholes = 128;
    if (length > Fraction(kMaxWholes)) {
        return {};
    }
    return core::splitIntoPlainDurations(length);
}

/// Rests that fill `gap`: plain values, or rests of the next note's tuplet
/// when the gap is inside a tuplet.
std::optional<std::vector<Duration>> restsFor(const Fraction& gap,
                                              const std::optional<Duration>& next) {
    if (auto plain = plainParts(gap); !plain.empty()) {
        return plain;
    }
    if (next && !next->tuplet().isNone()) {
        const Duration unit(next->value(), 0, next->tuplet());
        const Fraction count = gap / unit.length();
        if (count.denominator() == 1 && count.numerator() > 0 && count.numerator() <= 64) {
            return std::vector<Duration>(static_cast<std::size_t>(count.numerator()), unit);
        }
    }
    return std::nullopt;
}

/// The fermata a <fermata> writes by its shape (ADR-0085): angled ones are
/// short, square ones long, the others (an empty one too) normal.
Fermata fermataOf(pugi::xml_node fermata) {
    const std::string_view shape = fermata.child_value();
    if (shape == "angled" || shape == "double-angled") {
        return Fermata::Short;
    }
    if (shape == "square" || shape == "double-square") {
        return Fermata::Long;
    }
    return Fermata::Normal;
}

/// Number at the start of text such as "100" or "c. 92".
std::optional<double> leadingNumber(std::string_view text) {
    const auto digit = text.find_first_of("0123456789");
    if (digit == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string number(text.substr(digit));
    const double value = std::strtod(number.c_str(), nullptr);
    if (!std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

/// The note sounded at `midi`, keeping the source spelling when only the
/// octave differs.
Pitch respell(const Pitch& source, int midi, const KeySignature& key) {
    const int difference = midi - source.midiNumber();
    if (difference % core::kSemitonesPerOctave == 0) {
        try {
            return Pitch(source.step(), source.alter(),
                         source.octave() + difference / core::kSemitonesPerOctave);
        } catch (const std::invalid_argument&) {
        }
    }
    return key.spell(midi);
}

void mergeEffects(NoteEffects& into, const NoteEffects& from) {
    if (into.bend.isEmpty()) {
        into.bend = from.bend;
    }
    if (into.harmonic.kind == HarmonicKind::None) {
        into.harmonic = from.harmonic;
    }
    into.tiedFromPrevious = into.tiedFromPrevious || from.tiedFromPrevious;
    into.legatoFromPrevious = into.legatoFromPrevious || from.legatoFromPrevious;
    if (into.slideIn == SlideIn::None) {
        into.slideIn = from.slideIn;
    }
    if (into.slideOut == SlideOut::None) {
        into.slideOut = from.slideOut;
    }
    if (into.vibrato == Vibrato::None) {
        into.vibrato = from.vibrato;
    }
    into.palmMute = into.palmMute || from.palmMute;
    into.deadNote = into.deadNote || from.deadNote;
    into.ghost = into.ghost || from.ghost;
    into.letRing = into.letRing || from.letRing;
    into.staccato = into.staccato || from.staccato;
    into.staccatissimo = into.staccatissimo || from.staccatissimo;
    into.tenuto = into.tenuto || from.tenuto;
    if (into.accent == Accent::None) {
        into.accent = from.accent;
    }
    if (into.trill == Trill{}) {
        into.trill = from.trill;
    }
    if (into.ornament == Ornament::None) {
        into.ornament = from.ornament;
    }
    if (into.fingering == Finger::None) {
        into.fingering = from.fingering;
    }
    if (into.pluck == Finger::None) {
        into.pluck = from.pluck;
    }
    if (into.sticking == Sticking::None) {
        into.sticking = from.sticking;
    }
    if (!into.velocity.isCustom() && from.velocity.isCustom()) {
        into.velocity = from.velocity;
    }
    if (!into.timing.isCustom() && from.timing.isCustom()) {
        into.timing = from.timing;
    }
}

// ---- Part list and part layout ------------------------------------------------

struct PartInfo {
    std::string id{};
    std::string name{};
    std::string shortName{};          // its <part-abbreviation>
    std::string instrumentName{};     // the first <score-instrument>; drum names on percussion
    std::optional<int> midiProgram{}; // 0-based
    std::vector<std::pair<std::string, int>> drumKeys{}; // instrument id -> GM key
    TrackMix mix{};
};

// The mix of a <midi-instrument> (ADR-0020): the volume is a percentage, the
// pan in degrees from -90 (hard left) to 90 (hard right); beyond is behind the
// listener, as far to the side as its mirror in front. Nullopt when the
// instrument has none, or one that is not a number in range.

std::optional<double> midiVolume(pugi::xml_node midi) {
    const auto volume = decimalIn(midi.child("volume"), 0.0, 100.0);
    return volume ? std::optional(*volume / 100.0) : std::nullopt;
}

std::optional<double> midiPan(pugi::xml_node midi) {
    auto pan = decimalIn(midi.child("pan"), -180.0, 180.0);
    if (!pan) {
        return std::nullopt;
    }
    if (*pan > 90.0) {
        *pan = 180.0 - *pan;
    } else if (*pan < -90.0) {
        *pan = -180.0 - *pan;
    }
    return *pan / 90.0;
}

std::vector<PartInfo> readPartList(pugi::xml_node score) {
    std::vector<PartInfo> parts;
    for (pugi::xml_node part : score.child("part-list").children("score-part")) {
        PartInfo info;
        info.id = part.attribute("id").value();
        info.name = textOf(part.child("part-name"));
        info.shortName = textOf(part.child("part-abbreviation"));
        if (info.name.empty()) {
            info.name = std::exchange(info.shortName, {});
        }
        info.instrumentName = textOf(part.child("score-instrument").child("instrument-name"));
        bool volumeSet = false;
        bool panSet = false;
        for (pugi::xml_node midi : part.children("midi-instrument")) {
            const int program = midi.child("midi-program").text().as_int(0);
            if (!info.midiProgram && program >= 1 && program <= 128) {
                info.midiProgram = program - 1;
            }
            if (const auto volume = midiVolume(midi); !volumeSet && volume) {
                info.mix.volume = *volume;
                volumeSet = true;
            }
            if (const auto pan = midiPan(midi); !panSet && pan) {
                info.mix.pan = *pan;
                panSet = true;
            }
            const int key = midi.child("midi-unpitched").text().as_int(0);
            if (key >= 1 && key <= 128) {
                info.drumKeys.emplace_back(midi.attribute("id").value(), key - 1);
            }
        }
        parts.push_back(std::move(info));
    }
    return parts;
}

struct ClefInfo {
    std::string sign = "G";
    int line = 2;
    int octaveChange = 0;
    friend bool operator==(const ClefInfo&, const ClefInfo&) = default;
};

ClefInfo readClef(pugi::xml_node clef) {
    ClefInfo info;
    info.sign = textOf(clef.child("sign"));
    info.line = clef.child("line").text().as_int(info.sign == "F" ? 4 : 2);
    info.octaveChange = intIn(clef.child("clef-octave-change"), 0, -2, 2);
    return info;
}

struct Transposition {
    int chromatic = 0;
    int diatonic = 0;
    int octaveChange = 0;
    [[nodiscard]] int semitones() const noexcept {
        return chromatic + core::kSemitonesPerOctave * octaveChange;
    }
    [[nodiscard]] int steps() const noexcept { return diatonic + 7 * octaveChange; }
    friend bool operator==(const Transposition&, const Transposition&) = default;
};

Transposition readTranspose(pugi::xml_node transpose) {
    Transposition result;
    result.chromatic = intIn(transpose.child("chromatic"), 0, -24, 24);
    result.octaveChange = intIn(transpose.child("octave-change"), 0, -4, 4);
    const pugi::xml_node diatonic = transpose.child("diatonic");
    // Without <diatonic>, the nearest number of steps keeps the spelling sane.
    result.diatonic = diatonic ? intIn(diatonic, 0, -14, 14)
                               : static_cast<int>(std::lround(result.chromatic * 7.0 / 12.0));
    return result;
}

struct StaffDetails {
    std::optional<Tuning> tuning{};
    int capo = 0;
};

/// MusicXML numbers tuning lines from the bottom of the TAB staff (the lowest
/// string); the model numbers strings from the top.
std::optional<StaffDetails> readStaffDetails(pugi::xml_node details) {
    StaffDetails result;
    result.capo = details.child("capo").text().as_int(0);
    std::vector<std::pair<int, Pitch>> lines;
    for (pugi::xml_node tuning : details.children("staff-tuning")) {
        const auto step = stepOf(textOf(tuning.child("tuning-step")));
        if (!step) {
            continue;
        }
        const int alter = roundedIn(tuning.child("tuning-alter"), -2, 2);
        const int octave = intIn(tuning.child("tuning-octave"), 4, -1, 9);
        try {
            lines.emplace_back(tuning.attribute("line").as_int(0), Pitch(*step, alter, octave));
        } catch (const std::invalid_argument&) {
        }
    }
    std::ranges::sort(lines, std::less<>{}, &std::pair<int, Pitch>::first);
    const bool complete = !lines.empty() && std::cmp_less_equal(lines.size(), Tuning::kMaxStrings);
    bool numbered = complete;
    for (std::size_t i = 0; numbered && i < lines.size(); ++i) {
        numbered = lines[i].first == static_cast<int>(i) + 1;
    }
    if (numbered) {
        std::vector<Pitch> strings;
        for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
            strings.push_back(it->second);
        }
        result.tuning = Tuning(std::span<const Pitch>(strings));
    }
    if (!result.tuning && result.capo == 0) {
        return std::nullopt;
    }
    return result;
}

/// Where a MusicXML staff (1-based number) goes in the track.
struct StaffMap {
    std::size_t staff = 0; // index of the model staff
    bool tab = false;      // a TAB staff merged into that staff
};

struct PartLayout {
    std::vector<StaffMap> map{}; // index = MusicXML staff number - 1
    std::vector<Staff> staves{};
    Instrument instrument{};
    Transposition transposition{};
    int clefOctave = 0; // of its first clef: in the written offset, so for every clef
};

Clef clefFor(const ClefInfo& clef, const std::optional<Tuning>& tuning) {
    if (clef.sign == "G") {
        return clef.octaveChange == -1 ? Clef::Treble8vb : Clef::Treble;
    }
    if (clef.sign == "F") {
        return clef.octaveChange == -1 ? Clef::Bass8vb : Clef::Bass;
    }
    if (clef.sign == "C") {
        return clef.line == 4 ? Clef::Tenor : Clef::Alto;
    }
    if (clef.sign == "percussion") {
        return Clef::Percussion;
    }
    if (clef.sign == "TAB" && tuning) {
        return core::frettedClef(*tuning);
    }
    return clef.sign == "TAB" ? Clef::Treble8vb : Clef::Treble;
}

/// The clef a change to `clef` gives a staff whose own clef is `own`
/// (ADR-0087), and whether the change's octave differs from `octave`, the
/// part's: an octave clef's octave is in the instrument's written offset, the
/// same for the whole part, so a change keeps it. Nullopt for a change
/// Ghostnote does not draw: to or from percussion or tablature.
struct ClefChange {
    std::optional<Clef> clef;
    bool octaveDropped = false;
};

ClefChange clefChange(const ClefInfo& clef, Clef own, int octave) {
    if (own == Clef::Percussion) {
        return {};
    }
    if (clef.sign == "G" || clef.sign == "F") {
        const bool treble = clef.sign == "G";
        return {.clef = core::writtenClef(own, treble ? Clef::Treble : Clef::Bass),
                .octaveDropped = clef.octaveChange != octave};
    }
    if (clef.sign == "C") {
        return {.clef = clef.line == 4 ? Clef::Tenor : Clef::Alto,
                .octaveDropped = clef.octaveChange != octave};
    }
    return {};
}

/// Reads the staff structure of a part before its notes: how many staves, which
/// are tablature, tunings, transposition and the kind of instrument.
PartLayout layoutPart(pugi::xml_node part, const PartInfo& info, Warnings& warnings,
                      const detail::SharedBudget& budget) {
    int staffCount = 1;
    std::vector<std::optional<ClefInfo>> clefs;
    std::vector<std::optional<StaffDetails>> details;
    std::optional<Transposition> transposition;
    bool unpitched = false;
    const auto slot = [](auto& list, int number) -> auto& {
        if (std::cmp_less(list.size(), number)) {
            list.resize(static_cast<std::size_t>(number));
        }
        return list[static_cast<std::size_t>(number - 1)];
    };
    // Only a transposition written before the first note is the part's own: a
    // later one is a change, read where it stands (ADR-0278).
    bool opening = true;
    for (pugi::xml_node measure : part.children("measure")) {
        for (pugi::xml_node child : measure.children()) {
            const std::string_view name = child.name();
            if (name == "note") {
                // Asked only until answered: this runs on every note of the file.
                const bool drum = (opening || !unpitched) && child.child("unpitched");
                unpitched = unpitched || drum;
                if (opening && (drum || child.child("pitch")) && !child.child("cue")) {
                    opening = false;
                }
                continue;
            }
            if (name != "attributes") {
                continue;
            }
            const pugi::xml_node attributes = child;
            const int declaredStaves = attributes.child("staves").text().as_int(1);
            if (declaredStaves > 0) {
                budget.checkStavesPerTrack(static_cast<std::size_t>(declaredStaves));
            }
            staffCount = std::max(staffCount, declaredStaves);
            for (pugi::xml_node clef : attributes.children("clef")) {
                const int number = clef.attribute("number").as_int(1);
                if (number >= 1 && number <= 16) {
                    staffCount = std::max(staffCount, number);
                    auto& first = slot(clefs, number);
                    if (!first) {
                        first = readClef(clef);
                    }
                }
            }
            for (pugi::xml_node staffDetails : attributes.children("staff-details")) {
                const int number = staffDetails.attribute("number").as_int(1);
                if (number >= 1 && number <= 16) {
                    auto& first = slot(details, number);
                    if (!first) {
                        first = readStaffDetails(staffDetails);
                    }
                }
            }
            if (const pugi::xml_node transpose = attributes.child("transpose");
                transpose && opening && !transposition) {
                transposition = readTranspose(transpose);
            }
        }
    }
    staffCount = std::clamp(staffCount, 1, 16);
    budget.checkStavesPerTrack(static_cast<std::size_t>(staffCount));
    clefs.resize(static_cast<std::size_t>(staffCount));
    details.resize(static_cast<std::size_t>(staffCount));

    std::vector<int> standard;
    std::vector<int> tabs;
    bool percussion = unpitched;
    for (int number = 1; number <= staffCount; ++number) {
        const auto& clef = clefs[static_cast<std::size_t>(number - 1)];
        (clef && clef->sign == "TAB" ? tabs : standard).push_back(number);
        percussion = percussion || (clef && clef->sign == "percussion");
    }
    const bool tabOnly = standard.empty();
    const std::vector<int>& modelStaves = tabOnly ? tabs : standard;

    PartLayout layout;
    layout.transposition = transposition.value_or(Transposition{});
    layout.map.resize(static_cast<std::size_t>(staffCount));
    bool fretted = false;
    for (std::size_t index = 0; index < modelStaves.size(); ++index) {
        const auto number = static_cast<std::size_t>(modelStaves[index]);
        layout.map[number - 1] = StaffMap{.staff = index, .tab = false};
        // A merged TAB staff carries the tuning of the first standard staff.
        std::optional<StaffDetails> setup = details[number - 1];
        if (!tabOnly && index == 0 && !tabs.empty()) {
            if (const auto& tab = details[static_cast<std::size_t>(tabs.front() - 1)]; tab) {
                setup = tab;
            }
        }
        std::optional<Tuning> tuning;
        int capo = 0;
        if (setup && !percussion) {
            tuning = setup->tuning;
            capo = setup->capo;
            if (capo < 0 || capo > Tuning::kMaxFret) {
                warnings.add(info.name, "capo off the neck dropped", 0);
                capo = 0;
            }
            if (!tuning && capo != 0) {
                warnings.add(info.name, "capo without a tuning dropped", 0);
                capo = 0;
            }
        }
        fretted = fretted || tuning.has_value();
        ClefInfo clef = clefs[number - 1].value_or(
            percussion ? ClefInfo{.sign = "percussion", .line = 3, .octaveChange = 0} : ClefInfo{});
        if (clef.sign == "G" || clef.sign == "F" || clef.sign == "C") {
            if (index == 0) {
                layout.clefOctave = clef.octaveChange;
            } else if (clef.octaveChange != layout.clefOctave) {
                warnings.add(info.name, "clef octave changes dropped", 0);
                clef.octaveChange = layout.clefOctave;
            }
        }
        layout.staves.emplace_back(clefFor(clef, tuning), tuning, capo);
    }
    if (!tabOnly) {
        for (const int number : tabs) {
            layout.map[static_cast<std::size_t>(number - 1)] = StaffMap{.staff = 0, .tab = true};
        }
    }

    // The written offset makes notes sit where the source shows them, like the
    // presets: an octave clef (treble 8vb for guitar) means written +12.
    if (tabOnly && !transposition) {
        layout.clefOctave = -1; // tablature alone, as a guitar's
    }
    int writtenOffset =
        -layout.transposition.semitones() - core::kSemitonesPerOctave * layout.clefOctave;
    if (percussion) {
        writtenOffset = 0;
    }
    // A pitched part's <score-instrument> names its instrument; a drum part's
    // name its drums.
    const bool named = !percussion && !info.instrumentName.empty();
    layout.instrument = Instrument{
        .name = named ? info.instrumentName : info.name,
        .kind = detail::kindOfPart(percussion, fretted, layout.staves.size(), info.midiProgram),
        .midiProgram = percussion ? 0 : info.midiProgram.value_or(0),
        .writtenOffset = writtenOffset};
    return layout;
}

// ---- Measures -------------------------------------------------------------------

/// One <note> on its way into a voice. Onsets are from the start of the measure,
/// in whole notes.
/// A slur's start or stop on a note, by its number (ADR-0086).
struct SlurMark {
    int number = 1;
    bool start = false;
    bool grace = false; // on a grace note of the beat
};

struct Event {
    Fraction onset{};
    Fraction length{};    // from <duration>: what moves the cursor
    Fraction tolerance{}; // one division: rounding allowed between the two
    std::optional<Duration> written{};
    std::size_t staff = 0;
    bool tab = false;
    bool chord = false;
    bool measureRest = false;
    std::string voice{};
    std::optional<Note> note{}; // nullopt: a rest
    BeatEffects beatEffects{};
    std::vector<Grace> graces{};    // lead into the beat (ADR-0079)
    std::vector<Syllable> lyrics{}; // verse n + 1 at index n, ending with one sung (ADR-0084)
    std::vector<SlurMark> slurs{};  // its grace notes' first
};

/// Grace notes read before the note they lead into (ADR-0079).
struct PendingGrace {
    std::size_t staff = 0;
    bool tab = false;
    std::string voice{};
    Grace grace{};
    std::vector<SlurMark> slurs{};
};

/// A beat a slur starts or stops on (ADR-0086).
/// A run of measure repeats (ADR-0102): each repeats the `size` measures
/// before it, from measure `first` on.
struct RepeatRun {
    int size = 1;
    std::size_t first = 0;
};

struct SlurEnd {
    std::size_t measure = 0;
    std::size_t staff = 0;
    std::size_t voice = 0;
    std::size_t beat = 0;
    bool grace = false;
};

struct DynamicMark {
    Fraction onset{};
    std::optional<std::size_t> staff{}; // nullopt: every staff
    std::optional<Dynamic> dynamic{};
    core::Stress stress = core::Stress::None; // of the beat there alone (ADR-0478)
};

/// A volume, pan or program a <sound> sets, and where (ADR-0191, ADR-0208).
struct MixMark {
    Fraction onset{};
    MixParameter parameter = MixParameter::Volume;
    double value = 0.0;
};

/// A chord symbol and where it goes (ADR-0080).
struct ChordMark {
    Fraction onset{};
    std::optional<std::size_t> staff{}; // nullopt: the first staff
    ChordSymbol symbol{};
};

/// A direction's words and where they go (ADR-0081).
struct TextMark {
    Fraction onset{};
    std::optional<std::size_t> staff{}; // nullopt: the first staff
    std::string text{};
    core::Pizzicato pizzicato = core::Pizzicato::None; // "pizz." or "arco", no text (ADR-0478)
};

/// A clef change read in a measure, where its <attributes> stood (ADR-0087).
struct ClefMark {
    std::size_t staff = 0;
    Fraction onset{};
    Clef clef = Clef::Treble;
};

/// A tuning change read in a measure, where its <staff-details> stood
/// (ADR-0201).
struct TuningMark {
    std::size_t staff = 0;
    Fraction onset{};
    Tuning tuning = Tuning::standardGuitar();
};

/// The beat of `measure` that starts at `onset`, the voices looked at in
/// order; none when every voice is between beats there.
Beat* beatStartingAt(Measure& measure, const Fraction& onset) {
    for (Voice& voice : measure.voices) {
        Fraction at;
        for (Beat& beat : voice.beats) {
            if (at == onset) {
                return &beat;
            }
            at += beat.duration.length();
        }
    }
    return nullptr;
}

/// Sharps or flats for an alteration in semitones.
std::string alterText(double alter) {
    if (!std::isfinite(alter)) {
        return {};
    }
    const long semitones = std::lround(std::clamp(alter, -2.0, 2.0));
    return std::string(static_cast<std::size_t>(std::abs(semitones)), semitones > 0 ? '#' : 'b');
}

/// A pitch of a <root> or <bass> as a chord name spells it, or the text the
/// file gives to print instead.
std::string chordStep(pugi::xml_node step, pugi::xml_node alter) {
    if (const pugi::xml_attribute text = step.attribute("text")) {
        return text.value();
    }
    return textOf(step) + alterText(alter.text().as_double(0.0));
}

/// The name of a <harmony> as a chord symbol writes it: root, kind, degrees
/// and bass, with the texts the file gives to print. None for a chord written
/// as a Roman numeral or a function.
std::optional<std::string> harmonyName(pugi::xml_node harmony) {
    const pugi::xml_node kind = harmony.child("kind");
    const std::string_view kindValue = textView(kind);
    const pugi::xml_attribute kindText = kind.attribute("text");
    if (kindValue == "none") {
        return kindText ? std::string(kindText.value()) : std::string("N.C.");
    }
    const pugi::xml_node root = harmony.child("root");
    if (!root) {
        return std::nullopt;
    }
    std::string name = chordStep(root.child("root-step"), root.child("root-alter"));
    if (kindText) {
        name += kindText.value();
    } else if (const auto known =
                   std::ranges::find(detail::kChordKinds, kindValue, &detail::ChordKind::kind);
               known != detail::kChordKinds.end()) {
        name += known->suffix;
    }
    for (const pugi::xml_node degree : harmony.children("degree")) {
        if (std::string_view(degree.attribute("print-object").value()) == "no") {
            continue;
        }
        const pugi::xml_node type = degree.child("degree-type");
        const std::string_view change = textView(type);
        if (const pugi::xml_attribute text = type.attribute("text")) {
            name += text.value();
        } else if (change == "add") {
            name += "add";
        } else if (change == "subtract") {
            name += "no";
        }
        name += alterText(degree.child("degree-alter").text().as_double(0.0));
        name += textView(degree.child("degree-value"));
    }
    if (const pugi::xml_node bass = harmony.child("bass")) {
        name += '/';
        name += chordStep(bass.child("bass-step"), bass.child("bass-alter"));
    }
    return name;
}

/// A <frame>'s diagram: string 1 is the highest, and strings without a
/// <frame-note> are not played. It has the staff's `strings`, or on a staff
/// without a tuning (0) as many as the frame has.
std::optional<ChordDiagram> frameDiagram(pugi::xml_node frame, int strings) {
    if (!frame) {
        return std::nullopt;
    }
    const int count =
        strings > 0 ? strings : intIn(frame.child("frame-strings"), 6, 1, Tuning::kMaxStrings);
    ChordDiagram diagram{
        .firstFret =
            static_cast<std::uint8_t>(intIn(frame.child("first-fret"), 1, 1, Tuning::kMaxFret)),
        .frets = std::vector<std::int8_t>(static_cast<std::size_t>(count), ChordDiagram::kMuted)};
    bool played = false;
    for (const pugi::xml_node note : frame.children("frame-note")) {
        const int string = note.child("string").text().as_int(0);
        const int fret = note.child("fret").text().as_int(-1);
        if (string >= 1 && string <= count && fret >= 0 && fret <= Tuning::kMaxFret) {
            diagram.frets[static_cast<std::size_t>(string - 1)] = static_cast<std::int8_t>(fret);
            played = true;
        }
    }
    return played ? std::optional(std::move(diagram)) : std::nullopt;
}

/// Where a wedge (ADR-0078), an octave line (ADR-0089) or the sustain pedal
/// (ADR-0092) starts, changes or stops (None).
struct SpanMark {
    Fraction onset{};
    std::optional<std::size_t> staff{}; // nullopt: every staff
    std::variant<Hairpin, Ottava, Pedal> value{};
};

/// The sustain pedal of a staff at the end of a measure.
struct PedalState {
    bool down = false;   // as the marks say
    bool goesOn = false; // and it went down before the barline
    bool held = false;   // the beats before the barline hold it
};

struct Bend {
    int cents = 0;
    bool preBend = false;
    bool release = false;
};

BendCurve bendCurveOf(const std::vector<Bend>& bends) {
    const Bend& first = bends.front();
    const bool released = std::ranges::any_of(bends.begin() + 1, bends.end(),
                                              [](const Bend& bend) { return bend.release; });
    const int cents = std::min(std::abs(first.cents), BendCurve::kMaxCents);
    if (cents == 0) {
        return {};
    }
    if (first.preBend) {
        return released ? BendCurve::preBendRelease(cents) : BendCurve::preBend(cents);
    }
    if (first.release) { // released from a bend held over from the previous note
        return BendCurve::preBendRelease(cents);
    }
    return released ? BendCurve::bendRelease(cents) : BendCurve::bend(cents);
}

/// The signs and jumps one <direction>, <sound> or <barline> sets (ADR-0049).
struct Navigation {
    int segno = 0;  ///< 1: segno, 2: segno segno
    int coda = 0;   ///< 1: coda, 2: double coda
    int toCoda = 0; ///< 1: To Coda, 2: To Double Coda
    bool fine = false;
    JumpTo jump = JumpTo::None;
    std::optional<JumpThen> then{}; ///< empty: not said (a <sound> alone)

    /// Takes what `other` sets, keeping this one's ending of the same jump.
    void merge(const Navigation& other) {
        segno = other.segno != 0 ? other.segno : segno;
        coda = other.coda != 0 ? other.coda : coda;
        toCoda = other.toCoda != 0 ? other.toCoda : toCoda;
        fine = fine || other.fine;
        if (other.jump != JumpTo::None) {
            then = other.then ? other.then : (other.jump == jump ? then : std::nullopt);
            jump = other.jump;
        }
    }
};

/// 2 for the second sign of a kind: the `segno`, `coda`, `tocoda` and
/// `dalsegno` attributes name their sign, and Ghostnote writes "segno-segno" and
/// "double-coda" for the second ones.
int signKind(std::string_view id, std::string_view second) {
    return id == second ? 2 : 1;
}

/// What the <sound> attributes of a direction say about the play order.
Navigation soundNavigation(pugi::xml_node sound) {
    Navigation navigation;
    if (const pugi::xml_attribute segno = sound.attribute("segno")) {
        navigation.segno = signKind(segno.value(), "segno-segno");
    }
    if (const pugi::xml_attribute coda = sound.attribute("coda")) {
        navigation.coda = signKind(coda.value(), "double-coda");
    }
    if (const pugi::xml_attribute toCoda = sound.attribute("tocoda")) {
        navigation.toCoda = signKind(toCoda.value(), "double-coda");
    }
    navigation.fine = static_cast<bool>(sound.attribute("fine"));
    if (sound.attribute("dacapo").as_bool()) {
        navigation.jump = JumpTo::Start;
    }
    if (const pugi::xml_attribute segno = sound.attribute("dalsegno")) {
        navigation.jump =
            signKind(segno.value(), "segno-segno") == 2 ? JumpTo::SegnoSegno : JumpTo::Segno;
    }
    return navigation;
}

/// The text's letters in lower case, without spaces, dots or other signs.
std::string lowerLetters(std::string_view text) {
    std::string letters;
    for (const char c : text) {
        const auto lower = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        if (lower >= 'a' && lower <= 'z') {
            letters += lower;
        }
    }
    return letters;
}

/// Whether the words ask for a gradual tempo change ("accel.", "rit.", "poco
/// rall."; ADR-0082), read letter by letter without case.
bool rampWords(std::string_view text) {
    std::string letters = lowerLetters(text);
    for (const std::string_view modifier : {"pocoapoco", "poco", "molto"}) {
        if (letters.starts_with(modifier)) {
            letters.erase(0, modifier.size());
            break;
        }
    }
    constexpr std::array<std::string_view, 10> kRamps{
        "accel",      "accelerando", "stringendo",  "rit",    "ritard",
        "ritardando", "rall",        "rallentando", "allarg", "allargando"};
    return std::ranges::find(kRamps, letters) != kRamps.end();
}

/// Words that end a ramp without a tempo of their own.
bool rampEndWords(std::string_view text) {
    const std::string letters = lowerLetters(text);
    return letters.starts_with("atempo") || letters == "tempoi" || letters == "tempoprimo" ||
           rampWords(text);
}

/// Whether a tempo is set after `direction` in its part, within a few measures and
/// before words that end the ramp: then words there start a ramp to it (ADR-0082).
bool tempoFollows(pugi::xml_node direction) {
    constexpr int kLookahead = 64; // measures; bounds the work on damaged files
    pugi::xml_node node = direction.next_sibling();
    pugi::xml_node measure = direction.parent();
    for (int measures = 0; measures <= kLookahead; ++measures) {
        for (; node; node = node.next_sibling()) {
            const std::string_view name = node.name();
            if (name == "sound" && node.attribute("tempo")) {
                return true;
            }
            if (name != "direction") {
                continue;
            }
            if (node.child("sound").attribute("tempo")) {
                return true;
            }
            std::string words;
            for (pugi::xml_node type : node.children("direction-type")) {
                if (type.child("metronome")) {
                    return true;
                }
                for (pugi::xml_node word : type.children("words")) {
                    words += word.child_value();
                }
            }
            if (rampEndWords(words)) {
                return false;
            }
        }
        measure = measure.next_sibling("measure");
        if (!measure) {
            return false;
        }
        node = measure.first_child();
    }
    return false;
}

/// The usual navigation texts ("D.S. al Coda", "Da Capo", "Fine", "To Coda"),
/// read letter by letter without case, or empty for any other text.
std::optional<Navigation> navigationWords(std::string_view text) {
    const std::string letters = lowerLetters(text);
    if (letters == "fine") {
        return Navigation{.fine = true};
    }
    if (letters == "tocoda" || letters == "todoublecoda") {
        return Navigation{.toCoda = letters == "tocoda" ? 1 : 2};
    }
    // The longer prefix first: "dss" also starts with "ds".
    constexpr std::array<std::pair<std::string_view, JumpTo>, 6> kTargets{{
        {"dalsegnosegno", JumpTo::SegnoSegno},
        {"dss", JumpTo::SegnoSegno},
        {"dalsegno", JumpTo::Segno},
        {"ds", JumpTo::Segno},
        {"dacapo", JumpTo::Start},
        {"dc", JumpTo::Start},
    }};
    constexpr std::array<std::pair<std::string_view, JumpThen>, 4> kEndings{{
        {"", JumpThen::End},
        {"alfine", JumpThen::Fine},
        {"alcoda", JumpThen::Coda},
        {"aldoublecoda", JumpThen::DoubleCoda},
    }};
    const std::string_view all = letters;
    for (const auto& [prefix, to] : kTargets) {
        if (!all.starts_with(prefix)) {
            continue;
        }
        for (const auto& [suffix, then] : kEndings) {
            if (all.substr(prefix.size()) == suffix) {
                return Navigation{.jump = to, .then = then};
            }
        }
    }
    return std::nullopt;
}

/// Song-wide results the first part writes and the other parts only read.
struct ScoreState {
    std::vector<MeasureHeader> headers{};
    /// Tempos and ramps, in reading order; core settles them (ADR-0393).
    std::vector<ReadTempo> tempos{};
};

/// The children of a <note>, found in one pass: every pugixml child() lookup is
/// a linear scan, and a note has a dozen kinds of children.
struct NoteParts {
    pugi::xml_node pitch{};
    pugi::xml_node unpitched{};
    pugi::xml_node rest{};
    pugi::xml_node duration{};
    pugi::xml_node type{};
    pugi::xml_node timeModification{};
    pugi::xml_node staff{};
    pugi::xml_node voice{};
    pugi::xml_node notehead{};
    pugi::xml_node instrument{};
    pugi::xml_node notations{}; // the first; more may follow as siblings
    int dots = 0;
    pugi::xml_node grace{};
    bool chord = false;
    bool cue = false;
    bool tieStop = false;
    bool palmMute = false;
    pugi::xml_node lyric{}; // the first; more may follow as siblings
    std::optional<std::int8_t> velocity{};
    const char* attack = nullptr;
    const char* release = nullptr;
};

NoteParts scanNote(pugi::xml_node note) {
    NoteParts parts;
    for (const pugi::xml_attribute attr : note.attributes()) {
        const char* n = attr.name();
        if (n[0] == 'd' && n[1] == 'y' && std::strcmp(n, "dynamics") == 0) {
            parts.velocity = noteDynamicsVelocity(attr.value());
        } else if (n[0] == 'a' && n[1] == 't' && std::strcmp(n, "attack") == 0) {
            parts.attack = attr.value();
        } else if (n[0] == 'r' && n[1] == 'e' && std::strcmp(n, "release") == 0) {
            parts.release = attr.value();
        }
    }
    for (pugi::xml_node child : note.children()) {
        const char* n = child.name();
        switch (n[0]) {
        case 'p':
            if (std::strcmp(n, "pitch") == 0) {
                parts.pitch = child;
            } else if (std::strcmp(n, "play") == 0) {
                parts.palmMute = parts.palmMute || textView(child.child("mute")) == "palm";
            }
            break;
        case 'd':
            if (std::strcmp(n, "duration") == 0) {
                parts.duration = child;
            } else if (std::strcmp(n, "dot") == 0) {
                ++parts.dots;
            }
            break;
        case 'v':
            if (std::strcmp(n, "voice") == 0) {
                parts.voice = child;
            }
            break;
        case 't':
            if (std::strcmp(n, "type") == 0) {
                parts.type = child;
            } else if (std::strcmp(n, "time-modification") == 0) {
                parts.timeModification = child;
            } else if (std::strcmp(n, "tie") == 0) {
                parts.tieStop = parts.tieStop || isType(child, "stop");
            }
            break;
        case 's':
            if (std::strcmp(n, "staff") == 0) {
                parts.staff = child;
            }
            break;
        case 'n':
            if (std::strcmp(n, "notations") == 0) {
                if (!parts.notations) {
                    parts.notations = child;
                }
            } else if (std::strcmp(n, "notehead") == 0) {
                parts.notehead = child;
            }
            break;
        case 'c':
            if (std::strcmp(n, "chord") == 0) {
                parts.chord = true;
            } else if (std::strcmp(n, "cue") == 0) {
                parts.cue = true;
            }
            break;
        case 'r':
            if (std::strcmp(n, "rest") == 0) {
                parts.rest = child;
            }
            break;
        case 'u':
            if (std::strcmp(n, "unpitched") == 0) {
                parts.unpitched = child;
            }
            break;
        case 'i':
            if (std::strcmp(n, "instrument") == 0) {
                parts.instrument = child;
            }
            break;
        case 'g':
            if (std::strcmp(n, "grace") == 0) {
                parts.grace = child;
            }
            break;
        case 'l':
            if (std::strcmp(n, "lyric") == 0 && !parts.lyric) {
                parts.lyric = child;
            }
            break;
        default:
            break;
        }
    }
    return parts;
}

/// Reads one <part> into the measures of one track.
class PartReader {
public:
    PartReader(const PartInfo& info, PartLayout layout, bool first, ScoreState& score,
               Warnings& warnings, detail::SharedBudget& budget)
        : info_(info), layout_(std::move(layout)), first_(first), score_(score),
          warnings_(warnings), budget_(budget), mix_(info.mix), voiceIds_(layout_.staves.size()),
          dynamics_(layout_.staves.size(), Dynamic::MF),
          hairpins_(layout_.staves.size(), Hairpin::None),
          ottavas_(layout_.staves.size(), Ottava::None), pedals_(layout_.staves.size()),
          measures_(layout_.staves.size()) {
        nextClefs_.resize(layout_.staves.size());
        repeatRuns_.resize(layout_.staves.size());
        clefs_.reserve(layout_.staves.size());
        tuningsRead_.reserve(layout_.staves.size());
        for (const Staff& staff : layout_.staves) {
            clefs_.push_back(staff.clef());
            tuningsRead_.push_back(staff.tuning());
        }
        inForce_ = tuningsRead_;
        startTunings_.resize(layout_.staves.size());
        nextTunings_.resize(layout_.staves.size());
    }

    void read(pugi::xml_node part) {
        std::size_t reserveCount = 0;
        for ([[maybe_unused]] pugi::xml_node measure : part.children("measure")) {
            ++reserveCount;
            if (first_) {
                budget_.shared().checkMeasures(reserveCount);
            } else if (reserveCount >= score_.headers.size()) {
                break;
            }
        }
        for (auto& staff : measures_) {
            staff.reserve(reserveCount);
        }
        std::size_t index = 0;
        for (pugi::xml_node measure : part.children("measure")) {
            if (!first_ && index >= score_.headers.size()) {
                warn("measures beyond the first part dropped", index);
                break;
            }
            readMeasure(measure, index);
            ++index;
        }
        if (first_) {
            endOpenJumps();
        }
        endSlurs();
        if (hasCustomTiming_) {
            resolveTiedPlayedTiming();
        }
        budget_.flush();
    }

    [[nodiscard]] std::size_t staffCount() const noexcept { return layout_.staves.size(); }

    [[nodiscard]] Track takeTrack() {
        Track track(info_.name, layout_.instrument, std::move(layout_.staves));
        track.setShortName(info_.shortName);
        track.setMix(mix_);
        return track;
    }

    /// The track's mix changes (ADR-0191, ADR-0208) as the part gives them,
    /// in the order read: core settles them (detail::settleMix()).
    [[nodiscard]] const std::vector<MixChange>& mixChanges() const noexcept { return mixChanges_; }

    /// Measures per staff, in order; fewer than the song's when the part is short.
    [[nodiscard]] std::vector<std::vector<Measure>>& measures() noexcept { return measures_; }

private:
    void warn(LossPhrase what, std::size_t measure) { warnings_.add(info_.name, what, measure); }

    [[nodiscard]] Fraction divisionsToWholes(std::int64_t divisions) const {
        return Fraction(divisions, 4 * divisions_);
    }

    [[nodiscard]] static std::int64_t nonNegativeDuration(pugi::xml_node node) {
        const std::string_view text = textView(node);
        if (text.size() == 1 && text[0] >= '0' && text[0] <= '9') {
            return text[0] - '0';
        }
        if (text.empty() || text.front() == '-') {
            return 0;
        }
        std::int64_t value = 0;
        const auto* end = text.data() + text.size();
        const auto [ptr, error] = std::from_chars(text.data(), end, value);
        if (error == std::errc{} && ptr == end) {
            return value;
        }
        return std::max<std::int64_t>(0, node.text().as_llong(0));
    }

    [[nodiscard]] StaffMap staffFor(int number) const {
        if (number < 1 || std::cmp_greater(number, layout_.map.size())) {
            return layout_.map.front();
        }
        return layout_.map[static_cast<std::size_t>(number - 1)];
    }

    [[nodiscard]] bool isPercussion() const noexcept {
        return layout_.instrument.kind == InstrumentKind::Percussion;
    }

    void readMeasure(pugi::xml_node measure, std::size_t index) {
        MeasureHeader header;
        if (first_) {
            header = index == 0 ? MeasureHeader{} : score_.headers.back().continuation();
            concertKey_ = header.keySignature;
        } else {
            concertKey_ = score_.headers[index].keySignature;
        }
        jumpEndOpen_ = false;

        // Buffers reused from measure to measure.
        std::vector<Event>& events = events_;
        std::vector<DynamicMark>& dynamics = dynamicMarks_;
        std::vector<SpanMark>& hairpins = hairpinMarks_;
        std::vector<ReadTempo>& tempos = tempoMarks_;
        std::vector<ChordMark>& chords = chordMarks_;
        std::vector<TextMark>& texts = textMarks_;
        clefMarks_.clear();
        tuningMarks_.clear();
        events.clear();
        dynamics.clear();
        hairpins.clear();
        chords.clear();
        texts.clear();
        tempos.clear();
        mixMarks_.clear();
        if (!eventReleases_.empty()) {
            eventReleases_.clear();
        }
        Fraction cursor;
        Fraction lastOnset;
        Fraction end;
        for (pugi::xml_node child : measure.children()) {
            const std::string_view name = child.name();
            if (name == "attributes") {
                readAttributes(child, index, cursor, first_ ? &header : nullptr);
            } else if (name == "note") {
                const NoteParts parts = scanNote(child);
                if (parts.grace) {
                    readGrace(parts, cursor, index, dynamics);
                    continue;
                }
                const Fraction length = divisionsToWholes(nonNegativeDuration(parts.duration));
                const bool chord = parts.chord;
                const Fraction onset = chord ? lastOnset : cursor;
                if (!chord) {
                    lastOnset = cursor;
                    cursor += length;
                    end = std::max(end, cursor);
                }
                if (parts.cue) {
                    warn("cue notes dropped", index);
                    continue;
                }
                if (auto event = readNote(parts, onset, length, index, dynamics)) {
                    if (!chord) {
                        takeGraces(*event);
                    }
                    events.push_back(std::move(*event));
                }
            } else if (name == "backup") {
                cursor -= divisionsToWholes(nonNegativeDuration(child.child("duration")));
                cursor = std::max(cursor, Fraction(0));
            } else if (name == "forward") {
                cursor += divisionsToWholes(nonNegativeDuration(child.child("duration")));
                end = std::max(end, cursor);
            } else if (name == "direction") {
                readDirection(child, cursor, index, dynamics, hairpins, tempos, texts,
                              first_ ? &header : nullptr);
            } else if (name == "sound") {
                if (first_) {
                    navigate(header, soundNavigation(child), index);
                    readSwing(child, index, header);
                }
                if (auto tempo = readSound(child)) {
                    tempo->offset = cursor;
                    tempos.push_back(*tempo);
                }
                readMix(child, cursor, cursor);
            } else if (name == "harmony") {
                readHarmony(child, cursor, index, chords);
            } else if (name == "figured-bass") {
                warn("figured bass dropped", index);
            } else if (name == "barline") {
                readBarline(child, index, header);
            }
        }

        if (!pendingGraces_.empty()) {
            warn("grace notes after the last note of a voice dropped", index);
            pendingGraces_.clear();
        }
        const TimeSignature time =
            first_ ? header.timeSignature : score_.headers[index].timeSignature;
        const Fraction measureLength = time.measureLength();
        if (measure.attribute("implicit").as_bool() && end > Fraction(0) && end < measureLength) {
            if (index == 0) {
                // The model has no partial measures: the pickup ends the measure.
                const Fraction shift = measureLength - end;
                for (Event& event : events) {
                    event.onset += shift;
                }
                for (DynamicMark& mark : dynamics) {
                    mark.onset += shift;
                }
                for (SpanMark& mark : hairpins) {
                    mark.onset += shift;
                }
                for (ChordMark& mark : chords) {
                    mark.onset += shift;
                }
                for (TextMark& mark : texts) {
                    mark.onset += shift;
                }
                for (ReadTempo& mark : tempos) {
                    mark.offset += shift;
                }
                // A sound before the first note still sets the start mix.
                for (MixMark& mark : mixMarks_) {
                    if (mark.onset > Fraction(0)) {
                        mark.onset += shift;
                    }
                }
                if (first_) {
                    warnings_.add({}, "pickup measure filled with leading rests", index);
                }
            } else if (first_) {
                warnings_.add({}, "short measure filled with rests", index);
            }
        }

        if (first_) {
            // The first part's tempos are the song's.
            for (ReadTempo& mark : tempos) {
                mark.measure = index;
                score_.tempos.push_back(mark);
            }
            // An alternate ending spans the measures from its start to its stop.
            header.alternateEndings = ending_;
            if (endingStops_) {
                ending_ = 0;
                endingStops_ = false;
            }
            if (header.jump != JumpTo::None && jumpEndOpen_) {
                openJumps_.push_back(index);
            }
            score_.headers.push_back(std::move(header));
        }
        if (first_) {
            budget_.shared().checkMeasures(score_.headers.size());
        }

        placeMix(index, measureLength);
        markTunings(index, events, time.measureLength());
        build(index, events, dynamics, hairpins, time);
        markChords(index, chords, time.measureLength());
        markTexts(index, texts, time.measureLength());
        markClefs(index, events, time.measureLength());
        markRepeats(index);
    }

    /// The measure repeats in force in measure `index` (ADR-0102). The music
    /// written out under the sign goes: the sign plays the measures before.
    void markRepeats(std::size_t index) {
        for (std::size_t s = 0; s < measures_.size(); ++s) {
            if (!repeatRuns_[s] || measures_[s].empty()) {
                continue;
            }
            const RepeatRun& run = *repeatRuns_[s];
            Measure& measure = measures_[s].back();
            if (run.size == 1) {
                measure.repeat = MeasureRepeat::One;
            } else {
                measure.repeat = (index - run.first) % 2 == 0 ? MeasureRepeat::TwoFirst
                                                              : MeasureRepeat::TwoSecond;
            }
            for (Voice& voice : measure.voices) {
                voice.beats.clear();
            }
        }
    }

    /// The clef changes read in measure `index` (ADR-0087): one at its start
    /// is its own; one later moves to the next measure, with a warning when
    /// notes of its staff follow it in this one.
    void markClefs(std::size_t index, const std::vector<Event>& events,
                   const Fraction& measureLength) {
        for (std::size_t s = 0; s < measures_.size(); ++s) {
            if (nextClefs_[s] && !measures_[s].empty()) {
                measures_[s].back().clef = std::exchange(nextClefs_[s], std::nullopt);
            }
        }
        for (const ClefMark& mark : clefMarks_) {
            if (mark.onset.isZero()) {
                measures_[mark.staff].back().clef = mark.clef;
                continue;
            }
            const bool notesAfter = std::ranges::any_of(events, [&](const Event& event) {
                return event.staff == mark.staff && !event.tab && event.onset >= mark.onset &&
                       event.onset < measureLength;
            });
            if (notesAfter) {
                warn("clef changes inside a measure moved to the next measure", index);
            }
            nextClefs_[mark.staff] = mark.clef;
        }
    }

    /// The tuning changes read in measure `index` (ADR-0201), before it is
    /// built: one at its start is its own and in force for its notes; one
    /// later moves to the next measure, with a warning when notes of its staff
    /// follow it in this one.
    void markTunings(std::size_t index, const std::vector<Event>& events,
                     const Fraction& measureLength) {
        for (std::size_t s = 0; s < nextTunings_.size(); ++s) {
            if (nextTunings_[s]) {
                inForce_[s] = nextTunings_[s];
                startTunings_[s] = std::exchange(nextTunings_[s], std::nullopt);
            }
        }
        for (const TuningMark& mark : tuningMarks_) {
            if (mark.onset.isZero()) {
                inForce_[mark.staff] = mark.tuning;
                startTunings_[mark.staff] = mark.tuning;
                continue;
            }
            const bool notesAfter = std::ranges::any_of(events, [&](const Event& event) {
                return event.staff == mark.staff && event.onset >= mark.onset &&
                       event.onset < measureLength;
            });
            if (notesAfter) {
                warn("tuning changes inside a measure moved to the next measure", index);
            }
            nextTunings_[mark.staff] = mark.tuning;
        }
    }

    /// A tuning in a measure's <staff-details> other than the one read last
    /// for its staff (ADR-0201), kept with as many strings as the staff has;
    /// the capo stays the staff's.
    void readTuningChange(pugi::xml_node node, std::size_t index, const Fraction& cursor) {
        const StaffMap map = staffFor(std::clamp(node.attribute("number").as_int(1), 1, 16));
        const Staff& staff = layout_.staves[map.staff];
        if (!staff.tuning()) {
            return;
        }
        const std::optional<StaffDetails> details = readStaffDetails(node);
        if (details && node.child("capo") && details->capo != staff.capo()) {
            warn("capo changes dropped", index);
        }
        if (!details || !details->tuning || details->tuning == tuningsRead_[map.staff]) {
            return;
        }
        if (details->tuning->stringCount() != staff.tuning()->stringCount()) {
            warn("tuning changes to another number of strings dropped", index);
            return;
        }
        tuningsRead_[map.staff] = details->tuning;
        tuningMarks_.push_back(
            TuningMark{.staff = map.staff, .onset = cursor, .tuning = *details->tuning});
    }

    /// A chord symbol, with a diagram from its <frame> (ADR-0080).
    void readHarmony(pugi::xml_node harmony, const Fraction& cursor, std::size_t index,
                     std::vector<ChordMark>& chords) {
        const std::optional<std::string> name = harmonyName(harmony);
        if (!name) {
            warn("chord symbols written as functions dropped", index);
            return;
        }
        std::optional<std::size_t> staff;
        if (const pugi::xml_node number = harmony.child("staff")) {
            staff = staffFor(number.text().as_int(1)).staff;
        }
        const Staff& target = layout_.staves[staff.value_or(0)];
        ChordSymbol symbol{.name = *name, .diagram = {}};
        if (!isPercussion()) {
            symbol.diagram = frameDiagram(harmony.child("frame"),
                                          target.tuning() ? target.tuning()->stringCount() : 0);
        }
        if (symbol.name.empty() && !symbol.diagram) {
            return;
        }
        const Fraction offset = divisionsToWholes(harmony.child("offset").text().as_llong(0));
        chords.push_back(ChordMark{.onset = std::max(Fraction(0), cursor + offset),
                                   .staff = staff,
                                   .symbol = std::move(symbol)});
    }

    /// The beat of `staff` in measure `index`, the last read and `length`
    /// long, that starts at `onset`; where none does, the beat sounding across
    /// it splits into tied beats, in the first voice that can, and a measure
    /// rest written as one is written out as rests first (ADR-0096). Null
    /// when none can.
    Beat* beatAt(std::size_t index, std::size_t staff, const Fraction& onset,
                 const Fraction& length) {
        Measure& measure = measures_[staff].back();
        if (onset < length && std::ranges::all_of(measure.voices, &Voice::isEmpty)) {
            if (const auto rests = plainParts(length); !rests.empty()) {
                for (const Duration& rest : rests) {
                    budget_.shared().checkBeatsPerVoice(measure.voices[0].beats.size() + 1);
                    budget_.addBeats(1);
                    measure.voices[0].beats.push_back(Beat{.duration = rest});
                }
            }
        }
        if (Beat* beat = beatStartingAt(measure, onset)) {
            return beat;
        }
        for (std::size_t v = 0; v < measure.voices.size(); ++v) {
            if (const auto split = core::splitBeatAt(measure.voices[v], onset)) {
                moveSlurEnds(SlurEnd{.measure = index,
                                     .staff = staff,
                                     .voice = v,
                                     .beat = split->first,
                                     .grace = false},
                             split->added);
                if (hasCustomTiming_) {
                    movePendingReleases(index, staff, v, split->first, split->added);
                }
                return &measure.voices[v].beats[split->at];
            }
        }
        return nullptr;
    }

    void movePendingReleases(std::size_t measure, std::size_t staff, std::size_t voice,
                             std::size_t splitBeat, std::size_t added) {
        for (auto it = pendingTieReleases_.rbegin();
             it != pendingTieReleases_.rend() && it->measure == measure; ++it) {
            if (it->staff == staff && it->voice == voice && it->beat >= splitBeat) {
                it->beat += added;
            }
        }
    }

    /// Slur ends on beats after `split` in its voice and measure move on by
    /// the `added` beats it split into, so that slurs keep their notes.
    void moveSlurEnds(const SlurEnd& split, std::size_t added) {
        const auto move = [&](SlurEnd& end) {
            if (end.measure == split.measure && end.staff == split.staff &&
                end.voice == split.voice && end.beat > split.beat) {
                end.beat += added;
            }
        };
        for (auto& [number, open] : openSlurs_) {
            move(open);
        }
        for (auto& [from, to] : slurs_) {
            move(from);
            move(to);
        }
    }

    /// Each chord symbol goes on the beat of its staff that starts where it
    /// does, the voices looked at in order (ADR-0080, ADR-0096).
    void markChords(std::size_t index, std::vector<ChordMark>& chords, const Fraction& length) {
        for (ChordMark& mark : chords) {
            Beat* target = beatAt(index, mark.staff.value_or(0), mark.onset, length);
            if (target == nullptr) {
                warn("chord symbols between beats dropped", index);
                continue;
            }
            target->chord = chordPool_.share(std::move(mark.symbol));
        }
    }

    /// Each direction's words become the text of the beat of its staff that
    /// starts where it does; two on one beat join with a space (ADR-0081).
    void markTexts(std::size_t index, std::vector<TextMark>& texts, const Fraction& length) {
        for (TextMark& mark : texts) {
            Beat* target = beatAt(index, mark.staff.value_or(0), mark.onset, length);
            if (target == nullptr) {
                warn("text directions dropped", index);
                continue;
            }
            if (mark.pizzicato != core::Pizzicato::None) {
                target->effects.pizzicato = mark.pizzicato;
                continue;
            }
            if (target->text) {
                mark.text = *target->text + ' ' + mark.text;
            }
            target->text = SharedOptional(std::move(mark.text));
        }
    }

    void readAttributes(pugi::xml_node attributes, std::size_t index, const Fraction& cursor,
                        MeasureHeader* header) {
        if (const pugi::xml_node divisions = attributes.child("divisions")) {
            const std::string_view text = textView(divisions);
            std::int64_t value = 0;
            const auto* end = text.data() + text.size();
            const auto [ptr, error] = std::from_chars(text.data(), end, value);
            if (text.empty() || error != std::errc{} || ptr != end || value <= 0 ||
                value > detail::kMaxDivisions) {
                throw FormatError{std::format("MusicXML: divisions {} is outside 1..{}", text,
                                              detail::kMaxDivisions)};
            }
            divisions_ = value;
            oneDivision_ = divisionsToWholes(1);
        }
        // The notes after a new transposition sound by it, and so does the key
        // written with it; the track is still written in its first (ADR-0278).
        if (const pugi::xml_node transpose = attributes.child("transpose")) {
            if (const Transposition changed = readTranspose(transpose);
                changed != layout_.transposition) {
                layout_.transposition = changed;
                warn("notes after a transposition change written in the first transposition",
                     index);
            }
        }
        if (header != nullptr) {
            if (const pugi::xml_node key = attributes.child("key")) {
                readKey(key, index, *header);
            }
            if (const pugi::xml_node time = attributes.child("time")) {
                readTime(time, index, *header);
            }
            concertKey_ = header->keySignature;
        }
        for (pugi::xml_node clef : attributes.children("clef")) {
            const auto number =
                static_cast<std::size_t>(std::clamp(clef.attribute("number").as_int(1), 1, 16));
            if (lastClefs_.size() < number) {
                lastClefs_.resize(number);
            }
            const ClefInfo info = readClef(clef);
            const std::optional<ClefInfo> previous = std::exchange(lastClefs_[number - 1], info);
            const StaffMap map = staffFor(static_cast<int>(number));
            if (!previous || *previous == info || map.tab || info.sign == "TAB") {
                continue; // the staff's own clef, the same again, or a view of the notes
            }
            const ClefChange change =
                clefChange(info, layout_.staves[map.staff].clef(), layout_.clefOctave);
            if (!change.clef) {
                warn("clef changes dropped", index);
                continue;
            }
            if (change.octaveDropped) {
                warn("clef octave changes dropped", index);
            }
            if (*change.clef != clefs_[map.staff]) {
                clefs_[map.staff] = *change.clef;
                clefMarks_.push_back(
                    ClefMark{.staff = map.staff, .onset = cursor, .clef = *change.clef});
            }
        }
        for (pugi::xml_node details : attributes.children("staff-details")) {
            readTuningChange(details, index, cursor);
        }
        for (pugi::xml_node style : attributes.children("measure-style")) {
            readMeasureRepeat(style, index);
        }
    }

    /// A measure repeat starts or stops in measure `index`, on the staff the
    /// style numbers or on all of them (ADR-0102).
    void readMeasureRepeat(pugi::xml_node style, std::size_t index) {
        const pugi::xml_node repeat = style.child("measure-repeat");
        if (!repeat) {
            return;
        }
        std::optional<RepeatRun> run;
        if (std::string_view(repeat.attribute("type").value()) == "start") {
            const int size = repeat.text().as_int(1);
            if (size == 1 || size == 2) {
                run = RepeatRun{.size = size, .first = index};
            } else {
                warn("measure repeats of more than two measures dropped", index);
            }
        }
        const int number = style.attribute("number").as_int(0);
        if (number <= 0) {
            std::ranges::fill(repeatRuns_, run);
        } else {
            repeatRuns_[staffFor(number).staff] = run;
        }
    }

    void readKey(pugi::xml_node key, std::size_t index, MeasureHeader& header) {
        const pugi::xml_node fifths = key.child("fifths");
        if (!fifths) {
            warn("non-traditional key signatures dropped", index);
            return;
        }
        const std::string mode = textOf(key.child("mode"));
        if (!mode.empty() && mode != "major" && mode != "minor" && mode != "none") {
            warn("modes other than major and minor read as major", index);
        }
        const int written = fifths.text().as_int(0);
        if (written < -KeySignature::kMaxFifths || written > KeySignature::kMaxFifths) {
            warn("key signatures with more than seven accidentals dropped", index);
            return;
        }
        header.keySignature =
            KeySignature(transposedFifths(written, layout_.transposition.chromatic,
                                          layout_.transposition.diatonic),
                         mode == "minor" ? KeyMode::Minor : KeyMode::Major);
    }

    void readTime(pugi::xml_node time, std::size_t index, MeasureHeader& header) {
        if (time.child("senza-misura")) {
            warn("unmeasured time dropped", index);
            return;
        }
        const auto beatsElements = time.children("beats");
        if (std::distance(beatsElements.begin(), beatsElements.end()) > 1) {
            warn("composite time signatures read as their first part", index);
        }
        int numerator = 0;
        const std::string beats = textOf(time.child("beats"));
        for (std::size_t start = 0; start <= beats.size();) {
            const std::size_t plus = std::min(beats.find('+', start), beats.size());
            int value = 0;
            const std::string_view part = trim(std::string_view(beats).substr(start, plus - start));
            (void)std::from_chars(part.data(), part.data() + part.size(), value);
            numerator = std::min(numerator + std::clamp(value, 0, 1000), 1000);
            start = plus + 1;
        }
        try {
            header.timeSignature =
                TimeSignature(numerator, time.child("beat-type").text().as_int(0));
        } catch (const std::invalid_argument&) {
            warn("unsupported time signatures dropped", index);
        }
    }

    // <swing> (ADR-0104): straight, or the ratio of a pair of eighths or
    // sixteenths, from its measure on (new measures continue the feel).
    void readSwing(pugi::xml_node sound, std::size_t index, MeasureHeader& header) {
        const pugi::xml_node swing = sound.child("swing");
        if (!swing) {
            return;
        }
        if (swing.child("straight")) {
            header.tripletFeel = TripletFeel::None;
            return;
        }
        const std::int64_t first = swing.child("first").text().as_llong(0);
        const std::int64_t second = swing.child("second").text().as_llong(0);
        const std::string_view type = trim(swing.child("swing-type").text().as_string());
        const bool sixteenth = type == "16th";
        constexpr std::int64_t kMaxSwingPart = 10'000;
        if (first <= 0 || second <= 0 || first > kMaxSwingPart || second > kMaxSwingPart ||
            (!sixteenth && !type.empty() && type != "eighth")) {
            warn("unusual swing dropped", index);
            return;
        }
        if (first == 2 * second) {
            header.tripletFeel = sixteenth ? TripletFeel::Sixteenth : TripletFeel::Eighth;
        } else if (first == 3 * second) {
            header.tripletFeel =
                sixteenth ? TripletFeel::DottedSixteenth : TripletFeel::DottedEighth;
        } else if (second == 3 * first) {
            header.tripletFeel =
                sixteenth ? TripletFeel::ScottishSixteenth : TripletFeel::ScottishEighth;
        } else {
            warn("unusual swing dropped", index);
        }
    }

    /// A sound's tempo, in quarters a minute; core settles it (ADR-0393).
    static std::optional<ReadTempo> readSound(pugi::xml_node sound) {
        if (const pugi::xml_attribute tempo = sound.attribute("tempo")) {
            return ReadTempo{.bpm = tempo.as_double(0.0)};
        }
        return std::nullopt;
    }

    /// The volumes, pans and programs a <sound> sets for the part's MIDI
    /// instruments (ADR-0191, ADR-0208): at `onset`, or at the sound's own
    /// offset from `cursor`, which counts over its direction's.
    void readMix(pugi::xml_node sound, const Fraction& cursor, const Fraction& onset) {
        Fraction at = onset;
        if (const pugi::xml_node offset = sound.child("offset")) {
            at = std::max(Fraction(0), cursor + divisionsToWholes(offset.text().as_llong(0)));
        }
        for (pugi::xml_node midi : sound.children("midi-instrument")) {
            if (const auto volume = midiVolume(midi)) {
                mixMarks_.push_back(
                    MixMark{.onset = at, .parameter = MixParameter::Volume, .value = *volume});
            }
            if (const auto pan = midiPan(midi)) {
                mixMarks_.push_back(
                    MixMark{.onset = at, .parameter = MixParameter::Pan, .value = *pan});
            }
            const int program = midi.child("midi-program").text().as_int(0); // 1 to 128
            if (program >= 1 && program <= 128) {
                mixMarks_.push_back(MixMark{.onset = at,
                                            .parameter = MixParameter::Program,
                                            .value = static_cast<double>(program - 1)});
            }
        }
    }

    /// The mix marks of measure `index` into the track's mix changes, in the
    /// order read: one at or past the end of the measure is at the start of
    /// the next.
    void placeMix(std::size_t index, const Fraction& measureLength) {
        std::ranges::stable_sort(mixMarks_, std::less<>{}, &MixMark::onset);
        for (const MixMark& mark : mixMarks_) {
            const bool next = mark.onset >= measureLength;
            mixChanges_.push_back(MixChange{.measure = next ? index + 1 : index,
                                            .offset = next ? Fraction(0) : mark.onset,
                                            .parameter = mark.parameter,
                                            .value = mark.value,
                                            .gradual = false});
        }
    }

    static std::optional<ReadTempo> readMetronome(pugi::xml_node metronome) {
        const auto value = noteValueOf(textOf(metronome.child("beat-unit")));
        const auto perMinute = leadingNumber(textOf(metronome.child("per-minute")));
        if (!value || !perMinute) {
            return std::nullopt; // metric modulation or text only
        }
        const auto dots = metronome.children("beat-unit-dot");
        const int dotCount =
            std::min(static_cast<int>(std::distance(dots.begin(), dots.end())), Duration::kMaxDots);
        return ReadTempo{.bpm = *perMinute, .beatUnit = Duration(*value, dotCount)};
    }

    // `header`: the first part's measure, which takes the signs and jumps.
    void readDirection(pugi::xml_node direction, const Fraction& cursor, std::size_t index,
                       std::vector<DynamicMark>& dynamics, std::vector<SpanMark>& hairpins,
                       std::vector<ReadTempo>& tempos, std::vector<TextMark>& texts,
                       MeasureHeader* header) {
        const Fraction onset = std::max(
            Fraction(0), cursor + divisionsToWholes(direction.child("offset").text().as_llong(0)));
        std::optional<std::size_t> staff;
        if (const pugi::xml_node number = direction.child("staff")) {
            staff = staffFor(number.text().as_int(1)).staff;
        }
        std::optional<ReadTempo> tempo;
        std::string words;
        std::string text; // the words as written, spaces between runs kept
        bool segnoGlyph = false;
        bool codaGlyph = false;
        for (pugi::xml_node type : direction.children("direction-type")) {
            for (pugi::xml_node mark : type.children()) {
                const std::string_view name = mark.name();
                if (name == "dynamics") {
                    readDynamics(mark, onset, staff, dynamics, index);
                } else if (name == "metronome") {
                    tempo = readMetronome(mark);
                } else if (name == "words") {
                    words += textView(mark);
                    text += mark.child_value();
                } else if (name == "rehearsal") {
                    // The section that starts here (ADR-0062); the first part's
                    // marks name them, as they hold the signs.
                    if (header != nullptr && header->section.empty()) {
                        header->section = textOf(mark);
                    }
                } else if (name == "segno") {
                    segnoGlyph = true;
                } else if (name == "coda") {
                    codaGlyph = true;
                } else if (name == "wedge") {
                    // From its start to its stop (ADR-0078); "continue" changes nothing.
                    const Hairpin hairpin = isType(mark, "crescendo")    ? Hairpin::Crescendo
                                            : isType(mark, "diminuendo") ? Hairpin::Diminuendo
                                                                         : Hairpin::None;
                    if (hairpin != Hairpin::None || isType(mark, "stop")) {
                        hairpins.push_back(
                            SpanMark{.onset = onset, .staff = staff, .value = hairpin});
                    }
                } else if (name == "octave-shift") {
                    // From its start to its stop (ADR-0089): "down" writes the
                    // notes an octave lower than they sound (8va), size 15 two.
                    const int size = mark.attribute("size").as_int(8);
                    Ottava ottava = Ottava::None;
                    if (isType(mark, "down")) {
                        ottava = size == 15 ? Ottava::QuindicesimaAlta : Ottava::Alta;
                    } else if (isType(mark, "up")) {
                        ottava = size == 15 ? Ottava::QuindicesimaBassa : Ottava::Bassa;
                    }
                    if (size != 8 && size != 15 && ottava != Ottava::None) {
                        warn("octave lines of three octaves dropped", index);
                    } else if (ottava != Ottava::None || isType(mark, "stop")) {
                        hairpins.push_back(
                            SpanMark{.onset = onset, .staff = staff, .value = ottava});
                    }
                } else if (name == "pedal") {
                    // The sustain pedal from its start to its stop (ADR-0092), on
                    // the staff of the direction, else the first; "resume" and
                    // "discontinue" go on with the pedal and stop it without a
                    // sign, "continue" changes nothing.
                    const std::optional<std::size_t> under = staff.value_or(0);
                    if (isType(mark, "start") || isType(mark, "resume")) {
                        hairpins.push_back(
                            SpanMark{.onset = onset, .staff = under, .value = Pedal::Down});
                    } else if (isType(mark, "change")) {
                        hairpins.push_back(
                            SpanMark{.onset = onset, .staff = under, .value = Pedal::Change});
                    } else if (isType(mark, "stop") || isType(mark, "discontinue")) {
                        hairpins.push_back(
                            SpanMark{.onset = onset, .staff = under, .value = Pedal::None});
                    } else if (isType(mark, "sostenuto")) {
                        warn("sostenuto pedal marks dropped", index);
                    }
                } else if (mark.type() == pugi::node_element && name != "dashes" &&
                           name != "bracket") {
                    // Dashes and brackets only draw how far the words before
                    // them go (ADR-0279).
                    warn("directions other than words, dynamics, tempos, hairpins, octave lines, "
                         "pedals, rehearsal marks and signs dropped",
                         index);
                }
            }
        }
        const std::optional<Navigation> fromWords = navigationWords(words);
        // Words of a ramp become the gradual change (ADR-0082); with no tempo to
        // go to, they stay the text of the beat.
        const bool ramp = !fromWords && rampWords(words) && tempoFollows(direction);
        if (const core::Pizzicato pizzicato = pizzicatoOf(words, direction);
            pizzicato != core::Pizzicato::None) {
            texts.push_back(
                TextMark{.onset = onset, .staff = staff, .text = {}, .pizzicato = pizzicato});
        } else if (!fromWords && !ramp && !trim(text).empty()) {
            texts.push_back(
                TextMark{.onset = onset, .staff = staff, .text = std::string(trim(text))});
        }
        Navigation navigation = fromWords.value_or(Navigation{});
        if (const pugi::xml_node sound = direction.child("sound")) {
            navigation.merge(soundNavigation(sound));
            if (header != nullptr) {
                readSwing(sound, index, *header);
            }
            const auto soundTempo = readSound(sound);
            if (!tempo) {
                tempo = soundTempo;
            }
            readMix(sound, cursor, onset);
        }
        if (tempo || ramp) {
            // A ramp with no tempo of its own starts from the tempo in force.
            ReadTempo mark = tempo.value_or(ReadTempo{});
            mark.offset = onset;
            mark.gradual = ramp;
            tempos.push_back(mark);
        }
        if (header != nullptr) {
            // A glyph alone is a sign; next to a jump or "To Coda" it decorates it.
            const bool jumps = navigation.jump != JumpTo::None || navigation.toCoda != 0;
            if (segnoGlyph && navigation.segno == 0 && !jumps) {
                navigation.segno = 1;
            }
            if (codaGlyph && navigation.coda == 0 && !jumps) {
                navigation.coda = 1;
            }
            navigate(*header, navigation, index);
        }
    }

    void navigate(MeasureHeader& header, const Navigation& navigation, std::size_t index) {
        header.segno = header.segno || navigation.segno == 1;
        header.segnoSegno = header.segnoSegno || navigation.segno == 2;
        header.coda = header.coda || navigation.coda == 1;
        header.doubleCoda = header.doubleCoda || navigation.coda == 2;
        header.toCoda = header.toCoda || navigation.toCoda == 1;
        header.toDoubleCoda = header.toDoubleCoda || navigation.toCoda == 2;
        header.fine = header.fine || navigation.fine;
        if (navigation.jump == JumpTo::None) {
            return;
        }
        if (navigation.then) {
            if (header.jump != JumpTo::None &&
                (header.jump != navigation.jump ||
                 (!jumpEndOpen_ && header.jumpThen != *navigation.then))) {
                warn("two jumps in one measure: the last one kept", index);
            }
            header.jumpThen = *navigation.then;
            jumpEndOpen_ = false;
        } else if (header.jump != navigation.jump) {
            if (header.jump != JumpTo::None) {
                warn("two jumps in one measure: the last one kept", index);
            }
            header.jumpThen = JumpThen::End;
            jumpEndOpen_ = true;
        }
        header.jump = navigation.jump;
    }

    // A jump read from <sound> alone says where it goes, not where it ends:
    // al Coda when the song has a To Coda, al Fine when it has a Fine.
    void endOpenJumps() {
        const auto has = [&](bool MeasureHeader::* flag) {
            return std::ranges::any_of(score_.headers,
                                       [&](const MeasureHeader& header) { return header.*flag; });
        };
        JumpThen then = JumpThen::End;
        if (has(&MeasureHeader::toCoda)) {
            then = JumpThen::Coda;
        } else if (has(&MeasureHeader::toDoubleCoda)) {
            then = JumpThen::DoubleCoda;
        } else if (has(&MeasureHeader::fine)) {
            then = JumpThen::Fine;
        }
        for (const std::size_t m : openJumps_) {
            score_.headers[m].jumpThen = then;
        }
    }

    // Repeats and alternate endings belong to the measure header, which the
    // first part writes; the other parts repeat them.
    void readBarline(pugi::xml_node barline, std::size_t index, MeasureHeader& header) {
        if (first_) {
            readRepeats(barline, index, header);
            readDoubleBar(barline, index, header);
        }
        if (barline.child("fermata")) {
            warn("fermatas dropped", index);
        }
        if (first_) {
            // <segno/> and <coda/>, named for playback by the attributes.
            Navigation navigation;
            if (barline.child("segno") || barline.attribute("segno")) {
                navigation.segno = signKind(barline.attribute("segno").value(), "segno-segno");
            }
            if (barline.child("coda") || barline.attribute("coda")) {
                navigation.coda = signKind(barline.attribute("coda").value(), "double-coda");
            }
            navigate(header, navigation, index);
        }
    }

    /// A light-light barline (ADR-0103): on the right of measure `index`, or
    /// on its left for the measure before.
    void readDoubleBar(pugi::xml_node barline, std::size_t index, MeasureHeader& header) {
        if (textOf(barline.child("bar-style")) != "light-light") {
            return;
        }
        const std::string_view location = barline.attribute("location").value();
        if (location == "left") {
            if (index > 0 && index <= score_.headers.size()) {
                score_.headers[index - 1].doubleBar = true;
            }
        } else if (location.empty() || location == "right") {
            header.doubleBar = true;
        }
    }

    void readRepeats(pugi::xml_node barline, std::size_t index, MeasureHeader& header) {
        if (const pugi::xml_node repeat = barline.child("repeat")) {
            if (repeat.attribute("direction").value() == std::string_view("backward")) {
                header.repeatTimes = static_cast<std::uint8_t>(
                    std::clamp(repeat.attribute("times").as_int(2), 2, 255));
            } else {
                header.repeatStart = true;
            }
        }
        if (const pugi::xml_node ending = barline.child("ending")) {
            // number="1, 2": the times through the repeat that play it.
            std::uint8_t times = 0;
            std::string_view numbers = ending.attribute("number").value();
            while (!numbers.empty()) {
                const std::size_t at = numbers.find_first_of(", ");
                const std::string_view number = numbers.substr(0, at);
                numbers =
                    at == std::string_view::npos ? std::string_view{} : numbers.substr(at + 1);
                int time = 0;
                const auto [end, error] =
                    std::from_chars(number.data(), number.data() + number.size(), time);
                if (number.empty()) {
                    continue;
                }
                if (error != std::errc{} || end != number.data() + number.size() || time < 1 ||
                    time > MeasureHeader::kMaxEnding) {
                    warn("alternate endings after the eighth time dropped", index);
                    continue;
                }
                times = static_cast<std::uint8_t>(times | (1U << (time - 1)));
            }
            if (isType(ending, "start")) {
                ending_ = times;
                endingStops_ = false;
            } else {
                ending_ = ending_ != 0 ? ending_ : times;
                endingStops_ = true;
            }
        }
    }

    // ---- Notes ----------------------------------------------------------------------

    std::optional<Event> readNote(const NoteParts& parts, const Fraction& onset,
                                  const Fraction& length, std::size_t index,
                                  std::vector<DynamicMark>& dynamics) {
        const bool chord = parts.chord;
        Event event;
        event.onset = onset;
        event.length = length;
        event.tolerance = oneDivision_;
        event.chord = chord;
        event.written = writtenDuration(parts);
        const StaffMap map = staffFor(parts.staff.text().as_int(1));
        event.staff = map.staff;
        event.tab = map.tab;
        event.voice = textView(parts.voice);
        if (event.voice.empty()) {
            event.voice = "1";
        }
        readLyrics(parts.lyric, event, index);
        readFermata(parts.notations, event);
        if (parts.rest) {
            event.measureRest = parts.rest.attribute("measure").as_bool();
            return event;
        }

        Note note;
        if (parts.pitch) {
            const double alter = numberIn(parts.pitch.child("alter"), -3.0, 3.0);
            if (std::abs(alter - std::round(alter)) > 0.001) {
                warn("quarter tones rounded to semitones", index);
            }
            const auto sounding = soundingPitch(parts.pitch);
            if (!sounding) {
                warn("notes outside the MIDI range dropped", index);
                return chord ? std::nullopt : std::optional<Event>(std::move(event));
            }
            note.pitch = *sounding;
        } else if (parts.unpitched) {
            const auto key = drumKey(parts.instrument, parts.unpitched, parts.notehead, index);
            if (!key) {
                return chord ? std::nullopt : std::optional<Event>(std::move(event));
            }
            note = core::drumNoteOfKey(*key);
        } else {
            return event; // no pitch: keep the time as a rest
        }
        readMarks(parts, event, note, index, dynamics);
        event.note = std::move(note);
        return event;
    }

    /// The longest fermata of the note's or rest's notations (ADR-0085).
    static void readFermata(pugi::xml_node first, Event& event) {
        for (pugi::xml_node notations = first; notations;
             notations = notations.next_sibling("notations")) {
            for (pugi::xml_node fermata : notations.children("fermata")) {
                event.beatEffects.fermata = std::max(event.beatEffects.fermata, fermataOf(fermata));
            }
        }
    }

    // ---- Lyrics (ADR-0084) ----------------------------------------------------------

    static constexpr std::size_t kMaxVerses = core::kMaxVerses;

    /// The syllable of each verse sung on the note: the first printed <lyric>
    /// of the verse that has text.
    void readLyrics(pugi::xml_node first, Event& event, std::size_t index) {
        for (pugi::xml_node lyric = first; lyric; lyric = lyric.next_sibling("lyric")) {
            if (!lyric.attribute("print-object").as_bool(true)) {
                continue;
            }
            std::optional<Syllable> syllable = syllableOf(lyric);
            if (!syllable) {
                continue;
            }
            const std::optional<std::size_t> verse = verseOf(lyric.attribute("number").value());
            if (!verse) {
                warn("verses after the 16th dropped", index);
                continue;
            }
            if (*verse >= event.lyrics.size()) {
                event.lyrics.resize(*verse + 1);
            }
            if (event.lyrics[*verse].text.empty()) {
                event.lyrics[*verse] = std::move(*syllable);
            }
        }
    }

    /// A lyric's verse: number n from 1 to 16 is verse n (index n - 1), no
    /// number verse 1, a name its place among the names the part uses.
    std::optional<std::size_t> verseOf(std::string_view number) {
        if (number.empty()) {
            return 0;
        }
        std::size_t value = 0;
        const char* end = number.data() + number.size();
        if (const auto read = std::from_chars(number.data(), end, value);
            read.ec == std::errc{} && read.ptr == end) {
            if (value > kMaxVerses) {
                return std::nullopt;
            }
            return std::max<std::size_t>(value, 1) - 1;
        }
        const auto found = std::ranges::find(verseNames_, number);
        if (found != verseNames_.end()) {
            return static_cast<std::size_t>(found - verseNames_.begin());
        }
        if (verseNames_.size() == kMaxVerses) {
            return std::nullopt;
        }
        verseNames_.emplace_back(number);
        return verseNames_.size() - 1;
    }

    /// A <lyric>'s syllable: its texts joined by their elisions ("‿" when the
    /// file leaves the symbol to the reader), joined to the next syllable after
    /// a begin or middle one or when typed with a hyphen, held by <extend>;
    /// none without text.
    static std::optional<Syllable> syllableOf(pugi::xml_node lyric) {
        Syllable syllable;
        std::string_view syllabic;
        for (pugi::xml_node child : lyric.children()) {
            const std::string_view name = child.name();
            if (name == "syllabic") {
                syllabic = textView(child);
            } else if (name == "text") {
                syllable.text += textView(child);
            } else if (name == "elision") {
                const std::string_view symbol = textView(child);
                syllable.text += symbol.empty() ? "‿"sv : symbol;
            } else if (name == "extend") {
                const std::string_view type = child.attribute("type").value();
                syllable.extend = type.empty() || type == "start";
            } else if (name == "end-line" || name == "end-paragraph") { // ADR-0480
                syllable.lineEnd = true;
            }
        }
        // As in song.json, a syllable's text never ends with its own extender
        // or hyphen.
        std::string& text = syllable.text;
        if (text.size() > 1 && text.ends_with('_')) {
            text.pop_back();
            syllable.extend = true;
        }
        if (text.size() > 1 && text.ends_with('-')) {
            text.pop_back();
            syllable.hyphen = true;
        }
        syllable.hyphen = syllable.hyphen || syllabic == "begin" || syllabic == "middle";
        if (text.empty()) {
            return std::nullopt;
        }
        return syllable;
    }

    /// The marks a chord note, or the copy of a note on a TAB staff, gives its
    /// beat: a fermata or a breath mark stronger than the beat's, and tremolo
    /// picking, an arpeggio, a pick stroke or a tap the beat has none of.
    static void addBeatEffects(BeatEffects& beat, const BeatEffects& note) {
        beat.fermata = std::max(beat.fermata, note.fermata);
        beat.breath = std::max(beat.breath, note.breath);
        if (!beat.tremoloPicking) {
            beat.tremoloPicking = note.tremoloPicking;
        }
        if (beat.strum == Strum::None) {
            beat.strum = note.strum;
            beat.strumStyle = note.strumStyle;
        }
        beat.golpe = beat.golpe || note.golpe;
        beat.buzzRoll = beat.buzzRoll || note.buzzRoll;
        if (beat.pickStroke == PickStroke::None) {
            beat.pickStroke = note.pickStroke;
        }
        if (beat.bassTechnique == BassTechnique::None) {
            beat.bassTechnique = note.bassTechnique;
        }
        if (beat.wah == Wah::None) {
            beat.wah = note.wah;
        }
    }

    /// A chord note's syllables go on its beat where their verse sings nothing yet.
    static void addLyrics(Beat& beat, std::vector<Syllable>& lyrics) {
        if (lyrics.empty()) {
            return;
        }
        std::vector<Syllable> verses = beat.lyrics ? *beat.lyrics : std::vector<Syllable>{};
        if (verses.size() < lyrics.size()) {
            verses.resize(lyrics.size());
        }
        for (std::size_t v = 0; v < lyrics.size(); ++v) {
            if (verses[v].text.empty()) {
                verses[v] = std::move(lyrics[v]);
            }
        }
        beat.lyrics = SharedOptional(std::move(verses));
    }

    static std::optional<Duration> writtenDuration(const NoteParts& parts) {
        const auto value = noteValueOf(textView(parts.type));
        if (!value) {
            return std::nullopt;
        }
        const int dotCount = std::min(parts.dots, Duration::kMaxDots);
        Tuplet tuplet;
        if (const pugi::xml_node modification = parts.timeModification) {
            const int actual = modification.child("actual-notes").text().as_int(0);
            const int normal = modification.child("normal-notes").text().as_int(0);
            if (actual >= 1 && actual <= Tuplet::kMaxCount && normal >= 1 &&
                normal <= Tuplet::kMaxCount) {
                tuplet = Tuplet(actual, normal);
            }
        }
        return Duration(*value, dotCount, tuplet);
    }

    /// Written pitch + transposition, spelled with the transposition's steps.
    [[nodiscard]] std::optional<Pitch> soundingPitch(pugi::xml_node pitch) {
        const auto step = stepOf(textView(pitch.child("step")));
        if (!step) {
            return std::nullopt;
        }
        const int alter = roundedIn(pitch.child("alter"), -3, 3);
        const int octave = intIn(pitch.child("octave"), 4, -2, 10);
        const Transposition& transposition = layout_.transposition;
        const int midi = midiOf(*step, alter, octave) + transposition.semitones();
        if (!core::isMidi(midi)) {
            return std::nullopt;
        }
        const int diatonic = octave * 7 + static_cast<int>(*step) + transposition.steps();
        int newOctave = diatonic / 7;
        int newStep = diatonic % 7;
        if (newStep < 0) {
            newStep += 7;
            --newOctave;
        }
        const auto spelledStep = static_cast<Step>(newStep);
        const int newAlter = midi - midiOf(spelledStep, 0, newOctave);
        if (newAlter >= Pitch::kMinAlter && newAlter <= Pitch::kMaxAlter) {
            return Pitch(spelledStep, newAlter, newOctave);
        }
        return concertKey_.spell(midi);
    }

    std::optional<int> drumKey(pugi::xml_node instrument, pugi::xml_node unpitched,
                               pugi::xml_node notehead, std::size_t index) {
        if (instrument) {
            const std::string_view id = instrument.attribute("id").value();
            for (const auto& [instrumentId, key] : info_.drumKeys) {
                if (instrumentId == id) {
                    return key;
                }
            }
        } else if (!info_.drumKeys.empty()) {
            return info_.drumKeys.front().second;
        }
        // No MIDI key: the stroke written at that staff position and head, the
        // inverse of core's row for a stroke (ADR-0470).
        const auto step = stepOf(textOf(unpitched.child("display-step")));
        const int octave = intIn(unpitched.child("display-octave"), 4, -1, 9);
        const std::string_view shape = textView(notehead);
        const core::DrumHead head = shape == "x"          ? core::DrumHead::X
                                    : shape == "diamond"  ? core::DrumHead::Diamond
                                    : shape == "circle-x" ? core::DrumHead::CircleX
                                                          : core::DrumHead::Normal;
        const int diatonic = octave * 7 + static_cast<int>(step.value_or(Step::C));
        warn("drum notes without a MIDI key placed by their staff position", index);
        if (const int key = core::drumIdAt(detail::kDrumTopLineDiatonic - diatonic, head);
            key >= 0) {
            return key;
        }
        // No stroke is written there: keep the staff position as the pitch.
        const int midi = midiOf(step.value_or(Step::C), 0, octave);
        if (!core::isMidi(midi)) {
            return std::nullopt;
        }
        return midi;
    }

    void readMarks(const NoteParts& parts, Event& event, Note& note, std::size_t index,
                   std::vector<DynamicMark>& dynamics) {
        NoteEffects& fx = note.effects;
        if (const pugi::xml_node head = parts.notehead) {
            if (!isPercussion() && textView(head) == "x") {
                fx.deadNote = true;
            }
            if (head.attribute("parentheses").as_bool()) {
                fx.ghost = true;
            }
        }
        fx.tiedFromPrevious = parts.tieStop;
        fx.palmMute = parts.palmMute;
        if (parts.velocity) {
            fx.velocity = {.mode = VelocityMode::Value, .value = *parts.velocity};
        }

        std::optional<int> string;
        std::optional<int> fret;
        std::vector<Bend> bends;
        for (pugi::xml_node notations = parts.notations; notations;
             notations = notations.next_sibling("notations")) {
            for (pugi::xml_node mark : notations.children()) {
                const std::string_view name = mark.name();
                if (name == "tied") {
                    if (isType(mark, "stop")) {
                        fx.tiedFromPrevious = true;
                    } else if (isType(mark, "let-ring")) {
                        fx.letRing = true;
                    }
                } else if (name == "slur") {
                    // From its start to its stop (ADR-0086); "continue" changes nothing.
                    if (isType(mark, "start") || isType(mark, "stop")) {
                        event.slurs.push_back(SlurMark{.number = mark.attribute("number").as_int(1),
                                                       .start = isType(mark, "start")});
                    }
                } else if (name == "slide" || name == "glissando") {
                    if (isType(mark, "start")) {
                        fx.slideOut = SlideOut::Legato;
                    }
                } else if (name == "arpeggiate") {
                    // Rolled upwards is played like a downstroke (low strings first).
                    event.beatEffects.strum =
                        mark.attribute("direction").value() == "down"sv ? Strum::Up : Strum::Down;
                    event.beatEffects.strumStyle = strumStyleIn(notations);
                } else if (name == "dynamics") {
                    readDynamics(mark, event.onset, event.staff, dynamics, index);
                } else if (name == "technical") {
                    readTechnical(mark, event, note, string, fret, bends, index);
                } else if (name == "articulations") {
                    readArticulations(mark, event, fx, index);
                } else if (name == "ornaments") {
                    readOrnaments(mark, event, note, index);
                }
            }
        }
        if (string || fret) {
            if (string && fret && *string >= 1 && *string <= Tuning::kMaxStrings && *fret >= 0 &&
                *fret <= Tuning::kMaxFret) {
                note.position = FretPosition{.string = static_cast<std::int8_t>(*string),
                                             .fret = static_cast<std::int8_t>(*fret)};
            } else if (!isPercussion()) {
                warn("string and fret off the neck dropped", index);
            }
        }
        if (fx.harmonic.kind == HarmonicKind::Natural) {
            fx.harmonic.fretTenths =
                static_cast<std::int16_t>(note.position ? note.position->fret * 10 : 120);
        }
        if (!bends.empty()) {
            fx.bend = bendCurveOf(bends);
        }
        if ((parts.attack != nullptr || parts.release != nullptr) && !parts.grace &&
            event.length > Fraction(0)) {
            const std::optional<double> releaseDivs =
                parts.release != nullptr ? noteTimingDivisions(parts.release) : std::nullopt;
            const std::int64_t releaseTicks =
                releaseDivs ? musicXmlTimingDeltaTicks(*releaseDivs, divisions_) : 0;
            if (releaseTicks != 0) {
                eventReleases_.push_back(
                    EventRelease{.eventIndex = events_.size(), .releaseTicks = releaseTicks});
                hasCustomTiming_ = true;
            }
            if (!fx.tiedFromPrevious) {
                const std::optional<double> attackDivs =
                    parts.attack != nullptr ? noteTimingDivisions(parts.attack) : std::nullopt;
                const std::int64_t rawStart =
                    attackDivs ? musicXmlTimingDeltaTicks(*attackDivs, divisions_) : 0;
                const std::int64_t startOffset =
                    std::clamp<std::int64_t>(rawStart, -core::NoteTiming::kMaxStartOffset,
                                             core::NoteTiming::kMaxStartOffset);
                const Fraction writtenLength =
                    event.written ? event.written->length() : event.length;
                const std::int64_t writtenTicks = ticksOf(writtenLength);
                fx.timing = core::NoteTiming{
                    .startOffset = static_cast<std::int16_t>(startOffset),
                    .playedLength = playedLengthTicks(writtenTicks, startOffset, releaseTicks),
                };
                if (fx.timing.isCustom()) {
                    hasCustomTiming_ = true;
                }
            }
        }
    }

    /// How the hand goes over an <arpeggiate> of `notations` (ADR-0478): string
    /// by string unless a mark beside it says otherwise.
    static core::StrumStyle strumStyleIn(pugi::xml_node notations) {
        for (const pugi::xml_node other : notations.children("other-notation")) {
            if (const auto style = detail::valueNamed(detail::kStrumStyles, textView(other))) {
                return *style;
            }
        }
        return core::StrumStyle::Arpeggio;
    }

    /// Whether a direction plucks the strings or bows them again (ADR-0478): by
    /// its words, else by its <sound>.
    [[nodiscard]] core::Pizzicato pizzicatoOf(std::string_view words,
                                              pugi::xml_node direction) const {
        const std::string_view word = trim(words);
        if (word == "pizz." || word == "pizz" || word == "pizzicato") {
            return core::Pizzicato::Pizzicato;
        }
        if (word == "arco") {
            return core::Pizzicato::Arco;
        }
        if (const pugi::xml_attribute sound = direction.child("sound").attribute("pizzicato");
            sound && word.empty()) {
            return sound.as_bool() ? core::Pizzicato::Pizzicato : core::Pizzicato::Arco;
        }
        return core::Pizzicato::None;
    }

    /// Adds what a <dynamics> sets at `onset`: a level from there on, an accent
    /// (sf, sfz, fp and the like) on that beat alone (ADR-0478), or both. Its
    /// words have no place in the model and are reported (ADR-0279).
    void readDynamics(pugi::xml_node dynamics, const Fraction& onset,
                      std::optional<std::size_t> staff, std::vector<DynamicMark>& marks,
                      std::size_t index) {
        std::optional<Dynamic> level;
        core::Stress stress = core::Stress::None;
        for (pugi::xml_node mark : dynamics.children()) {
            if (mark.type() != pugi::node_element) {
                continue;
            }
            if (const auto dynamic = detail::dynamicNamed(mark.name())) {
                level = level.value_or(*dynamic);
            } else if (const auto accent = detail::valueNamed(detail::kStresses, mark.name())) {
                stress = *accent;
            } else {
                warn("dynamics other than ppp to fff and accents dropped", index);
            }
        }
        if (level || stress != core::Stress::None) {
            marks.push_back(
                DynamicMark{.onset = onset, .staff = staff, .dynamic = level, .stress = stress});
        }
    }

    void readTechnical(pugi::xml_node technical, Event& event, Note& note,
                       std::optional<int>& string, std::optional<int>& fret,
                       std::vector<Bend>& bends, std::size_t index) {
        NoteEffects& fx = note.effects;
        // On the hi-hat "o", "+" and their half are strokes of their own.
        const bool hiHat = isPercussion() && core::drumSound(core::drumId(note)).piece == 42;
        bool fingered = false; // a second fingering is a substitution or an alternative
        bool plucked = false;
        for (pugi::xml_node mark : technical.children()) {
            const std::string_view name = mark.name();
            if (name == "fingering" || name == "pluck") { // ADR-0093
                const std::string_view text = textView(mark);
                const bool fingering = name == "fingering";
                if (const auto hand =
                        fingering ? detail::valueNamed(detail::kStickings, text) : std::nullopt) {
                    fx.sticking = *hand; // ADR-0478: no finger is an R or an L
                    continue;
                }
                const std::optional<Finger> finger =
                    fingering
                        ? fingerOfText(text, layout_.instrument.kind == InstrumentKind::Fretted)
                        : pluckOfText(text);
                if (!finger || (fingering ? fingered : plucked)) {
                    warn(fingering
                             ? LossPhrase{"fingerings other than one finger dropped"}
                             : LossPhrase{"plucking fingers other than p, i, m, a and c dropped"},
                         index);
                } else if (fingering) {
                    fx.fingering = *finger;
                } else {
                    fx.pluck = *finger;
                }
                (fingering ? fingered : plucked) = true;
            } else if (name == "string") {
                string = mark.text().as_int(0);
            } else if (name == "fret") {
                fret = mark.text().as_int(-1);
            } else if (name == "hammer-on" || name == "pull-off") {
                if (isType(mark, "stop")) {
                    fx.legatoFromPrevious = true;
                }
            } else if (name == "bend") {
                bends.push_back(Bend{.cents = static_cast<int>(std::lround(
                                         numberIn(mark.child("bend-alter"), -24.0, 24.0) * 100.0)),
                                     .preBend = static_cast<bool>(mark.child("pre-bend")),
                                     .release = static_cast<bool>(mark.child("release"))});
            } else if (name == "harmonic") {
                fx.harmonic = mark.child("artificial")
                                  ? Harmonic{.kind = HarmonicKind::Artificial, .fretTenths = 120}
                                  : Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 0};
            } else if (name == "tap") {
                // The beat's (ADR-0060), with either hand (ADR-0478).
                event.beatEffects.bassTechnique = mark.attribute("hand").value() == "left"sv
                                                      ? BassTechnique::LeftTap
                                                      : BassTechnique::Tap;
            } else if (name == "golpe") {
                event.beatEffects.golpe = true;
            } else if (hiHat && (name == "open" || name == "stopped" || name == "half-open" ||
                                 name == "half-muted")) {
                const core::Note struck = core::drumNote(name == "open"      ? 46
                                                         : name == "stopped" ? 42
                                                                             : 92);
                note.pitch = struck.pitch;
                note.drumArticulation = struck.drumArticulation;
            } else if (name == "open" || name == "stopped") {
                // "o" and "+", the wah pedal's marks (ADR-0429).
                event.beatEffects.wah = name == "open" ? Wah::Open : Wah::Closed;
            } else if (const auto stroke = detail::valueNamed(detail::kPickStrokes, name)) {
                event.beatEffects.pickStroke = *stroke;
            } else if (mark.type() == pugi::node_element) {
                warn("technical marks other than fingers, string and fret, hammer-ons, pull-offs, "
                     "bends, harmonics, taps, golpes, wah marks and pick strokes dropped",
                     index);
            }
        }
    }

    void readArticulations(pugi::xml_node articulations, Event& event, NoteEffects& fx,
                           std::size_t index) {
        for (pugi::xml_node mark : articulations.children()) {
            if (const detail::ArticulationMark* known = detail::articulationNamed(mark.name())) {
                detail::addMark(*known, fx, event.beatEffects.breath);
            } else {
                warn("articulations other than staccato, tenuto, accents and breaths dropped",
                     index);
            }
        }
    }

    void readOrnaments(pugi::xml_node ornaments, Event& event, Note& note, std::size_t index) {
        NoteEffects& fx = note.effects;
        // A trill's wavy line is the trill's, not a vibrato (ADR-0090), unless it
        // is drawn as a guitar's vibrato stroke.
        const bool trill = static_cast<bool>(ornaments.child("trill-mark"));
        std::optional<int> otherAlter; // from an accidental mark: the other note's
        for (pugi::xml_node mark : ornaments.children()) {
            const std::string_view name = mark.name();
            if (name == "trill-mark") {
                continue;
            }
            if (name == "accidental-mark") {
                if (trill) {
                    otherAlter = accidentalAlter(textView(mark));
                }
                continue;
            }
            if (name == "tremolo") {
                const std::string_view type = mark.attribute("type").value();
                if (type.empty() || type == "single") {
                    event.beatEffects.tremoloPicking = detail::tremoloSpeed(mark.text().as_int(3));
                } else if (type == "unmeasured") {
                    event.beatEffects.buzzRoll = true; // ADR-0478
                } else {
                    warn("tremolos between notes dropped", index);
                }
            } else if (const auto ornament = detail::valueNamed(detail::kOrnaments, name)) {
                fx.ornament = *ornament; // ADR-0091
            } else if (name == "wavy-line") {
                const std::string_view glyph = mark.attribute("smufl").value();
                const bool wide = glyph == detail::kWideVibratoGlyph;
                if (isType(mark, "start") && (!trill || wide || glyph == detail::kVibratoGlyph)) {
                    fx.vibrato = wide ? Vibrato::Wide : Vibrato::Slight;
                }
            } else {
                warn("ornaments dropped", index);
            }
        }
        if (trill) {
            // To the next step of the key unless an accidental mark says
            // otherwise, at thirty-seconds.
            int semitones = core::semitonesToNextStep(note.pitch, concertKey_);
            // An accidental mark spells the step above the note as written,
            // so the interval holds for a transposing part as well.
            const pugi::xml_node pitch = ornaments.parent().parent().child("pitch");
            const auto step = stepOf(textView(pitch.child("step")));
            if (otherAlter && step) {
                const int alter = roundedIn(pitch.child("alter"), -3, 3);
                const int octave = intIn(pitch.child("octave"), 4, -2, 10);
                const int next = (static_cast<int>(*step) + 1) % 7;
                semitones = detail::midiOf(next, *otherAlter, next == 0 ? octave + 1 : octave) -
                            midiOf(*step, alter, octave);
            }
            if (semitones > 0 && semitones <= Trill::kMaxSemitones) {
                fx.trill = Trill{.semitones = static_cast<std::int8_t>(semitones)};
            } else {
                warn("trills to an unusual note dropped", index);
            }
        }
    }

    // The alteration an accidental mark writes; nullopt for one it does not.
    static std::optional<int> accidentalAlter(std::string_view text) {
        if (text == "sharp") {
            return 1;
        }
        if (text == "natural") {
            return 0;
        }
        if (text == "flat") {
            return -1;
        }
        if (text == "double-sharp" || text == "sharp-sharp") {
            return 2;
        }
        if (text == "flat-flat") {
            return -2;
        }
        return std::nullopt;
    }

    // ---- Building voices ---------------------------------------------------------

    /// The model voice of a MusicXML voice on a staff, numbered in order of
    /// appearance; nullopt past the fourth.
    std::optional<std::size_t> voiceSlot(std::size_t staff, const std::string& voice,
                                         std::size_t index) {
        auto& ids = voiceIds_[staff];
        if (const auto found = std::ranges::find(ids, voice); found != ids.end()) {
            return static_cast<std::size_t>(std::distance(ids.begin(), found));
        }
        if (ids.size() == Measure::kMaxVoices) {
            warn("notes in a fifth voice on a staff dropped", index);
            return std::nullopt;
        }
        ids.push_back(voice);
        return ids.size() - 1;
    }

    struct Placed {
        std::size_t staff = 0;
        std::size_t voice = 0;
        std::size_t beat = 0;
        std::size_t note = 0;
        Fraction onset{};
        int midi = 0;
        bool merged = false;
    };

    struct EventRelease {
        std::size_t eventIndex = 0;
        std::int64_t releaseTicks = 0;
    };

    struct PendingRelease {
        std::size_t measure = 0;
        std::size_t staff = 0;
        std::size_t voice = 0;
        std::size_t beat = 0;
        std::size_t note = 0;
        std::int64_t releaseTicks = 0;
    };

    /// A grace note: a new grace of its voice, or a note of the one before it
    /// when it is a chord. A slashed grace (an acciaccatura) or one taking time
    /// from the note before is played before the beat; the others on it.
    void readGrace(const NoteParts& parts, const Fraction& cursor, std::size_t index,
                   std::vector<DynamicMark>& dynamics) {
        auto event = readNote(parts, cursor, Fraction(0), index, dynamics);
        if (!event || !event->note) {
            return; // a grace rest means nothing
        }
        if (!event->lyrics.empty()) {
            warn("lyrics on grace notes dropped", index);
        }
        for (SlurMark& slur : event->slurs) {
            slur.grace = true;
        }
        auto& pending = pendingGraces_;
        if (parts.chord && !pending.empty() && pending.back().tab == event->tab &&
            pending.back().voice == event->voice) {
            if (pending.back().staff != event->staff) {
                warn(kChordStaffMoved, index);
            }
            budget_.shared().checkNotesPerBeat(pending.back().grace.notes.size() + 1);
            budget_.addNotes(1);
            pending.back().grace.notes.push_back(std::move(*event->note));
            pending.back().slurs.insert(pending.back().slurs.end(), event->slurs.begin(),
                                        event->slurs.end());
            return;
        }
        budget_.addBeats(1);
        budget_.addNotes(1);
        const bool before = parts.grace.attribute("slash").as_string() == "yes"sv ||
                            parts.grace.attribute("steal-time-previous");
        pending.push_back(PendingGrace{
            .staff = event->staff,
            .tab = event->tab,
            .voice = std::move(event->voice),
            .grace = Grace{.duration = event->written.value_or(Duration(NoteValue::Eighth)),
                           .notes = {std::move(*event->note)},
                           .onBeat = !before},
            .slurs = std::move(event->slurs)});
    }

    /// Moves the grace notes waiting in the event's voice onto it.
    void takeGraces(Event& event) {
        auto& pending = pendingGraces_;
        if (pending.empty()) {
            return;
        }
        const auto mine = [&event](const PendingGrace& grace) {
            return grace.staff == event.staff && grace.tab == event.tab &&
                   grace.voice == event.voice;
        };
        std::vector<SlurMark> slurs;
        for (PendingGrace& grace : pending) {
            if (mine(grace)) {
                event.graces.push_back(std::move(grace.grace));
                slurs.insert(slurs.end(), grace.slurs.begin(), grace.slurs.end());
            }
        }
        std::erase_if(pending, mine);
        if (!slurs.empty()) {
            slurs.insert(slurs.end(), event.slurs.begin(), event.slurs.end());
            event.slurs = std::move(slurs);
        }
    }

    /// Opens and closes the slurs marked on an event placed on `beat` of voice
    /// `voice` of `staff` in measure `measure` (ADR-0086). The marks of its
    /// grace notes come first, and stops before starts, so a note that ends
    /// one slur and starts the next joins them. A slur goes on one voice, and
    /// one from a grace note to its own beat is dropped.
    void slurAt(const Event& event, std::size_t staff, std::size_t voice, std::size_t beat,
                std::size_t measure) {
        if (event.slurs.empty()) {
            return;
        }
        for (const bool grace : {true, false}) {
            for (const bool start : {false, true}) {
                for (const SlurMark& mark : event.slurs) {
                    if (mark.grace != grace || mark.start != start) {
                        continue;
                    }
                    const SlurEnd here{.measure = measure,
                                       .staff = staff,
                                       .voice = voice,
                                       .beat = beat,
                                       .grace = grace};
                    if (start) {
                        openSlurs_.insert_or_assign(mark.number, here);
                        continue;
                    }
                    const auto open = openSlurs_.find(mark.number);
                    if (open == openSlurs_.end()) {
                        continue; // its start was dropped with its note
                    }
                    const SlurEnd from = open->second;
                    openSlurs_.erase(open);
                    if (from.staff != staff || from.voice != voice) {
                        warn("slurs between voices dropped", measure);
                    } else if (from.measure == measure && from.beat == beat) {
                        if (from.grace || grace) {
                            warn("slurs on grace notes dropped", measure);
                        }
                    } else {
                        slurs_.emplace_back(from, here);
                    }
                }
            }
        }
    }

    /// Slurs every beat from each slur's start to the beat before its stop,
    /// across barlines, once the part is read (ADR-0086).
    void endSlurs() {
        for (const auto& [from, to] : slurs_) {
            std::vector<Measure>& staff = measures_[from.staff];
            for (std::size_t m = from.measure; m <= to.measure && m < staff.size(); ++m) {
                std::vector<Beat>& beats = staff[m].voices[from.voice].beats;
                const std::size_t first = m == from.measure ? from.beat : 0;
                const std::size_t last =
                    m == to.measure ? std::min(to.beat, beats.size()) : beats.size();
                for (std::size_t b = first; b < last; ++b) {
                    beats[b].effects.slur = true;
                }
            }
        }
        for (const auto& [number, open] : openSlurs_) {
            warn("slurs without an end dropped", open.measure);
        }
        slurs_.clear();
        openSlurs_.clear();
    }

    void build(std::size_t index, std::vector<Event>& events, std::vector<DynamicMark>& dynamics,
               std::vector<SpanMark>& hairpins, const TimeSignature& time) {
        const std::size_t staffCount = layout_.staves.size();
        std::vector<Measure> built(staffCount);
        auto& ends = ends_;
        auto& dropped = dropped_;
        auto& placed = placed_;
        ends.assign(staffCount, {});
        dropped.assign(staffCount, {});
        placed.clear();

        // First pass: the voice of each event, then storage for every beat and
        // chord is reserved once instead of grown note by note.
        auto& slots = slots_;
        auto& chordSizes = chordSizes_;
        slots.assign(events.size(), kNoSlot);
        chordSizes.assign(events.size(), 1);
        std::vector<std::array<std::size_t, Measure::kMaxVoices>> beatCounts(staffCount);
        std::size_t head = kNoSlot; // the last note that is not a later one of a chord
        for (std::size_t e = 0; e < events.size(); ++e) {
            Event& event = events[e];
            if (event.tab) {
                continue;
            }
            if (event.chord) {
                // A chord's notes go with its first one, though one may be written
                // on another staff (a chord shared by the hands).
                if (head == kNoSlot || slots[head] == kNoSlot) {
                    continue;
                }
                if (event.staff != events[head].staff) {
                    warn(kChordStaffMoved, index);
                    event.staff = events[head].staff;
                }
                slots[e] = slots[head];
                ++chordSizes[head];
                continue;
            }
            head = e;
            if (const auto slot = voiceSlot(event.staff, event.voice, index)) {
                slots[e] = *slot;
                ++beatCounts[event.staff][*slot];
            }
        }
        for (std::size_t staff = 0; staff < staffCount; ++staff) {
            for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
                built[staff].voices[v].beats.reserve(beatCounts[staff][v]);
            }
        }

        std::ranges::stable_sort(dynamics, std::less<>{}, &DynamicMark::onset);
        const auto dynamicAt = [&](std::size_t staff, const Fraction& onset) {
            Dynamic dynamic = dynamics_[staff];
            for (const DynamicMark& mark : dynamics) {
                if (mark.onset > onset) {
                    break;
                }
                if (mark.dynamic && (!mark.staff || *mark.staff == staff)) {
                    dynamic = *mark.dynamic;
                }
            }
            return dynamic;
        };

        std::size_t relCursor = 0;
        std::size_t nextReleaseEvent =
            eventReleases_.empty() ? kNoSlot : eventReleases_[0].eventIndex;
        std::vector<std::pair<std::size_t, std::size_t>> splitTails;
        for (std::size_t e = 0; e < events.size(); ++e) {
            if (e > nextReleaseEvent) [[unlikely]] {
                while (relCursor < eventReleases_.size() &&
                       eventReleases_[relCursor].eventIndex < e) {
                    ++relCursor;
                }
                nextReleaseEvent = relCursor < eventReleases_.size()
                                       ? eventReleases_[relCursor].eventIndex
                                       : kNoSlot;
            }
            Event& event = events[e];
            const std::optional<std::size_t> slot =
                slots[e] == kNoSlot ? std::nullopt : std::optional<std::size_t>(slots[e]);
            if (!slot) {
                continue;
            }
            Voice& voice = built[event.staff].voices[*slot];
            Fraction& end = ends[event.staff][*slot];
            bool& lastDropped = dropped[event.staff][*slot];
            if (event.note) {
                event.note->effects.dynamic = dynamicAt(event.staff, event.onset);
            }
            if (event.chord) {
                if (event.note && !lastDropped && !voice.beats.empty()) {
                    slurAt(event, event.staff, *slot, voice.beats.size() - 1, index);
                    Beat& beat = voice.beats.back();
                    budget_.shared().checkNotesPerBeat(beat.notes.size() + 1);
                    budget_.addNotes(1);
                    addLyrics(beat, event.lyrics);
                    addBeatEffects(beat.effects, event.beatEffects);
                    placed.push_back(Placed{.staff = event.staff,
                                            .voice = *slot,
                                            .beat = voice.beats.size() - 1,
                                            .note = beat.notes.size(),
                                            .onset = event.onset,
                                            .midi = event.note->pitch.midiNumber()});
                    if (e == nextReleaseEvent) [[unlikely]] {
                        pendingTieReleases_.push_back(PendingRelease{
                            .measure = index,
                            .staff = event.staff,
                            .voice = *slot,
                            .beat = voice.beats.size() - 1,
                            .note = beat.notes.size(),
                            .releaseTicks = eventReleases_[relCursor].releaseTicks,
                        });
                        ++relCursor;
                        nextReleaseEvent = relCursor < eventReleases_.size()
                                               ? eventReleases_[relCursor].eventIndex
                                               : kNoSlot;
                    }
                    beat.notes.push_back(std::move(*event.note));
                }
                continue;
            }
            lastDropped = false;
            if (!event.note && !event.written && event.onset.isZero() &&
                event.length == time.measureLength()) {
                event.measureRest = true; // a whole-measure rest without the attribute
            }
            if (event.measureRest && event.beatEffects.fermata == Fermata::None) {
                continue; // an empty voice is a measure rest; a held one is written out
            }

            const Fraction gap = event.onset - end;
            if (gap > Fraction(0) && gap >= event.tolerance) {
                if (const auto rests = restsFor(gap, event.written)) {
                    for (const Duration& rest : *rests) {
                        budget_.shared().checkBeatsPerVoice(voice.beats.size() + 1);
                        budget_.addBeats(1);
                        voice.beats.push_back(Beat{.duration = rest});
                    }
                    end += gap;
                } else {
                    warn("gaps off the 1/128 grid ignored", index);
                }
            } else if (gap < Fraction(0) && -gap >= event.tolerance) {
                warn("overlapping notes dropped", index);
                lastDropped = true;
                continue;
            }

            std::vector<Duration> pieces;
            if (event.written) {
                pieces.push_back(*event.written);
            } else if (auto split = plainParts(event.length); !split.empty()) {
                pieces = std::move(split);
            } else {
                warn("notes without a readable length dropped", index);
                lastDropped = true;
                continue;
            }
            for (std::size_t p = 0; p < pieces.size(); ++p) {
                budget_.shared().checkBeatsPerVoice(voice.beats.size() + 1);
                budget_.addBeats(1);
                Beat beat{.duration = pieces[p]};
                if (p == 0) {
                    slurAt(event, event.staff, *slot, voice.beats.size(), index);
                    beat.effects = event.beatEffects;
                    budget_.shared().checkGracesPerBeat(event.graces.size());
                    beat.graces = std::move(event.graces);
                    if (!event.lyrics.empty()) {
                        beat.lyrics = SharedOptional(std::move(event.lyrics));
                    }
                    for (Grace& grace : beat.graces) {
                        for (Note& note : grace.notes) {
                            note.effects.dynamic = dynamicAt(event.staff, event.onset);
                        }
                    }
                }
                if (event.note) {
                    budget_.shared().checkNotesPerBeat(1);
                    budget_.addNotes(1);
                    beat.notes.reserve(p == 0 ? chordSizes[e] : 1);
                    Note note = p + 1 < pieces.size() ? *event.note : std::move(*event.note);
                    if (p == 0) {
                        placed.push_back(Placed{.staff = event.staff,
                                                .voice = *slot,
                                                .beat = voice.beats.size(),
                                                .note = 0,
                                                .onset = event.onset,
                                                .midi = note.pitch.midiNumber()});
                        if (!eventReleases_.empty() && pieces.size() > 1) [[unlikely]] {
                            splitTails.emplace_back(placed.size() - 1,
                                                    voice.beats.size() + pieces.size() - 1);
                        }
                    } else { // a length written as tied notes
                        note.effects = NoteEffects{.velocity = note.effects.velocity,
                                                   .tiedFromPrevious = true,
                                                   .dynamic = note.effects.dynamic};
                    }
                    if (e == nextReleaseEvent && p + 1 == pieces.size()) [[unlikely]] {
                        pendingTieReleases_.push_back(PendingRelease{
                            .measure = index,
                            .staff = event.staff,
                            .voice = *slot,
                            .beat = voice.beats.size(),
                            .note = 0,
                            .releaseTicks = eventReleases_[relCursor].releaseTicks,
                        });
                        ++relCursor;
                        nextReleaseEvent = relCursor < eventReleases_.size()
                                               ? eventReleases_[relCursor].eventIndex
                                               : kNoSlot;
                    }
                    beat.notes.push_back(std::move(note));
                }
                end += pieces[p].length();
                voice.beats.push_back(std::move(beat));
            }
        }

        mergeTab(index, events, built, placed, splitTails);
        std::ranges::stable_sort(hairpins, std::less<>{}, &SpanMark::onset);
        for (std::size_t staff = 0; staff < staffCount; ++staff) {
            if (startTunings_[staff]) { // ADR-0201
                built[staff].tuning =
                    SharedOptional<Tuning>(*std::exchange(startTunings_[staff], std::nullopt));
            }
            if (!isPercussion()) {
                checkPositions(layout_.staves[staff], inForce_[staff], built[staff], index);
            }
            for (Voice& voice : built[staff].voices) {
                const VoiceFill fill = voiceFill(voice, time);
                if (fill == VoiceFill::Incomplete) {
                    const std::size_t before = voice.beats.size();
                    (void)fillWithRests(voice, time);
                    if (voice.beats.size() > before) {
                        budget_.shared().checkBeatsPerVoice(voice.beats.size());
                        budget_.addBeats(voice.beats.size() - before);
                    }
                } else if (fill == VoiceFill::Overfull) {
                    warn("voices longer than their measure kept as written", index);
                }
            }
            markStresses(built[staff], staff, dynamics, index);
            markHairpins(built[staff], staff, hairpins);
            markOttavas(built[staff], staff, hairpins);
        }
        for (std::size_t staff = 0; staff < staffCount; ++staff) {
            markPedals(built, staff, hairpins, index);
        }
        for (std::size_t staff = 0; staff < staffCount; ++staff) {
            measures_[staff].push_back(std::move(built[staff]));
        }
        for (const DynamicMark& mark : dynamics) {
            for (std::size_t staff = 0; staff < staffCount; ++staff) {
                if (mark.dynamic && (!mark.staff || *mark.staff == staff)) {
                    dynamics_[staff] = *mark.dynamic;
                }
            }
        }
    }

    /// The accents written with the dynamics go on the notes that start under
    /// them, of the first voice that has some there (ADR-0478).
    void markStresses(Measure& measure, std::size_t staff, const std::vector<DynamicMark>& marks,
                      std::size_t index) {
        for (const DynamicMark& mark : marks) {
            if (mark.stress == core::Stress::None || (mark.staff && *mark.staff != staff)) {
                continue;
            }
            bool found = false;
            for (Voice& voice : measure.voices) {
                Fraction at;
                for (Beat& beat : voice.beats) {
                    if (at >= mark.onset) {
                        if (at == mark.onset && !beat.isRest()) {
                            beat.effects.stress = mark.stress;
                            found = true;
                        }
                        break;
                    }
                    at += beat.duration.length();
                }
                if (found) {
                    break;
                }
            }
            if (!found) {
                warn("accents under no note dropped", index);
            }
        }
    }

    /// The wedges of a measure go on the beats of the staff's first voice that
    /// start under them; the hairpin in force carries over to the next measure.
    /// `marks` are in time order.
    void markHairpins(Measure& measure, std::size_t staff, const std::vector<SpanMark>& marks) {
        Hairpin& state = hairpins_[staff];
        auto mark = marks.begin();
        const auto passUntil = [&](const std::optional<Fraction>& at) {
            for (; mark != marks.end() && (!at || mark->onset <= *at); ++mark) {
                const auto* hairpin = std::get_if<Hairpin>(&mark->value);
                if (hairpin != nullptr && (!mark->staff || *mark->staff == staff)) {
                    state = *hairpin;
                }
            }
        };
        const auto voice =
            std::ranges::find_if(measure.voices, [](const Voice& v) { return !v.isEmpty(); });
        if (voice != measure.voices.end()) {
            Fraction at;
            for (Beat& beat : voice->beats) {
                passUntil(at);
                beat.effects.hairpin = state;
                at += beat.duration.length();
            }
        }
        passUntil(std::nullopt);
    }

    /// The octave lines of a measure (ADR-0089) go on the beats of every voice
    /// that start under them, rests too; the line in force carries over to the
    /// next measure. `marks` are in time order.
    void markOttavas(Measure& measure, std::size_t staff, const std::vector<SpanMark>& marks) {
        const auto pass = [staff](const SpanMark& mark, Ottava& state) {
            const auto* ottava = std::get_if<Ottava>(&mark.value);
            if (ottava != nullptr && (!mark.staff || *mark.staff == staff)) {
                state = *ottava;
            }
        };
        for (Voice& voice : measure.voices) {
            Ottava state = ottavas_[staff];
            auto mark = marks.begin();
            Fraction at;
            for (Beat& beat : voice.beats) {
                for (; mark != marks.end() && mark->onset <= at; ++mark) {
                    pass(*mark, state);
                }
                beat.effects.ottava = state;
                at += beat.duration.length();
            }
        }
        for (const SpanMark& mark : marks) {
            pass(mark, ottavas_[staff]);
        }
    }

    /// The pedal marks of a measure (ADR-0092) go on the beats of its staves
    /// that hold them as they are, those of `staff` before the others'
    /// (markPedalPresses()). A change, or a stop and a start together, lifts
    /// the pedal and presses it again. It carries over to the next measure.
    /// `marks` are in time order.
    void markPedals(std::vector<Measure>& built, std::size_t staff,
                    const std::vector<SpanMark>& marks, std::size_t index) {
        PedalState& state = pedals_[staff];
        std::vector<detail::PedalPress> presses;
        Fraction down; // where the pedal went down, when it is
        bool goesOn = state.goesOn;
        const auto liftAt = [&](const Fraction& up) {
            if (state.down && down < up) {
                presses.push_back({.down = down, .up = up, .goesOn = goesOn});
            }
        };
        for (const SpanMark& mark : marks) {
            const auto* pedal = std::get_if<Pedal>(&mark.value);
            if (pedal == nullptr || (mark.staff && *mark.staff != staff) ||
                (*pedal == Pedal::Down && state.down)) {
                continue;
            }
            liftAt(mark.onset);
            state.down = *pedal != Pedal::None;
            down = mark.onset;
            goesOn = false;
        }
        if (state.down) {
            Fraction end;
            for (const Measure& measure : built) {
                for (const Voice& voice : measure.voices) {
                    end = std::max(end, voice.length());
                }
            }
            liftAt(end);
            state.goesOn = goesOn || down < end;
        } else {
            state.goesOn = false;
        }
        if (presses.empty()) {
            state.held = false;
            return;
        }
        std::vector<Measure*> staves{&built[staff]};
        for (std::size_t other = 0; other < built.size(); ++other) {
            if (other != staff) {
                staves.push_back(&built[other]);
            }
        }
        const detail::MarkedPedal marked =
            detail::markPedalPresses(staves, std::move(presses), state.held, oneDivision_);
        state.held = marked.held;
        if (!marked.asWritten) {
            warn("sustain pedal moved to where a beat starts or ends", index);
        }
    }

    static void mergeTabNote(Note& into, const Note& tab) {
        if (!into.position) {
            into.position = tab.position;
        }
        mergeEffects(into.effects, tab.effects);
    }

    /// Merges a TAB chord's grace notes into those of the beats its notes
    /// matched, one for each voice, by order and pitch. Returns whether every
    /// one had its match.
    static bool mergeTabGraces(const std::vector<Beat*>& beats, const std::vector<Grace>& tab) {
        bool matched = true;
        std::vector<std::size_t> next(beats.size(), 0); // of each beat, past those matched
        for (const Grace& copy : tab) {
            const auto written = [&copy](const Note& note) {
                return std::ranges::find(copy.notes, note.pitch.midiNumber(),
                                         [](const Note& n) { return n.pitch.midiNumber(); });
            };
            std::size_t merged = 0;
            for (std::size_t b = 0; b < beats.size(); ++b) {
                const std::span<Grace> left = std::span(beats[b]->graces).subspan(next[b]);
                const auto same = std::ranges::find_if(left, [&](const Grace& grace) {
                    return std::ranges::any_of(grace.notes, [&](const Note& note) {
                        return written(note) != copy.notes.end();
                    });
                });
                if (same == left.end()) {
                    continue;
                }
                for (Note& note : same->notes) {
                    if (const auto from = written(note); from != copy.notes.end()) {
                        mergeTabNote(note, *from);
                        ++merged;
                    }
                }
                next[b] += static_cast<std::size_t>(same - left.begin()) + 1;
            }
            matched = matched && merged >= copy.notes.size();
        }
        return matched;
    }

    /// A TAB staff repeats the notes of its standard staff: its string, fret and
    /// techniques go to the note with the same onset and pitch, its beat's marks
    /// to that note's beat, and its grace notes to those of its chord's notes.
    void mergeTab(std::size_t index, const std::vector<Event>& events, std::vector<Measure>& built,
                  std::vector<Placed>& placed,
                  const std::vector<std::pair<std::size_t, std::size_t>>& splitTails) {
        const bool checkReleases = !eventReleases_.empty();
        std::size_t relCursor = 0;
        const std::vector<Grace>* graces = nullptr; // the TAB chord's
        std::vector<Beat*> beats;                   // those its notes matched, when it has graces
        const auto settleGraces = [&] {
            if (!beats.empty() && !mergeTabGraces(beats, *graces)) {
                warn("TAB notes without a matching note dropped", index);
            }
            beats.clear();
        };
        for (std::size_t e = 0; e < events.size(); ++e) {
            const Event& event = events[e];
            if (!event.tab) {
                continue;
            }
            if (!event.chord) {
                settleGraces();
                graces = &event.graces;
            }
            if (!event.note) {
                continue;
            }
            const int midi = event.note->pitch.midiNumber();
            const auto match = std::ranges::find_if(placed, [&](const Placed& candidate) {
                return !candidate.merged && candidate.staff == event.staff &&
                       candidate.onset == event.onset && candidate.midi == midi;
            });
            if (match == placed.end()) {
                warn("TAB notes without a matching note dropped", index);
                continue;
            }
            match->merged = true;
            Beat& beat = built[match->staff].voices[match->voice].beats[match->beat];
            addBeatEffects(beat.effects, event.beatEffects);
            if (graces != nullptr && !graces->empty() && !std::ranges::contains(beats, &beat)) {
                beats.push_back(&beat);
            }
            Note& target = beat.notes[match->note];
            const bool allowTabRelease = checkReleases && (target.effects.tiedFromPrevious ||
                                                           !target.effects.timing.isCustom());
            mergeTabNote(target, *event.note);
            if (allowTabRelease) [[unlikely]] {
                while (relCursor < eventReleases_.size() &&
                       eventReleases_[relCursor].eventIndex < e) {
                    ++relCursor;
                }
                if (relCursor < eventReleases_.size() &&
                    eventReleases_[relCursor].eventIndex == e) {
                    const std::size_t placedIdx = static_cast<std::size_t>(match - placed.begin());
                    std::size_t tailBeat = match->beat;
                    for (const auto& [idx, tail] : splitTails) {
                        if (idx == placedIdx) {
                            tailBeat = tail;
                            break;
                        }
                    }
                    bool alreadyRecorded = false;
                    for (auto it = pendingTieReleases_.rbegin();
                         it != pendingTieReleases_.rend() && it->measure == index; ++it) {
                        if (it->staff == match->staff && it->voice == match->voice &&
                            it->beat == tailBeat && it->note == match->note) {
                            alreadyRecorded = true;
                            break;
                        }
                    }
                    if (!alreadyRecorded) {
                        pendingTieReleases_.push_back(PendingRelease{
                            .measure = index,
                            .staff = match->staff,
                            .voice = match->voice,
                            .beat = tailBeat,
                            .note = match->note,
                            .releaseTicks = eventReleases_[relCursor].releaseTicks,
                        });
                        hasCustomTiming_ = true;
                    }
                }
            }
        }
        settleGraces();
    }

    struct ActiveTieChain {
        std::size_t startMeasure = 0;
        std::size_t startBeat = 0;
        std::size_t startNote = 0;
        const Note* last = nullptr; // the chain's latest note, which a tie continues
        Fraction writtenTotal{};
        std::int64_t endReleaseTicks = 0;
        bool hasRelease = false;
    };

    static auto releaseKey(const PendingRelease& rel) noexcept {
        return std::tie(rel.staff, rel.voice, rel.measure, rel.beat, rel.note);
    }

    void finalizeTieChains(std::size_t staff, std::size_t voice,
                           const std::vector<ActiveTieChain>& chains) {
        for (const ActiveTieChain& chain : chains) {
            Note& attack = measures_[staff][chain.startMeasure]
                               .voices[voice]
                               .beats[chain.startBeat]
                               .notes[chain.startNote];
            if (attack.effects.tiedFromPrevious) {
                continue;
            }
            if (!attack.effects.timing.isCustom() && !chain.hasRelease) {
                continue;
            }
            attack.effects.timing.playedLength =
                playedLengthTicks(ticksOf(chain.writtenTotal), attack.effects.timing.startOffset,
                                  chain.endReleaseTicks);
        }
    }

    std::pair<bool, std::int64_t> takePendingRelease(std::size_t staff, std::size_t voice,
                                                     std::size_t measure, std::size_t beat,
                                                     std::size_t note,
                                                     std::size_t& releaseIdx) const noexcept {
        const auto target = std::tie(staff, voice, measure, beat, note);
        while (releaseIdx < pendingTieReleases_.size() &&
               releaseKey(pendingTieReleases_[releaseIdx]) < target) {
            ++releaseIdx;
        }
        if (releaseIdx < pendingTieReleases_.size() &&
            releaseKey(pendingTieReleases_[releaseIdx]) == target) {
            return {true, pendingTieReleases_[releaseIdx].releaseTicks};
        }
        return {false, 0};
    }

    void resolveVoiceTiedTiming(std::size_t staff, std::size_t voiceIndex, std::size_t& releaseIdx,
                                std::vector<ActiveTieChain>& open,
                                std::vector<ActiveTieChain>& next) {
        open.clear();
        Fraction position;
        Fraction expectedStart;
        for (std::size_t m = 0; m < measures_[staff].size(); ++m) {
            const Fraction measureLength = score_.headers[m].timeSignature.measureLength();
            const Voice& voice = measures_[staff][m].voices[voiceIndex];
            if (voice.isEmpty()) {
                finalizeTieChains(staff, voiceIndex, open);
                open.clear();
                expectedStart += measureLength;
                continue;
            }
            if (!open.empty() && position != expectedStart) {
                finalizeTieChains(staff, voiceIndex, open);
                open.clear();
            }
            position = expectedStart;
            expectedStart += measureLength;
            for (std::size_t b = 0; b < voice.beats.size(); ++b) {
                const Beat& beat = voice.beats[b];
                const Fraction beatLen = beat.duration.length();
                next.clear();
                for (std::size_t n = 0; n < beat.notes.size(); ++n) {
                    const Note& note = beat.notes[n];
                    const auto [hasRel, relTicks] =
                        takePendingRelease(staff, voiceIndex, m, b, n, releaseIdx);
                    // What core's tie chains continue (ADR-0394).
                    const auto joined =
                        std::ranges::find_if(open, [&note](const ActiveTieChain& candidate) {
                            return continuesTie(*candidate.last, note);
                        });
                    if (note.effects.tiedFromPrevious && joined != open.end()) {
                        ActiveTieChain chain = *joined;
                        open.erase(joined);
                        chain.writtenTotal += beatLen;
                        chain.endReleaseTicks = relTicks;
                        chain.hasRelease = hasRel;
                        chain.last = &note;
                        next.push_back(chain);
                    } else {
                        next.push_back(ActiveTieChain{
                            .startMeasure = m,
                            .startBeat = b,
                            .startNote = n,
                            .last = &note,
                            .writtenTotal = beatLen,
                            .endReleaseTicks = relTicks,
                            .hasRelease = hasRel,
                        });
                    }
                }
                finalizeTieChains(staff, voiceIndex, open);
                std::swap(open, next);
                position += beatLen;
            }
        }
        finalizeTieChains(staff, voiceIndex, open);
    }

    void resolveTiedPlayedTiming() {
        std::ranges::stable_sort(pendingTieReleases_,
                                 [](const PendingRelease& a, const PendingRelease& b) {
                                     return releaseKey(a) < releaseKey(b);
                                 });
        std::size_t releaseIdx = 0;
        std::vector<ActiveTieChain> open;
        std::vector<ActiveTieChain> next;
        for (std::size_t s = 0; s < measures_.size(); ++s) {
            for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
                resolveVoiceTiedTiming(s, v, releaseIdx, open, next);
            }
        }
    }

    void checkNotePosition(const Staff& staff, const std::optional<Tuning>& tuning, Note& note,
                           std::size_t index) {
        if (!note.position) {
            return;
        }
        if (!tuning) {
            note.position.reset();
            warn("string and fret without a tuning dropped", index);
            return;
        }
        const int string = note.position->string;
        const int fret = note.position->fret;
        if (string > tuning->stringCount() || staff.capo() + fret > Tuning::kMaxFret) {
            note.position.reset();
            warn("string and fret off the neck dropped", index);
            return;
        }
        const int fretted = tuning->midiAt(string, fret, staff.capo());
        if (fretted != note.pitch.midiNumber()) {
            note.pitch = respell(note.pitch, fretted, concertKey_);
            if (note.effects.harmonic.kind == HarmonicKind::None) {
                warn("pitches corrected to match string and fret", index);
            }
        }
    }

    /// String and fret win over the written pitch on a fretted staff: tablature
    /// is what the player reads, under `tuning`, the one in force in the
    /// measure (ADR-0201). Natural harmonics are stored at their fret.
    void checkPositions(const Staff& staff, const std::optional<Tuning>& tuning, Measure& measure,
                        std::size_t index) {
        for (Voice& voice : measure.voices) {
            for (Beat& beat : voice.beats) {
                if (!beat.graces.empty()) {
                    for (Grace& grace : beat.graces) {
                        for (Note& note : grace.notes) {
                            checkNotePosition(staff, tuning, note, index);
                        }
                    }
                }
                for (Note& note : beat.notes) {
                    checkNotePosition(staff, tuning, note, index);
                }
            }
        }
    }

    const PartInfo& info_;
    PartLayout layout_;
    bool first_;
    std::uint8_t ending_ = 0;              // the alternate ending being read, as times
    bool endingStops_ = false;             // it stops at the end of this measure
    bool jumpEndOpen_ = false;             // this measure's jump came without its ending
    std::vector<std::size_t> openJumps_{}; // the measures whose jump ending is inferred
    ScoreState& score_;                    // written by the first part only
    Warnings& warnings_;
    detail::SharedBudget::Local budget_;
    TrackMix mix_;                        // at the start, from the part list
    std::vector<MixChange> mixChanges_{}; // as read, measure by measure (ADR-0191)
    std::int64_t divisions_ = 1;
    Fraction oneDivision_{1, 4};
    KeySignature concertKey_{};
    std::vector<std::optional<ClefInfo>> lastClefs_{}; // per MusicXML staff number
    std::vector<Clef> clefs_{};                        // per staff, in force when read
    std::vector<std::optional<Clef>> nextClefs_{};     // per staff, for the next measure
    // Per staff (ADR-0201): the tuning read last, the one in force in the
    // measure being built, a change at its start, and one for the next.
    std::vector<std::optional<Tuning>> tuningsRead_{};
    std::vector<std::optional<Tuning>> inForce_{};
    std::vector<std::optional<Tuning>> startTunings_{};
    std::vector<std::optional<Tuning>> nextTunings_{};
    std::vector<std::optional<RepeatRun>> repeatRuns_{}; // per staff, the measure repeats in force
    std::vector<std::vector<std::string>> voiceIds_;     // per staff, MusicXML voice ids
    std::vector<Dynamic> dynamics_;      // per staff, at the end of the last measure
    std::vector<Hairpin> hairpins_;      // per staff, at the end of the last measure
    std::vector<Ottava> ottavas_;        // per staff, at the end of the last measure
    std::vector<PedalState> pedals_;     // per staff: how it was left by the last measure
    std::map<int, SlurEnd> openSlurs_{}; // by number: where each open slur starts
    std::vector<std::pair<SlurEnd, SlurEnd>> slurs_{}; // closed slurs, from start to stop
    std::vector<std::vector<Measure>> measures_;       // per staff
    detail::ChordPool chordPool_;                      // one symbol for equal chords

    // Per-measure buffers, kept to reuse their storage.
    static constexpr std::size_t kNoSlot = static_cast<std::size_t>(-1);
    static constexpr auto kChordStaffMoved =
        "chord notes on another staff moved to their chord's staff";
    std::vector<Event> events_{};
    std::vector<DynamicMark> dynamicMarks_{};
    std::vector<SpanMark> hairpinMarks_{};
    std::vector<ChordMark> chordMarks_{};
    std::vector<TextMark> textMarks_{};
    std::vector<ReadTempo> tempoMarks_{};
    std::vector<MixMark> mixMarks_{};
    std::vector<ClefMark> clefMarks_{};
    std::vector<TuningMark> tuningMarks_{};
    std::vector<PendingGrace> pendingGraces_{};
    std::vector<std::string> verseNames_{}; // lyric numbers that are names, in order
    std::vector<Placed> placed_{};
    std::vector<std::array<Fraction, Measure::kMaxVoices>> ends_{};
    std::vector<std::array<bool, Measure::kMaxVoices>> dropped_{};
    std::vector<std::size_t> slots_{};
    std::vector<std::size_t> chordSizes_{};
    std::vector<EventRelease> eventReleases_{};
    std::vector<PendingRelease> pendingTieReleases_{};
    bool hasCustomTiming_ = false;
};

// ---- Score ------------------------------------------------------------------------

SongInfo readInfo(pugi::xml_node score) {
    SongInfo info;
    const std::string work = textOf(score.child("work").child("work-title"));
    const std::string movement = textOf(score.child("movement-title"));
    info.title = work.empty() ? movement : work;
    if (!work.empty() && !movement.empty() && movement != work) {
        info.subtitle = movement;
    }
    const pugi::xml_node identification = score.child("identification");
    for (pugi::xml_node creator : identification.children("creator")) {
        const std::string_view type = creator.attribute("type").value();
        if (type == "composer" && info.music.empty()) {
            info.music = textOf(creator);
        } else if ((type == "lyricist" || type == "poet") && info.words.empty()) {
            info.words = textOf(creator);
        } else if (type == "artist" && info.artist.empty()) {
            info.artist = textOf(creator);
        } else if (type == "transcriber" && info.transcriber.empty()) {
            info.transcriber = textOf(creator);
        }
    }
    for (pugi::xml_node field :
         identification.child("miscellaneous").children("miscellaneous-field")) {
        const std::string_view name = field.attribute("name").value();
        if (name == "album") {
            info.album = textOf(field);
        } else if (name == "notes") {
            info.notes = textOf(field);
        }
    }
    info.copyright = textOf(identification.child("rights"));
    // Credits (the printed page) fill what the metadata leaves empty.
    for (pugi::xml_node credit : score.children("credit")) {
        const std::string type = textOf(credit.child("credit-type"));
        const std::string words = textOf(credit.child("credit-words"));
        const auto fill = [&words](std::string& field) {
            if (field.empty()) {
                field = words;
            }
        };
        if (type == "title") {
            fill(info.title);
        } else if (type == "subtitle") {
            fill(info.subtitle);
        } else if (type == "composer") {
            fill(info.music);
        } else if (type == "lyricist") {
            fill(info.words);
        } else if (type == "rights") {
            fill(info.copyright);
        }
    }
    return info;
}

// A part's entry in the part list, found by its element's id; named "Part n"
// when the list gives it no name.
PartInfo partInfo(const std::vector<PartInfo>& partList, pugi::xml_node part, std::size_t index) {
    const std::string_view id = part.attribute("id").value();
    const auto known =
        std::ranges::find_if(partList, [&](const PartInfo& info) { return info.id == id; });
    PartInfo info = known != partList.end() ? *known : PartInfo{.id = std::string(id)};
    if (info.name.empty()) {
        info.name = std::format("Part {}", index + 1);
    }
    return info;
}

// Where a score's parts are: the children of its element in a document parsed
// whole, or spans of a text whose parts are parsed one by one (ADR-0239).
struct PartSource {
    std::vector<pugi::xml_node> nodes{};
    char* text = nullptr; // the spans' text; null when the parts are nodes
    std::vector<std::pair<std::size_t, std::size_t>> spans{};

    [[nodiscard]] std::size_t size() const { return text != nullptr ? spans.size() : nodes.size(); }
};

using Imported = std::expected<ImportResult, FormatError>;

// The score `score` heads, its parts from `parts`. Nullopt when a part parsed
// on its own does not parse: the text is then parsed whole, which says where.
std::optional<Imported> importScore(pugi::xml_node score, const PartSource& parts,
                                    std::size_t bytes, const MusicXmlOptions& options,
                                    const detail::ImportBudget& budget) {
    const std::vector<PartInfo> partList = readPartList(score);
    const std::size_t count = parts.size();
    detail::SharedBudget budgetTracker(budget, "MusicXML");
    budgetTracker.checkTracks(count);

    // The first part writes the measure headers every other part reads, so it
    // goes first; the others only read the shared state and their own part,
    // so they can be read on several threads. A part parsed on its own is
    // parsed in place on the thread that reads it, and its tree is freed once
    // the part is read. Warnings are kept per part and merged in score order:
    // the result does not depend on the threads.
    ScoreState state;
    std::vector<PartInfo> infos(count);
    std::vector<Warnings> warnings(count);
    std::vector<std::optional<PartReader>> readers(count);
    std::atomic<bool> unparsed{false}; // a part parsed on its own did not parse
    const auto readPart = [&](std::size_t i) {
        if (unparsed.load()) {
            return;
        }
        pugi::xml_document own;
        pugi::xml_node part;
        if (parts.text == nullptr) {
            part = parts.nodes[i];
        } else {
            const auto [begin, end] = parts.spans[i];
            const pugi::xml_parse_result parsed = own.load_buffer_inplace(
                parts.text + begin, end - begin, kParseOptions, pugi::encoding_utf8);
            if (!parsed) {
                unparsed = true;
                return;
            }
            part = own.document_element();
        }
        infos[i] = partInfo(partList, part, i);
        PartLayout layout = layoutPart(part, infos[i], warnings[i], budgetTracker);
        if (i > 0) {
            budgetTracker.addStaves(layout.staves.size(), state.headers.size());
        }
        readers[i].emplace(infos[i], std::move(layout), i == 0, state, warnings[i], budgetTracker);
        readers[i]->read(part);
    };
    if (count > 0) {
        readPart(0);
    }
    if (count > 0 && !unparsed.load()) {
        budgetTracker.addStaves(readers[0]->staffCount(), state.headers.size());
        if (count > 1) {
            // Each remaining part carries at least one staff: fail before reading
            // or expanding them when their minimum slots already pass the budget.
            budgetTracker.checkTrackStaffMeasures(readers[0]->staffCount() + (count - 1),
                                                  state.headers.size());
        }
    }
    if (count > 1 && !unparsed.load()) {
        // Threads only for large documents (measured on the benchmark score).
        // Parts parsed on their own are read at most four at a time: each
        // holds its tree until it is read (measured on the huge song, 20 parts
        // of 3.7 MiB: peak 159 MiB with two in flight, 179 with four, 232 with
        // eight, 379 with all; ADR-0239).
        constexpr std::size_t kParallelBytes = std::size_t{1} << 20;
        constexpr unsigned kPartsInFlight = 4;
        const unsigned threads =
            detail::threadsFor(options.threads, bytes, kParallelBytes, count - 1);
        detail::forEachIndex(1, count,
                             parts.text != nullptr ? std::min(threads, kPartsInFlight) : threads,
                             readPart);
    }
    if (unparsed.load()) {
        return std::nullopt;
    }
    Warnings merged;
    for (const Warnings& part : warnings) {
        merged.append(part);
    }

    Song song;
    song.info() = readInfo(score);
    song.appendMeasures(state.headers.size());
    for (std::size_t m = 0; m < state.headers.size(); ++m) {
        song.measureHeader(m) = std::move(state.headers[m]);
    }
    detail::settleTempos(song, state.tempos, merged);
    for (std::optional<PartReader>& reader : readers) {
        auto measures = std::move(reader->measures());
        const std::size_t track = song.addTrack(reader->takeTrack());
        for (std::size_t staff = 0; staff < measures.size(); ++staff) {
            for (std::size_t m = 0; m < measures[staff].size(); ++m) {
                song.track(track).staff(staff).measure(m) = std::move(measures[staff][m]);
            }
        }
        detail::settleMix(song, track, reader->mixChanges(), merged);
    }
    return Imported(ImportResult{.song = std::move(song), .warnings = merged.losses()});
}

/// The score inside a compressed .mxl archive.
std::expected<std::string, FormatError> mxlScore(std::span<const std::uint8_t> bytes,
                                                 const detail::ImportBudget& budget) {
    detail::ZipReader zip(bytes, budget.maxArchiveBytes);
    if (!zip.ok()) {
        return std::unexpected(FormatError{"damaged .mxl archive"});
    }
    std::string root;
    const std::size_t containerLimit =
        std::min<std::size_t>(std::size_t{1} << 20, budget.maxEntryBytes);
    if (const auto container = zip.entry("META-INF/container.xml", containerLimit)) {
        pugi::xml_document document;
        if (!document.load_buffer(container->data(), container->size())) {
            return std::unexpected(FormatError{"damaged .mxl container"});
        }
        for (pugi::xml_node file :
             document.child("container").child("rootfiles").children("rootfile")) {
            const std::string_view type = file.attribute("media-type").value();
            if (type.empty() || type.find("musicxml") != std::string_view::npos) {
                root = file.attribute("full-path").value();
                break;
            }
        }
        if (root.empty()) {
            return std::unexpected(FormatError{"the .mxl container names no score"});
        }
    } else {
        for (const std::string& name : zip.names()) {
            const bool score = name.ends_with(".musicxml") || name.ends_with(".xml");
            if (score && !name.starts_with("META-INF/")) {
                root = name;
                break;
            }
        }
        if (root.empty()) {
            return std::unexpected(FormatError{"no MusicXML score in the .mxl archive"});
        }
    }
    auto text = zip.entry(root, budget.maxEntryBytes);
    if (!text) {
        return std::unexpected(FormatError{std::format("the .mxl archive has no {}", root)});
    }
    return std::move(*text);
}

} // namespace

namespace {

// The score in `document`, as parsed from `bytes` bytes of XML.
std::expected<ImportResult, FormatError> importDocument(const pugi::xml_document& document,
                                                        const pugi::xml_parse_result& parsed,
                                                        std::size_t bytes,
                                                        const MusicXmlOptions& options);

// Why a text was not read part by part.
enum class Unread {
    untouched, // nothing was parsed in place: the text can be parsed whole as it is
    changed,   // a part did not parse after others were parsed in place: read it again
};

// The score in `xml` read part by part (ADR-0239): the text without its parts
// is parsed first, then each part in place on the thread that reads it, its
// tree freed once the part is read. Unread when the scan gives way (see
// partSpans), the text is not UTF-8 or its rest does not parse as a
// score-partwise document, or a part does not parse: the text parsed whole
// then gives the same song, warnings or error.
std::variant<Imported, Unread> importByParts(std::span<char> xml, const MusicXmlOptions& options) {
    std::optional<detail::PartSpans> spans =
        detail::partSpans(std::string_view(xml.data(), xml.size()));
    if (!spans || spans->head.find('\0') != std::string::npos) {
        return Unread::untouched;
    }
    pugi::xml_document head;
    const pugi::xml_parse_result parsed =
        head.load_buffer_inplace(spans->head.data(), spans->head.size(), kParseOptions);
    const pugi::xml_node root = head.document_element();
    if (!parsed || parsed.encoding != pugi::encoding_utf8 ||
        std::string_view(root.name()) != "score-partwise") {
        return Unread::untouched;
    }
    const PartSource parts{.text = xml.data(), .spans = std::move(spans->parts)};
    if (std::optional<Imported> imported =
            importScore(root, parts, xml.size(), options, detail::kDefaultImportBudget)) {
        return std::move(*imported);
    }
    return Unread::changed;
}

// The score in `xml`, a buffer the caller owns, parsed whole in place: the
// document holds no copy of the text. The buffer changes and must outlive
// the import.
Imported importInPlace(std::span<char> xml, const MusicXmlOptions& options) {
    pugi::xml_document document;
    const pugi::xml_parse_result parsed =
        document.load_buffer_inplace(xml.data(), xml.size(), kParseOptions);
    return importDocument(document, parsed, xml.size(), options);
}

std::span<char> chars(std::string& text) {
    return {text.data(), text.size()};
}

std::span<char> chars(std::vector<std::uint8_t>& bytes) {
    return {reinterpret_cast<char*>(bytes.data()), bytes.size()};
}

// The score in `xml`, a text the import owns: read part by part, or parsed
// whole in place when it cannot be. `again` gives the text anew, as an
// expected text, when reading part by part has changed it.
template <typename Again>
Imported importOwnedText(std::span<char> xml, const Again& again, const MusicXmlOptions& options) {
    std::variant<Imported, Unread> byParts = importByParts(xml, options);
    if (Imported* imported = std::get_if<Imported>(&byParts)) {
        return std::move(*imported);
    }
    if (std::get<Unread>(byParts) == Unread::untouched) {
        return importInPlace(xml, options);
    }
    return again().and_then([&options](auto text) { return importInPlace(chars(text), options); });
}

// The score inside an .mxl archive: once unpacked, a text the import owns.
Imported importArchive(std::span<const std::uint8_t> bytes, const MusicXmlOptions& options) {
    return mxlScore(bytes, detail::kDefaultImportBudget).and_then([&](std::string xml) {
        return importOwnedText(
            chars(xml), [&bytes] { return mxlScore(bytes, detail::kDefaultImportBudget); },
            options);
    });
}

// The score in `xml`, a text the caller owns: parsed whole into a copy.
Imported importText(std::string_view xml, const MusicXmlOptions& options) {
    pugi::xml_document document;
    const pugi::xml_parse_result parsed =
        document.load_buffer(xml.data(), xml.size(), kParseOptions);
    return importDocument(document, parsed, xml.size(), options);
}

std::expected<ImportResult, FormatError> importDocument(const pugi::xml_document& document,
                                                        const pugi::xml_parse_result& parsed,
                                                        std::size_t bytes,
                                                        const MusicXmlOptions& options) {
    if (!parsed) {
        return std::unexpected(FormatError{
            std::format("invalid XML at byte {}: {}", parsed.offset, parsed.description())});
    }
    const pugi::xml_node root = document.document_element();
    const std::string_view name = root.name();
    if (name == "score-timewise") {
        return std::unexpected(
            FormatError{"score-timewise documents are not supported (only score-partwise)"});
    }
    if (name != "score-partwise") {
        return std::unexpected(FormatError{
            std::format("not a MusicXML score (root element <{}>)", name.empty() ? "none" : name)});
    }
    // Parts that are nodes of the document always parse.
    const auto partRange = root.children("part");
    return *importScore(root, PartSource{.nodes = {partRange.begin(), partRange.end()}}, bytes,
                        options, detail::kDefaultImportBudget);
}

} // namespace

std::expected<ImportResult, FormatError> importMusicXml(std::string_view xml,
                                                        const MusicXmlOptions& options) {
    return detail::finishImport(kFormat, [&] { return importText(xml, options); });
}

std::expected<ImportResult, FormatError> importMusicXmlBytes(std::span<const std::uint8_t> bytes,
                                                             const MusicXmlOptions& options) {
    return detail::finishImport(kFormat, [&] {
        if (!detail::looksLikeZip(bytes)) {
            return importText(
                std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                options);
        }
        return importArchive(bytes, options);
    });
}

std::expected<ImportResult, FormatError> importMusicXmlFile(const std::filesystem::path& path,
                                                            const MusicXmlOptions& options) {
    return detail::readFile(path, detail::kDefaultImportBudget.maxFileBytes)
        .and_then([&](std::vector<std::uint8_t> bytes) {
            return detail::finishImport(kFormat, [&] {
                if (detail::looksLikeZip(bytes)) {
                    return importArchive(bytes, options);
                }
                return importOwnedText(
                    chars(bytes),
                    [&path] {
                        return detail::readFile(path, detail::kDefaultImportBudget.maxFileBytes);
                    },
                    options);
            });
        });
}

} // namespace ghostnote::io

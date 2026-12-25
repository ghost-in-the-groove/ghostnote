// SPDX-License-Identifier: AGPL-3.0-or-later
// MusicXML export (ADR-0008), written from the MusicXML 4.0 specification. It is
// the reverse of the import mapping: what MusicXML can hold imports back
// unchanged, the rest is listed in the warnings.
#include <ghostnote/core/chord_name.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/core/tuplet_group.hpp>
#include <ghostnote/core/version.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/musicxml.hpp>

#include "archive.hpp"
#include "musicxml_shared.hpp"
#include "parallel.hpp"
#include "warnings.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <iterator>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::io {

namespace {

using namespace core;
using detail::kTypeNames;
using detail::Warnings;

// ---- XML text -------------------------------------------------------------------

/// The MusicXML <kind> for a chord name's suffix; "other" when none says it.
std::string_view kindFor(std::string_view suffix) {
    if (const auto known =
            std::ranges::find(detail::kChordKinds, suffix, &detail::ChordKind::suffix);
        known != detail::kChordKinds.end()) {
        return known->kind;
    }
    static constexpr std::array<detail::ChordKind, 10> kAliases{{
        {"minor", "min"},
        {"minor", "-"},
        {"major", "maj"},
        {"major-seventh", "M7"},
        {"augmented", "aug"},
        {"diminished", "o"},
        {"diminished-seventh", "o7"},
        {"half-diminished", "m7(b5)"},
        {"suspended-fourth", "sus"},
        {"minor-seventh", "min7"},
    }};
    if (const auto alias = std::ranges::find(kAliases, suffix, &detail::ChordKind::suffix);
        alias != kAliases.end()) {
        return alias->kind;
    }
    return "other";
}

/// Appends indented XML to a string. The caller writes elements in the order
/// the MusicXML schema requires; the writer only handles the syntax.
class XmlWriter {
public:
    /// `pretty`: one element per line, indented by depth; otherwise no
    /// whitespace at all (for archives, which nobody reads by eye).
    XmlWriter(std::string& out, int depth, bool pretty)
        : out_(out), depth_(depth), pretty_(pretty) {}

    /// <name>, then children until close(name).
    void open(std::string_view name) {
        start(name);
        endOpen();
    }

    /// "<name", then attributes; finish with endOpen(), endEmpty() or endText().
    void start(std::string_view name) {
        newLine();
        out_ += '<';
        out_ += name;
    }

    void attribute(std::string_view name, std::string_view value) {
        out_ += ' ';
        out_ += name;
        out_ += "=\"";
        escape(value);
        out_ += '"';
    }

    void attribute(std::string_view name, std::int64_t value) {
        out_ += ' ';
        out_ += name;
        out_ += "=\"";
        appendNumber(value);
        out_ += '"';
    }

    void endOpen() {
        out_ += '>';
        ++depth_;
    }

    void endEmpty() { out_ += "/>"; }

    void endText(std::string_view name, std::string_view text) {
        out_ += '>';
        escape(text);
        closeInline(name);
    }

    void endNumber(std::string_view name, std::int64_t value) {
        out_ += '>';
        appendNumber(value);
        closeInline(name);
    }

    void close(std::string_view name) {
        --depth_;
        newLine();
        out_ += "</";
        out_ += name;
        out_ += '>';
    }

    /// <name/>
    void empty(std::string_view name) {
        start(name);
        endEmpty();
    }

    /// <name>text</name>
    void text(std::string_view name, std::string_view value) {
        start(name);
        endText(name, value);
    }

    /// <name>number</name>
    void number(std::string_view name, std::int64_t value) {
        start(name);
        endNumber(name, value);
    }

private:
    void newLine() {
        if (!pretty_) {
            return;
        }
        out_ += '\n';
        out_.append(static_cast<std::size_t>(2 * depth_), ' ');
    }

    void closeInline(std::string_view name) {
        out_ += "</";
        out_ += name;
        out_ += '>';
    }

    void appendNumber(std::int64_t value) {
        std::array<char, 24> buffer{};
        const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
        out_.append(buffer.data(), result.ptr);
    }

    void escape(std::string_view text) {
        while (!text.empty()) {
            const auto special = std::ranges::find_if(text, [](char c) {
                return c == '&' || c == '<' || c == '>' || c == '"' || c == '\'' ||
                       (static_cast<unsigned char>(c) < 0x20 && c != '\t' && c != '\n' &&
                        c != '\r');
            });
            const auto plain = static_cast<std::size_t>(special - text.begin());
            out_.append(text.substr(0, plain));
            if (plain == text.size()) {
                return;
            }
            switch (text[plain]) {
            case '&':
                out_ += "&amp;";
                break;
            case '<':
                out_ += "&lt;";
                break;
            case '>':
                out_ += "&gt;";
                break;
            case '"':
                out_ += "&quot;";
                break;
            case '\'':
                out_ += "&apos;";
                break;
            default:
                break; // control characters are not allowed in XML 1.0
            }
            text.remove_prefix(plain + 1);
        }
    }

    std::string& out_;
    int depth_;
    bool pretty_;
};

/// Shortest text that reads back as exactly `value`.
std::string decimal(double value) {
    return std::format("{}", value);
}

/// `value` with at most four decimals, so 0.7 * 100 is written as 70.
double fourDecimals(double value) {
    return std::round(value * 1e4) / 1e4;
}

// ---- Vocabulary -----------------------------------------------------------------

constexpr std::array<std::string_view, 7> kStepNames{"C", "D", "E", "F", "G", "A", "B"};

/// Where a stroke is drawn on a five-line staff, read from core's row for it
/// (ADR-0470): its step below the top line (F5) as a note name in treble-clef
/// positions, and its notehead.
struct DrumDisplay {
    std::string_view step{};
    int octave = 5;
    std::string_view notehead{};
};

DrumDisplay drumDisplay(int id) {
    const core::DrumSound sound = core::drumSound(id);
    const int diatonic = detail::kDrumTopLineDiatonic - sound.step;
    std::string_view head = "normal";
    switch (sound.head) {
    case core::DrumHead::Normal:
        break;
    case core::DrumHead::X:
        head = "x";
        break;
    case core::DrumHead::Diamond:
        head = "diamond";
        break;
    case core::DrumHead::CircleX:
        head = "circle-x";
        break;
    }
    return {kStepNames[static_cast<std::size_t>(diatonic % 7)], diatonic / 7, head};
}

std::string drumName(int key) {
    if (core::drumKnown(key)) {
        return std::string(core::drumSound(key).name);
    }
    return std::format("Percussion {}", key);
}

int floorDiv(int a, int b) {
    const int quotient = a / b;
    return (a % b != 0 && (a < 0) != (b < 0)) ? quotient - 1 : quotient;
}

/// The one of `notes` that `note` (at `index` among its own) continues: the
/// one on the same string, else the one at the same index, else the first.
std::optional<std::size_t> partnerIn(const std::vector<Note>& notes, const Note& note,
                                     std::size_t index) {
    if (notes.empty()) {
        return std::nullopt;
    }
    if (note.position) {
        for (std::size_t k = 0; k < notes.size(); ++k) {
            const auto& position = notes[k].position;
            if (position && position->string == note.position->string) {
                return k;
            }
        }
    }
    return index < notes.size() ? index : 0;
}

const Beat* beatBefore(const Staff& staff, std::size_t measure, std::size_t voice,
                       std::size_t beat) {
    if (beat > 0) {
        return &staff.measure(measure).voices[voice].beats[beat - 1];
    }
    if (measure == 0) {
        return nullptr;
    }
    const auto& beats = staff.measure(measure - 1).voices[voice].beats;
    return beats.empty() ? nullptr : &beats.back();
}

const Beat* beatAfter(const Staff& staff, std::size_t measure, std::size_t voice,
                      std::size_t beat) {
    const auto& beats = staff.measure(measure).voices[voice].beats;
    if (beat + 1 < beats.size()) {
        return &beats[beat + 1];
    }
    if (measure + 1 >= staff.measureCount()) {
        return nullptr;
    }
    const auto& next = staff.measure(measure + 1).voices[voice].beats;
    return next.empty() ? nullptr : &next.front();
}

// ---- Divisions --------------------------------------------------------------------

/// Divisions per quarter note that make every length of the song a whole number
/// of divisions. A song whose tuplets need more than kMaxDivisions is rounded.
class Grid {
public:
    static constexpr std::int64_t kMaxDivisions = detail::kMaxDivisions;

    void add(const Fraction& wholes) {
        const std::int64_t need = (wholes * Fraction(4)).denominator();
        if (divisions_ % need == 0) {
            return;
        }
        const std::int64_t factor = need / std::gcd(divisions_, need);
        if (divisions_ > kMaxDivisions / factor) {
            exact_ = false;
            return;
        }
        divisions_ *= factor;
    }

    [[nodiscard]] std::int64_t divisions() const noexcept { return divisions_; }
    [[nodiscard]] bool exact() const noexcept { return exact_; }

    [[nodiscard]] std::int64_t toDivisions(const Fraction& wholes) const {
        const Fraction value = wholes * Fraction(4 * divisions_);
        if (value.denominator() == 1) {
            return value.numerator();
        }
        return static_cast<std::int64_t>(std::llround(value.toDouble()));
    }

private:
    std::int64_t divisions_ = 1;
    bool exact_ = true;
};

/// The song's grid, and how much each track has to write (beats plus notes),
/// to size buffers and decide on threads.
struct SongScan {
    Grid grid{};
    std::vector<std::size_t> work{};
};

SongScan scan(const Song& song) {
    SongScan result;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const MeasureHeader& header = song.measureHeader(m);
        result.grid.add(header.timeSignature.measureLength());
        for (const TempoChange& change : header.tempoChanges) {
            result.grid.add(change.offset);
        }
    }
    result.work.resize(song.trackCount());
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Track& track = song.track(t);
        for (const MixChange& change : track.mixChanges()) {
            result.grid.add(change.offset);
        }
        std::size_t work = 0;
        std::optional<Duration> last;
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const Staff& staff = track.staff(s);
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                for (const Voice& voice : staff.measure(m).voices) {
                    for (const Beat& beat : voice.beats) {
                        work += 1 + beat.notes.size();
                        if (beat.duration != last) {
                            result.grid.add(beat.duration.length());
                            last = beat.duration;
                        }
                    }
                }
            }
        }
        result.work[t] = work;
    }
    return result;
}

// ---- Parts ------------------------------------------------------------------------

/// written + semitones() = sounding, as in MusicXML's <transpose>.
struct Transposition {
    int chromatic = 0;
    int diatonic = 0;
    int octaveChange = 0;
    [[nodiscard]] int semitones() const noexcept {
        return chromatic + core::kSemitonesPerOctave * octaveChange;
    }
    [[nodiscard]] int steps() const noexcept { return diatonic + 7 * octaveChange; }
};

struct Spelled {
    int step = 0;
    int alter = 0;
    int octave = 4;
};

struct DynamicMark {
    Fraction onset{};
    Dynamic dynamic = Dynamic::MF;
    bool written = false;
};

/// A run of a staff's measure under one octave line.
struct OctaveSpan {
    Fraction start{};
    Fraction end{};
    Ottava ottava = Ottava::None;
};

struct OctaveMark {
    Fraction at{};
    Ottava ottava = Ottava::None;
    bool stop = false;
    bool written = false;
};

struct PedalMark {
    Fraction at{};
    std::string_view type{}; // "start", "change" or "stop"
    bool written = false;
};

struct TempoMark {
    Fraction offset{};
    Tempo tempo{};
    std::string_view word{}; // "accel." or "rit.": a ramp starts here (ADR-0082)
    bool endsRamp = false;   // the dashes of the ramp before stop here
    bool written = false;
};

/// The volume and pan a track's mix changes set at one place (ADR-0191).
struct MixMark {
    Fraction offset{};
    std::optional<double> volume{};
    std::optional<double> pan{};
    std::optional<int> program{}; // ADR-0208
    bool written = false;
};

struct Onset {
    Fraction onset{};
    Dynamic dynamic = Dynamic::MF;
};

/// Where a beat is written: its place among its neighbours, the MusicXML voice
/// and staff numbers and its tuplet bracket marks.
struct BeatPlace {
    const Beat* beat = nullptr;
    std::size_t at = 0;            // its place in PartWriter::line_
    const Beat* tieNext = nullptr; // the beat a tie from this one reaches (TieChains, ADR-0394)
    const TieChains* ties = nullptr;
    std::size_t beatIndex = 0;
    int voice = 1;
    int staff = 1;
    std::size_t measure = 0;
    std::uint8_t tuplet = 0; // bit 0: bracket starts, bit 1: bracket stops
    std::uint8_t grace = 0;  // a grace note (ADR-0079): 1 before the beat, 2 on it
    int slurStart = 0;       // the number of the slur it starts (ADR-0086), 0 for none
    int slurStop = 0;        // the number of the slur it stops
    // Per verse, whether its word goes on from the syllable before (ADR-0084);
    // null: no lyrics written here (the TAB copy, grace notes).
    std::vector<bool>* words = nullptr;
};

constexpr std::uint8_t kGraceBefore = 1;
constexpr int kSlurNumbers = 16; // MusicXML's number-level
constexpr std::uint8_t kGraceOn = 2;

constexpr std::uint8_t kTupletStart = 1;
constexpr std::uint8_t kTupletStop = 2;

/// Writes one track as a <part>, mirroring how the importer reads it back.
/// What a measure of a staff writes in its <measure-style> (ADR-0102).
enum class RepeatStyle : std::uint8_t { None, StartOne, StartTwo, Stop };

class PartWriter {
public:
    PartWriter(const Song& song, std::size_t index, const Grid& grid, int channel)
        : song_(song), track_(song.track(index)), index_(index), id_(std::format("P{}", index + 1)),
          grid_(grid), channel_(channel),
          percussion_(track_.instrument().kind == InstrumentKind::Percussion),
          tabCopy_(!percussion_ && track_.staffCount() == 1 && track_.staff(0).isFretted()),
          staffCount_(static_cast<int>(track_.staffCount())),
          xmlStaves_(staffCount_ + (tabCopy_ ? 1 : 0)),
          dynamics_(track_.staffCount(), Dynamic::MF) {
        transposition_ = transpositionFor();
        words_.resize(track_.staffCount() * Measure::kMaxVoices);
        collectRepeatStyles();
        if (percussion_) {
            collectDrumKeys();
            if (track_.instrument().name != track_.name()) {
                warnings_.add(track_.name(), "drum kit names other than the track name dropped", 0);
            }
            warnDrumKit();
        }
        if (track_.mix().mute || track_.mix().solo) {
            warnings_.add(track_.name(), "mute and solo dropped");
        }
        const InstrumentKind readBack = kindReadBack();
        if (readBack != track_.instrument().kind && song_.measureCount() > 0) {
            warnings_.addWith(
                track_.name(), "{} instrument read back as {}",
                {std::string(nameOf(track_.instrument().kind)), std::string(nameOf(readBack))},
                detail::Warnings::Location::atMeasure(0));
        }
    }

    void writeScorePart(XmlWriter& xml) const {
        xml.start("score-part");
        xml.attribute("id", id_);
        xml.endOpen();
        xml.text("part-name", track_.name());
        if (!track_.shortName().empty()) {
            xml.text("part-abbreviation", track_.shortName());
        }
        const auto instrument = [&](int number, std::string_view name) {
            xml.start("score-instrument");
            xml.attribute("id", std::format("{}-I{}", id_, number));
            xml.endOpen();
            xml.text("instrument-name", name);
            xml.close("score-instrument");
        };
        const auto midi = [&](int number, int channel, std::optional<int> program,
                              std::optional<int> key) {
            xml.start("midi-instrument");
            xml.attribute("id", std::format("{}-I{}", id_, number));
            xml.endOpen();
            xml.number("midi-channel", channel);
            if (program) {
                xml.number("midi-program", *program + 1);
            }
            if (key) {
                xml.number("midi-unpitched", *key + 1);
            }
            // The mix: the volume as a percentage, the pan in degrees from -90
            // (hard left) to 90 (hard right). Every drum of a kit carries it.
            const TrackMix& mix = track_.mix();
            if (mix.volume != TrackMix::kDefaultVolume) {
                xml.text("volume", decimal(fourDecimals(mix.volume * 100.0)));
            }
            if (mix.pan != 0.0) {
                xml.text("pan", decimal(fourDecimals(mix.pan * 90.0)));
            }
            xml.close("midi-instrument");
        };
        if (percussion_ && !drumKeys_.empty()) {
            for (const int key : drumKeys_) {
                instrument(key + 1, drumName(key));
            }
            for (const int key : drumKeys_) {
                midi(key + 1, 10, 0, key);
            }
        } else {
            instrument(1, track_.instrument().name);
            midi(1, percussion_ ? 10 : channel_, partProgram(), std::nullopt);
        }
        xml.close("score-part");
    }

    void writePart(XmlWriter& xml) {
        xml.start("part");
        xml.attribute("id", id_);
        xml.endOpen();
        for (std::size_t m = 0; m < song_.measureCount(); ++m) {
            writeMeasure(xml, m);
        }
        xml.close("part");
    }

    [[nodiscard]] const Warnings& warnings() const noexcept { return warnings_; }

private:
    // Notes of the TAB copy repeat the standard staff: report them once.
    void warn(LossPhrase what, std::size_t measure) {
        if (!tabPass_) {
            warnings_.add(track_.name(), what, measure);
        }
    }

    [[nodiscard]] Transposition transpositionFor() {
        const Instrument& instrument = track_.instrument();
        if (percussion_) {
            if (instrument.writtenOffset != 0) {
                warnings_.add(track_.name(), "written offsets of drums dropped", 0);
            }
            return {};
        }
        int offset = instrument.writtenOffset;
        const Clef clef = track_.staff(0).clef();
        if (core::hasOctave(clef)) {
            offset -= core::kSemitonesPerOctave; // the octave clef holds that octave (ADR-0008)
        }
        constexpr int kMaxSemitones = 59; // what <octave-change> -4..4 can carry
        int semitones = -offset;
        if (std::abs(semitones) > kMaxSemitones) {
            warnings_.add(track_.name(), "written offsets beyond 59 semitones clamped", 0);
            semitones = std::clamp(semitones, -kMaxSemitones, kMaxSemitones);
        }
        Transposition result;
        result.octaveChange = semitones / core::kSemitonesPerOctave;
        result.chromatic = semitones % core::kSemitonesPerOctave;
        result.diatonic = static_cast<int>(std::lround(result.chromatic * 7.0 / 12.0));
        return result;
    }

    /// What MusicXML has no place for in a drum track's kit and strokes (ADR-0458, ADR-0470).
    void warnDrumKit() {
        if (const auto& kit = track_.instrument().kit) {
            if (std::ranges::any_of(kit->levels, [](const core::DrumLevel& level) {
                    return level != core::DrumLevel{};
                })) {
                warnings_.add(track_.name(), "drum kit mixer dropped", 0);
            }
            if (kit->brushes) {
                warnings_.add(track_.name(), "drum brushes dropped", 0);
            }
            if (!kit->sources.empty()) {
                warnings_.add(track_.name(), "drum kit sources dropped", 0);
            }
        }
        if (strokesWrittenAsKeys_) {
            warnings_.add(track_.name(), "drum strokes written as the key they sound", 0);
        }
    }

    void collectDrumKeys() {
        std::array<bool, core::kMidiValues> used{};
        for (std::size_t s = 0; s < track_.staffCount(); ++s) {
            const Staff& staff = track_.staff(s);
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                for (const Voice& voice : staff.measure(m).voices) {
                    for (const Beat& beat : voice.beats) {
                        for (const Note& note : beat.notes) {
                            const int key = core::drumExchangeKey(note);
                            strokesWrittenAsKeys_ |= key != core::drumId(note);
                            used[static_cast<std::size_t>(key)] = true;
                        }
                    }
                }
            }
        }
        for (int key = 0; key <= core::kMidiMax; ++key) {
            if (used[static_cast<std::size_t>(key)]) {
                drumKeys_.push_back(key);
            }
        }
    }

    /// The instrument kind the importer derives from what is written.
    [[nodiscard]] InstrumentKind kindReadBack() const {
        bool percussionClef = false;
        bool fretted = false;
        for (std::size_t s = 0; s < track_.staffCount(); ++s) {
            percussionClef = percussionClef || track_.staff(s).clef() == Clef::Percussion;
            fretted = fretted || track_.staff(s).isFretted();
        }
        return detail::kindOfPart((percussion_ && !drumKeys_.empty()) || percussionClef,
                                  fretted && !percussion_, track_.staffCount(), partProgram());
    }

    /// The MIDI program the part is written with. An instrument that is no
    /// keyboard and has the first piano's, as one read from a part without a
    /// program, is written without it: with it, it would come back as a piano.
    [[nodiscard]] std::optional<int> partProgram() const {
        const int program = percussion_ ? 0 : core::clampMidi(track_.instrument().midiProgram);
        if (program == 0 && track_.instrument().kind == InstrumentKind::Pitched) {
            return std::nullopt;
        }
        return program;
    }

    /// The written key that the importer turns back into `concert`.
    [[nodiscard]] int writtenFifths(const KeySignature& concert, std::size_t measure) {
        const int chromatic = transposition_.chromatic;
        const int diatonic = transposition_.diatonic;
        const int written = detail::transposedFifths(concert.fifths(), -chromatic, -diatonic);
        if (detail::transposedFifths(written, chromatic, diatonic) != concert.fifths()) {
            // e.g. concert C-sharp major for a B-flat instrument: D-sharp major
            // has nine sharps, and E-flat major reads back as D-flat major.
            warnings_.add(track_.name(), "concert keys changed by the transposition", measure);
        }
        return written;
    }

    /// The written spelling: the sounding pitch moved back by the transposition's
    /// steps and semitones, so the importer finds the same spelling.
    [[nodiscard]] Spelled written(const Pitch& sounding) const {
        const int step = static_cast<int>(sounding.step());
        if (transposition_.semitones() == 0) {
            return {step, sounding.alter(), sounding.octave()};
        }
        const int diatonic = sounding.octave() * 7 + step - transposition_.steps();
        const int octave = floorDiv(diatonic, 7);
        const int newStep = diatonic - octave * 7;
        const int midi = sounding.midiNumber() - transposition_.semitones();
        const int alter = midi - detail::midiOf(newStep, 0, octave);
        if (alter >= -3 && alter <= 3) {
            return {newStep, alter, octave};
        }
        constexpr std::array<std::pair<int, int>, 12> kSharps{{{0, 0},
                                                               {0, 1},
                                                               {1, 0},
                                                               {1, 1},
                                                               {2, 0},
                                                               {3, 0},
                                                               {3, 1},
                                                               {4, 0},
                                                               {4, 1},
                                                               {5, 0},
                                                               {5, 1},
                                                               {6, 0}}};
        const int pitchClass =
            midi - floorDiv(midi, core::kSemitonesPerOctave) * core::kSemitonesPerOctave;
        const auto [sharpStep, sharpAlter] = kSharps[static_cast<std::size_t>(pitchClass)];
        return {sharpStep, sharpAlter, floorDiv(midi, core::kSemitonesPerOctave) - 1};
    }

    // ---- Measures -----------------------------------------------------------------

    void writeMeasure(XmlWriter& xml, std::size_t m) {
        xml.start("measure");
        xml.attribute("number", static_cast<std::int64_t>(m + 1));
        xml.endOpen();
        writeLeftBarline(xml, m);
        writeAttributes(xml, m);
        const Fraction measureLength = song_.measureHeader(m).timeSignature.measureLength();
        tempoMarks_.clear();
        if (index_ == 0) {
            collectTempoMarks(m);
            writeSigns(xml, m);
        }
        collectMixMarks(m);
        for (int s = 0; s < xmlStaves_; ++s) {
            tabPass_ = s >= staffCount_;
            const std::size_t modelStaff = tabPass_ ? 0 : static_cast<std::size_t>(s);
            const Staff& staff = track_.staff(modelStaff);
            const Measure& measure = staff.measure(m);
            dynamicMarks_.clear();
            if (!tabPass_) {
                collectDynamicMarks(measure, modelStaff, m);
            }
            collectOctaveMarks(staff, m);
            collectPedalMarks(staff, m);
            std::size_t last = 0;
            for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
                if (!measure.voices[v].isEmpty()) {
                    last = v;
                }
            }
            for (std::size_t v = 0; v <= last; ++v) {
                if (cursor_ > Fraction(0)) {
                    xml.open("backup");
                    xml.number("duration", grid_.toDivisions(cursor_));
                    xml.close("backup");
                }
                cursor_ = writeVoice(xml, staff, m, s, v, measureLength);
            }
        }
        tabPass_ = false;
        cursor_ = Fraction(0);
        if (index_ == 0) {
            writeJumps(xml, m);
        }
        writeRightBarline(xml, m);
        xml.close("measure");
    }

    // "1, 2": the times through the repeat that play an alternate ending.
    static std::string endingNumbers(std::uint8_t times) {
        std::string numbers;
        for (int time = 1; time <= MeasureHeader::kMaxEnding; ++time) {
            if (((static_cast<unsigned>(times) >> static_cast<unsigned>(time - 1)) & 1U) != 0) {
                numbers += (numbers.empty() ? "" : ", ") + std::to_string(time);
            }
        }
        return numbers;
    }

    // A start repeat and the start of an alternate ending, before the notes.
    void writeLeftBarline(XmlWriter& xml, std::size_t m) const {
        const MeasureHeader& header = song_.measureHeader(m);
        const bool endingStarts =
            header.alternateEndings != 0 &&
            (m == 0 || song_.measureHeader(m - 1).alternateEndings != header.alternateEndings);
        if (!header.repeatStart && !endingStarts) {
            return;
        }
        xml.start("barline");
        xml.attribute("location", "left");
        xml.endOpen();
        if (header.repeatStart) {
            xml.text("bar-style", "heavy-light");
        }
        if (endingStarts) {
            xml.start("ending");
            xml.attribute("number", endingNumbers(header.alternateEndings));
            xml.attribute("type", "start");
            xml.endEmpty();
        }
        if (header.repeatStart) {
            xml.start("repeat");
            xml.attribute("direction", "forward");
            xml.endEmpty();
        }
        xml.close("barline");
    }

    // The end of an alternate ending (with a hook when a repeat ends there), an
    // end repeat, or the final barline.
    void writeRightBarline(XmlWriter& xml, std::size_t m) const {
        const MeasureHeader& header = song_.measureHeader(m);
        const bool last = m + 1 == song_.measureCount();
        const bool endingStops =
            header.alternateEndings != 0 &&
            (last || song_.measureHeader(m + 1).alternateEndings != header.alternateEndings);
        // A double barline that shows (ADR-0103).
        const bool doubleBar = header.doubleBar && !last && !header.repeatEnd();
        if (!last && !header.repeatEnd() && !endingStops && !doubleBar) {
            return;
        }
        xml.start("barline");
        xml.attribute("location", "right");
        xml.endOpen();
        if (last || header.repeatEnd()) {
            xml.text("bar-style", "light-heavy");
        } else if (doubleBar) {
            xml.text("bar-style", "light-light");
        }
        if (endingStops) {
            xml.start("ending");
            xml.attribute("number", endingNumbers(header.alternateEndings));
            xml.attribute("type", header.repeatEnd() ? "stop" : "discontinue");
            xml.endEmpty();
        }
        if (header.repeatEnd()) {
            xml.start("repeat");
            xml.attribute("direction", "backward");
            if (header.repeatTimes != 2) {
                xml.attribute("times", std::to_string(header.repeatTimes));
            }
            xml.endEmpty();
        }
        xml.close("barline");
    }

    void writeAttributes(XmlWriter& xml, std::size_t m) {
        const MeasureHeader& header = song_.measureHeader(m);
        const MeasureHeader* previous = m > 0 ? &song_.measureHeader(m - 1) : nullptr;
        const bool key = previous == nullptr || previous->keySignature != header.keySignature;
        const bool time = previous == nullptr || previous->timeSignature != header.timeSignature;
        bool clefs = false;
        for (int s = 0; s < staffCount_ && previous != nullptr; ++s) {
            clefs = clefs || clefChanges(m, s);
        }
        bool tunings = false;
        for (int s = 0; s < xmlStaves_ && previous != nullptr; ++s) {
            tunings = tunings || tuningChanges(m, s);
        }
        const bool repeats =
            std::ranges::any_of(repeatStyles_, [m](const std::vector<RepeatStyle>& styles) {
                return styles[m] != RepeatStyle::None;
            });
        if (!key && !time && !clefs && !tunings && !repeats) {
            return;
        }
        xml.open("attributes");
        if (previous == nullptr) {
            xml.number("divisions", grid_.divisions());
        }
        if (key) {
            xml.start("key");
            if (percussion_) {
                xml.attribute("print-object", "no");
            }
            xml.endOpen();
            xml.number("fifths", writtenFifths(header.keySignature, m));
            xml.text("mode", header.keySignature.mode() == KeyMode::Minor ? "minor" : "major");
            xml.close("key");
        }
        if (time) {
            xml.open("time");
            xml.number("beats", header.timeSignature.numerator());
            xml.number("beat-type", header.timeSignature.denominator());
            xml.close("time");
        }
        if (previous == nullptr) {
            if (xmlStaves_ > 1) {
                xml.number("staves", xmlStaves_);
            }
            for (int s = 0; s < xmlStaves_; ++s) {
                writeClef(xml, s, 0);
            }
            for (int s = 0; s < xmlStaves_; ++s) {
                writeStaffDetails(xml, s, 0);
            }
            if (transposition_.semitones() != 0) {
                xml.open("transpose");
                xml.number("diatonic", transposition_.diatonic);
                xml.number("chromatic", transposition_.chromatic);
                if (transposition_.octaveChange != 0) {
                    xml.number("octave-change", transposition_.octaveChange);
                }
                xml.close("transpose");
            }
        } else {
            for (int s = 0; s < staffCount_; ++s) {
                if (clefChanges(m, s)) {
                    writeClef(xml, s, m);
                }
            }
            for (int s = 0; s < xmlStaves_; ++s) {
                if (tuningChanges(m, s)) {
                    writeStaffDetails(xml, s, m);
                }
            }
        }
        for (std::size_t s = 0; s < repeatStyles_.size(); ++s) {
            writeRepeatStyle(xml, s, repeatStyles_[s][m]);
        }
        xml.close("attributes");
    }

    /// Where each staff's runs of measure repeats start and stop (ADR-0102):
    /// a run goes on while each measure repeats as the one before says.
    void collectRepeatStyles() {
        repeatStyles_.assign(track_.staffCount(),
                             std::vector<RepeatStyle>(song_.measureCount(), RepeatStyle::None));
        for (std::size_t s = 0; s < track_.staffCount(); ++s) {
            const Staff& staff = track_.staff(s);
            int size = 0;          // the run's measures per repeat, 0 out of a run
            std::size_t first = 0; // its first measure
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                const MeasureRepeat repeat = staff.measure(m).repeat;
                MeasureRepeat expected = MeasureRepeat::None;
                if (size == 1) {
                    expected = MeasureRepeat::One;
                } else if (size == 2) {
                    expected =
                        (m - first) % 2 == 0 ? MeasureRepeat::TwoFirst : MeasureRepeat::TwoSecond;
                }
                if (repeat == expected) {
                    continue;
                }
                if (repeat == MeasureRepeat::None) {
                    repeatStyles_[s][m] = RepeatStyle::Stop;
                    size = 0;
                    continue;
                }
                size = repeat == MeasureRepeat::One ? 1 : 2;
                first = m;
                repeatStyles_[s][m] = size == 1 ? RepeatStyle::StartOne : RepeatStyle::StartTwo;
            }
        }
    }

    /// A run of measure repeats starting or stopping on staff s, numbered
    /// when the part has more staves than one; a TAB copy shares its staff's.
    void writeRepeatStyle(XmlWriter& xml, std::size_t s, RepeatStyle style) const {
        if (style == RepeatStyle::None) {
            return;
        }
        xml.start("measure-style");
        if (staffCount_ > 1) {
            xml.attribute("number", static_cast<std::int64_t>(s + 1));
        }
        xml.endOpen();
        xml.start("measure-repeat");
        if (style == RepeatStyle::Stop) {
            xml.attribute("type", "stop");
            xml.endEmpty();
        } else {
            xml.attribute("type", "start");
            xml.endNumber("measure-repeat", style == RepeatStyle::StartOne ? 1 : 2);
        }
        xml.close("measure-style");
    }

    /// Whether measure m changes the clef of staff s (ADR-0087); TAB staves
    /// keep theirs.
    [[nodiscard]] bool clefChanges(std::size_t m, int s) const {
        if (m == 0 || s >= staffCount_) {
            return false;
        }
        const Staff& staff = track_.staff(static_cast<std::size_t>(s));
        const std::optional<Clef>& clef = staff.measure(m).clef;
        return clef && *clef != staff.clefAt(m - 1);
    }

    /// The clef of staff s in force at measure m.
    void writeClef(XmlWriter& xml, int s, std::size_t m) const {
        xml.start("clef");
        if (xmlStaves_ > 1) {
            xml.attribute("number", s + 1);
        }
        xml.endOpen();
        const auto sign = [&xml](std::string_view name, int line, int octaveChange) {
            xml.text("sign", name);
            if (line != 0) {
                xml.number("line", line);
            }
            if (octaveChange != 0) {
                xml.number("clef-octave-change", octaveChange);
            }
        };
        if (s >= staffCount_) {
            sign("TAB", 5, 0);
        } else {
            const Staff& staff = track_.staff(static_cast<std::size_t>(s));
            // The octave its own clef stands for, in every clef (ADR-0087).
            const int octave = core::hasOctave(staff.clef()) ? -1 : 0;
            switch (staff.clefAt(m)) {
            case Clef::Treble:
                sign("G", 2, 0);
                break;
            case Clef::Treble8vb:
                sign("G", 2, -1);
                break;
            case Clef::Bass:
                sign("F", 4, 0);
                break;
            case Clef::Bass8vb:
                sign("F", 4, -1);
                break;
            case Clef::Alto:
                sign("C", 3, octave);
                break;
            case Clef::Tenor:
                sign("C", 4, octave);
                break;
            case Clef::Percussion:
                sign("percussion", 0, 0);
                break;
            }
        }
        xml.close("clef");
    }

    /// Whether measure m retunes the strings of staff s (ADR-0201); a TAB copy
    /// shares its staff's.
    [[nodiscard]] bool tuningChanges(std::size_t m, int s) const {
        const bool tab = s >= staffCount_;
        const Staff& staff = track_.staff(tab ? 0 : static_cast<std::size_t>(s));
        if (m == 0 || percussion_ || !staff.tuning() || (tabCopy_ && !tab)) {
            return false;
        }
        const SharedOptional<Tuning>& tuning = staff.measure(m).tuning;
        return tuning && *tuning != *staff.tuningAt(m - 1);
    }

    /// Tuning and capo: on the TAB staff of a single fretted staff, otherwise on
    /// each fretted staff; the tuning in force at measure m (ADR-0201).
    void writeStaffDetails(XmlWriter& xml, int s, std::size_t m) const {
        const bool tab = s >= staffCount_;
        const Staff& staff = track_.staff(tab ? 0 : static_cast<std::size_t>(s));
        if (percussion_ || !staff.tuning() || (tabCopy_ && !tab)) {
            return;
        }
        const Tuning& tuning = *staff.tuningAt(m);
        xml.start("staff-details");
        if (xmlStaves_ > 1) {
            xml.attribute("number", s + 1);
        }
        xml.endOpen();
        if (tab) {
            xml.number("staff-lines", tuning.stringCount());
        }
        // Lines count from the bottom of the TAB staff: the lowest string.
        for (int line = 1; line <= tuning.stringCount(); ++line) {
            const Pitch open = tuning.openString(tuning.stringCount() - line + 1);
            xml.start("staff-tuning");
            xml.attribute("line", line);
            xml.endOpen();
            xml.text("tuning-step", kStepNames[static_cast<std::size_t>(open.step())]);
            if (open.alter() != 0) {
                xml.number("tuning-alter", open.alter());
            }
            xml.number("tuning-octave", open.octave());
            xml.close("staff-tuning");
        }
        if (staff.capo() != 0) {
            xml.number("capo", staff.capo());
        }
        xml.close("staff-details");
    }

    // ---- Directions -----------------------------------------------------------------

    // The signs and jumps (ADR-0049), in the first part: a glyph or a text for
    // the reader and a <sound> attribute for playback, which names the second
    // segno and coda "segno-segno" and "double-coda".
    static void writeNavigation(XmlWriter& xml, std::string_view glyph, std::string_view words,
                                std::string_view attribute, std::string_view value) {
        xml.start("direction");
        xml.attribute("placement", "above");
        xml.endOpen();
        xml.open("direction-type");
        if (glyph.empty()) {
            xml.text("words", words);
        } else {
            xml.empty(glyph);
        }
        xml.close("direction-type");
        xml.start("sound");
        xml.attribute(attribute, value);
        xml.endEmpty();
        xml.close("direction");
    }

    // The section's name (ADR-0062) and the signs open the measure.
    void writeSigns(XmlWriter& xml, std::size_t m) const {
        const MeasureHeader& header = song_.measureHeader(m);
        if (!header.section.empty()) {
            xml.start("direction");
            xml.attribute("placement", "above");
            xml.endOpen();
            xml.open("direction-type");
            xml.text("rehearsal", header.section);
            xml.close("direction-type");
            xml.close("direction");
        }
        if (header.segno) {
            writeNavigation(xml, "segno", {}, "segno", "segno");
        }
        if (header.segnoSegno) {
            writeNavigation(xml, "segno", {}, "segno", "segno-segno");
        }
        if (header.coda) {
            writeNavigation(xml, "coda", {}, "coda", "coda");
        }
        if (header.doubleCoda) {
            writeNavigation(xml, "coda", {}, "coda", "double-coda");
        }
        // The triplet feel where it changes (ADR-0104).
        const TripletFeel before =
            m == 0 ? TripletFeel::None : song_.measureHeader(m - 1).tripletFeel;
        if (header.tripletFeel != before) {
            writeSwing(xml, header.tripletFeel);
        }
    }

    static void writeSwing(XmlWriter& xml, TripletFeel feel) {
        xml.open("sound");
        xml.open("swing");
        if (feel == TripletFeel::None) {
            xml.empty("straight");
        } else {
            const bool sixteenth = feel == TripletFeel::Sixteenth ||
                                   feel == TripletFeel::DottedSixteenth ||
                                   feel == TripletFeel::ScottishSixteenth;
            const bool dotted =
                feel == TripletFeel::DottedEighth || feel == TripletFeel::DottedSixteenth;
            const bool scottish =
                feel == TripletFeel::ScottishEighth || feel == TripletFeel::ScottishSixteenth;
            xml.number("first", scottish ? 1 : (dotted ? 3 : 2));
            xml.number("second", scottish ? 3 : 1);
            xml.text("swing-type", sixteenth ? "16th" : "eighth");
        }
        xml.close("swing");
        xml.close("sound");
    }

    // Fine, To Coda and the jump close it.
    void writeJumps(XmlWriter& xml, std::size_t m) const {
        const MeasureHeader& header = song_.measureHeader(m);
        if (header.fine) {
            writeNavigation(xml, {}, "Fine", "fine", "yes");
        }
        if (header.toCoda) {
            writeNavigation(xml, {}, "To Coda", "tocoda", "coda");
        }
        if (header.toDoubleCoda) {
            writeNavigation(xml, {}, "To Double Coda", "tocoda", "double-coda");
        }
        if (header.jump == JumpTo::None) {
            return;
        }
        constexpr std::array<std::string_view, 4> kTexts{"", "D.C.", "D.S.", "D.S.S."};
        constexpr std::array<std::string_view, 4> kEndings{"", " al Fine", " al Coda",
                                                           " al Double Coda"};
        const std::string words =
            std::string(kTexts.at(static_cast<std::size_t>(header.jump))) +
            std::string(kEndings.at(static_cast<std::size_t>(header.jumpThen)));
        if (header.jump == JumpTo::Start) {
            writeNavigation(xml, {}, words, "dacapo", "yes");
        } else {
            writeNavigation(xml, {}, words, "dalsegno",
                            header.jump == JumpTo::Segno ? "segno" : "segno-segno");
        }
    }

    void collectTempoMarks(std::size_t m) {
        const MeasureHeader& header = song_.measureHeader(m);
        const bool changeAtStart =
            m == 0 && !header.tempoChanges.empty() && header.tempoChanges.front().offset.isZero();
        if (m == 0) {
            if (changeAtStart) {
                warnings_.add({}, "a tempo change at the start replaces the start tempo", 0);
            } else {
                tempoMarks_.push_back(
                    TempoMark{.offset = Fraction(0), .tempo = writable(song_.startTempo(), m)});
            }
        }
        for (std::size_t i = 0; i < header.tempoChanges.size(); ++i) {
            const TempoChange& change = header.tempoChanges[i];
            TempoMark mark{.offset = change.offset,
                           .tempo = writable(change.tempo, m),
                           .endsRamp = std::exchange(rampOpen_, false)};
            if (const TempoChange* next = change.gradual ? changeAfter(m, i) : nullptr) {
                mark.word = rampWord(change.tempo, next->tempo);
                rampOpen_ = !mark.word.empty();
            }
            tempoMarks_.push_back(mark);
        }
    }

    /// The tempo change after the `index`th of measure `m`, if any.
    [[nodiscard]] const TempoChange* changeAfter(std::size_t m, std::size_t index) const {
        for (std::size_t at = m; at < song_.measureCount(); ++at) {
            const auto& changes = song_.measureHeader(at).tempoChanges;
            const std::size_t from = at == m ? index + 1 : 0;
            if (from < changes.size()) {
                return &changes[from];
            }
        }
        return nullptr;
    }

    /// A ramp to the same speed is no ramp: nothing to write.
    static std::string_view rampWord(const Tempo& from, const Tempo& to) {
        const double start = from.wholesPerSecond();
        const double end = to.wholesPerSecond();
        return end > start ? "accel." : end < start ? "rit." : "";
    }

    /// A metronome mark has no tuplets: such beat units become quarter notes.
    Tempo writable(const Tempo& tempo, std::size_t m) {
        if (tempo.beatUnit().tuplet() == Tuplet{}) {
            return tempo;
        }
        warnings_.add({}, "tempos with a tuplet beat unit written in quarter notes", m);
        const double quarters = tempo.bpm() * tempo.beatUnit().length().toDouble() * 4.0;
        return Tempo(std::clamp(quarters, Tempo::kMinBpm, Tempo::kMaxBpm));
    }

    static void writeDashes(XmlWriter& xml, std::string_view type) {
        xml.open("direction-type");
        xml.start("dashes");
        xml.attribute("type", type);
        xml.endEmpty();
        xml.close("direction-type");
    }

    /// Tempo marks inside [from, to) are written before the element that starts
    /// at `from`, with an offset when they fall inside it; `to` empty: all left.
    void flushTempo(XmlWriter& xml, const Fraction& from, std::optional<Fraction> to) {
        for (TempoMark& mark : tempoMarks_) {
            if (mark.written || mark.offset < from || (to && mark.offset >= *to)) {
                continue;
            }
            mark.written = true;
            const Tempo& tempo = mark.tempo;
            xml.start("direction");
            xml.attribute("placement", "above");
            xml.endOpen();
            if (mark.endsRamp) {
                writeDashes(xml, "stop");
            }
            xml.open("direction-type");
            xml.open("metronome");
            xml.text("beat-unit", kTypeNames[static_cast<std::size_t>(tempo.beatUnit().value())]);
            for (int dot = 0; dot < tempo.beatUnit().dots(); ++dot) {
                xml.empty("beat-unit-dot");
            }
            xml.text("per-minute", decimal(tempo.bpm()));
            xml.close("metronome");
            xml.close("direction-type");
            if (!mark.word.empty()) {
                xml.open("direction-type");
                xml.start("words");
                xml.attribute("font-style", "italic");
                xml.endText("words", mark.word);
                xml.close("direction-type");
                writeDashes(xml, "start");
            }
            if (mark.offset != from) {
                xml.start("offset");
                xml.attribute("sound", "yes");
                xml.endNumber("offset", grid_.toDivisions(mark.offset - from));
            }
            xml.start("sound");
            xml.attribute("tempo",
                          decimal(tempo.bpm() * tempo.beatUnit().length().toDouble() * 4.0));
            xml.endEmpty();
            xml.close("direction");
        }
    }

    /// The track's mix changes in measure `m` (ADR-0191), one mark per place.
    /// MusicXML has no way to move a MIDI volume or pan gradually, and the
    /// importer reads a sound at the very start as the start mix.
    void collectMixMarks(std::size_t m) {
        mixMarks_.clear();
        for (const MixChange& change : core::changesIn(track_, m)) {
            if (change.parameter == MixParameter::ReverbSend ||
                change.parameter == MixParameter::DelaySend) {
                continue; // MusicXML has no sends (ADR-0456)
            }
            const bool program = change.parameter == MixParameter::Program; // ADR-0208
            if (m == 0 && change.offset.isZero() && program) {
                warnings_.add(track_.name(),
                              "a sound change at the start replaces the track's sound", m);
            } else if (m == 0 && change.offset.isZero()) {
                warnings_.add(track_.name(),
                              "a volume or pan change at the start replaces the start mix", m);
            }
            if (change.gradual) {
                warnings_.add(track_.name(),
                              "gradual volume and pan changes written as sudden ones", m);
            }
            if (mixMarks_.empty() || mixMarks_.back().offset != change.offset) {
                mixMarks_.push_back(MixMark{.offset = change.offset});
            }
            MixMark& mark = mixMarks_.back();
            if (program) {
                mark.program = static_cast<int>(change.value);
            } else {
                (change.parameter == MixParameter::Volume ? mark.volume : mark.pan) = change.value;
            }
        }
    }

    /// Mix marks inside [from, to) are written before the element that starts
    /// at `from`, with an offset when they fall inside it; `to` empty: all
    /// left. Each is a <sound> of its own, as it shows nothing, setting every
    /// MIDI instrument of the part as the part list does.
    void flushMix(XmlWriter& xml, const Fraction& from, std::optional<Fraction> to) {
        for (MixMark& mark : mixMarks_) {
            if (mark.written || mark.offset < from || (to && mark.offset >= *to)) {
                continue;
            }
            mark.written = true;
            xml.open("sound");
            const auto midi = [&](int number) {
                xml.start("midi-instrument");
                xml.attribute("id", std::format("{}-I{}", id_, number));
                xml.endOpen();
                if (mark.program) {
                    xml.number("midi-program", *mark.program + 1);
                }
                if (mark.volume) {
                    xml.text("volume", decimal(fourDecimals(*mark.volume * 100.0)));
                }
                if (mark.pan) {
                    xml.text("pan", decimal(fourDecimals(*mark.pan * 90.0)));
                }
                xml.close("midi-instrument");
            };
            if (percussion_ && !drumKeys_.empty()) {
                for (const int key : drumKeys_) {
                    midi(key + 1);
                }
            } else {
                midi(1);
            }
            if (mark.offset != from) {
                xml.start("offset");
                xml.attribute("sound", "yes");
                xml.endNumber("offset", grid_.toDivisions(mark.offset - from));
            }
            xml.close("sound");
        }
    }

    /// Dynamics are marked per staff where they change, from MF. Notes that
    /// start together on a staff share the mark, so they need one dynamic.
    void collectDynamicMarks(const Measure& measure, std::size_t staff, std::size_t m) {
        auto& onsets = onsets_;
        onsets.clear();
        std::size_t voices = 0;
        for (const Voice& voice : measure.voices) {
            Fraction onset;
            if (!voice.isEmpty()) {
                ++voices;
            }
            for (const Beat& beat : voice.beats) {
                for (const Note& note : beat.notes) {
                    onsets.push_back(Onset{.onset = onset, .dynamic = note.effects.dynamic});
                }
                onset += beat.duration.length();
            }
        }
        if (voices > 1) {
            std::ranges::stable_sort(onsets, std::less<>{}, &Onset::onset);
        }
        Dynamic& current = dynamics_[staff];
        for (std::size_t i = 0; i < onsets.size();) {
            const Onset& first = onsets[i];
            bool mixed = false;
            std::size_t j = i;
            for (; j < onsets.size() && onsets[j].onset == first.onset; ++j) {
                mixed = mixed || onsets[j].dynamic != first.dynamic;
            }
            if (mixed) {
                warn("notes of different dynamics at the same time written with one dynamic", m);
            }
            if (first.dynamic != current) {
                dynamicMarks_.push_back(
                    DynamicMark{.onset = first.onset, .dynamic = first.dynamic});
                current = first.dynamic;
            }
            i = j;
        }
    }

    void flushDynamics(XmlWriter& xml, const Fraction& onset, int staffNumber) {
        for (DynamicMark& mark : dynamicMarks_) {
            if (mark.written || mark.onset != onset) {
                continue;
            }
            mark.written = true;
            xml.start("direction");
            xml.attribute("placement", "below");
            xml.endOpen();
            xml.open("direction-type");
            xml.open("dynamics");
            xml.empty(detail::nameOf(detail::kDynamics, mark.dynamic));
            xml.close("dynamics");
            xml.close("direction-type");
            if (xmlStaves_ > 1) {
                xml.number("staff", staffNumber);
            }
            // <sound dynamics> is a percentage of forte, MIDI velocity 90.
            xml.start("sound");
            xml.attribute("dynamics", static_cast<std::int64_t>(std::lround(
                                          dynamicVelocity(mark.dynamic) * 100.0 / 90.0)));
            xml.endEmpty();
            xml.close("direction");
        }
    }

    /// An accent written with the dynamics, on one beat alone (ADR-0478).
    void writeStress(XmlWriter& xml, core::Stress stress, int staffNumber) {
        if (stress == core::Stress::None) {
            return;
        }
        xml.start("direction");
        xml.attribute("placement", "below");
        xml.endOpen();
        xml.open("direction-type");
        xml.open("dynamics");
        xml.empty(detail::nameOf(detail::kStresses, stress));
        xml.close("dynamics");
        xml.close("direction-type");
        if (xmlStaves_ > 1) {
            xml.number("staff", staffNumber);
        }
        xml.close("direction");
    }

    /// Bowed strings plucked from here on, or bowed again (ADR-0478).
    void writePizzicato(XmlWriter& xml, core::Pizzicato pizzicato, int staffNumber) {
        if (pizzicato == core::Pizzicato::None) {
            return;
        }
        const bool plucked = pizzicato == core::Pizzicato::Pizzicato;
        xml.start("direction");
        xml.attribute("placement", "above");
        xml.endOpen();
        xml.open("direction-type");
        xml.text("words", plucked ? "pizz." : "arco");
        xml.close("direction-type");
        if (xmlStaves_ > 1) {
            xml.number("staff", staffNumber);
        }
        xml.start("sound");
        xml.attribute("pizzicato", plucked ? "yes" : "no");
        xml.endEmpty();
        xml.close("direction");
    }

    /// A wedge's start or stop; voices number their wedges apart.
    void writeWedge(XmlWriter& xml, std::string_view type, std::size_t voice, int staffNumber) {
        xml.start("direction");
        xml.attribute("placement", "below");
        xml.endOpen();
        xml.open("direction-type");
        xml.start("wedge");
        xml.attribute("type", type);
        xml.attribute("number", static_cast<std::int64_t>(voice + 1));
        xml.endEmpty();
        xml.close("direction-type");
        if (xmlStaves_ > 1) {
            xml.number("staff", staffNumber);
        }
        xml.close("direction");
    }

    /// An octave line's start or stop (ADR-0089): 8va writes the notes an
    /// octave down from their pitch.
    void writeOctaveShift(XmlWriter& xml, Ottava ottava, bool stop, int staffNumber) {
        const bool above = ottavaOctaves(ottava) > 0;
        xml.start("direction");
        xml.attribute("placement", above ? "above" : "below");
        xml.endOpen();
        xml.open("direction-type");
        xml.start("octave-shift");
        xml.attribute("type", stop ? "stop" : (above ? "down" : "up"));
        xml.attribute("size",
                      static_cast<std::int64_t>(std::abs(ottavaOctaves(ottava)) == 2 ? 15 : 8));
        xml.endEmpty();
        xml.close("direction-type");
        if (xmlStaves_ > 1) {
            xml.number("staff", staffNumber);
        }
        xml.close("direction");
    }

    /// The octave lines of a measure, in order: the runs of all its voices
    /// joined (ADR-0089). A staff holds one line at a time, so where two
    /// different ones overlap, the one that started first ends first.
    static std::vector<OctaveSpan> octaveSpans(const Measure& measure) {
        std::vector<OctaveSpan> spans;
        for (const Voice& voice : measure.voices) {
            Fraction at;
            for (const Beat& beat : voice.beats) {
                const Fraction end = at + beat.duration.length();
                if (beat.effects.ottava != Ottava::None) {
                    spans.push_back({.start = at, .end = end, .ottava = beat.effects.ottava});
                }
                at = end;
            }
        }
        std::ranges::stable_sort(spans, {}, &OctaveSpan::start);
        std::size_t kept = 0;
        for (OctaveSpan span : spans) {
            if (kept > 0) {
                OctaveSpan& last = spans[kept - 1];
                if (last.ottava == span.ottava && span.start <= last.end) {
                    last.end = std::max(last.end, span.end);
                    continue;
                }
                span.start = std::max(span.start, last.end);
            }
            if (span.start < span.end) {
                spans[kept++] = span;
            }
        }
        spans.resize(kept);
        return spans;
    }

    /// Where the octave lines of a staff's measure start and stop, whichever
    /// voices hold them. A TAB staff has none of its own.
    void collectOctaveMarks(const Staff& staff, std::size_t m) {
        octaveMarks_.clear();
        if (tabPass_) {
            return;
        }
        for (const OctaveSpan& span : octaveSpans(staff.measure(m))) {
            // One that reaches the barline goes on under the same line.
            bool goesOn = false;
            if (span.start.isZero() && m > 0) {
                const std::vector<OctaveSpan> before = octaveSpans(staff.measure(m - 1));
                goesOn = !before.empty() && before.back().ottava == span.ottava &&
                         before.back().end == lengthOf(staff.measure(m - 1));
            }
            if (!goesOn) {
                octaveMarks_.push_back({.at = span.start, .ottava = span.ottava});
            }
            bool staysOn = false;
            if (m + 1 < staff.measureCount() && span.end == lengthOf(staff.measure(m))) {
                const std::vector<OctaveSpan> after = octaveSpans(staff.measure(m + 1));
                staysOn = !after.empty() && after.front().ottava == span.ottava &&
                          after.front().start.isZero();
            }
            if (!staysOn) {
                octaveMarks_.push_back({.at = span.end, .ottava = span.ottava, .stop = true});
            }
        }
    }

    /// Writes the octave marks at `at`, the stops or the starts, that no voice
    /// before had a beat to write them at.
    void flushOctaves(XmlWriter& xml, const Fraction& at, bool stops, int staffNumber) {
        for (OctaveMark& mark : std::ranges::equal_range(octaveMarks_, at, {}, &OctaveMark::at)) {
            if (!mark.written && mark.stop == stops) {
                writeOctaveShift(xml, mark.ottava, stops, staffNumber);
                mark.written = true;
            }
        }
    }

    /// A start, change or stop of the sustain pedal (ADR-0092), drawn as a line.
    void writePedal(XmlWriter& xml, std::string_view type, int staffNumber) {
        xml.start("direction");
        xml.attribute("placement", "below");
        xml.endOpen();
        xml.open("direction-type");
        xml.start("pedal");
        xml.attribute("type", type);
        xml.attribute("line", "yes");
        if (type == "start") {
            xml.attribute("sign", "yes");
        }
        xml.endEmpty();
        xml.close("direction-type");
        if (xmlStaves_ > 1) {
            xml.number("staff", staffNumber);
        }
        xml.close("direction");
    }

    /// Where the pedal of a staff's measure goes down, is changed and comes up,
    /// whichever voices hold it (ADR-0092). A TAB staff has none of its own.
    void collectPedalMarks(const Staff& staff, std::size_t m) {
        pedalMarks_.clear();
        if (tabPass_) {
            return;
        }
        const std::vector<core::PedalSpan> spans = core::pedalSpans(staff.measure(m));
        for (std::size_t i = 0; i < spans.size(); ++i) {
            const core::PedalSpan& span = spans[i];
            const bool wasDown =
                i > 0 ? spans[i - 1].end == span.start
                      : span.start.isZero() && m > 0 && endsPedalled(staff.measure(m - 1));
            if (!wasDown) {
                pedalMarks_.push_back({.at = span.start, .type = "start"});
            } else if (span.change) {
                pedalMarks_.push_back({.at = span.start, .type = "change"});
            }
            const bool staysDown = i + 1 < spans.size() ? spans[i + 1].start == span.end
                                                        : span.end == lengthOf(staff.measure(m)) &&
                                                              m + 1 < staff.measureCount() &&
                                                              startsPedalled(staff.measure(m + 1));
            if (!staysDown) {
                pedalMarks_.push_back({.at = span.end, .type = "stop"});
            }
        }
    }

    /// The length of a measure's longest voice.
    static Fraction lengthOf(const Measure& measure) {
        Fraction length;
        for (const Voice& voice : measure.voices) {
            length = std::max(length, voice.length());
        }
        return length;
    }

    static bool startsPedalled(const Measure& measure) {
        const std::vector<core::PedalSpan> spans = core::pedalSpans(measure);
        return !spans.empty() && spans.front().start.isZero();
    }

    static bool endsPedalled(const Measure& measure) {
        const std::vector<core::PedalSpan> spans = core::pedalSpans(measure);
        return !spans.empty() && spans.back().end == lengthOf(measure);
    }

    /// Writes the pedal marks at `at`, the stops or the others, that no voice
    /// before had a beat to write them at.
    void flushPedals(XmlWriter& xml, const Fraction& at, bool stops, int staffNumber) {
        for (PedalMark& mark : std::ranges::equal_range(pedalMarks_, at, {}, &PedalMark::at)) {
            if (!mark.written && (mark.type == "stop") == stops) {
                writePedal(xml, mark.type, staffNumber);
                mark.written = true;
            }
        }
    }

    // ---- Voices and notes -------------------------------------------------------------

    /// Writes one voice of one staff and returns where it ends.
    Fraction writeVoice(XmlWriter& xml, const Staff& staff, std::size_t m, int s, std::size_t v,
                        const Fraction& measureLength) {
        const Voice& voice = staff.measure(m).voices[v];
        const int voiceNumber = s * 4 + static_cast<int>(v) + 1;
        const bool carriesTempo = s == 0 && v == 0;
        if (voice.isEmpty()) {
            if (carriesTempo) {
                flushTempo(xml, Fraction(0), std::nullopt);
                flushMix(xml, Fraction(0), std::nullopt);
            }
            // An empty voice before the last one only keeps the voice numbers.
            xml.start("note");
            if (v > 0) {
                xml.attribute("print-object", "no");
            }
            xml.endOpen();
            xml.start("rest");
            xml.attribute("measure", "yes");
            xml.endEmpty();
            xml.number("duration", grid_.toDivisions(measureLength));
            xml.number("voice", voiceNumber);
            if (xmlStaves_ > 1) {
                xml.number("staff", s + 1);
            }
            xml.close("note");
            return measureLength;
        }
        markTuplets(voice);
        const TieChains ties(song_, staff, v);
        std::vector<bool>* words =
            tabPass_ ? nullptr : &words_[static_cast<std::size_t>(s) * Measure::kMaxVoices + v];
        Fraction onset;
        for (std::size_t i = 0; i < voice.beats.size(); ++i) {
            const Beat& beat = voice.beats[i];
            if (beat.room != 0) {
                warn("room before beats dropped", m);
            }
            const Fraction length = beat.duration.length();
            if (carriesTempo) {
                flushTempo(xml, onset, onset + length);
                flushMix(xml, onset, onset + length);
            }
            flushDynamics(xml, onset, s + 1);
            const Beat* previous = beatBefore(staff, m, v, i);
            const Beat* next = beatAfter(staff, m, v, i);
            flushOctaves(xml, onset, false, s + 1);
            flushPedals(xml, onset, false, s + 1);
            // A run of beats with one hairpin is a wedge from its first beat to
            // the end of its last (ADR-0078).
            const Hairpin hairpin = tabPass_ ? Hairpin::None : beat.effects.hairpin;
            if (hairpin != Hairpin::None &&
                (previous == nullptr || previous->effects.hairpin != hairpin)) {
                writeWedge(xml, hairpin == Hairpin::Crescendo ? "crescendo" : "diminuendo", v,
                           s + 1);
            }
            if (beat.chord && !tabPass_) {
                writeHarmony(xml, *beat.chord, s + 1);
            }
            if (beat.text && !tabPass_) {
                writeWords(xml, *beat.text, s + 1);
            }
            if (!tabPass_) {
                writePizzicato(xml, beat.effects.pizzicato, s + 1);
                writeStress(xml, beat.effects.stress, s + 1);
            }
            lineUp(previous, beat, next);
            writeGraces(xml, beat, voiceNumber, s + 1, m);
            // A slur from the first beat slurred in a row to the beat after the
            // last (ADR-0086), numbered by staff and voice; a beat slurred to
            // nothing after it starts none.
            const int slur = (voiceNumber - 1) % kSlurNumbers + 1;
            const bool slurred = !tabPass_ && previous != nullptr && previous->effects.slur;
            const bool starts = !tabPass_ && beat.effects.slur && !slurred && next != nullptr;
            const bool stops = slurred && (!beat.effects.slur || next == nullptr);
            writeBeat(xml, BeatPlace{.beat = &beat,
                                     .at = principal_,
                                     .tieNext = ties.beatAfter(m, i),
                                     .ties = &ties,
                                     .beatIndex = i,
                                     .voice = voiceNumber,
                                     .staff = s + 1,
                                     .measure = m,
                                     .tuplet = tuplets_[i],
                                     .slurStart = starts ? slur : 0,
                                     .slurStop = stops ? slur : 0,
                                     .words = words});
            if (hairpin != Hairpin::None && (next == nullptr || next->effects.hairpin != hairpin)) {
                writeWedge(xml, "stop", v, s + 1);
            }
            onset += length;
            flushOctaves(xml, onset, true, s + 1);
            flushPedals(xml, onset, true, s + 1);
        }
        if (carriesTempo) {
            flushTempo(xml, onset, std::nullopt);
            flushMix(xml, onset, std::nullopt);
        }
        return onset;
    }

    /// Tuplet brackets: consecutive beats of one tuplet, closed where the shared
    /// rule says (TupletGroupCloser, ADR-0461), when the tuplet changes or at
    /// the end.
    void markTuplets(const Voice& voice) {
        tuplets_.assign(voice.beats.size(), 0);
        for (std::size_t i = 0; i < voice.beats.size();) {
            const Tuplet tuplet = voice.beats[i].duration.tuplet();
            if (tuplet.isNone()) {
                ++i;
                continue;
            }
            const std::size_t first = i;
            TupletGroupCloser closer;
            while (i < voice.beats.size() && voice.beats[i].duration.tuplet() == tuplet) {
                const bool closes = closer.add(voice.beats[i].duration);
                ++i;
                if (closes) {
                    break;
                }
            }
            tuplets_[first] = static_cast<std::uint8_t>(tuplets_[first] | kTupletStart);
            tuplets_[i - 1] = static_cast<std::uint8_t>(tuplets_[i - 1] | kTupletStop);
        }
    }

    /// A chord symbol before its beat (ADR-0080): the name's root, kind (with
    /// the name's own suffix to print) and bass, and its diagram as a frame. A
    /// name that does not start with a pitch ("N.C.") is printed as it is.
    void writeHarmony(XmlWriter& xml, const ChordSymbol& chord, int staff) {
        xml.start("harmony");
        if (chord.diagram) {
            xml.attribute("print-frame", "yes");
        }
        xml.endOpen();
        const std::optional<ChordNameParts> spelling = splitChordName(chord.name);
        xml.open("root");
        if (spelling) {
            writeStep(xml, "root-step", "root-alter", spelling->root);
        } else {
            xml.start("root-step");
            xml.attribute("text", "");
            xml.endText("root-step", "C");
        }
        xml.close("root");
        xml.start("kind");
        xml.attribute("text", spelling ? spelling->suffix : std::string_view(chord.name));
        xml.endText("kind", spelling ? kindFor(spelling->suffix) : "none");
        if (spelling && spelling->bass) {
            xml.open("bass");
            writeStep(xml, "bass-step", "bass-alter", *spelling->bass);
            xml.close("bass");
        }
        if (chord.diagram) {
            writeFrame(xml, *chord.diagram);
        }
        if (xmlStaves_ > 1) {
            xml.number("staff", staff);
        }
        xml.close("harmony");
    }

    /// A beat's text: words above its staff (ADR-0081).
    void writeWords(XmlWriter& xml, std::string_view text, int staff) const {
        xml.start("direction");
        xml.attribute("placement", "above");
        xml.endOpen();
        xml.open("direction-type");
        xml.text("words", text);
        xml.close("direction-type");
        if (xmlStaves_ > 1) {
            xml.number("staff", staff);
        }
        xml.close("direction");
    }

    static void writeStep(XmlWriter& xml, std::string_view step, std::string_view alter,
                          const ChordPitch& pitch) {
        xml.text(step, kStepNames[static_cast<std::size_t>(pitch.step)]);
        if (pitch.alter != 0) {
            xml.number(alter, pitch.alter);
        }
    }

    /// String 1 is the highest; strings not played get no <frame-note>.
    static void writeFrame(XmlWriter& xml, const ChordDiagram& diagram) {
        xml.open("frame");
        xml.number("frame-strings", static_cast<std::int64_t>(diagram.frets.size()));
        int highest = diagram.firstFret;
        for (const std::int8_t fret : diagram.frets) {
            highest = std::max<int>(highest, fret);
        }
        xml.number("frame-frets", std::max(4, highest - diagram.firstFret + 1));
        if (diagram.firstFret > 1) {
            xml.number("first-fret", diagram.firstFret);
        }
        for (std::size_t i = 0; i < diagram.frets.size(); ++i) {
            if (diagram.frets[i] == ChordDiagram::kMuted) {
                continue;
            }
            xml.open("frame-note");
            xml.number("string", static_cast<std::int64_t>(i + 1));
            xml.number("fret", diagram.frets[i]);
            xml.close("frame-note");
        }
        xml.close("frame");
    }

    /// The notes written around `beat`, in the order they are written, for the
    /// slides, hammer-ons and pull-offs between them: the beat before it, its
    /// grace notes, its own, the next beat's grace notes and that beat's.
    void lineUp(const Beat* previous, const Beat& beat, const Beat* next) {
        line_.clear();
        line_.push_back(previous != nullptr ? &previous->notes : nullptr);
        for (const Grace& grace : beat.graces) {
            line_.push_back(&grace.notes);
        }
        principal_ = line_.size();
        line_.push_back(&beat.notes);
        if (next != nullptr) {
            for (const Grace& grace : next->graces) {
                line_.push_back(&grace.notes);
            }
            line_.push_back(&next->notes);
        }
    }

    /// The place in line_ that a note at `at` goes on from: the nearest with a
    /// note on its string, back to the beat before, taken when none has one;
    /// without a string, the place just before.
    [[nodiscard]] std::size_t continuedFrom(std::size_t at, const Note& note) const {
        if (!note.position) {
            return at - 1;
        }
        const std::size_t beatBeforeAt = at > principal_ ? principal_ : 0;
        for (std::size_t j = at - 1; j > beatBeforeAt; --j) {
            if (std::ranges::any_of(*line_[j], [&note](const Note& other) {
                    return other.position && other.position->string == note.position->string;
                })) {
                return j;
            }
        }
        return beatBeforeAt;
    }

    /// The grace notes leading into `beat`, before it and with no duration: a
    /// slash for those before the beat (acciaccaturas), none for those on it.
    void writeGraces(XmlWriter& xml, const Beat& beat, int voice, int staff, std::size_t m) {
        for (std::size_t g = 0; g < beat.graces.size(); ++g) {
            const Grace& grace = beat.graces[g];
            const Beat notes{.duration = grace.duration, .notes = grace.notes};
            const BeatPlace place{.beat = &notes,
                                  .at = g + 1,
                                  .voice = voice,
                                  .staff = staff,
                                  .measure = m,
                                  .grace = grace.onBeat ? kGraceOn : kGraceBefore};
            for (std::size_t n = 0; n < notes.notes.size(); ++n) {
                writeNote(xml, place, n);
            }
        }
    }

    void writeBeat(XmlWriter& xml, const BeatPlace& place) {
        const Beat& beat = *place.beat;
        if (beat.isRest()) {
            BeatEffects others = beat.effects;
            others.hairpin = Hairpin::None;
            others.fermata = Fermata::None;
            others.slur = false;
            others.ottava = Ottava::None;
            others.pedal = Pedal::None;
            others.pizzicato = core::Pizzicato::None;
            if (others != BeatEffects{}) {
                warn("effects on rests dropped", place.measure);
            }
            xml.open("note");
            xml.empty("rest");
            xml.number("duration", grid_.toDivisions(beat.duration.length()));
            xml.number("voice", place.voice);
            writeType(xml, beat.duration);
            if (xmlStaves_ > 1) {
                xml.number("staff", place.staff);
            }
            if (place.tuplet != 0 || beat.effects.fermata != Fermata::None ||
                place.slurStart != 0 || place.slurStop != 0) {
                xml.open("notations");
                writeTupletMarks(xml, place.tuplet);
                writeSlurs(xml, place);
                writeFermata(xml, beat.effects.fermata);
                xml.close("notations");
            }
            writeLyrics(xml, place);
            xml.close("note");
            return;
        }
        if (!beat.effects.whammyBar.isEmpty() || beat.effects.barVibrato != Vibrato::None) {
            warn("whammy bar dropped", place.measure);
        }
        if (beat.effects.fade != core::Fade::None) {
            warn("fades within a note dropped", place.measure);
        }
        if (beat.effects.pickScrape != core::PickScrape::None) {
            warn("pick scrapes dropped", place.measure);
        }
        if (beat.effects.strumTiming != core::StrumTiming{}) {
            warn("how long strums take dropped", place.measure);
        }
        if (beat.effects.bassTechnique == BassTechnique::Slap ||
            beat.effects.bassTechnique == BassTechnique::Pop) {
            warn("slap and pop dropped", place.measure);
        }
        for (std::size_t n = 0; n < beat.notes.size(); ++n) {
            writeNote(xml, place, n);
        }
    }

    void writeType(XmlWriter& xml, const Duration& duration) const {
        xml.text("type", kTypeNames[static_cast<std::size_t>(duration.value())]);
        for (int dot = 0; dot < duration.dots(); ++dot) {
            xml.empty("dot");
        }
        if (duration.tuplet() != Tuplet{}) {
            xml.open("time-modification");
            xml.number("actual-notes", duration.tuplet().actual());
            xml.number("normal-notes", duration.tuplet().normal());
            xml.close("time-modification");
        }
    }

    /// A fermata above the beat, its shape by its length (ADR-0085).
    static void writeFermata(XmlWriter& xml, Fermata fermata) {
        if (fermata == Fermata::None) {
            return;
        }
        xml.start("fermata");
        xml.attribute("type", "upright");
        xml.endText("fermata", fermata == Fermata::Short  ? "angled"
                               : fermata == Fermata::Long ? "square"
                                                          : "normal");
    }

    /// The slur a beat stops and the one it starts (ADR-0086).
    static void writeSlurs(XmlWriter& xml, const BeatPlace& place) {
        for (const auto& [number, type] :
             {std::pair{place.slurStop, "stop"}, std::pair{place.slurStart, "start"}}) {
            if (number != 0) {
                xml.start("slur");
                xml.attribute("type", type);
                xml.attribute("number", static_cast<std::int64_t>(number));
                xml.endEmpty();
            }
        }
    }

    static void writeTupletMarks(XmlWriter& xml, std::uint8_t marks) {
        if ((marks & kTupletStart) != 0) {
            xml.start("tuplet");
            xml.attribute("type", "start");
            xml.attribute("bracket", "yes");
            xml.endEmpty();
        }
        if ((marks & kTupletStop) != 0) {
            xml.start("tuplet");
            xml.attribute("type", "stop");
            xml.endEmpty();
        }
    }

    // Hairpins are not written in MusicXML: the dynamic's own velocity.
    static int effectiveVelocity(const NoteEffects& fx) noexcept {
        return writtenNoteVelocity(dynamicVelocity(fx.dynamic), fx);
    }

    static std::int64_t timingTicksOf(const Fraction& wholes) noexcept {
        return static_cast<std::int64_t>(
            std::llround((static_cast<double>(wholes.numerator()) *
                          static_cast<double>(NoteTiming::kTicksPerWhole)) /
                         static_cast<double>(wholes.denominator())));
    }

    void writeTimingAttribute(XmlWriter& xml, std::string_view name, std::int64_t ticks) const {
        const std::int64_t num = ticks * grid_.divisions();
        if (num % NoteTiming::kTicksPerQuarter == 0) {
            xml.attribute(name, num / NoteTiming::kTicksPerQuarter);
            return;
        }
        std::string text = std::format(
            "{:.9f}", static_cast<double>(num) / static_cast<double>(NoteTiming::kTicksPerQuarter));
        while (!text.empty() && text.back() == '0') {
            text.pop_back();
        }
        if (!text.empty() && text.back() == '.') {
            text.pop_back();
        }
        xml.attribute(name, text);
    }

    void writeNote(XmlWriter& xml, const BeatPlace& place, std::size_t n) {
        const Beat& beat = *place.beat;
        const Note& note = beat.notes[n];
        const NoteEffects& fx = note.effects;
        const BeatEffects& beatFx = beat.effects;
        const bool firstNote = n == 0;
        const int midi = note.pitch.midiNumber();

        // Connections to the notes written around it.
        const bool tieStart =
            place.tieNext != nullptr &&
            std::ranges::any_of(place.tieNext->notes, [&beat, n](const Note& other) {
                return other.effects.tiedFromPrevious && tiedNoteIn(beat, other) == n;
            });
        const Note* previousNote = nullptr;
        if (const auto* before = line_[continuedFrom(place.at, note)]) {
            if (const auto from = partnerIn(*before, note, n)) {
                previousNote = &(*before)[*from];
            }
        }
        const auto slides = [](const Note* other) {
            return other != nullptr && (other->effects.slideOut == SlideOut::Legato ||
                                        other->effects.slideOut == SlideOut::Shift);
        };
        // A note on another string takes the slide only as partnerIn()'s
        // fallback: never a grace note, nor past one on the sliding string.
        const bool slideStop =
            slides(previousNote) && (!note.position || !previousNote->position ||
                                     previousNote->position->string == note.position->string ||
                                     (place.grace == 0 && continuedFrom(place.at, *previousNote) ==
                                                              continuedFrom(place.at, note)));
        const bool slideStart = slides(&note);
        std::optional<bool> legatoStart; // true: hammer-on, false: pull-off
        for (std::size_t later = place.at + 1; later < line_.size() && !legatoStart; ++later) {
            const std::vector<Note>& others = *line_[later];
            for (std::size_t j = 0; j < others.size(); ++j) {
                const Note& other = others[j];
                if (other.effects.legatoFromPrevious && continuedFrom(later, other) == place.at &&
                    partnerIn(beat.notes, other, j) == n) {
                    legatoStart = other.pitch.midiNumber() >= midi;
                    break;
                }
            }
        }

        if (fx.letRing) {
            warn("let ring dropped", place.measure);
        }
        if (fx.slideOut == SlideOut::Shift) {
            warn("shift slides written as legato slides", place.measure);
        }

        std::optional<std::int64_t> attackTicks;
        std::optional<std::int64_t> releaseTicks;
        if (place.grace == 0 && place.ties != nullptr) {
            const TiePlace here{.measure = place.measure, .beat = place.beatIndex, .note = n};
            const bool continues = place.ties->previous(here).has_value();
            if (!continues && !fx.tiedFromPrevious && fx.timing.startOffset != 0) {
                attackTicks = fx.timing.startOffset;
            }
            if (!tieStart) {
                const TiePlace headPlace = place.ties->head(here);
                const Note* headNote = place.ties->noteAt(headPlace);
                if (headNote != nullptr && !headNote->effects.tiedFromPrevious &&
                    headNote->effects.timing.isCustom()) {
                    const NoteTiming& timing = headNote->effects.timing;
                    const std::int64_t writtenTicks =
                        timingTicksOf(place.ties->lengthFrom(headPlace));
                    const std::int64_t effectivePlayed =
                        timing.playedLength != 0 ? static_cast<std::int64_t>(timing.playedLength)
                                                 : writtenTicks;
                    const std::int64_t rel = static_cast<std::int64_t>(timing.startOffset) +
                                             effectivePlayed - writtenTicks;
                    if (rel != 0) {
                        releaseTicks = rel;
                    }
                }
            }
        }

        if (fx.velocity.isCustom() || attackTicks.has_value() || releaseTicks.has_value()) {
            xml.start("note");
            if (fx.velocity.isCustom()) {
                if (fx.velocity.mode == core::VelocityMode::Offset) {
                    warn("velocities relative to the dynamics written as fixed ones",
                         place.measure);
                }
                xml.attribute("dynamics", static_cast<std::int64_t>(
                                              std::lround(effectiveVelocity(fx) * 100.0 / 90.0)));
            }
            if (attackTicks) {
                writeTimingAttribute(xml, "attack", *attackTicks);
            }
            if (releaseTicks) {
                writeTimingAttribute(xml, "release", *releaseTicks);
            }
            xml.endOpen();
        } else {
            xml.open("note");
        }
        if (place.grace == kGraceBefore) {
            xml.start("grace");
            xml.attribute("slash", "yes");
            xml.endEmpty();
        } else if (place.grace == kGraceOn) {
            xml.empty("grace");
        }
        if (n > 0) {
            xml.empty("chord");
        }
        if (percussion_) {
            const DrumDisplay display = drumDisplay(core::drumId(note));
            xml.open("unpitched");
            xml.text("display-step", display.step);
            xml.number("display-octave", display.octave);
            xml.close("unpitched");
        } else {
            const Spelled spelled = written(note.pitch);
            xml.open("pitch");
            xml.text("step", kStepNames[static_cast<std::size_t>(spelled.step)]);
            if (spelled.alter != 0) {
                xml.number("alter", spelled.alter);
            }
            xml.number("octave", spelled.octave);
            xml.close("pitch");
        }
        if (place.grace == 0) { // a grace note takes no time
            xml.number("duration", grid_.toDivisions(beat.duration.length()));
        }
        if (fx.tiedFromPrevious) {
            xml.start("tie");
            xml.attribute("type", "stop");
            xml.endEmpty();
        }
        if (tieStart) {
            xml.start("tie");
            xml.attribute("type", "start");
            xml.endEmpty();
        }
        if (percussion_) {
            xml.start("instrument");
            xml.attribute("id", std::format("{}-I{}", id_, core::drumExchangeKey(note) + 1));
            xml.endEmpty();
        }
        xml.number("voice", place.voice);
        writeType(xml, beat.duration);
        writeNotehead(xml, note, place.measure);
        if (xmlStaves_ > 1) {
            xml.number("staff", place.staff);
        }

        const bool tupletMarks = firstNote && place.tuplet != 0;
        const bool ornaments =
            fx.vibrato != Vibrato::None || fx.trill.isTrill() || fx.ornament != Ornament::None ||
            (firstNote && (beatFx.tremoloPicking.has_value() || beatFx.buzzRoll));
        const bool tapped = firstNote && (beatFx.bassTechnique == BassTechnique::Tap ||
                                          beatFx.bassTechnique == BassTechnique::LeftTap);
        const bool golpe = firstNote && beatFx.golpe;
        constexpr int kHiHat = 42; // the piece of a kit its strokes are of
        bool wah = firstNote && beatFx.wah != Wah::None;
        if (wah && percussion_ && core::drumSound(core::drumId(note)).piece == kHiHat) {
            // On a hi-hat "o" and "+" say how it is struck: read back, the
            // mark would be another stroke.
            warn("wah marks on hi-hats dropped", place.measure);
            wah = false;
        }
        // A half-open hat sounds the open one's key: its mark tells them apart.
        constexpr int kHalfOpenHat = 92;
        const bool halfOpen = percussion_ && core::drumId(note) == kHalfOpenHat;
        const bool technical = tapped || golpe || wah || halfOpen ||
                               (firstNote && beatFx.pickStroke != PickStroke::None) ||
                               fx.sticking != core::Sticking::None || fx.legatoFromPrevious ||
                               legatoStart.has_value() || (note.position && !percussion_) ||
                               !fx.bend.isEmpty() || fx.harmonic.kind != HarmonicKind::None ||
                               fx.fingering != Finger::None || fx.pluck != Finger::None;
        // A breath mark or a caesura goes on the first note (ADR-0095).
        const Breath breath = firstNote ? beatFx.breath : Breath::None;
        const auto marked = [&fx, breath](const detail::ArticulationMark& mark) {
            return detail::hasMark(mark, fx, breath);
        };
        const bool articulations = std::ranges::any_of(detail::kArticulations, marked);
        const bool arpeggiate = beatFx.strum != Strum::None;
        const bool fermata = firstNote && beatFx.fermata != Fermata::None;
        const bool slurs = firstNote && (place.slurStart != 0 || place.slurStop != 0);
        if (fx.tiedFromPrevious || tieStart || slideStop || slideStart || tupletMarks ||
            ornaments || technical || articulations || arpeggiate || fermata || slurs) {
            xml.open("notations");
            if (fx.tiedFromPrevious) {
                xml.start("tied");
                xml.attribute("type", "stop");
                xml.endEmpty();
            }
            if (tieStart) {
                xml.start("tied");
                xml.attribute("type", "start");
                xml.endEmpty();
            }
            if (slideStop) {
                xml.start("slide");
                xml.attribute("type", "stop");
                xml.endEmpty();
            }
            if (slideStart) {
                xml.start("slide");
                xml.attribute("type", "start");
                xml.attribute("line-type", "solid");
                xml.endEmpty();
            }
            if (tupletMarks) {
                writeTupletMarks(xml, place.tuplet);
            }
            if (slurs) {
                writeSlurs(xml, place);
            }
            if (fermata) {
                writeFermata(xml, beatFx.fermata);
            }
            if (ornaments) {
                writeOrnaments(xml, note, firstNote ? beatFx.tremoloPicking : std::nullopt,
                               firstNote && beatFx.buzzRoll, place.measure);
            }
            if (technical) {
                xml.open("technical");
                if (firstNote && beatFx.pickStroke != PickStroke::None) {
                    xml.empty(detail::nameOf(detail::kPickStrokes, beatFx.pickStroke));
                }
                if (tapped) {
                    xml.start("tap");
                    if (beatFx.bassTechnique == BassTechnique::LeftTap) {
                        xml.attribute("hand", "left");
                    }
                    xml.endText("tap", "T");
                }
                if (golpe) {
                    xml.empty("golpe");
                }
                if (wah) {
                    // "o" and "+" as brass mutes are written (ADR-0429).
                    xml.empty(beatFx.wah == Wah::Open ? "open" : "stopped");
                }
                if (halfOpen) {
                    xml.empty("half-muted");
                }
                if (fx.legatoFromPrevious) {
                    const bool pull =
                        previousNote != nullptr && midi < previousNote->pitch.midiNumber();
                    xml.start(pull ? "pull-off" : "hammer-on");
                    xml.attribute("type", "stop");
                    xml.endEmpty();
                }
                if (legatoStart) {
                    const std::string_view name = *legatoStart ? "hammer-on" : "pull-off";
                    xml.start(name);
                    xml.attribute("type", "start");
                    xml.endText(name, *legatoStart ? "H" : "P");
                }
                if (fx.fingering != Finger::None) { // ADR-0093
                    xml.text("fingering", fingeringText(fx.fingering, track_.instrument().kind ==
                                                                          InstrumentKind::Fretted));
                }
                if (fx.sticking != core::Sticking::None) { // ADR-0478
                    xml.text("fingering", detail::nameOf(detail::kStickings, fx.sticking));
                }
                if (fx.pluck != Finger::None) {
                    xml.text("pluck", pluckText(fx.pluck));
                }
                if (note.position && !percussion_) {
                    xml.number("string", note.position->string);
                    xml.number("fret", note.position->fret);
                }
                if (!fx.bend.isEmpty()) {
                    writeBend(xml, fx.bend, place.measure);
                }
                if (fx.harmonic.kind != HarmonicKind::None) {
                    writeHarmonic(xml, note, place.measure);
                }
                xml.close("technical");
            }
            if (articulations) {
                xml.open("articulations");
                for (const detail::ArticulationMark& mark : detail::kArticulations) {
                    if (marked(mark)) {
                        xml.empty(mark.name);
                    }
                }
                xml.close("articulations");
            }
            if (arpeggiate) {
                // A downstroke plays the low strings first: rolled upwards.
                xml.start("arpeggiate");
                xml.attribute("direction", beatFx.strum == Strum::Up ? "down" : "up");
                xml.endEmpty();
                if (firstNote && beatFx.strumStyle != core::StrumStyle::Arpeggio) { // ADR-0478
                    xml.start("other-notation");
                    xml.attribute("type", "single");
                    xml.attribute("print-object", "no");
                    xml.endText("other-notation",
                                detail::nameOf(detail::kStrumStyles, beatFx.strumStyle));
                }
            }
            xml.close("notations");
        }
        if (firstNote) {
            writeLyrics(xml, place);
        }
        if (fx.palmMute) {
            xml.open("play");
            xml.text("mute", "palm");
            xml.close("play");
        }
        xml.close("note");
    }

    /// One <lyric> per verse sung on the beat (ADR-0084). The syllabic follows
    /// from the hyphens: a syllable after one joined to it ends or goes on with
    /// its word, any other is single or begins one.
    static void writeLyrics(XmlWriter& xml, const BeatPlace& place) {
        if (place.words == nullptr || !place.beat->lyrics) {
            return;
        }
        static constexpr std::array<std::array<std::string_view, 2>, 2> kSyllabic{
            {{"single", "begin"}, {"end", "middle"}}};
        const std::vector<Syllable>& verses = *place.beat->lyrics;
        std::vector<bool>& open = *place.words;
        if (open.size() < verses.size()) {
            open.resize(verses.size(), false);
        }
        for (std::size_t v = 0; v < verses.size(); ++v) {
            const Syllable& syllable = verses[v];
            if (syllable.text.empty()) {
                continue;
            }
            xml.start("lyric");
            xml.attribute("number", static_cast<std::int64_t>(v + 1));
            xml.endOpen();
            xml.text("syllabic", kSyllabic[open[v] ? 1 : 0][syllable.hyphen ? 1 : 0]);
            xml.text("text", syllable.text);
            if (syllable.extend) {
                xml.empty("extend");
            }
            if (syllable.lineEnd) { // ADR-0480
                xml.empty("end-line");
            }
            xml.close("lyric");
            open[v] = syllable.hyphen;
        }
    }

    void writeNotehead(XmlWriter& xml, const Note& note, std::size_t m) {
        const NoteEffects& fx = note.effects;
        std::string_view head;
        if (percussion_) {
            if (fx.deadNote) {
                warn("dead notes on drums dropped", m);
            }
            head = drumDisplay(core::drumId(note)).notehead;
            if (head == "normal" && !fx.ghost) {
                return;
            }
        } else if (fx.deadNote || fx.ghost) {
            head = fx.deadNote ? "x" : "normal";
        } else {
            return;
        }
        xml.start("notehead");
        if (fx.ghost) {
            xml.attribute("parentheses", "yes");
        }
        xml.endText("notehead", head);
    }

    void writeOrnaments(XmlWriter& xml, const Note& note, std::optional<NoteValue> tremolo,
                        bool buzzRoll, std::size_t m) {
        const NoteEffects& fx = note.effects;
        xml.open("ornaments");
        if (fx.trill.isTrill()) {
            writeTrill(xml, note, m);
        }
        if (fx.ornament != Ornament::None) { // ADR-0091
            xml.empty(detail::nameOf(detail::kOrnaments, fx.ornament));
        }
        if (fx.vibrato != Vibrato::None) {
            xml.start("wavy-line");
            xml.attribute("type", "start");
            xml.attribute("smufl", fx.vibrato == Vibrato::Wide ? detail::kWideVibratoGlyph
                                                               : detail::kVibratoGlyph);
            xml.endEmpty();
            xml.start("wavy-line");
            xml.attribute("type", "stop");
            xml.endEmpty();
        }
        if (tremolo) {
            const int strokes = detail::tremoloStrokes(*tremolo);
            if (detail::tremoloSpeed(strokes) != *tremolo) {
                warn("tremolo picking written at the nearest speed (eighths, sixteenths or "
                     "thirty-seconds)",
                     m);
            }
            xml.start("tremolo");
            xml.attribute("type", "single");
            xml.endNumber("tremolo", strokes);
        }
        if (buzzRoll) { // ADR-0478
            xml.start("tremolo");
            xml.attribute("type", "unmeasured");
            xml.endNumber("tremolo", 0);
        }
        xml.close("ornaments");
    }

    /// A trill mark (ADR-0090), with an accidental mark when its other note is
    /// not the next step of the key. MusicXML trills go up, at no set speed.
    void writeTrill(XmlWriter& xml, const Note& note, std::size_t m) {
        const Trill& trill = note.effects.trill;
        xml.empty("trill-mark");
        if (trill.semitones < 0) {
            warn("trills to a lower note written as trills to the next step up", m);
            return;
        }
        if (trill.speed != NoteValue::ThirtySecond) {
            warn("trill speeds dropped", m);
        }
        if (trill.semitones ==
            semitonesToNextStep(note.pitch, song_.measureHeader(m).keySignature)) {
            return;
        }
        // The step above the note as written, altered to reach the other note.
        const Spelled at = written(note.pitch);
        const int next = (at.step + 1) % 7;
        const int alter = detail::midiOf(at.step, at.alter, at.octave) + trill.semitones -
                          detail::midiOf(next, 0, next == 0 ? at.octave + 1 : at.octave);
        static constexpr std::array<std::string_view, 5> kMarks{"flat-flat", "flat", "natural",
                                                                "sharp", "double-sharp"};
        if (alter < -2 || alter > 2) {
            warn("trills to notes other than the next step written to the next step", m);
            return;
        }
        xml.text("accidental-mark", kMarks[static_cast<std::size_t>(alter + 2)]);
    }

    /// MusicXML bends are a bend, optionally a pre-bend, optionally released:
    /// other curves become the nearest of those.
    void writeBend(XmlWriter& xml, const BendCurve& curve, std::size_t m) {
        const int first = curve.points().front().cents;
        const int last = curve.points().back().cents;
        const bool preBend = first > 0;
        const int cents = preBend ? first : curve.maxCents();
        if (cents <= 0) {
            warn("bend curves written as the nearest bend, release or pre-bend", m);
            return;
        }
        const bool release = last < cents;
        const BendCurve nearest =
            preBend ? (release ? BendCurve::preBendRelease(cents) : BendCurve::preBend(cents))
                    : (release ? BendCurve::bendRelease(cents) : BendCurve::bend(cents));
        if (nearest != curve) {
            warn("bend curves written as the nearest bend, release or pre-bend", m);
        }
        xml.open("bend");
        xml.text("bend-alter", decimal(cents / 100.0));
        if (preBend) {
            xml.empty("pre-bend");
        }
        xml.close("bend");
        if (release) {
            xml.open("bend");
            xml.text("bend-alter", decimal(-cents / 100.0));
            xml.empty("release");
            xml.close("bend");
        }
    }

    void writeHarmonic(XmlWriter& xml, const Note& note, std::size_t m) {
        const Harmonic& harmonic = note.effects.harmonic;
        bool natural = false;
        switch (harmonic.kind) {
        case HarmonicKind::Natural:
            natural = true;
            if (harmonic.fretTenths != (note.position ? note.position->fret * 10 : 120)) {
                warn("natural harmonics written at their fret", m);
            }
            break;
        case HarmonicKind::Artificial:
            if (harmonic.fretTenths != 120) {
                warn("artificial harmonics written twelve frets above the note", m);
            }
            break;
        default:
            warn("pinch, tapped and semi harmonics written as artificial harmonics", m);
            break;
        }
        xml.open("harmonic");
        xml.empty(natural ? "natural" : "artificial");
        xml.close("harmonic");
    }

    const Song& song_;
    const Track& track_;
    std::size_t index_;
    std::string id_;
    const Grid& grid_;
    int channel_;
    bool percussion_;
    bool tabCopy_; // a single fretted staff is written with a TAB staff after it
    int staffCount_;
    int xmlStaves_;
    Transposition transposition_{};
    std::vector<int> drumKeys_{};
    bool strokesWrittenAsKeys_ = false;
    std::vector<Dynamic> dynamics_; // per model staff, at the end of the last measure
    std::vector<std::vector<RepeatStyle>> repeatStyles_{}; // per model staff and measure
    std::vector<std::vector<bool>> words_{}; // BeatPlace::words per model staff and voice
    Warnings warnings_{};
    bool tabPass_ = false;
    Fraction cursor_{};

    // Buffers reused from measure to measure.
    std::vector<TempoMark> tempoMarks_{};
    std::vector<MixMark> mixMarks_{};
    bool rampOpen_ = false; // dashes started and not yet stopped
    std::vector<DynamicMark> dynamicMarks_{};
    std::vector<OctaveMark> octaveMarks_{};        // of the staff's measure, in order
    std::vector<PedalMark> pedalMarks_{};          // of the staff's measure, in order
    std::vector<const std::vector<Note>*> line_{}; // lineUp()'s, of the beat being written
    std::size_t principal_ = 0;                    // where the beat itself is in line_
    std::vector<Onset> onsets_{};
    std::vector<std::uint8_t> tuplets_{};
};

// ---- Score ------------------------------------------------------------------------

void writeHeader(XmlWriter& xml, std::string& out, const SongInfo& info) {
    out += R"(<?xml version="1.0" encoding="UTF-8" standalone="no"?>)"
           "\n"
           R"(<!DOCTYPE score-partwise PUBLIC "-//Recordare//DTD MusicXML 4.0 Partwise//EN" )"
           R"("http://www.musicxml.org/dtds/partwise.dtd">)";
    xml.start("score-partwise");
    xml.attribute("version", "4.0");
    xml.endOpen();
    // The importer reads work-title as the title and a different movement-title
    // as the subtitle; a subtitle that cannot go there goes in a credit.
    bool subtitleCredit = false;
    if (!info.title.empty()) {
        xml.open("work");
        xml.text("work-title", info.title);
        xml.close("work");
        if (!info.subtitle.empty() && info.subtitle != info.title) {
            xml.text("movement-title", info.subtitle);
        } else {
            subtitleCredit = !info.subtitle.empty();
        }
    } else {
        subtitleCredit = !info.subtitle.empty();
    }
    xml.open("identification");
    const auto creator = [&xml](std::string_view type, const std::string& name) {
        if (!name.empty()) {
            xml.start("creator");
            xml.attribute("type", type);
            xml.endText("creator", name);
        }
    };
    creator("composer", info.music);
    creator("lyricist", info.words);
    creator("artist", info.artist);
    creator("transcriber", info.transcriber);
    if (!info.copyright.empty()) {
        xml.text("rights", info.copyright);
    }
    xml.open("encoding");
    xml.text("software", std::format("Ghostnote {}", core::version()));
    for (const char* element : {"accidental", "beam", "stem"}) {
        xml.start("supports");
        xml.attribute("element", element);
        xml.attribute("type", "no");
        xml.endEmpty();
    }
    xml.close("encoding");
    if (!info.album.empty() || !info.notes.empty()) {
        xml.open("miscellaneous");
        const auto field = [&xml](std::string_view name, const std::string& value) {
            if (!value.empty()) {
                xml.start("miscellaneous-field");
                xml.attribute("name", name);
                xml.endText("miscellaneous-field", value);
            }
        };
        field("album", info.album);
        field("notes", info.notes);
        xml.close("miscellaneous");
    }
    xml.close("identification");
    if (subtitleCredit) {
        xml.start("credit");
        xml.attribute("page", 1);
        xml.endOpen();
        xml.text("credit-type", "subtitle");
        xml.text("credit-words", info.subtitle);
        xml.close("credit");
    }
}

constexpr std::string_view kMxlContainer =
    R"(<?xml version="1.0" encoding="UTF-8"?>
<container>
  <rootfiles>
    <rootfile full-path="score.musicxml" media-type="application/vnd.recordare.musicxml+xml"/>
  </rootfiles>
</container>
)";

std::string lowercase(std::string text) {
    std::ranges::transform(text, text.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

} // namespace

/// The song as MusicXML writes it (ADR-0102): each measure repeat that
/// counts holds the music it plays, written out under its sign; one that does
/// not count goes, with a warning. Empty when the song has no signs.
std::optional<Song> writtenOut(const Song& song, Warnings& warnings) {
    using TuningMark = std::pair<std::size_t, const Tuning*>;
    std::optional<Song> written;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Track& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const Staff& staff = track.staff(s);
            std::vector<TuningMark> tuningChanges;
            std::vector<std::size_t> sources; // once a measure repeats another
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                const Measure& original = staff.measure(m);
                if (staff.isFretted() && original.tuning) {
                    tuningChanges.emplace_back(m, &*original.tuning);
                }
                if (original.repeat == MeasureRepeat::None) {
                    continue;
                }
                if (!written) {
                    written.emplace(song);
                }
                Measure& measure = written->track(t).staff(s).measure(m);
                if (sources.empty()) {
                    sources = repeatSources(song, staff);
                }
                const std::size_t source = sources[m];
                if (source == m) {
                    measure.repeat = MeasureRepeat::None;
                    warnings.add(track.name(), "measure repeats that do not count dropped", m);
                    continue;
                }
                const Tuning* fromTuning = nullptr;
                const Tuning* toTuning = nullptr;
                if (staff.isFretted() && !tuningChanges.empty() &&
                    tuningChanges.back().first > source) {
                    const auto afterSource =
                        std::ranges::upper_bound(tuningChanges, source, {}, &TuningMark::first);
                    fromTuning = afterSource == tuningChanges.begin()
                                     ? &*staff.tuning()
                                     : std::prev(afterSource)->second;
                    toTuning = tuningChanges.back().second;
                }
                ExpandedMeasureRepeat expanded = expandMeasureRepeat(
                    original, staff.measure(source), m, source, fromTuning, toTuning, staff.capo(),
                    RepeatFretPolicy::DropUnplayable, false);
                measure = std::move(expanded.measure);
                if (expanded.droppedFrets) {
                    warnings.add(track.name(),
                                 "unplayable fret positions in measure repeats dropped", m);
                }
            }
        }
    }
    return written;
}

namespace {

/// A MusicXML document as written: its text holds the head (declaration, part
/// list and the parts written on the calling thread) up to `head`, then the
/// end; the parts written on other threads lie between, in score order.
struct Document {
    std::string text;
    std::size_t head = 0;
    std::vector<std::string> parts;
    std::vector<Loss> warnings;

    /// The document in reading order, without joining it.
    [[nodiscard]] std::vector<std::string_view> pieces() const {
        const std::string_view whole = text;
        std::vector<std::string_view> result{whole.substr(0, head)};
        result.insert(result.end(), parts.begin(), parts.end());
        result.push_back(whole.substr(head));
        return result;
    }

    /// The document as one text. The parts are joined one by one, each let go
    /// once copied: they and the whole document are never all held at once.
    [[nodiscard]] std::string joined() && {
        if (parts.empty()) {
            return std::move(text);
        }
        std::string end = text.substr(head);
        text.resize(head);
        std::size_t total = text.size() + end.size();
        for (const std::string& part : parts) {
            total += part.size();
        }
        text.reserve(total);
        for (std::string& part : parts) {
            text += part;
            std::string().swap(part);
        }
        text += end;
        return std::move(text);
    }
};

Document writeDocument(const Song& original, const MusicXmlExportOptions& options) {
    Warnings scoreWarnings;
    detail::reportLayoutDropped(original, scoreWarnings);
    detail::reportEffectsDropped(original, scoreWarnings);
    detail::reportLoopsDropped(original, scoreWarnings);
    detail::reportOwnDataDropped(original, scoreWarnings);
    const std::optional<Song> written = writtenOut(original, scoreWarnings);
    const Song& song = written ? *written : original;
    const SongScan songScan = scan(song);
    const Grid& grid = songScan.grid;
    if (!grid.exact()) {
        scoreWarnings.add({}, "durations rounded to the MusicXML grid", 0);
    }
    if (song.trackCount() == 0 && song.measureCount() > 0) {
        scoreWarnings.add({}, "songs without tracks keep no measures", 0);
    }
    if (song.trackCount() > 0 && song.measureCount() == 0) {
        scoreWarnings.add({}, "songs without measures keep only track names and instruments", 0);
    }

    std::vector<PartWriter> parts;
    parts.reserve(song.trackCount());
    int pitchedParts = 0;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        // Channels 1-16 without 10, which General MIDI keeps for drums.
        const int slot = pitchedParts % 15;
        if (song.track(t).instrument().kind != InstrumentKind::Percussion) {
            ++pitchedParts;
        }
        parts.emplace_back(song, t, grid, slot < 9 ? slot + 1 : slot + 2);
    }

    // Beats and notes each part writes, twice for a track that gets a TAB staff.
    std::vector<std::size_t> partWork(song.trackCount());
    std::size_t work = 0;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const bool tab = song.track(t).staffCount() == 1 && song.track(t).staff(0).isFretted();
        partWork[t] = songScan.work[t] * (tab ? 2 : 1);
        work += partWork[t];
    }
    // Bytes of text per beat or note, measured on the benchmark song: 258 for
    // indented text, 148 for the compact text archives get.
    const std::size_t bytesPerItem = options.compressed ? 150 : 260;
    constexpr std::size_t kParallelWork = 20'000; // beats + notes; measured
    const unsigned threads =
        parts.size() <= 1 ? 1U
                          : detail::threadsFor(options.threads, work, kParallelWork, parts.size());
    Document document;
    std::string& xml = document.text;
    if (threads <= 1) {
        xml.reserve(work * bytesPerItem + 4096);
    }
    XmlWriter writer(xml, 0, !options.compressed);
    writeHeader(writer, xml, song.info());
    writer.open("part-list");
    for (const PartWriter& part : parts) {
        part.writeScorePart(writer);
    }
    writer.close("part-list");

    if (threads <= 1) {
        for (PartWriter& part : parts) {
            XmlWriter partWriter(xml, 1, !options.compressed);
            part.writePart(partWriter);
        }
    } else {
        // Parts only read the song: each is written on any thread, to its own
        // text, and the texts stay apart (see Document).
        document.parts.resize(parts.size());
        detail::forEachIndex(0, parts.size(), threads, [&](std::size_t i) {
            document.parts[i].reserve(partWork[i] * bytesPerItem);
            XmlWriter partWriter(document.parts[i], 1, !options.compressed);
            parts[i].writePart(partWriter);
        });
    }
    document.head = xml.size();
    writer.close("score-partwise");
    xml += '\n';

    for (const PartWriter& part : parts) {
        scoreWarnings.append(part.warnings());
    }
    document.warnings = scoreWarnings.losses();
    return document;
}

} // namespace

ExportResult exportMusicXml(const Song& song, const MusicXmlExportOptions& options) {
    Document document = writeDocument(song, options);
    ExportResult result{.data = {}, .warnings = std::move(document.warnings)};
    if (options.compressed) {
        // The parts are packed where they lie, between the head and the end.
        const std::vector<std::string_view> pieces = document.pieces();
        const std::array entries{
            detail::ZipEntry{.name = "mimetype", .content = detail::kMxlMimeType, .level = 0},
            detail::ZipEntry{.name = "META-INF/container.xml", .content = kMxlContainer},
            detail::ZipEntry{.name = "score.musicxml", .pieces = pieces}};
        result.data = detail::writeZip<std::string>(entries);
    } else {
        result.data = std::move(document).joined();
    }
    return result;
}

std::vector<Loss> exportMusicXmlFile(const Song& song, const std::filesystem::path& path,
                                     const MusicXmlExportOptions& options) {
    MusicXmlExportOptions chosen = options;
    chosen.compressed = lowercase(files::utf8(path.extension())) == ".mxl";
    if (chosen.compressed) {
        ExportResult result = exportMusicXml(song, chosen);
        detail::writeFileAtomically(path, result.data);
        return std::move(result.warnings);
    }
    // The parts go to the disk where they lie: the file is never one text in
    // memory, which for a large song is as big as the song's parts again.
    Document document = writeDocument(song, chosen);
    detail::writeFileAtomically(path, document.pieces());
    return std::move(document.warnings);
}

} // namespace ghostnote::io

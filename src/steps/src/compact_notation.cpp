// SPDX-License-Identifier: AGPL-3.0-or-later
// The compact notation of `ghostnote-cli read` (ADR-0231): written by
// measureText(), read by parseMeasureText(), each the other's inverse.
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/tempo.hpp>
#include <ghostnote/steps/compact_notation.hpp>
#include <ghostnote/steps/edit_steps.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace ghostnote::steps {

namespace {

using core::Beat;
using core::BeatEffects;
using core::BendCurve;
using core::BendForm;
using core::BendPoint;
using core::ChordDiagram;
using core::ChordSymbol;
using core::Duration;
using core::Dynamic;
using core::Finger;
using core::Fraction;
using core::Grace;
using core::Measure;
using core::MeasureHeader;
using core::nameOf;
using core::Note;
using core::NoteEffects;
using core::NoteValue;
using core::parseName;
using core::Pitch;
using core::Song;
using core::Syllable;
using core::Tuning;
using core::Voice;

constexpr std::string_view kNotationHint = "measures are written as ghostnote-cli read prints them";

[[noreturn]] void wrong(std::string message, std::vector<std::string> valid = {}) {
    throw StepSyntaxError("write: " + message, std::move(valid), std::string(kNotationHint));
}

template <typename Kind>
std::vector<std::string> namesOf(std::optional<Kind> leftOut = std::nullopt) {
    std::vector<std::string> names;
    for (const Kind value : core::enumValues<Kind>()) {
        if (value != leftOut) {
            names.emplace_back(nameOf(value));
        }
    }
    return names;
}

// The value `name` names, but `leftOut`; throws naming `what` and the names.
template <typename Kind>
Kind named(std::string_view what, std::string_view name, std::optional<Kind> leftOut) {
    const std::optional<Kind> value = parseName<Kind>(name);
    if (!value || value == leftOut) {
        wrong(std::format("not {}: {}", what, name), namesOf<Kind>(leftOut));
    }
    return *value;
}

template <typename T>
std::optional<T> numberOf(std::string_view text) {
    T value{};
    const char* const end = text.data() + text.size();
    const auto [at, error] = std::from_chars(text.data(), end, value);
    if (text.empty() || error != std::errc{} || at != end) {
        return std::nullopt;
    }
    return value;
}

template <typename T>
T number(std::string_view what, std::string_view text) {
    const std::optional<T> value = numberOf<T>(text);
    if (!value) {
        wrong(std::format("not {}: {}", what, text));
    }
    return *value;
}

std::optional<int> unsignedNumber(std::string_view text) {
    if (text.empty() || text.front() < '0' || text.front() > '9') {
        return std::nullopt;
    }
    return numberOf<int>(text);
}

// Parses `vel=<value>`: `1..127` for an explicit velocity or `+n`/`-n` in
// `-127..127` for a dynamic-relative offset (ADR-0231, ADR-0303).
core::NoteVelocity noteVelocityOf(std::string_view value) {
    if (value.starts_with('+') || value.starts_with('-')) {
        const std::optional<int> mag = unsignedNumber(value.substr(1));
        if (!mag || *mag > core::kMidiMax) {
            wrong(std::format("a velocity offset is -{} to +{}, not {}", core::kMidiMax,
                              core::kMidiMax, value));
        }
        const int offset = value.front() == '-' ? -*mag : *mag;
        return {.mode = core::VelocityMode::Offset, .value = static_cast<std::int8_t>(offset)};
    }
    const std::optional<int> parsed = unsignedNumber(value);
    if (!parsed || *parsed < 1 || *parsed > core::kMidiMax) {
        wrong(std::format("a velocity is 1 to {} or +n/-n, not {}", core::kMidiMax, value));
    }
    return {.mode = core::VelocityMode::Value, .value = static_cast<std::int8_t>(*parsed)};
}

// Parses `off=<value>`: signed tick offset in `-7680..7680` (ADR-0231, ADR-0306).
int noteStartOffsetOf(std::string_view value) {
    const bool hasSign = value.starts_with('+') || value.starts_with('-');
    const std::optional<int> mag = unsignedNumber(hasSign ? value.substr(1) : value);
    if (!mag || *mag > core::NoteTiming::kMaxStartOffset) {
        wrong(std::format("a start offset is -{} to +{}, not {}", core::NoteTiming::kMaxStartOffset,
                          core::NoteTiming::kMaxStartOffset, value));
    }
    return value.starts_with('-') ? -*mag : *mag;
}

// Parses `plen=<value>`: explicit played length in `1..61440` ticks (ADR-0231, ADR-0306).
std::uint16_t notePlayedLengthOf(std::string_view value) {
    const std::optional<int> parsed = unsignedNumber(value);
    if (!parsed || *parsed < 1 || *parsed > core::NoteTiming::kMaxLength) {
        wrong(
            std::format("a played length is 1 to {}, not {}", core::NoteTiming::kMaxLength, value));
    }
    return static_cast<std::uint16_t>(*parsed);
}

// ---- Marks ------------------------------------------------------------------

// The forms of a bend and of the whammy bar, as the bend and whammy steps name
// them (ADR-0055, ADR-0060).
constexpr std::array<std::pair<std::string_view, BendForm>, 4> kBendForms{{
    {"bend", BendForm::Bend},
    {"release", BendForm::BendRelease},
    {"pre-bend", BendForm::PreBend},
    {"pre-release", BendForm::PreBendRelease},
}};
constexpr std::array<std::pair<std::string_view, BendForm>, 4> kWhammyForms{{
    {"dive", BendForm::Bend},
    {"dip", BendForm::BendRelease},
    {"pre-dive", BendForm::PreBend},
    {"return", BendForm::PreBendRelease},
}};

// A note's marks that are on or off, in the order they are written.
enum class Flag : std::uint8_t {
    PalmMute,
    DeadNote,
    Ghost,
    LetRing,
    Staccato,
    Staccatissimo,
    Tenuto
};

struct FlagMark {
    std::string_view name;
    Flag flag = Flag::PalmMute;
};

constexpr std::array<FlagMark, 7> kFlagMarks{{
    {"pm", Flag::PalmMute},
    {"x", Flag::DeadNote},
    {"g", Flag::Ghost},
    {"lr", Flag::LetRing},
    {"st", Flag::Staccato},
    {"sti", Flag::Staccatissimo},
    {"ten", Flag::Tenuto},
}};

// The effects' bit of a flag: its value, or set.
bool hasFlag(const NoteEffects& e, Flag flag) {
    switch (flag) {
    case Flag::PalmMute:
        return e.palmMute;
    case Flag::DeadNote:
        return e.deadNote;
    case Flag::Ghost:
        return e.ghost;
    case Flag::LetRing:
        return e.letRing;
    case Flag::Staccato:
        return e.staccato;
    case Flag::Staccatissimo:
        return e.staccatissimo;
    case Flag::Tenuto:
        return e.tenuto;
    }
    return false;
}

void setFlag(NoteEffects& e, Flag flag) {
    switch (flag) {
    case Flag::PalmMute:
        e.palmMute = true;
        break;
    case Flag::DeadNote:
        e.deadNote = true;
        break;
    case Flag::Ghost:
        e.ghost = true;
        break;
    case Flag::LetRing:
        e.letRing = true;
        break;
    case Flag::Staccato:
        e.staccato = true;
        break;
    case Flag::Staccatissimo:
        e.staccatissimo = true;
        break;
    case Flag::Tenuto:
        e.tenuto = true;
        break;
    }
}

// A note's marks that name one value of a kind, the kind's "none" written as
// no mark.
constexpr std::array<std::pair<std::string_view, core::SlideIn>, 2> kSlideIns{{
    {"sib", core::SlideIn::FromBelow},
    {"sia", core::SlideIn::FromAbove},
}};
constexpr std::array<std::pair<std::string_view, core::SlideOut>, 4> kSlideOuts{{
    {"ss", core::SlideOut::Shift},
    {"sl", core::SlideOut::Legato},
    {"sod", core::SlideOut::Downwards},
    {"sou", core::SlideOut::Upwards},
}};
constexpr std::array<std::pair<std::string_view, core::Vibrato>, 2> kVibratos{{
    {"v", core::Vibrato::Slight},
    {"vw", core::Vibrato::Wide},
}};
constexpr std::array<std::pair<std::string_view, core::Accent>, 2> kAccents{{
    {"ac", core::Accent::Accent},
    {"mc", core::Accent::Marcato},
}};

constexpr auto kNoteMarkNames = std::to_array<std::string_view>({"t",       "h",
                                                                 "b",       "sib",
                                                                 "sia",     "ss",
                                                                 "sl",      "sod",
                                                                 "sou",     "v",
                                                                 "vw",      "pm",
                                                                 "x",       "g",
                                                                 "lr",      "st",
                                                                 "sti",     "ten",
                                                                 "ac",      "mc",
                                                                 "mordent", "upper-mordent",
                                                                 "turn",    "inverted-turn",
                                                                 "tr",      "hm",
                                                                 "fi",      "pl",
                                                                 "hand",    "hat",
                                                                 "vel",     "off",
                                                                 "plen"});
constexpr auto kBeatMarkNames = std::to_array<std::string_view>(
    {"pick",   "strum", "scrape", "tremolo", "whammy", "bar",  "bass",    "golpe",
     "buzz",   "pizz",  "fade",   "stress",  "cresc",  "dim",  "fermata", "slur",
     "ottava", "pedal", "breath", "wah",     "chord",  "text", "lyrics",  "room"});

constexpr auto kMarkNames = [] {
    std::array<std::string_view, kNoteMarkNames.size() + core::EnumNames<Dynamic>::kNames.size() +
                                     1 + kBeatMarkNames.size()>
        names{};
    std::size_t i = 0;
    for (const std::string_view name : kNoteMarkNames) {
        names[i++] = name;
    }
    for (const std::string_view name : core::EnumNames<Dynamic>::kNames) {
        names[i++] = name;
    }
    names[i++] = "grace";
    for (const std::string_view name : kBeatMarkNames) {
        names[i++] = name;
    }
    return names;
}();

template <typename Table>
std::vector<std::string> wordsOf(const Table& table) {
    std::vector<std::string> words;
    for (const auto& entry : table) {
        words.emplace_back(entry.first);
    }
    return words;
}

template <typename Table, typename Value>
std::string_view nameIn(const Table& table, Value value) {
    for (const auto& [name, entry] : table) {
        if (entry == value) {
            return name;
        }
    }
    return {};
}

template <typename Table>
const auto* findIn(const Table& table, std::string_view name) {
    const auto found = std::ranges::find(table, name, &Table::value_type::first);
    return found == table.end() ? nullptr : &found->second;
}

// ---- Writing ------------------------------------------------------------------

// What the notes of a staff's measure are written against.
struct Context {
    const Tuning* tuning = nullptr; // in force in the measure; none when not fretted
    int capo = 0;
    core::KeySignature key{};
    bool percussion = false;
    const core::DrumKit* kit = nullptr;

    // An ordinary kit key already identifies its source if there is exactly one
    // matching entry (core::impliedDrumSource). Spell out all exceptions,
    // including a newly written hit that has no link to that source.
    std::uint8_t impliedSource(const Note& note) const {
        return core::impliedDrumSource(kit, note);
    }
};

Context contextOf(const Song& song, const StaffMeasure& at, const Tuning* tuning) {
    const core::Track& track = song.track(at.track);
    return Context{.tuning = tuning,
                   .capo = track.staff(at.staff).capo(),
                   .key = song.measureHeader(at.measure).keySignature,
                   .percussion = track.instrument().kind == core::InstrumentKind::Percussion,
                   .kit = track.instrument().kit ? &*track.instrument().kit : nullptr};
}

// The pitch a string and fret sound, spelled in the key; none off the neck.
std::optional<Pitch> soundOf(const Context& context, core::FretPosition position) {
    if (context.tuning == nullptr || position.string < 1 ||
        position.string > context.tuning->stringCount() || position.fret < 0 ||
        context.capo + position.fret > Tuning::kMaxFret) {
        return std::nullopt;
    }
    const int midi = context.tuning->midiAt(position.string, position.fret, context.capo);
    if (midi > core::kMidiMax) {
        return std::nullopt;
    }
    return context.key.spell(midi);
}

void put(std::string& out, std::string_view token) {
    if (!out.empty()) {
        out += ' ';
    }
    out += token;
}

std::string quotedText(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c;
    }
    out += '"';
    return out;
}

std::string pitchText(const Context& context, const Pitch& pitch) {
    if (context.percussion && pitch == Pitch::fromMidi(pitch.midiNumber())) {
        return std::format("d{}", pitch.midiNumber());
    }
    return pitch.toString();
}

std::string valueText(NoteValue value) {
    return Duration(value).toString();
}

std::string fretText(int tenths) {
    return tenths % 10 == 0 ? std::format("{}", tenths / 10)
                            : std::format("{}.{}", tenths / 10, tenths % 10);
}

// A bend or whammy curve: its form and cents when it is one of the forms the
// steps make, its points otherwise ("0:0;30:150;100:50").
template <std::size_t N>
std::string curveText(const BendCurve& curve,
                      const std::array<std::pair<std::string_view, BendForm>, N>& forms,
                      bool whammy) {
    const BendForm form = whammy ? core::whammyForm(curve) : core::bendForm(curve);
    if (const std::string_view name = nameIn(forms, form); !name.empty()) {
        const int cents = whammy ? core::whammyCents(curve) : curve.maxCents();
        if ((whammy ? core::whammyCurve(form, cents) : core::bendCurve(form, cents)) == curve) {
            return std::format("{}:{}", name, cents);
        }
    }
    std::string text;
    for (const BendPoint& point : curve.points()) {
        if (!text.empty()) {
            text += ';';
        }
        text += std::format("{}:{}", point.position, point.cents);
    }
    return text;
}

void writeNoteMarks(std::string& out, const NoteEffects& e, Dynamic dynamic) {
    const auto mark = [&out](std::string_view name) {
        out += '/';
        out += name;
    };
    if (e.tiedFromPrevious) {
        mark("t");
    }
    if (e.legatoFromPrevious) {
        mark("h");
    }
    if (!e.bend.isEmpty()) {
        mark("b=" + curveText(e.bend, kBendForms, false));
    }
    if (e.slideIn != core::SlideIn::None) {
        mark(nameIn(kSlideIns, e.slideIn));
    }
    if (e.slideOut != core::SlideOut::None) {
        mark(nameIn(kSlideOuts, e.slideOut));
    }
    if (e.vibrato != core::Vibrato::None) {
        mark(nameIn(kVibratos, e.vibrato));
    }
    for (const FlagMark& flag : kFlagMarks) {
        if (hasFlag(e, flag.flag)) {
            mark(flag.flag == Flag::PalmMute && e.palmMute.partial()
                     ? std::format("pm={}", e.palmMute.percent)
                     : std::string(flag.name));
        }
    }
    if (e.accent != core::Accent::None) {
        mark(nameIn(kAccents, e.accent));
    }
    if (e.ornament != core::Ornament::None) {
        mark(nameOf(e.ornament));
    }
    if (e.trill.isTrill()) {
        mark(e.trill.speed == NoteValue::ThirtySecond
                 ? std::format("tr={}", e.trill.semitones)
                 : std::format("tr={}:{}", e.trill.semitones, valueText(e.trill.speed)));
    }
    if (e.harmonic.kind != core::HarmonicKind::None) {
        mark(std::format("hm={}:{}", nameOf(e.harmonic.kind), fretText(e.harmonic.fretTenths)));
    }
    if (e.fingering != Finger::None) {
        mark(std::format("fi={}", std::to_underlying(e.fingering)));
    }
    if (e.pluck != Finger::None) {
        mark(std::format("pl={}", core::pluckText(e.pluck)));
    }
    if (e.sticking != core::Sticking::None) {
        mark(std::format("hand={}", nameOf(e.sticking)));
    }
    if (e.hatPedal.isSet()) {
        mark(e.hatPedal.moves() ? std::format("hat={}:{}", static_cast<int>(e.hatPedal.value),
                                              static_cast<int>(e.hatPedal.to))
                                : std::format("hat={}", static_cast<int>(e.hatPedal.value)));
    }
    if (e.velocity.isCustom()) {
        if (e.velocity.mode == core::VelocityMode::Offset) {
            mark(std::format("vel={:+}", static_cast<int>(e.velocity.value)));
        } else {
            mark(std::format("vel={}", static_cast<int>(e.velocity.value)));
        }
    }
    if (e.timing.hasStartOffset()) {
        mark(std::format("off={:+}", static_cast<int>(e.timing.startOffset)));
    }
    if (e.timing.hasPlayedLength()) {
        mark(std::format("plen={}", static_cast<int>(e.timing.playedLength)));
    }
    if (e.dynamic != dynamic) {
        mark(nameOf(e.dynamic));
    }
}

void writeNotes(std::string& out, const Context& context, const std::vector<Note>& notes,
                Dynamic dynamic) {
    for (std::size_t i = 0; i < notes.size(); ++i) {
        const Note& note = notes[i];
        if (i > 0) {
            out += '+';
        }
        if (note.position) {
            out += std::format("{}:{}", note.position->string, note.position->fret);
            if (soundOf(context, *note.position) != note.pitch) {
                (out += '=') += pitchText(context, note.pitch);
            }
        } else {
            out += pitchText(context, note.pitch);
        }
        if (note.drumArticulation) {
            out += std::format("/hit={}", note.drumArticulation);
        }
        if (note.drumSource != context.impliedSource(note)) {
            out += std::format("/src={}", note.drumSource);
        }
        writeNoteMarks(out, note.effects, dynamic);
    }
}

// The frets of a chord diagram from the lowest string, as guitarists write
// them ("x32010"), a dash between them when one has two digits, then the
// top fret of the grid after @ when it is not the one the frets give.
std::string diagramText(const ChordDiagram& diagram) {
    const bool wide = std::ranges::any_of(diagram.frets, [](std::int8_t fret) { return fret > 9; });
    std::string text;
    for (auto fret = diagram.frets.rbegin(); fret != diagram.frets.rend(); ++fret) {
        if (wide && !text.empty()) {
            text += '-';
        }
        text += *fret == ChordDiagram::kMuted ? std::string("x") : std::format("{}", *fret);
    }
    if (ChordDiagram::ofFrets(diagram.frets).firstFret != diagram.firstFret) {
        text += std::format("@{}", diagram.firstFret);
    }
    return text;
}

std::string lyricsText(const std::vector<Syllable>& verses) {
    std::string text;
    for (std::size_t i = 0; i < verses.size(); ++i) {
        if (i > 0) {
            text += ';';
        }
        text += quotedText(verses[i].text);
        if (verses[i].hyphen) {
            text += '-';
        }
        if (verses[i].extend) {
            text += '_';
        }
        if (verses[i].lineEnd) {
            text += '/';
        }
    }
    return text;
}

std::string roomText(int quarters) {
    return std::format("{}", quarters / 4.0);
}

// "down", "down:arpeggio", "down:arpeggio:240@50": the way, the movement when
// it is no brush, the ticks when they are set and what comes before the beat.
std::string strumText(const BeatEffects& e) {
    std::string text(nameOf(e.strum));
    const bool timed = e.strumTiming != core::StrumTiming{};
    if (timed || e.strumStyle != core::StrumStyle::Brush) {
        text += std::format(":{}", nameOf(e.strumStyle));
    }
    if (timed) {
        text += std::format(":{}", e.strumTiming.ticks);
        if (e.strumTiming.before != 0) {
            text += std::format("@{}", e.strumTiming.before);
        }
    }
    return text;
}

void writeBeatMarks(std::string& out, const Beat& beat) {
    std::vector<std::string> marks;
    const BeatEffects& e = beat.effects;
    if (e.pickStroke != core::PickStroke::None) {
        marks.push_back(std::format("pick={}", nameOf(e.pickStroke)));
    }
    if (e.strum != core::Strum::None) {
        marks.push_back(std::format("strum={}", strumText(e)));
    }
    if (e.pickScrape != core::PickScrape::None) {
        marks.push_back(std::format("scrape={}", nameOf(e.pickScrape)));
    }
    if (e.tremoloPicking) {
        marks.push_back("tremolo=" + valueText(*e.tremoloPicking));
    }
    if (!e.whammyBar.isEmpty()) {
        marks.push_back("whammy=" + curveText(e.whammyBar, kWhammyForms, true));
    }
    if (e.barVibrato != core::Vibrato::None) {
        marks.push_back(std::format("bar={}", nameOf(e.barVibrato)));
    }
    if (e.bassTechnique != core::BassTechnique::None) {
        marks.push_back(std::format("bass={}", nameOf(e.bassTechnique)));
    }
    if (e.golpe) {
        marks.emplace_back("golpe");
    }
    if (e.buzzRoll) {
        marks.emplace_back("buzz");
    }
    if (e.pizzicato != core::Pizzicato::None) {
        marks.push_back(std::format("pizz={}", nameOf(e.pizzicato)));
    }
    if (e.fade != core::Fade::None) {
        marks.push_back(std::format("fade={}", nameOf(e.fade)));
    }
    if (e.stress != core::Stress::None) {
        marks.push_back(std::format("stress={}", nameOf(e.stress)));
    }
    if (e.hairpin != core::Hairpin::None) {
        marks.emplace_back(e.hairpin == core::Hairpin::Crescendo ? "cresc" : "dim");
    }
    if (e.fermata != core::Fermata::None) {
        marks.push_back(std::format("fermata={}", nameOf(e.fermata)));
    }
    if (e.slur) {
        marks.emplace_back("slur");
    }
    if (e.ottava != core::Ottava::None) {
        marks.push_back(std::format("ottava={}", nameOf(e.ottava)));
    }
    if (e.pedal != core::Pedal::None) {
        marks.push_back(std::format("pedal={}", nameOf(e.pedal)));
    }
    if (e.breath != core::Breath::None) {
        marks.push_back(std::format("breath={}", nameOf(e.breath)));
    }
    if (e.wah != core::Wah::None) {
        marks.push_back(std::format("wah={}", nameOf(e.wah)));
    }
    if (beat.chord) {
        std::string chord = "chord=" + quotedText(beat.chord->name);
        if (beat.chord->diagram) {
            (chord += ':') += diagramText(*beat.chord->diagram);
        }
        marks.push_back(std::move(chord));
    }
    if (beat.text) {
        marks.push_back("text=" + quotedText(*beat.text));
    }
    if (beat.lyrics) {
        marks.push_back("lyrics=" + lyricsText(*beat.lyrics));
    }
    if (beat.room != 0) {
        marks.push_back("room=" + roomText(beat.room));
    }
    if (marks.empty()) {
        return;
    }
    out += '[';
    for (std::size_t i = 0; i < marks.size(); ++i) {
        if (i > 0) {
            out += ',';
        }
        out += marks[i];
    }
    out += ']';
}

// The dynamic a beat's notes are written under: its first note's, or its
// first grace note's.
std::optional<Dynamic> leadingDynamic(const Beat& beat) {
    if (!beat.notes.empty()) {
        return beat.notes.front().effects.dynamic;
    }
    for (const Grace& grace : beat.graces) {
        if (!grace.notes.empty()) {
            return grace.notes.front().effects.dynamic;
        }
    }
    return std::nullopt;
}

std::string beatToken(const Context& context, const Beat& beat, Dynamic dynamic) {
    std::string out;
    for (const Grace& grace : beat.graces) {
        out += '{';
        out += grace.duration.toString();
        out += ',';
        writeNotes(out, context, grace.notes, dynamic);
        if (grace.onBeat) {
            out += ",on";
        }
        out += '}';
    }
    if (beat.isRest()) {
        out += 'r';
    } else {
        writeNotes(out, context, beat.notes, dynamic);
    }
    writeBeatMarks(out, beat);
    return out;
}

void writeVoice(std::string& out, const Context& context, const Voice& voice) {
    std::optional<Duration> duration;
    Dynamic dynamic = Dynamic::MF;
    for (const Beat& beat : voice.beats) {
        if (duration != beat.duration) {
            duration = beat.duration;
            put(out, duration->toString());
        }
        if (const auto lead = leadingDynamic(beat); lead && *lead != dynamic) {
            dynamic = *lead;
            put(out, nameOf(dynamic));
        }
        put(out, beatToken(context, beat, dynamic));
    }
}

std::string tuningText(const Tuning& tuning) {
    std::string text = tuning.toString();
    std::ranges::replace(text, ' ', ',');
    return text;
}

// ---- Reading ------------------------------------------------------------------

// The words of a measure's text: split at spaces outside quotes.
std::vector<std::string_view> tokensOf(std::string_view text) {
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < text.size()) {
        if (text[i] == ' ') {
            ++i;
            continue;
        }
        const std::size_t start = i;
        bool inQuotes = false;
        for (; i < text.size() && (inQuotes || text[i] != ' '); ++i) {
            if (text[i] == '\\' && inQuotes) {
                ++i;
            } else if (text[i] == '"') {
                inQuotes = !inQuotes;
            }
        }
        if (inQuotes) {
            wrong(std::format("a quote not closed: {}", text.substr(start)));
        }
        tokens.push_back(text.substr(start, std::min(i, text.size()) - start));
    }
    return tokens;
}

// A beat's text, read from left to right.
class BeatReader {
public:
    BeatReader(const Context& context, std::string_view token, Dynamic dynamic)
        : context_(context), token_(token), dynamic_(dynamic) {}

    Beat read(Duration duration) {
        Beat beat;
        beat.duration = duration;
        while (take('{')) {
            beat.graces.push_back(grace());
        }
        if (rest().starts_with('r') && (rest().size() == 1 || rest()[1] == '[')) {
            ++at_;
        } else {
            beat.notes = notes();
        }
        if (take('[')) {
            beatMarks(beat);
        }
        if (at_ != token_.size()) {
            wrong(std::format("not a beat: {}", token_));
        }
        return beat;
    }

private:
    [[nodiscard]] std::string_view rest() const { return token_.substr(at_); }

    bool take(char c) {
        if (at_ < token_.size() && token_[at_] == c) {
            ++at_;
            return true;
        }
        return false;
    }

    // The text up to the first of `stops`, or to the end.
    std::string_view until(std::string_view stops) {
        const std::size_t end = std::min(token_.find_first_of(stops, at_), token_.size());
        const std::string_view text = token_.substr(at_, end - at_);
        at_ = end;
        return text;
    }

    Grace grace() {
        Grace grace;
        const std::string_view value = until(",}");
        const auto duration = Duration::parse(value);
        if (!duration || !take(',')) {
            wrong(std::format("not a grace note such as {{8,5:2}}: {}", token_));
        }
        grace.duration = *duration;
        grace.notes = notes();
        if (take(',')) {
            if (until("}") != "on") {
                wrong(std::format("a grace note ends with ,on or nothing: {}", token_), {"on"});
            }
            grace.onBeat = true;
        }
        if (!take('}')) {
            wrong(std::format("a grace note not closed: {}", token_));
        }
        return grace;
    }

    std::vector<Note> notes() {
        std::vector<Note> notes;
        do {
            notes.push_back(note());
        } while (take('+'));
        return notes;
    }

    Note note() {
        Note note;
        note.effects.dynamic = dynamic_;
        bool explicitSource = false;
        const std::string_view place = until("/+[,}");
        if (place.empty()) {
            wrong(std::format("not a beat: {}", token_));
        }
        if (place.front() >= '0' && place.front() <= '9') {
            fretted(note, place);
        } else {
            note.pitch = pitchOf(place);
        }
        while (take('/')) {
            std::string_view mark = until("/+[,}");
            // `vel=+n` and `off=+n` carry a leading '+' sign that does not start a chord note.
            if ((mark == "vel=" || mark == "off=") && take('+')) {
                const std::string_view rest = until("/+[,}");
                mark = std::string_view(mark.data(), mark.size() + 1 + rest.size());
            }
            if (context_.percussion && (mark.starts_with("hit=") || mark.starts_with("src="))) {
                const auto n = numberOf<int>(mark.substr(4));
                const bool source = mark.starts_with("src=");
                explicitSource |= source;
                const auto slots = context_.kit ? context_.kit->sources.size() : 0;
                if (!n || *n < (source ? 0 : 1) ||
                    static_cast<std::size_t>(*n) > (source ? slots : 127U)) {
                    wrong(std::format("invalid percussion reference: {}", mark));
                }
                (source ? note.drumSource : note.drumArticulation) = static_cast<std::uint8_t>(*n);
            } else {
                noteMark(note.effects, mark);
                if (mark.starts_with("hm=") && mark.find(':') == std::string_view::npos) {
                    touchHarmonic(note);
                }
            }
        }
        if (note.effects.hatPedal.isSet()) {
            if (!context_.percussion || !core::drumOnPedal(core::drumId(note))) {
                wrong("hat= is for a hi-hat closed, half-open or open");
            }
            core::setHatPedal(note, note.effects.hatPedal);
        }
        if (!explicitSource) {
            note.drumSource = context_.impliedSource(note);
        }
        return note;
    }

    // A harmonic written without its fret is touched where the harmonic step
    // touches it. A natural one on a note without a string has no fret to say.
    static void touchHarmonic(Note& note) {
        core::Harmonic& harmonic = note.effects.harmonic;
        if (!note.position && harmonic.kind == core::HarmonicKind::Natural) {
            return;
        }
        const int fret = note.position ? note.position->fret : 0;
        const auto touched = core::harmonicAt(harmonic.kind, fret);
        if (!touched) {
            wrong(std::format(
                "fret {} has no natural harmonic: hm=natural:12 says where it is touched", fret));
        }
        harmonic = *touched;
    }

    void fretted(Note& note, std::string_view place) {
        const std::size_t equals = place.find('=');
        const std::string_view position = place.substr(0, equals);
        const std::size_t colon = position.find(':');
        const auto string = numberOf<int>(position.substr(0, colon));
        const auto fret = colon == std::string_view::npos
                              ? std::nullopt
                              : numberOf<int>(position.substr(colon + 1));
        if (!string || !fret || *string < 1 || *string > 127 || *fret < 0 || *fret > 127) {
            wrong(std::format("not a string and fret such as 6:3: {}", place));
        }
        note.position = core::FretPosition{.string = static_cast<std::int8_t>(*string),
                                           .fret = static_cast<std::int8_t>(*fret)};
        if (equals != std::string_view::npos) {
            note.pitch = pitchOf(place.substr(equals + 1));
            return;
        }
        if (context_.tuning == nullptr) {
            wrong(std::format("{}: the staff has no strings; write a pitch such as E4", place));
        }
        if (*string > context_.tuning->stringCount()) {
            wrong(std::format("string {}: the staff has {} strings", *string,
                              context_.tuning->stringCount()));
        }
        const auto sound = soundOf(context_, *note.position);
        if (!sound) {
            wrong(std::format("fret {}: past the neck's {} frets", *fret, Tuning::kMaxFret));
        }
        note.pitch = *sound;
    }

    Pitch pitchOf(std::string_view text) const {
        // On drums "d38" is a key of the kit; elsewhere "d5" is the note D5.
        if (context_.percussion && text.size() > 1 && text.front() == 'd') {
            if (const auto key = numberOf<int>(text.substr(1)); key && core::isMidi(*key)) {
                return Pitch::fromMidi(*key);
            }
        }
        const auto pitch = Pitch::parse(text);
        if (!pitch) {
            wrong(std::format("not a note: {}", text));
        }
        return *pitch;
    }

    void noteMark(NoteEffects& e, std::string_view mark) {
        const std::size_t equals = mark.find('=');
        const std::string_view name = mark.substr(0, equals);
        const std::string_view value =
            equals == std::string_view::npos ? std::string_view{} : mark.substr(equals + 1);
        if (const auto dynamic = parseName<Dynamic>(mark)) {
            e.dynamic = *dynamic;
        } else if (mark == "t") {
            e.tiedFromPrevious = true;
        } else if (mark == "h") {
            e.legatoFromPrevious = true;
        } else if (const auto* in = findIn(kSlideIns, mark)) {
            e.slideIn = *in;
        } else if (const auto* out = findIn(kSlideOuts, mark)) {
            e.slideOut = *out;
        } else if (const auto* vibrato = findIn(kVibratos, mark)) {
            e.vibrato = *vibrato;
        } else if (const auto* accent = findIn(kAccents, mark)) {
            e.accent = *accent;
        } else if (const auto flag = std::ranges::find(kFlagMarks, mark, &FlagMark::name);
                   flag != kFlagMarks.end()) {
            setFlag(e, flag->flag);
        } else if (const auto ornament = parseName<core::Ornament>(mark);
                   ornament && *ornament != core::Ornament::None) {
            e.ornament = *ornament;
        } else if (name == "b" && !value.empty()) {
            e.bend = curveOf(value, kBendForms, false);
        } else if (name == "tr" && !value.empty()) {
            e.trill = trillOf(value);
        } else if (name == "hm" && !value.empty()) {
            e.harmonic = harmonicOf(value);
        } else if (name == "fi" && !value.empty()) {
            const int finger = number<int>("a finger from 1, the thumb, to 5", value);
            if (finger < 1 || finger > 5) {
                wrong(std::format("not a finger from 1, the thumb, to 5: {}", value));
            }
            e.fingering = static_cast<Finger>(finger);
        } else if (name == "pl" && !value.empty()) {
            const auto finger = core::pluckOfText(value);
            if (!finger || *finger == Finger::None) {
                wrong(std::format("not a plucking finger: {}", value), {"p", "i", "m", "a", "c"});
            }
            e.pluck = *finger;
        } else if (name == "hand") {
            e.sticking = named<core::Sticking>("a hand", value, core::Sticking::None);
        } else if (name == "pm" && !value.empty()) {
            const int percent = number<int>("a palm from 1 to 100 %", value);
            if (percent < 1 || percent > core::PalmMute::kWhole) {
                wrong(std::format("not a palm from 1 to 100 %: {}", value));
            }
            e.palmMute = core::PalmMute::of(percent);
        } else if (name == "hat" && !value.empty()) {
            const auto pedalOf = [&](std::string_view text) {
                const int pedal = number<int>("a pedal from 0, open, to 127, shut", text);
                if (!core::isMidi(pedal)) {
                    wrong(std::format("not a pedal from 0, open, to 127, shut: {}", text));
                }
                return static_cast<std::int8_t>(pedal);
            };
            const std::size_t to = value.find(':');
            e.hatPedal.value = pedalOf(value.substr(0, to));
            e.hatPedal.to =
                to == std::string_view::npos ? std::int8_t{-1} : pedalOf(value.substr(to + 1));
        } else if (name == "vel" && !value.empty()) {
            e.velocity = noteVelocityOf(value);
        } else if (name == "off" && !value.empty()) {
            e.timing.startOffset = static_cast<std::int16_t>(noteStartOffsetOf(value));
        } else if (name == "plen" && !value.empty()) {
            e.timing.playedLength = notePlayedLengthOf(value);
        } else {
            std::vector<std::string> names(kNoteMarkNames.begin(), kNoteMarkNames.end());
            for (const std::string_view loudness : core::EnumNames<Dynamic>::kNames) {
                names.emplace_back(loudness);
            }
            wrong(std::format("not a note's mark: {}", mark), std::move(names));
        }
    }

    template <std::size_t N>
    static BendCurve curveOf(std::string_view value,
                             const std::array<std::pair<std::string_view, BendForm>, N>& forms,
                             bool whammy) {
        // What the curves themselves refuse (too many points, cents past two
        // octaves) is said as the notation's error.
        const auto checked = [value](auto make) {
            try {
                return make();
            } catch (const std::invalid_argument& error) {
                wrong(std::format("not a curve: {}: {}", value, error.what()));
            }
        };
        if (value.front() >= 'a' && value.front() <= 'z') {
            const std::size_t colon = value.find(':');
            const BendForm* form = findIn(forms, value.substr(0, colon));
            if (form == nullptr || colon == std::string_view::npos) {
                wrong(std::format("not a {} such as {}:200: {}", whammy ? "whammy" : "bend",
                                  forms.front().first, value),
                      wordsOf(forms));
            }
            const int cents = number<int>("cents", value.substr(colon + 1));
            return checked([&] {
                return whammy ? core::whammyCurve(*form, cents) : core::bendCurve(*form, cents);
            });
        }
        {
            std::vector<BendPoint> points;
            while (!value.empty()) {
                const std::size_t end = std::min(value.find(';'), value.size());
                const std::string_view point = value.substr(0, end);
                const std::size_t colon = point.find(':');
                points.push_back(BendPoint{.position = number<int>("a curve's point such as 50:200",
                                                                   point.substr(0, colon)),
                                           .cents = number<int>("a curve's point such as 50:200",
                                                                colon == std::string_view::npos
                                                                    ? std::string_view{}
                                                                    : point.substr(colon + 1))});
                value.remove_prefix(std::min(end + 1, value.size()));
            }
            return checked([&points] { return BendCurve(std::move(points)); });
        }
    }

    static core::Trill trillOf(std::string_view value) {
        const std::size_t colon = value.find(':');
        const int semitones = number<int>("a trill such as 2 or 2:16", value.substr(0, colon));
        if (semitones == 0 || !core::Trill::inRange(semitones)) {
            wrong(std::format("not a trill of 1 to {} semitones up or down: {}",
                              core::Trill::kMaxSemitones, value));
        }
        core::Trill trill{.semitones = static_cast<std::int8_t>(semitones),
                          .speed = NoteValue::ThirtySecond};
        if (colon != std::string_view::npos) {
            const auto speed = Duration::parse(value.substr(colon + 1));
            if (!speed || speed->dots() != 0 || speed->tuplet() != core::Tuplet{}) {
                wrong(std::format("not a trill's speed: {}", value.substr(colon + 1)),
                      {"16", "32", "64"});
            }
            trill.speed = speed->value();
        }
        return trill;
    }

    static core::Harmonic harmonicOf(std::string_view value) {
        const std::size_t colon = value.find(':');
        core::Harmonic harmonic{.kind = named<core::HarmonicKind>(
                                    "a harmonic", value.substr(0, colon), core::HarmonicKind::None),
                                .fretTenths = 0};
        if (colon != std::string_view::npos) {
            const std::string fret(value.substr(colon + 1));
            char* end = nullptr;
            const double frets = std::strtod(fret.c_str(), &end);
            if (fret.empty() || end != fret.c_str() + fret.size() || frets < 0 || frets > 99) {
                wrong(std::format("not a harmonic's fret: {}", fret));
            }
            harmonic.fretTenths = static_cast<std::int16_t>(std::lround(frets * 10));
        }
        return harmonic;
    }

    // The marks of a beat, after its "[", to its "]".
    void beatMarks(Beat& beat) {
        while (true) {
            const std::size_t start = at_;
            bool inQuotes = false;
            for (; at_ < token_.size(); ++at_) {
                const char c = token_[at_];
                if (inQuotes && c == '\\') {
                    ++at_;
                } else if (c == '"') {
                    inQuotes = !inQuotes;
                } else if (!inQuotes && (c == ',' || c == ']')) {
                    break;
                }
            }
            beatMark(beat, token_.substr(start, at_ - start));
            if (take(']')) {
                return;
            }
            if (!take(',')) {
                wrong(std::format("a beat's marks not closed with ]: {}", token_));
            }
        }
    }

    static void strumOf(BeatEffects& e, std::string_view value) {
        const std::size_t first = value.find(':');
        e.strum = named<core::Strum>("a strum", value.substr(0, first), core::Strum::None);
        if (first == std::string_view::npos) {
            return;
        }
        const std::string_view rest = value.substr(first + 1);
        const std::size_t second = rest.find(':');
        e.strumStyle =
            named<core::StrumStyle>("a movement of a strum", rest.substr(0, second), std::nullopt);
        if (second == std::string_view::npos) {
            return;
        }
        const std::string_view time = rest.substr(second + 1);
        const std::size_t at = time.find('@');
        const auto ticks = numberOf<int>(time.substr(0, at));
        const auto before = at == std::string_view::npos ? std::optional<int>(0)
                                                         : numberOf<int>(time.substr(at + 1));
        if (!ticks || *ticks < 0 || *ticks > core::StrumTiming::kMaxTicks || !before ||
            *before < 0 || *before > 100) {
            wrong(std::format("not a strum's ticks up to {} and its percent before the beat: {}",
                              core::StrumTiming::kMaxTicks, time));
        }
        e.strumTiming = {.ticks = static_cast<std::uint16_t>(*ticks),
                         .before = static_cast<std::uint8_t>(*before)};
    }

    void beatMark(Beat& beat, std::string_view mark) {
        BeatEffects& e = beat.effects;
        const std::size_t equals = mark.find('=');
        const std::string_view name = mark.substr(0, equals);
        const std::string_view value =
            equals == std::string_view::npos ? std::string_view{} : mark.substr(equals + 1);
        if (mark == "cresc") {
            e.hairpin = core::Hairpin::Crescendo;
        } else if (mark == "dim") {
            e.hairpin = core::Hairpin::Diminuendo;
        } else if (mark == "slur") {
            e.slur = true;
        } else if (name == "pick") {
            e.pickStroke = named<core::PickStroke>("a pick stroke", value, core::PickStroke::None);
        } else if (name == "strum") {
            strumOf(e, value);
        } else if (name == "scrape") {
            e.pickScrape = named<core::PickScrape>("a pick scrape", value, core::PickScrape::None);
        } else if (name == "bar") {
            e.barVibrato = named<core::Vibrato>("a whammy-bar vibrato", value, core::Vibrato::None);
        } else if (mark == "golpe") {
            e.golpe = true;
        } else if (mark == "buzz") {
            e.buzzRoll = true;
        } else if (name == "pizz") {
            e.pizzicato =
                named<core::Pizzicato>("a way of playing a string", value, core::Pizzicato::None);
        } else if (name == "fade") {
            e.fade = named<core::Fade>("a fade", value, core::Fade::None);
        } else if (name == "stress") {
            e.stress = named<core::Stress>("a stress", value, core::Stress::None);
        } else if (name == "tremolo") {
            static constexpr std::array<std::pair<std::string_view, NoteValue>, 3> kSpeeds{{
                {"8", NoteValue::Eighth},
                {"16", NoteValue::Sixteenth},
                {"32", NoteValue::ThirtySecond},
            }};
            const NoteValue* speed = findIn(kSpeeds, value);
            if (speed == nullptr) {
                wrong(std::format("not a tremolo's speed: {}", value), wordsOf(kSpeeds));
            }
            e.tremoloPicking = *speed;
        } else if (name == "whammy" && !value.empty()) {
            e.whammyBar = curveOf(value, kWhammyForms, true);
        } else if (name == "bass") {
            e.bassTechnique =
                named<core::BassTechnique>("a bass technique", value, core::BassTechnique::None);
        } else if (name == "fermata") {
            e.fermata = named<core::Fermata>("a fermata", value, core::Fermata::None);
        } else if (name == "ottava") {
            e.ottava = named<core::Ottava>("an octave line", value, core::Ottava::None);
        } else if (name == "pedal") {
            e.pedal = named<core::Pedal>("a pedal mark", value, core::Pedal::None);
        } else if (name == "breath") {
            e.breath = named<core::Breath>("a breath mark", value, core::Breath::None);
        } else if (name == "wah") {
            e.wah = named<core::Wah>("a wah mark", value, core::Wah::None);
        } else if (name == "chord" && !value.empty()) {
            beat.chord = core::SharedOptional<ChordSymbol>(chordOf(value));
        } else if (name == "text" && !value.empty()) {
            std::string_view rest = value;
            std::string text = unquoted(rest);
            if (!rest.empty()) {
                wrong(std::format("not a quoted text: {}", value));
            }
            beat.text = core::SharedOptional<std::string>(std::move(text));
        } else if (name == "lyrics" && !value.empty()) {
            beat.lyrics = core::SharedOptional<std::vector<Syllable>>(lyricsOf(value));
        } else if (name == "room" && !value.empty()) {
            const std::string spaces(value);
            char* end = nullptr;
            const double scaled = std::strtod(spaces.c_str(), &end) * 4.0;
            if (end != spaces.c_str() + spaces.size() || std::trunc(scaled) != scaled ||
                !Beat::roomInRange(scaled)) {
                wrong(std::format("not room of a multiple of 0.25 from {} to {}: {}",
                                  Beat::kMinRoom / 4.0, Beat::kMaxRoom / 4.0, value));
            }
            beat.room = static_cast<std::int8_t>(scaled);
        } else {
            wrong(std::format("not a beat's mark: {}", mark),
                  std::vector<std::string>(kBeatMarkNames.begin(), kBeatMarkNames.end()));
        }
    }

    // A quoted text at the start of `text`, which it leaves after it.
    static std::string unquoted(std::string_view& text) {
        if (!text.starts_with('"')) {
            wrong(std::format("not a quoted text: {}", text));
        }
        std::string out;
        std::size_t i = 1;
        for (; i < text.size() && text[i] != '"'; ++i) {
            if (text[i] == '\\' && i + 1 < text.size()) {
                ++i;
            }
            out += text[i];
        }
        if (i == text.size()) {
            wrong(std::format("a quote not closed: {}", text));
        }
        text.remove_prefix(i + 1);
        return out;
    }

    static ChordSymbol chordOf(std::string_view value) {
        std::string_view rest = value;
        ChordSymbol chord{.name = unquoted(rest), .diagram = std::nullopt};
        if (rest.empty()) {
            return chord;
        }
        if (!rest.starts_with(':')) {
            wrong(std::format("not a chord such as \"Am\" or \"Am\":x02210: {}", value));
        }
        rest.remove_prefix(1);
        const std::size_t at = rest.find('@');
        const std::string_view frets = rest.substr(0, at);
        std::vector<std::int8_t> diagram;
        const auto fret = [&value](std::string_view text) -> std::int8_t {
            if (text == "x") {
                return ChordDiagram::kMuted;
            }
            const auto parsed = numberOf<int>(text);
            if (!parsed || *parsed < 0 || *parsed > Tuning::kMaxFret) {
                wrong(std::format("not a chord diagram's fret: {} in {}", text, value));
            }
            return static_cast<std::int8_t>(*parsed);
        };
        if (frets.find('-') != std::string_view::npos) {
            std::string_view list = frets;
            while (true) {
                const std::size_t dash = list.find('-');
                diagram.push_back(fret(list.substr(0, dash)));
                if (dash == std::string_view::npos) {
                    break;
                }
                list.remove_prefix(dash + 1);
            }
        } else {
            for (std::size_t i = 0; i < frets.size(); ++i) {
                diagram.push_back(fret(frets.substr(i, 1)));
            }
        }
        if (diagram.empty() || diagram.size() > static_cast<std::size_t>(Tuning::kMaxStrings)) {
            wrong(std::format("not a chord diagram of 1 to {} strings: {}", Tuning::kMaxStrings,
                              value));
        }
        std::ranges::reverse(diagram);
        ChordDiagram grid = ChordDiagram::ofFrets(std::move(diagram));
        if (at != std::string_view::npos) {
            const int first = number<int>("a chord diagram's top fret", rest.substr(at + 1));
            if (first < 1 || first > Tuning::kMaxFret) {
                wrong(std::format("not a chord diagram's top fret: {}", rest.substr(at + 1)));
            }
            grid.firstFret = static_cast<std::uint8_t>(first);
        }
        chord.diagram = std::move(grid);
        return chord;
    }

    static std::vector<Syllable> lyricsOf(std::string_view value) {
        std::vector<Syllable> verses;
        std::string_view rest = value;
        while (true) {
            Syllable syllable{.text = unquoted(rest)};
            syllable.hyphen = !rest.empty() && rest.front() == '-';
            if (syllable.hyphen) {
                rest.remove_prefix(1);
            }
            syllable.extend = !rest.empty() && rest.front() == '_';
            if (syllable.extend) {
                rest.remove_prefix(1);
            }
            syllable.lineEnd = !rest.empty() && rest.front() == '/';
            if (syllable.lineEnd) {
                rest.remove_prefix(1);
            }
            verses.push_back(std::move(syllable));
            if (rest.empty()) {
                return verses;
            }
            if (!rest.starts_with(';')) {
                wrong(std::format("not lyrics such as \"Hel\"-;\"Oh\"_: {}", value));
            }
            rest.remove_prefix(1);
        }
    }

    const Context& context_;
    std::string_view token_;
    Dynamic dynamic_;
    std::size_t at_ = 0;
};

// A word that changes the measure rather than writing a beat: clef=, tuning=,
// simile=.
bool measureWord(std::string_view token) {
    return token.starts_with("clef=") || token.starts_with("tuning=") ||
           token.starts_with("simile=");
}

void readMeasureWord(Measure& measure, std::string_view token) {
    const std::size_t equals = token.find('=');
    const std::string_view name = token.substr(0, equals);
    const std::string_view value = token.substr(equals + 1);
    if (name == "clef") {
        measure.clef = named<core::Clef>("a clef", value, std::nullopt);
    } else if (name == "simile") {
        measure.repeat = named<core::MeasureRepeat>("a simile", value, core::MeasureRepeat::None);
    } else {
        std::string notes(value);
        std::ranges::replace(notes, ',', ' ');
        const auto tuning = Tuning::parse(notes);
        if (!tuning) {
            wrong(std::format("not a tuning such as D2,A2,D3,G3,B3,E4: {}", value));
        }
        measure.tuning = core::SharedOptional<Tuning>(*tuning);
    }
}

// ---- What read prints ------------------------------------------------------------

std::string fractionText(const Fraction& fraction) {
    return fraction.toString();
}

// Whole, or with the decimals that a file gave it: "97.5".
std::string bpmText(double bpm) {
    return std::format("{}", bpm);
}

void headerLines(std::vector<std::string>& lines, const Song& song, std::size_t m,
                 const ReadRange& range, std::span<const std::size_t> tracks) {
    const MeasureHeader& header = song.measureHeader(m);
    const MeasureHeader* before = m == range.first ? nullptr : &song.measureHeader(m - 1);
    if (!header.section.empty()) {
        lines.push_back(std::format("section {} {}", m, header.section));
    }
    // The time and key where they change, and at the first measure read
    // unless they are what a new song has (4/4, C major).
    if (before == nullptr ? header.timeSignature != core::TimeSignature{}
                          : before->timeSignature != header.timeSignature) {
        lines.push_back(std::format("time {} {}", m, header.timeSignature.toString()));
    }
    if (before == nullptr ? header.keySignature != core::KeySignature{}
                          : before->keySignature != header.keySignature) {
        lines.push_back(std::format("key {} {}", m, header.keySignature.toString()));
    }
    // The feel at the first measure read when it is not straight, and
    // where it changes.
    if (before == nullptr ? header.tripletFeel != core::TripletFeel::None
                          : before->tripletFeel != header.tripletFeel) {
        lines.push_back(std::format("feel {} {}", m, nameOf(header.tripletFeel)));
    }
    for (const core::TempoChange& change : header.tempoChanges) {
        std::string line = std::format("tempo-from {} {}", m, bpmText(change.tempo.bpm()));
        if (change.offset != Fraction{}) {
            line += " at " + fractionText(change.offset);
        }
        if (change.tempo.beatUnit() != beatUnitBefore(song, m, change.offset)) {
            line += " beat " + change.tempo.beatUnit().toString();
        }
        if (change.gradual) {
            line += " gradual";
        }
        lines.push_back(std::move(line));
    }
    if (header.repeatStart || header.repeatEnd()) {
        std::string line = std::format("repeat {}", m);
        if (header.repeatStart) {
            line += " start";
        }
        if (header.repeatEnd()) {
            line += std::format(" end {}", header.repeatTimes);
        }
        lines.push_back(std::move(line));
    }
    if (header.alternateEndings != 0) {
        std::string line = std::format("ending {}", m);
        for (int time = 1; time <= MeasureHeader::kMaxEnding; ++time) {
            if (((static_cast<unsigned>(header.alternateEndings) >>
                  static_cast<unsigned>(time - 1)) &
                 1U) != 0) {
                line += std::format(" {}", time);
            }
        }
        lines.push_back(std::move(line));
    }
    std::string signs;
    for (const core::NavigationSign sign : core::enumValues<core::NavigationSign>()) {
        if (header.*core::signFlag(sign)) {
            (signs += ' ') += nameOf(sign);
        }
    }
    if (!signs.empty()) {
        lines.push_back(std::format("sign {}{}", m, signs));
    }
    if (header.jump != core::JumpTo::None) {
        std::string line = std::format("jump {} {}", m, nameOf(header.jump));
        if (header.jumpThen != core::JumpThen::End) {
            (line += ' ') += nameOf(header.jumpThen);
        }
        lines.push_back(std::move(line));
    }
    if (header.doubleBar) {
        lines.push_back(std::format("barline {} double", m));
    }
    for (const std::size_t t : tracks) {
        for (const core::MixChange& change : core::changesIn(song.track(t), m)) {
            std::string line =
                std::format("mix-change {} {} {} {}", t, m, nameOf(change.parameter), change.value);
            if (change.offset != Fraction{}) {
                line += " at " + fractionText(change.offset);
            }
            if (change.gradual) {
                line += " gradual";
            }
            lines.push_back(std::move(line));
        }
    }
}

} // namespace

std::string staffName(std::size_t track, std::size_t staff) {
    return staff == 0 ? std::format("{}", track) : std::format("{}.{}", track, staff);
}

std::string measureText(const Song& song, const StaffMeasure& at) {
    const core::Staff& staff = song.track(at.track).staff(at.staff);
    const Measure& measure = staff.measure(at.measure);
    const Context context = contextOf(song, at, staff.tuningAt(at.measure));
    std::string out;
    if (measure.clef) {
        put(out, std::format("clef={}", nameOf(*measure.clef)));
    }
    if (measure.tuning) {
        put(out, "tuning=" + tuningText(*measure.tuning));
    }
    if (measure.repeat != core::MeasureRepeat::None) {
        put(out, std::format("simile={}", nameOf(measure.repeat)));
    }
    std::size_t voices = Measure::kMaxVoices;
    while (voices > 0 && measure.voices[voices - 1].isEmpty()) {
        --voices;
    }
    for (std::size_t v = 0; v < voices; ++v) {
        if (v > 0) {
            put(out, "|");
        }
        writeVoice(out, context, measure.voices[v]);
    }
    return out;
}

Measure parseMeasureText(const Song& song, const StaffMeasure& at, std::string_view text) {
    const core::Staff& staff = song.track(at.track).staff(at.staff);
    (void)staff.measure(at.measure);
    const std::vector<std::string_view> tokens = tokensOf(text);
    Measure measure;
    std::size_t i = 0;
    for (; i < tokens.size() && measureWord(tokens[i]); ++i) {
        readMeasureWord(measure, tokens[i]);
    }
    // The strings the notes are on: the measure's own tuning, or the one in
    // force before it.
    const Tuning* tuning = nullptr;
    if (staff.isFretted()) {
        tuning = measure.tuning   ? &*measure.tuning
                 : at.measure > 0 ? staff.tuningAt(at.measure - 1)
                                  : &*staff.tuning();
    }
    const Context context = contextOf(song, at, tuning);
    std::size_t voice = 0;
    std::optional<Duration> duration;
    Dynamic dynamic = Dynamic::MF;
    // A duration no beat has taken yet: one written last says nothing.
    std::string_view unused;
    const auto requireBeat = [&unused] {
        if (!unused.empty()) {
            wrong(std::format("a duration with no beat after it: {}", unused));
        }
    };
    for (; i < tokens.size(); ++i) {
        const std::string_view token = tokens[i];
        if (token == "|") {
            requireBeat();
            if (++voice >= Measure::kMaxVoices) {
                wrong(std::format("at most {} voices", Measure::kMaxVoices));
            }
            duration.reset();
            dynamic = Dynamic::MF;
        } else if (const auto value = Duration::parse(token)) {
            duration = *value;
            unused = token;
        } else if (const auto loudness = parseName<Dynamic>(token)) {
            dynamic = *loudness;
        } else if (!duration) {
            wrong(std::format("a duration before the first beat: {}", token));
        } else {
            measure.voices[voice].beats.push_back(
                BeatReader(context, token, dynamic).read(*duration));
            unused = {};
        }
    }
    requireBeat();
    return measure;
}

std::string beatText(const Song& song, const StaffMeasure& at, std::size_t voice,
                     std::size_t beat) {
    const core::Staff& staff = song.track(at.track).staff(at.staff);
    const Beat& written = staff.measure(at.measure).voices.at(voice).beats.at(beat);
    const Context context = contextOf(song, at, staff.tuningAt(at.measure));
    std::string out = written.duration.toString();
    const Dynamic dynamic = leadingDynamic(written).value_or(Dynamic::MF);
    if (dynamic != Dynamic::MF) {
        put(out, nameOf(dynamic));
    }
    put(out, beatToken(context, written, dynamic));
    return out;
}

Duration beatUnitBefore(const Song& song, std::size_t m, const Fraction& offset) {
    for (std::size_t at = m + 1; at-- > 0;) {
        const auto& changes = song.measureHeader(at).tempoChanges;
        for (auto change = changes.rbegin(); change != changes.rend(); ++change) {
            if (at < m || change->offset < offset) {
                return change->tempo.beatUnit();
            }
        }
    }
    return song.startTempo().beatUnit();
}

std::span<const std::string_view> markNames() noexcept {
    return kMarkNames;
}

bool hasMark(const Beat& beat, std::string_view mark) {
    if (mark == "grace") {
        return !beat.graces.empty();
    }
    if (std::ranges::find(kBeatMarkNames, mark) != kBeatMarkNames.end()) {
        std::string marks;
        writeBeatMarks(marks, beat);
        const std::string_view text = marks;
        // Each mark follows "[" or ",", and is followed by "=", "," or "]".
        for (std::size_t at = text.find(mark); at != std::string_view::npos;
             at = text.find(mark, at + 1)) {
            const char before = text[at - 1];
            const char after = text[at + mark.size()];
            if ((before == '[' || before == ',') &&
                (after == '=' || after == ',' || after == ']')) {
                return true;
            }
        }
        return false;
    }
    const auto dynamic = parseName<Dynamic>(mark);
    return std::ranges::any_of(beat.notes, [&](const Note& note) {
        if (dynamic) {
            return note.effects.dynamic == *dynamic;
        }
        std::string marks;
        writeNoteMarks(marks, note.effects, note.effects.dynamic);
        marks += '/';
        const std::string_view text = marks;
        for (std::size_t at = text.find(mark); at != std::string_view::npos;
             at = text.find(mark, at + 1)) {
            const char after = text[at + mark.size()];
            if (text[at - 1] == '/' && (after == '/' || after == '=')) {
                return true;
            }
        }
        return false;
    });
}

std::vector<std::string> readLines(const Song& song, const ReadRange& range) {
    std::vector<std::size_t> tracks = range.tracks;
    if (tracks.empty()) {
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            tracks.push_back(t);
        }
    }
    std::vector<std::string> lines;
    for (const std::size_t t : tracks) {
        const core::Track& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const core::Staff& staff = track.staff(s);
            if (!staff.tuning()) {
                continue;
            }
            std::string line = std::format("tuning {} {}", t, staff.tuning()->toString());
            if (staff.capo() != 0) {
                line += std::format(" capo {}", staff.capo());
            }
            if (s != 0) {
                line += std::format(" staff {}", s);
            }
            lines.push_back(std::move(line));
        }
    }
    if (range.first == 0 && song.startTempo() != core::Tempo{}) {
        std::string line = "tempo " + bpmText(song.startTempo().bpm());
        if (song.startTempo().beatUnit() != Duration{}) {
            line += " beat " + song.startTempo().beatUnit().toString();
        }
        lines.push_back(std::move(line));
    }
    for (std::size_t m = range.first; m <= range.last && m < song.measureCount(); ++m) {
        headerLines(lines, song, m, range, tracks);
        for (const std::size_t t : tracks) {
            for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
                std::string line = std::format("write {} {}", staffName(t, s), m);
                const std::string text =
                    measureText(song, StaffMeasure{.track = t, .staff = s, .measure = m});
                if (!text.empty()) {
                    (line += ' ') += text;
                }
                lines.push_back(std::move(line));
            }
        }
    }
    return lines;
}

} // namespace ghostnote::steps

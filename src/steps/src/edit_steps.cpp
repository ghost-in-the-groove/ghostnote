// SPDX-License-Identifier: AGPL-3.0-or-later
// The steps of `ghostnote-cli edit` (edit_steps.hpp), each declared once in the
// table kSteps at the end of this file (ADR-0218) and run against a document
// as an undoable edit.
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_captures.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/edit_session.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/lyric_sheet.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/parameter_text.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/refusal.hpp>
#include <ghostnote/core/retune.hpp>
#include <ghostnote/core/tempo_edit.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/core/voice_dynamic.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/preset_library.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/staff_size.hpp>
#include <ghostnote/steps/compact_notation.hpp>
#include <ghostnote/steps/edit_steps.hpp>
#include <ghostnote/steps/names.hpp>
#include <ghostnote/steps/values.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace ghostnote::steps {

namespace {

using namespace core;

std::vector<std::string_view> splitWords(std::string_view text) {
    std::vector<std::string_view> words;
    while (!text.empty()) {
        const auto start = text.find_first_not_of(' ');
        if (start == std::string_view::npos) {
            break;
        }
        text.remove_prefix(start);
        const auto end = std::min(text.find(' '), text.size());
        words.push_back(text.substr(0, end));
        text.remove_prefix(end);
    }
    return words;
}

// The names of `Kind` in the model (core::EnumNames), but `leftOut`: the words
// a step that names one takes.
template <NamedEnum Kind>
std::vector<std::string> namesOf(std::optional<Kind> leftOut = std::nullopt) {
    std::vector<std::string> names;
    for (const Kind value : enumValues<Kind>()) {
        if (value != leftOut) {
            names.emplace_back(nameOf(value));
        }
    }
    return names;
}

// Words, as the names a step allows where it has another.
std::vector<std::string> wordsOf(std::initializer_list<std::string_view> words) {
    return {words.begin(), words.end()};
}

// The words of a step, and how a step reads them.
class Step {
public:
    explicit Step(std::string_view text, std::vector<std::string>* warnings = nullptr)
        : words_(splitWords(text)), warnings_(warnings) {
        if (words_.empty()) {
            throw StepSyntaxError("empty step");
        }
    }

    void warn(std::string message) const {
        if (warnings_) {
            warnings_->push_back(std::format("{}: {}", verb(), message));
        }
    }
    [[nodiscard]] std::string_view verb() const { return words_.front(); }
    [[nodiscard]] bool has(std::size_t i) const { return i < words_.size(); }

    [[nodiscard]] std::string_view word(std::size_t i) const {
        if (!has(i)) {
            throw StepSyntaxError(std::format("{}: missing argument {}", verb(), i));
        }
        read_ = std::max(read_, i + 1);
        return words_[i];
    }

    /// Refuses the words after those the step read: every word of a step
    /// means something.
    void requireNoMore() const {
        if (has(read_)) {
            throw StepSyntaxError(std::format("{}: unexpected {}", verb(), words_[read_]));
        }
    }

    template <typename T>
    [[nodiscard]] T number(std::size_t i) const {
        std::string_view text = word(i);
        if (text.size() > 1 && text.front() == '+') {
            text.remove_prefix(1); // "+2" as well as "2"
        }
        T value{};
        const auto* end = text.data() + text.size();
        const auto [ptr, error] = std::from_chars(text.data(), end, value);
        if (error != std::errc{} || ptr != end) {
            throw StepSyntaxError(std::format("{}: not a number: {}", verb(), text));
        }
        return value;
    }

    [[nodiscard]] std::size_t index(std::size_t i) const { return number<std::size_t>(i); }

    /// A decimal such as "0.75" or "-1" (strtod: from_chars for floating point
    /// is not on every toolchain yet).
    [[nodiscard]] double decimal(std::size_t i) const {
        const std::string text(word(i));
        char* end = nullptr;
        const double value = std::strtod(text.c_str(), &end);
        if (text.empty() || end != text.c_str() + text.size() || !std::isfinite(value)) {
            throw StepSyntaxError(std::format("{}: not a number: {}", verb(), text));
        }
        return value;
    }

    /// Words from `i` to the end, joined by single spaces.
    [[nodiscard]] std::string rest(std::size_t i) const {
        std::string text(word(i));
        for (std::size_t j = i + 1; j < words_.size(); ++j) {
            (text += ' ') += words_[j];
        }
        read_ = words_.size();
        return text;
    }

    /// The step's text from word `i` to its end as written, spaces between
    /// words kept.
    [[nodiscard]] std::string rawRest(std::size_t i) const {
        const std::string_view from = word(i);
        const std::string_view last = words_.back();
        read_ = words_.size();
        return {from.data(), static_cast<std::size_t>(last.data() + last.size() - from.data())};
    }

    /// Whether its words name a file, as its declaration says (StepFile).
    [[nodiscard]] bool namesFile() const { return namesFile_; }
    void declareFile(std::size_t word, bool named) {
        fileWord_ = word;
        namesFile_ = named;
    }

    /// The file named. A step opens no other: whoever runs it was told of this
    /// one (stepAccess()), and may have asked the player.
    [[nodiscard]] std::filesystem::path file() const {
        const std::string path = rawRest(fileWord_); // a missing word is told as any other
        if (!namesFile_) {
            throw std::logic_error(std::format("{}: opens a file it does not declare", verb()));
        }
        return ghostnote::files::pathFromUtf8(path);
    }

    /// The words from `i` to the end, not counted as read.
    [[nodiscard]] std::span<const std::string_view> peek(std::size_t i) const {
        return std::span(words_).subspan(std::min(i, words_.size()));
    }

    /// A note name from C to B.
    [[nodiscard]] core::Step noteName(std::size_t i) const {
        static constexpr std::string_view kNames = "CDEFGAB";
        const std::string_view text = word(i);
        const auto found = text.size() == 1 ? kNames.find(text.front()) : std::string_view::npos;
        if (found == std::string_view::npos) {
            throw StepSyntaxError(std::format("{}: not a note name (C to B): {}", verb(), text),
                                  wordsOf({"C", "D", "E", "F", "G", "A", "B"}));
        }
        return static_cast<core::Step>(found);
    }

    /// A note name with an octave ("E5", "C-1") as steps from C0, where it is
    /// written; empty for a note name without one or for other words.
    [[nodiscard]] std::optional<int> writtenNote(std::size_t i) const {
        static constexpr std::string_view kNames = "CDEFGAB";
        const std::string_view text = word(i);
        if (text.size() < 2 || kNames.find(text.front()) == std::string_view::npos) {
            return std::nullopt;
        }
        int octave = 0;
        const char* const end = text.data() + text.size();
        const auto [at, error] = std::from_chars(text.data() + 1, end, octave);
        if (error != std::errc{} || at != end) {
            return std::nullopt;
        }
        return octave * 7 + static_cast<int>(kNames.find(text.front()));
    }

    [[nodiscard]] Duration duration(std::size_t i) const {
        auto parsed = readDuration(word(i));
        if (!parsed) {
            parsed.error().message = std::format("{}: {}", verb(), parsed.error().message);
            throw StepSyntaxError(parsed.error());
        }
        return *parsed;
    }

private:
    std::vector<std::string_view> words_;
    std::vector<std::string>* warnings_;
    std::size_t fileWord_ = 0;
    bool namesFile_ = false;
    mutable std::size_t read_ = 1; // the verb, and the words up to the last one read
};

// ---- What the steps share ---------------------------------------------------

// Note-level edits replace the first staff's measure with an edited copy (ADR-0005).
template <typename Change>
std::unique_ptr<Command> editMeasure(const Song& song, std::size_t track, std::size_t measure,
                                     Change change) {
    const Measure& prior = song.track(track).staff(0).measure(measure);
    Measure content = prior;
    change(content);
    if (content == prior) {
        return nullptr;
    }
    return std::make_unique<ReplaceMeasure>(track, 0, measure, std::move(content));
}

// The forms `bend <form> [cents]` takes (ADR-0055).
constexpr std::array<std::pair<std::string_view, BendForm>, 5> kBendForms{{
    {"none", BendForm::None},
    {"bend", BendForm::Bend},
    {"release", BendForm::BendRelease},
    {"pre-bend", BendForm::PreBend},
    {"pre-release", BendForm::PreBendRelease},
}};

// Whammy-bar forms (ADR-0060), named for a dive: positive cents pull the bar
// up instead.
constexpr std::array<std::pair<std::string_view, BendForm>, 5> kWhammyForms{{
    {"none", BendForm::None},
    {"dive", BendForm::Bend},
    {"dip", BendForm::BendRelease},
    {"pre-dive", BendForm::PreBend},
    {"return", BendForm::PreBendRelease},
}};

// The names of a table of forms, as a step allows them.
template <std::size_t N>
std::vector<std::string>
formNames(const std::array<std::pair<std::string_view, BendForm>, N>& forms) {
    std::vector<std::string> names;
    for (const auto& form : forms) {
        names.emplace_back(form.first);
    }
    return names;
}

// The repeated notes' value `tremolo` takes, or none.
std::optional<NoteValue> tremoloSpeed(std::string_view word) {
    if (word == "none") {
        return std::nullopt;
    }
    static constexpr std::array<std::pair<std::string_view, NoteValue>, 3> kSpeeds{{
        {"8", NoteValue::Eighth},
        {"16", NoteValue::Sixteenth},
        {"32", NoteValue::ThirtySecond},
    }};
    const auto found =
        std::ranges::find_if(kSpeeds, [word](const auto& speed) { return speed.first == word; });
    if (found == kSpeeds.end()) {
        throw StepSyntaxError(std::format("tremolo: 8, 16, 32 or none, not {}", word),
                              wordsOf({"8", "16", "32", "none"}));
    }
    return found->second;
}

// A place in a measure in whole notes, "3/8" or "1" (ADR-0191): from 0 on.
Fraction wholeNotes(std::string_view word) {
    const auto part = [word](std::string_view text) {
        std::int64_t value = 0;
        const auto* end = text.data() + text.size();
        const auto [ptr, error] = std::from_chars(text.data(), end, value);
        if (text.empty() || error != std::errc{} || ptr != end) {
            throw StepSyntaxError(std::format("not whole notes such as 3/8: {}", word));
        }
        return value;
    };
    const auto slash = word.find('/');
    const std::int64_t numerator = part(word.substr(0, slash));
    const std::int64_t denominator =
        slash == std::string_view::npos ? 1 : part(word.substr(slash + 1));
    if (numerator < 0 || denominator <= 0) {
        throw StepSyntaxError(std::format("not whole notes such as 3/8: {}", word));
    }
    return Fraction(numerator, denominator);
}

// A direction `strum` and `pick` take (ADR-0056): down, up or none.
template <NamedEnum Direction>
Direction strokeDirection(std::string_view verb, std::string_view word) {
    const std::optional<Direction> direction = parseName<Direction>(word);
    if (!direction) {
        throw StepSyntaxError(std::format("{}: down, up or none, not {}", verb, word),
                              namesOf<Direction>());
    }
    return *direction;
}

// The speed a trill alternates its notes at (ADR-0090).
NoteValue trillSpeed(std::string_view word) {
    static constexpr std::array<std::pair<std::string_view, NoteValue>, 3> kSpeeds{{
        {"16", NoteValue::Sixteenth},
        {"32", NoteValue::ThirtySecond},
        {"64", NoteValue::SixtyFourth},
    }};
    const auto found =
        std::ranges::find_if(kSpeeds, [word](const auto& speed) { return speed.first == word; });
    if (found == kSpeeds.end()) {
        throw StepSyntaxError(std::format("trill: 16, 32 or 64, not {}", word),
                              wordsOf({"16", "32", "64"}));
    }
    return found->second;
}

// The kind `word` names among those `verb` takes: the values of `Kind` by
// their names in the model (core::EnumNames), but `leftOut`, which the step
// does not take.
template <NamedEnum Kind>
Kind kindOf(std::string_view verb, std::string_view word,
            std::optional<Kind> leftOut = std::nullopt) {
    const std::optional<Kind> kind = parseName<Kind>(word);
    if (!kind || kind == leftOut) {
        std::vector<std::string> names = namesOf<Kind>(leftOut);
        std::string all;
        for (const std::string& name : names) {
            all += std::format("{}{}", all.empty() ? "" : ", ", name);
        }
        throw StepSyntaxError(std::format("{}: {}, not {}", verb, all, word), std::move(names));
    }
    return *kind;
}

// The names of `Kind` as a choice: "a, b or c".
template <NamedEnum Kind>
std::string choiceOf() {
    std::string all;
    const auto values = enumValues<Kind>();
    for (std::size_t i = 0; i < values.size(); ++i) {
        all += i == 0 ? "" : i + 1 == values.size() ? " or " : ", ";
        all += nameOf(values[i]);
    }
    return all;
}

// The measure layouts a step names from word `at` on (ADR-0152): the track's
// after `track <n>`, the song's when the step ends there.
LayoutScope scopeAt(const Step& step, std::size_t at) {
    if (!step.has(at)) {
        return LayoutScope::song();
    }
    if (step.word(at) != "track") {
        throw StepSyntaxError(std::format("{}: expected track: {}", step.verb(), step.word(at)),
                              wordsOf({"track"}));
    }
    return LayoutScope::ofTrack(step.index(at + 1));
}

// A step's number as an int, the largest int for any larger one, which core
// then rejects as out of range.
int countOf(std::size_t number) {
    return static_cast<int>(std::min<std::size_t>(number, std::numeric_limits<int>::max()));
}

// Runs `check`, a check core makes of what a step names: what it rejects makes
// the step malformed, core's message following the step's verb.
template <typename Check>
auto checked(std::string_view verb, Check check) {
    try {
        return check();
    } catch (const std::invalid_argument& error) {
        throw StepSyntaxError(std::format("{}: {}", verb, error.what()));
    }
}

// A song without tracks or measures has no caret, and core says so.
void requireCaret(const Song& song, const EditSession& session) {
    (void)clampCaret(song, session.caret());
}

// Enters `edit` at the caret, as typing does. Nothing at the caret to take it
// is a warning and the steps go on, as with the app's keys (ADR-0123); any
// other refusal stops them (ADR-0180).
void enterAtCaret(Document& doc, EditSession& session, Entry edit, const Step& step) {
    const EntryResult entered = session.enter(doc, std::move(edit));
    if (entered.refused == Refusal::NothingAtCaret) {
        step.warn(std::string(nameOf(*entered.refused)));
    } else if (entered.refused) {
        throw std::runtime_error(std::format("refused: {}", nameOf(*entered.refused)));
    }
}

// ---- Steps that read the song -----------------------------------------------
// Each returns the edit it makes, null when the song has what it names already.

std::unique_ptr<Command> addTrackStep(const Song& song, const Step& step) {
    const auto* preset = findInstrumentPreset(step.word(1));
    if (preset == nullptr) {
        throw StepSyntaxError(std::format("unknown instrument preset: {}", step.word(1)),
                              instrumentPresetIds(), "ghostnote-cli instruments lists them");
    }
    const std::size_t at = step.has(2) ? step.index(2) : song.trackCount();
    return insertTrack(song, at, Track::fromPreset(*preset));
}

std::unique_ptr<Command> removeTrackStep(const Song& song, const Step& step) {
    return removeTrack(song, step.index(1));
}

// rename-track <track> [name]
std::unique_ptr<Command> renameTrackStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    return changeTrackName(song, track, step.has(2) ? step.rest(2) : std::string());
}

std::unique_ptr<Command> shortNameStep(const Song& song, const Step& step) {
    return changeTrackName(song, step.index(1), step.has(2) ? step.rest(2) : std::string(), true);
}

std::unique_ptr<Command> trackIconStep(const Song& song, const Step& step) {
    if (step.has(3)) {
        throw StepSyntaxError("track-icon: a track and an optional icon key");
    }
    return changeTrackIcon(song, step.index(1),
                           step.has(2) ? std::string(step.word(2)) : std::string());
}

// track-colour <track> <#rrggbb>: the colour it shows in (ADR-0419)
std::unique_ptr<Command> trackColourStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const std::optional<Colour> colour = Colour::parse(step.word(2));
    if (!colour) {
        throw StepSyntaxError("track-colour: a track and a colour as #rrggbb, e.g. #e07b24");
    }
    return changeTrackColour(song, track, *colour);
}

// playing-style <track> <style>: how its strings are plucked (ADR-0495)
std::unique_ptr<Command> playingStyleStep(const Song& song, const Step& step) {
    const std::optional<PlayingStyle> style = parseName<PlayingStyle>(step.word(2));
    if (!style || step.has(3)) {
        throw StepSyntaxError("playing-style: a track and a style, e.g. pick-down, or auto");
    }
    return changePlayingStyle(song, step.index(1), *style);
}

// program <track> <0..127>: its sound (ADR-0206)
std::unique_ptr<Command> programStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const int program = step.number<int>(2);
    if (step.has(3)) {
        throw StepSyntaxError("program: a track and a program from 0 to 127");
    }
    return changeTrackProgram(song, track, program);
}

std::unique_ptr<Command> insertMeasuresStep(const Song& song, const Step& step) {
    const std::size_t at = step.index(1);
    const std::size_t count = step.has(2) ? step.index(2) : 1;
    return insertMeasures(song, at, count);
}

std::unique_ptr<Command> appendMeasuresStep(const Song& song, const Step& step) {
    return insertMeasures(song, song.measureCount(), step.index(1));
}

std::unique_ptr<Command> removeMeasuresStep(const Song& song, const Step& step) {
    const std::size_t at = step.index(1);
    const std::size_t count = step.has(2) ? step.index(2) : 1;
    return removeMeasures(song, at, count);
}

// time <m> <N/D>: from the measure until the next change of the time signature.
std::unique_ptr<Command> timeStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    const auto time = readTimeSignature(step.word(2));
    if (!time) {
        throw StepSyntaxError(time.error());
    }
    return changeTimeSignature(song, measure, *time);
}

// key <m> <key>: from the measure until the next change of the key signature.
std::unique_ptr<Command> keyStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    const auto key = readKey(step.rest(2));
    if (!key) {
        throw StepSyntaxError(key.error());
    }
    return changeKeySignature(song, measure, *key);
}

// mix <track> <volume> <pan> [mute] [solo] [mono]
std::unique_ptr<Command> mixStep(const Song& song, const Step& step) {
    TrackMix mix{.volume = step.decimal(2), .pan = step.decimal(3)};
    for (std::size_t i = 4; step.has(i); ++i) {
        if (step.word(i) == "mute") {
            mix.mute = true;
        } else if (step.word(i) == "solo") {
            mix.solo = true;
        } else if (step.word(i) == "mono") {
            mix.mono = true;
        } else {
            throw StepSyntaxError(std::format("mix: not mute, solo or mono: {}", step.word(i)),
                                  wordsOf({"mute", "solo", "mono"}));
        }
    }
    return changeTrackMix(song, step.index(1), mix);
}

// mix-change <track> <m> <volume|pan|program|reverb-send|delay-send> <value|none> [at <n/d>]
// [gradual] (ADR-0191, ADR-0208, ADR-0456): sets or removes the change of a parameter at a place.
std::unique_ptr<Command> mixChangeStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const std::size_t measure = step.index(2);
    const std::optional<MixParameter> parameter = parseName<MixParameter>(step.word(3));
    if (!parameter) {
        throw StepSyntaxError(
            std::format("mix-change: not volume, pan, program, reverb-send or delay-send: {}",
                        step.word(3)),
            namesOf<MixParameter>());
    }
    const bool none = step.word(4) == "none";
    const double value = none ? 0.0 : step.decimal(4);
    Fraction offset;
    bool gradual = false;
    for (std::size_t i = 5; step.has(i); ++i) {
        if (step.word(i) == "gradual" && !none) {
            gradual = true;
        } else if (step.word(i) == "at" && step.has(i + 1)) {
            offset = wholeNotes(step.word(++i));
        } else {
            throw StepSyntaxError(
                std::format("mix-change: not at <n/d> or gradual: {}", step.word(i)),
                wordsOf({"at", "gradual"}));
        }
    }
    return changeMix(song, track, measure, offset, *parameter,
                     none ? std::nullopt : std::optional<double>(value), gradual);
}

// ---- Effects (ADR-0340) ------------------------------------------------------

// The chain word `i` names: a track's number, or reverb, delay or master.
ChainPlace chainOf(const Step& step, std::size_t i) {
    const std::string_view word = step.word(i);
    if (const std::optional<Bus> bus = parseName<Bus>(word)) {
        return ChainPlace::ofBus(*bus);
    }
    if (!word.empty() && std::ranges::all_of(word, [](char c) { return c >= '0' && c <= '9'; })) {
        return ChainPlace::ofTrack(step.index(i));
    }
    throw StepSyntaxError(
        std::format("{}: a track's number, reverb, delay or master, not {}", step.verb(), word),
        namesOf<Bus>());
}

// Word `i` as a switch: on or off.
bool onOrOff(const Step& step, std::size_t i) {
    const std::string_view word = step.word(i);
    if (word == "on" || word == "off") {
        return word == "on";
    }
    throw StepSyntaxError(std::format("{}: on or off, not {}", step.verb(), word),
                          wordsOf({"on", "off"}));
}

// vary-takes, doubled, human-touch and smart-articulations <track> <on|off>: the switches
// of how a track is played (ADR-0495, ADR-0513, ADR-0514)
template <auto change>
std::unique_ptr<Command> trackSwitchStep(const Song& song, const Step& step) {
    const bool on = onOrOff(step, 2); // first, so every compiler names the same word missing
    return change(song, step.index(1), on);
}

// Where the kinds and their parameters are listed.
constexpr std::string_view kEffectsListed = "ghostnote-cli effects lists the kinds and parameters";

// Word `i` as one of `parameter`'s choices: its place in their list.
std::size_t choiceOf(const Step& step, std::size_t i, const EffectParameter& parameter) {
    const std::string_view word = step.word(i);
    const auto found = std::ranges::find(parameter.choices, word);
    if (found != parameter.choices.end()) {
        return static_cast<std::size_t>(found - parameter.choices.begin());
    }
    std::vector<std::string> names;
    for (const std::string_view choice : parameter.choices) {
        names.emplace_back(choice);
    }
    // "an oversampling", "a style".
    const bool vowel = parameter.name.find_first_of("aeiou") == 0;
    throw StepSyntaxError(
        std::format("{}: not {} {}: {}", step.verb(), vowel ? "an" : "a", parameter.name, word),
        std::move(names), std::string(kEffectsListed));
}

// The kind of effect word `i` names.
EffectKind effectKindOf(const Step& step, std::size_t i) {
    const std::string_view word = step.word(i);
    if (const std::optional<EffectKind> kind = parseName<EffectKind>(word)) {
        return *kind;
    }
    throw StepSyntaxError(std::format("{}: not a kind of effect: {}", step.verb(), word),
                          namesOf<EffectKind>(), std::string(kEffectsListed));
}

// The effect `index` of the chain at `place`, as core's edits refuse one
// that is not there.
const Effect& effectAt(const Song& song, ChainPlace place, std::size_t index) {
    const std::vector<Effect>& chain = song.effects(place);
    if (index >= chain.size()) {
        throw std::out_of_range(std::format("no effect {} in a chain of {}", index, chain.size()));
    }
    return chain[index];
}

// effect-add <chain> <kind> [at <n>]: an effect at its defaults, at the end
// of the chain or before its effect <n>.
std::unique_ptr<Command> effectAddStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    const EffectKind kind = effectKindOf(step, 2);
    std::optional<std::size_t> at;
    if (step.has(3)) {
        if (step.word(3) != "at" || !step.has(4)) {
            throw StepSyntaxError(std::format("effect-add: not at <n>: {}", step.rest(3)),
                                  wordsOf({"at"}));
        }
        at = step.index(4);
    }
    return addEffect(song, place, kind, at);
}

// The words are read in order, one statement each: the order of a call's
// arguments is the compiler's, and the first word missing is the one named.

// effect-remove <chain> <n>
std::unique_ptr<Command> effectRemoveStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    return removeEffect(song, place, step.index(2));
}

// effect-move <chain> <n> <to>: effect <n> becomes effect <to>.
std::unique_ptr<Command> effectMoveStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    const std::size_t from = step.index(2);
    return moveEffect(song, place, from, step.index(3));
}

// effect-bypass <chain> <n> on|off: on leaves the sound as it comes.
std::unique_ptr<Command> effectBypassStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    const std::size_t index = step.index(2);
    return bypassEffect(song, place, index, onOrOff(step, 3));
}

// The parameter of a `kind` word `i` names.
std::size_t parameterOf(const Step& step, std::size_t i, EffectKind kind) {
    const std::string_view name = step.word(i);
    const std::optional<std::size_t> parameter = parameterIndex(kind, name);
    if (!parameter) {
        // Those a kind repeats are named once, as band<n>-shape.
        const RepeatedParameters repeated = repeatedParameters(kind);
        const std::span<const EffectParameter> known = effectParameters(kind);
        std::vector<std::string> names;
        for (std::size_t p = 0; p < known.size(); ++p) {
            const bool inGroup = repeated.count > 0 && p >= repeated.first &&
                                 p < repeated.first + (repeated.size * repeated.count);
            if (!inGroup) {
                names.emplace_back(known[p].name);
            } else if (p < repeated.first + repeated.size) {
                const std::string_view own = known[p].name.substr(known[p].name.find('-') + 1);
                names.push_back(std::format("{}<n>-{}", repeated.prefix, own));
            }
        }
        throw StepSyntaxError(
            std::format("{}: not a parameter of a {}: {}", step.verb(), nameOf(kind), name),
            std::move(names), std::string(kEffectsListed));
    }
    return *parameter;
}

// How a value is read in measure `measure` of `song`: a note value at its
// tempo there.
ValueReading readingAt(const Song& song, std::size_t measure) {
    ValueReading reading;
    if (song.measureCount() > 0) {
        reading.secondsPerWhole =
            song.tempoAt(std::min(measure, song.measureCount() - 1)).secondsFor(Fraction(1));
    }
    return reading;
}

// The value of `parameter` word `i` gives: on or off for a switch, a choice's
// name, for the others a number, or one written in its unit as the window
// takes it ("-6dB", "2k", "A4", "1/8.", ADR-0413). Unclamped: the edit
// refuses a value out of range.
double parameterValueOf(const Step& step, std::size_t i, const EffectParameter& parameter,
                        const ValueReading& reading) {
    if (parameter.unit == ParameterUnit::Switch) {
        return onOrOff(step, i) ? 1.0 : 0.0;
    }
    if (parameter.unit == ParameterUnit::Choice) {
        return static_cast<double>(choiceOf(step, i, parameter));
    }
    if (const std::optional<double> value = parseParameterValue(parameter, step.word(i), reading)) {
        return *value;
    }
    return step.decimal(i);
}

// effect-set <chain> <n> <parameter> <value>: a parameter by its name, a
// switch on or off.
std::unique_ptr<Command> effectSetStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    const std::size_t index = step.index(2);
    const EffectKind kind = effectAt(song, place, index).kind;
    const std::size_t parameter = parameterOf(step, 3, kind);
    const double value =
        parameterValueOf(step, 4, effectParameters(kind)[parameter], readingAt(song, 0));
    if (step.has(5)) {
        throw StepSyntaxError(std::format("effect-set: one value, not {}", step.rest(4)));
    }
    return setEffectParameter(song, place, index, parameter, value);
}

// The preset of the file the step names, its warnings told.
core::PresetFile presetFileOf(const Step& step) {
    const std::filesystem::path path = step.file();
    auto read = ghostnote::io::openPresetFile(path);
    if (!read) {
        throw std::runtime_error(
            std::format("{}: {}", ghostnote::files::utf8(path), read.error().message));
    }
    for (const ghostnote::io::Loss& warning : read->warnings) {
        step.warn(toString(warning));
    }
    return std::move(read->preset);
}

// effect-preset <chain> <n> <preset>|<path.ghostpreset>: a preset of the
// effect's kind, one step. Ghostnote's set the values they name (ADR-0430);
// its preset files, and a file named, open into every value (ADR-0457).
std::unique_ptr<Command> effectPresetStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    const std::size_t index = step.index(2);
    const EffectKind kind = effectAt(song, place, index).kind;
    if (step.namesFile()) {
        return applyEffectPreset(song, place, index, presetFileOf(step));
    }
    const std::string_view name = step.word(3);
    if (step.has(4)) {
        throw StepSyntaxError(std::format("effect-preset: one preset, not {}", step.rest(3)));
    }
    if (const std::optional<std::size_t> preset = findPreset(kind, name)) {
        return setEffectPreset(song, place, index, *preset);
    }
    if (const ghostnote::io::BuiltinPreset* builtin =
            ghostnote::io::findBuiltinPreset(kind, name)) {
        return applyEffectPreset(song, place, index, builtin->preset);
    }
    std::vector<std::string> names;
    for (const core::EffectPreset& known : effectPresets(kind)) {
        names.emplace_back(known.name);
    }
    for (const ghostnote::io::BuiltinPreset& builtin : ghostnote::io::builtinPresets()) {
        if (builtin.preset.kind() == kind) {
            names.push_back(builtin.id);
        }
    }
    throw StepSyntaxError(
        std::format("{}: not a preset of a {}: {}", step.verb(), nameOf(kind), name),
        std::move(names), "ghostnote-cli presets lists them");
}

// chain-preset <chain> <preset>|<path.ghostpreset> (ADR-0457): the chain
// replaced by a chain preset's effects, one step.
std::unique_ptr<Command> chainPresetStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    if (step.namesFile()) {
        return applyChainPreset(song, place, presetFileOf(step));
    }
    const std::string_view name = step.word(2);
    if (step.has(3)) {
        throw StepSyntaxError(std::format("chain-preset: one preset, not {}", step.rest(2)));
    }
    if (const ghostnote::io::BuiltinPreset* builtin =
            ghostnote::io::findBuiltinPreset(std::nullopt, name)) {
        return applyChainPreset(song, place, builtin->preset);
    }
    std::vector<std::string> names;
    for (const ghostnote::io::BuiltinPreset& builtin : ghostnote::io::builtinPresets()) {
        if (builtin.preset.chain) {
            names.push_back(builtin.id);
        }
    }
    throw StepSyntaxError(std::format("{}: not a chain preset: {}", step.verb(), name),
                          std::move(names), "ghostnote-cli presets lists them");
}

// The parameters a reset step names from word `first` on, and whether it
// asks for the kind's own values (`factory`) rather than the player's default.
struct ResetWords {
    std::vector<std::size_t> parameters;
    bool factory = false;
};

ResetWords resetWordsOf(const Step& step, std::size_t first, EffectKind kind) {
    ResetWords words;
    for (std::size_t i = first; step.has(i); ++i) {
        if (step.word(i) == "factory") {
            words.factory = true;
        } else {
            words.parameters.push_back(parameterOf(step, i, kind));
        }
    }
    return words;
}

// The player's own default for `kind` in the presets folder of `state`, every
// value in order; empty for none, for `factory`, and when no folder was given
// (ADR-0457). A folder that cannot be read is no default.
std::vector<double> ownDefaultFor(const StepState& state, EffectKind kind, bool factory) {
    if (factory || state.presets.empty()) {
        return {};
    }
    const auto listed = ghostnote::io::listPresetFolder(state.presets);
    return listed ? ghostnote::io::ownDefaultOf(*listed, kind) : std::vector<double>{};
}

// effect-reset <chain> <n> [parameter...] [factory]: every value of an effect
// back to its default, or those of the parameters named (ADR-0413). The
// default is the player's own for the kind when the run has their presets
// folder (edit --presets) and they made one; `factory` says the kind's own.
std::unique_ptr<Command> effectResetStep(const Song& song, const Step& step, StepState& state) {
    const ChainPlace place = chainOf(step, 1);
    const std::size_t index = step.index(2);
    const EffectKind kind = effectAt(song, place, index).kind;
    const ResetWords words = resetWordsOf(step, 3, kind);
    // At its defaults already, nothing changes and no undo step is added, as
    // a value set to the one there.
    return resetEffect(song, place, index, words.parameters,
                       ownDefaultFor(state, kind, words.factory));
}

// The place of the macro of `effect`'s card that word `i` names, or the
// error that lists the card's.
std::size_t macroOf(const Step& step, std::size_t i, const Effect& effect) {
    const std::string_view name = step.word(i);
    const std::optional<std::size_t> macro = findMacro(effect, name);
    if (!macro) {
        std::vector<std::string> names;
        const FaceMacros face = faceMacros(effect);
        for (std::size_t m = 0; m < face.count; ++m) {
            names.emplace_back(effectMacros(effect.kind)[face.places[m]].name);
        }
        throw StepSyntaxError(
            std::format("{}: not a macro of this {}: {}", step.verb(), nameOf(effect.kind), name),
            std::move(names), std::string(kEffectsListed));
    }
    return *macro;
}

// The position, 0 to 1 or 0% to 100%, that word `i` gives, with nothing after.
double macroPositionOf(const Step& step, std::size_t i) {
    std::string text(step.word(i));
    const bool percent = !text.empty() && text.back() == '%';
    if (percent) {
        text.pop_back();
    }
    char* end = nullptr;
    double position = std::strtod(text.c_str(), &end);
    if (text.empty() || end != text.c_str() + text.size() || !std::isfinite(position)) {
        throw StepSyntaxError(std::format("{}: not a position: {}", step.verb(), step.word(i)));
    }
    position = percent ? position / 100.0 : position;
    if (position < 0.0 || position > 1.0) {
        throw StepSyntaxError(std::format("{}: a position is from 0 to 1 (or 0% to 100%), not {}",
                                          step.verb(), step.word(i)));
    }
    if (step.has(i + 1)) {
        throw StepSyntaxError(std::format("{}: one position, not {}", step.verb(), step.rest(i)));
    }
    return position;
}

// effect-macro <chain> <n> <macro> <position>: a macro of the effect's card
// moved to a position from 0 to 1, or written as a percent, every parameter
// it moves set at once, one step (ADR-0417).
std::unique_ptr<Command> effectMacroStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    const std::size_t index = step.index(2);
    const std::size_t macro = macroOf(step, 3, effectAt(song, place, index));
    return setEffectMacro(song, place, index, macro, macroPositionOf(step, 4));
}

// effect-change <chain> <n> <parameter> <m> <value|none> [at <n/d>] [gradual]
// (ADR-0342): sets or removes the change of an effect's parameter at a place.
std::unique_ptr<Command> effectChangeStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    const std::size_t index = step.index(2);
    const EffectKind kind = effectAt(song, place, index).kind;
    const std::size_t parameter = parameterOf(step, 3, kind);
    const std::size_t measure = step.index(4);
    const bool none = step.word(5) == "none";
    const double value = none ? 0.0
                              : parameterValueOf(step, 5, effectParameters(kind)[parameter],
                                                 readingAt(song, measure));
    Fraction offset;
    bool gradual = false;
    for (std::size_t i = 6; step.has(i); ++i) {
        if (step.word(i) == "gradual" && !none) {
            gradual = true;
        } else if (step.word(i) == "at" && step.has(i + 1)) {
            offset = wholeNotes(step.word(++i));
        } else {
            throw StepSyntaxError(
                std::format("effect-change: not at <n/d> or gradual: {}", step.word(i)),
                wordsOf({"at", "gradual"}));
        }
    }
    return changeEffect(song, place, index, parameter, measure, offset,
                        none ? std::nullopt : std::optional<double>(value), gradual);
}

// ---- The equaliser's bands (ADR-0341) -----------------------------------------

// The band words from `i` on set, in pairs: shape <shape>, frequency <Hz>,
// gain <dB>, q <q>, slope 12|24|36|48, bypass on|off.
EqBand bandWords(const Step& step, std::size_t i, EqBand band) {
    while (step.has(i)) {
        const std::string_view field = step.word(i);
        if (!step.has(i + 1)) {
            throw StepSyntaxError(std::format("{}: {} needs a value", step.verb(), field));
        }
        if (field == "shape") {
            const std::optional<EqShape> shape = parseName<EqShape>(step.word(i + 1));
            if (!shape || *shape == EqShape::None) {
                throw StepSyntaxError(
                    std::format("{}: not a shape of band: {}", step.verb(), step.word(i + 1)),
                    wordsOf({"bell", "low-shelf", "high-shelf", "low-cut", "high-cut", "notch"}),
                    std::string(kEffectsListed));
            }
            band.shape = *shape;
        } else if (field == "frequency") {
            band.frequency = step.decimal(i + 1);
        } else if (field == "gain") {
            band.gain = step.decimal(i + 1);
        } else if (field == "q") {
            band.q = step.decimal(i + 1);
        } else if (field == "slope") {
            const std::optional<EqSlope> slope = parseName<EqSlope>(step.word(i + 1));
            if (!slope) {
                throw StepSyntaxError(std::format("{}: a slope of 12, 24, 36 or 48, not {}",
                                                  step.verb(), step.word(i + 1)),
                                      namesOf<EqSlope>(), std::string(kEffectsListed));
            }
            band.slope = *slope;
        } else if (field == "bypass") {
            band.bypassed = onOrOff(step, i + 1);
        } else {
            throw StepSyntaxError(std::format("{}: not a band's parameter: {}", step.verb(), field),
                                  wordsOf({"shape", "frequency", "gain", "q", "slope", "bypass"}));
        }
        i += 2;
    }
    return band;
}

// The equaliser `index` of the chain at `place`, as core's edits refuse one
// that is not there.
const Effect& equalizerAt(const Song& song, ChainPlace place, std::size_t index) {
    const Effect& effect = effectAt(song, place, index);
    if (effect.kind != EffectKind::Equalizer) {
        throw std::invalid_argument(
            std::format("effect {} is a {}, not an eq", index, nameOf(effect.kind)));
    }
    return effect;
}

// eq-band-add <chain> <n> <shape> <frequency> [gain <dB>] [q <q>]
// [slope <12|24|36|48>]: a band in the first free place of eq <n>.
std::unique_ptr<Command> eqBandAddStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    const std::size_t index = step.index(2);
    EqBand band;
    const std::string_view shapeWord = step.word(3);
    const std::optional<EqShape> shape = parseName<EqShape>(shapeWord);
    if (!shape || *shape == EqShape::None) {
        throw StepSyntaxError(
            std::format("eq-band-add: not a shape of band: {}", shapeWord),
            wordsOf({"bell", "low-shelf", "high-shelf", "low-cut", "high-cut", "notch"}),
            std::string(kEffectsListed));
    }
    band.shape = *shape;
    band.frequency = step.decimal(4);
    band = bandWords(step, 5, band);
    return addEqBand(song, place, index, band);
}

// eq-band-set <chain> <n> <band> <parameter> <value> [<parameter> <value>...]:
// band <band> of eq <n>, as one undo step.
std::unique_ptr<Command> eqBandSetStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    const std::size_t index = step.index(2);
    const std::size_t which = step.index(3);
    if (!step.has(4)) {
        throw StepSyntaxError("eq-band-set: no parameter to set",
                              wordsOf({"shape", "frequency", "gain", "q", "slope", "bypass"}));
    }
    const Effect& effect = equalizerAt(song, place, index);
    if (which >= EqParameter::kBands) {
        throw std::out_of_range(std::format("no band {}: an equaliser has bands 0 to {}", which,
                                            EqParameter::kBands - 1));
    }
    const EqBand band = bandWords(step, 4, eqBand(effect.values, which));
    return changeEqBand(song, place, index, which, band);
}

// eq-band-remove <chain> <n> <band>: band <band> of eq <n> freed.
std::unique_ptr<Command> eqBandRemoveStep(const Song& song, const Step& step) {
    const ChainPlace place = chainOf(step, 1);
    const std::size_t index = step.index(2);
    return removeEqBand(song, place, index, step.index(3));
}

// send <track> reverb|delay <level>: how much of the track, after its fader,
// goes to the bus, 0 to 1.
std::unique_ptr<Command> sendStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const Bus bus = kindOf<Bus>(step.verb(), step.word(2), Bus::Master);
    TrackSends sends = song.track(track).sends();
    (bus == Bus::Reverb ? sends.reverb : sends.delay) = step.decimal(3);
    return changeTrackSends(song, track, sends);
}

// ---- Rigs (ADR-0410) -----------------------------------------------------------
// Rigs and blocks are named by their identifiers (ghostnote-cli rigs lists
// them), never by their place.

// Where rigs and blocks are listed.
constexpr std::string_view kRigsListed = "ghostnote-cli rigs lists a song's rigs and blocks";

RigId rigOf(const Step& step, std::size_t i) {
    return step.number<RigId>(i);
}

RigBlockId blockOf(const Step& step, std::size_t i) {
    return step.number<RigBlockId>(i);
}

// The name from word `i` on, which a rig must have.
std::string rigNameOf(const Step& step, std::size_t i) {
    if (!step.has(i)) {
        throw StepSyntaxError(std::format("{}: a rig needs a name", step.verb()));
    }
    return step.rest(i);
}

// before <block>, or last: where block-add and block-move put a block.
std::optional<RigBlockId> placeOf(const Step& step, std::size_t i) {
    if (!step.has(i) || (step.word(i) == "last" && !step.has(i + 1))) {
        return std::nullopt;
    }
    if (step.word(i) == "before" && step.has(i + 1) && !step.has(i + 2)) {
        return blockOf(step, i + 1);
    }
    throw StepSyntaxError(
        std::format("{}: not before <block> or last: {}", step.verb(), step.rest(i)),
        wordsOf({"before", "last"}));
}

// The block of `rig` whose identifier is `block`, as core's edits refuse
// one that is not there.
const RigBlock& rigBlockAt(const Song& song, std::size_t track, RigId rig, RigBlockId block) {
    const Rig* found = findRig(song.track(track).rigs(), rig);
    if (found == nullptr) {
        throw std::out_of_range(std::format("no rig {} on track {}", rig, track));
    }
    const RigBlock* at = found->find(block);
    if (at == nullptr) {
        throw std::out_of_range(std::format("no block {} in rig {}", block, rig));
    }
    return *at;
}

// A cable's start, word `i`: input, or a block's identifier.
// <block>[:<port>]: a block's identifier and one of its ports, from 0
// (ADR-0410: a split's outputs, a mix's inputs), 0 when none is written.
std::optional<std::pair<RigBlockId, std::uint8_t>> blockPort(std::string_view word) {
    const auto digits = [](std::string_view part) {
        return !part.empty() &&
               std::ranges::all_of(part, [](char c) { return c >= '0' && c <= '9'; });
    };
    const std::size_t colon = word.find(':');
    const std::string_view block = word.substr(0, colon);
    const std::string_view port =
        colon == std::string_view::npos ? std::string_view("0") : word.substr(colon + 1);
    if (!digits(block) || !digits(port)) {
        return std::nullopt;
    }
    RigBlockId id = 0;
    unsigned value = 0;
    if (std::from_chars(block.data(), block.data() + block.size(), id).ec != std::errc{} ||
        std::from_chars(port.data(), port.data() + port.size(), value).ec != std::errc{} ||
        value > 255) {
        return std::nullopt;
    }
    return std::pair{id, static_cast<std::uint8_t>(value)};
}

// input|<block>[:<port>] <block>[:<port>], words `i` and `i + 1`: a cable
// from the rig's input or a block's output into a block's input, and that
// block.
std::pair<RigCable, RigBlockId> cableOf(const Step& step, std::size_t i) {
    RigCable cable = RigCable::ofInput();
    const std::string_view from = step.word(i);
    if (from != "input") {
        const auto source = blockPort(from);
        if (!source) {
            throw StepSyntaxError(
                std::format("{}: input or a block (and :port), not {}", step.verb(), from),
                wordsOf({"input"}), std::string(kRigsListed));
        }
        cable = RigCable::ofBlock(source->first);
        cable.fromPort = source->second;
    }
    const std::string_view to = step.word(i + 1);
    const auto into = blockPort(to);
    if (!into) {
        throw StepSyntaxError(std::format("{}: a block (and :port), not {}", step.verb(), to), {},
                              std::string(kRigsListed));
    }
    cable.toPort = into->second;
    return {cable, into->first};
}

// rig-add <track> <name>
std::unique_ptr<Command> rigAddStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    return addRig(song, track, rigNameOf(step, 2));
}

// rig-copy <track> <rig> <name>
std::unique_ptr<Command> rigCopyStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    return copyRig(song, track, rig, rigNameOf(step, 3));
}

// rig-rename <track> <rig> <name>
std::unique_ptr<Command> rigRenameStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    return renameRig(song, track, rig, rigNameOf(step, 3));
}

// rig-trim <track> <rig> <dB>
std::unique_ptr<Command> rigTrimStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    return trimRig(song, track, rig, step.decimal(3));
}

// rig-remove <track> <rig>
std::unique_ptr<Command> rigRemoveStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    return removeRig(song, track, rigOf(step, 2));
}

// The slot of a macro or a snapshot, from 0, in word `i`.
std::uint8_t slotOf(const Step& step, std::size_t i, std::size_t most, std::string_view what) {
    const std::size_t slot = step.index(i);
    if (slot >= most) {
        throw StepSyntaxError(std::format("{}: a {} slot is from 0 to {}, not {}", step.verb(),
                                          what, most - 1, slot));
    }
    return static_cast<std::uint8_t>(slot);
}

// rig-change <track> <m> <rig|none> [at <n/d>] [snapshot <slot>] (ADR-0410,
// section 5): sets or removes the change of rig at a place.
std::unique_ptr<Command> rigChangeStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const std::size_t measure = step.index(2);
    const std::optional<RigId> rig =
        step.word(3) == "none" ? std::nullopt : std::optional<RigId>(rigOf(step, 3));
    Fraction offset;
    std::optional<std::uint8_t> snapshot;
    for (std::size_t i = 4; step.has(i); ++i) {
        if (step.word(i) == "at" && step.has(i + 1)) {
            offset = wholeNotes(step.word(++i));
        } else if (step.word(i) == "snapshot" && step.has(i + 1)) {
            snapshot = slotOf(step, ++i, kMaxSnapshots, "snapshot");
        } else {
            throw StepSyntaxError(
                std::format("rig-change: not at <n/d> or snapshot <slot>: {}", step.word(i)),
                wordsOf({"at", "snapshot"}));
        }
    }
    return changeRig(song, track, measure, offset, rig, snapshot);
}

// block-add <track> <rig> <kind> [before <block>|last]
std::unique_ptr<Command> blockAddStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const EffectKind kind = effectKindOf(step, 3);
    return addRigBlock(song, track, rig, kind, placeOf(step, 4));
}

// block-remove <track> <rig> <block>
std::unique_ptr<Command> blockRemoveStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    return removeRigBlock(song, track, rig, blockOf(step, 3));
}

// block-move <track> <rig> <block> before <block>|last
//     | onto input|<block>[:<port>] <block>[:<port>]
std::unique_ptr<Command> blockMoveStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    if (step.word(4) == "onto") {
        const auto [cable, into] = cableOf(step, 5);
        return moveRigBlockOntoCable(song, track, rig, block, into, cable);
    }
    return moveRigBlock(song, track, rig, block, placeOf(step, 4));
}

// block-set <track> <rig> <block> <parameter> <value|on|off>
std::unique_ptr<Command> blockSetStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const std::size_t parameter = parameterOf(step, 4, kind);
    const double value =
        parameterValueOf(step, 5, effectParameters(kind)[parameter], readingAt(song, 0));
    if (step.has(6)) {
        throw StepSyntaxError(std::format("block-set: one value, not {}", step.rest(5)));
    }
    return setRigBlockParameter(song, track, rig, block, parameter, value);
}

// block-values <track> <rig> <block> <parameter> <value> [<parameter> <value>...]:
// several values of a block as one step (ADR-0441).
std::unique_ptr<Command> blockValuesStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const std::span<const EffectParameter> known = effectParameters(kind);
    const ValueReading reading = readingAt(song, 0);
    std::vector<ParameterValue> values;
    for (std::size_t i = 4; step.has(i) || i == 4; i += 2) {
        const std::size_t parameter = parameterOf(step, i, kind);
        values.push_back({.parameter = parameter,
                          .value = parameterValueOf(step, i + 1, known[parameter], reading)});
    }
    return setRigBlockParameters(song, track, rig, block, values);
}

// block-macro <track> <rig> <block> <macro> <position>: a macro of the block's
// card moved, every parameter it moves set at once (ADR-0441).
std::unique_ptr<Command> blockMacroStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    const std::size_t macro = macroOf(step, 4, rigBlockAt(song, track, rig, block).effect);
    return setRigBlockMacro(song, track, rig, block, macro, macroPositionOf(step, 5));
}

// block-preset <track> <rig> <block> <preset>
std::unique_ptr<Command> blockPresetStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const std::string_view name = step.word(4);
    const std::optional<std::size_t> preset = findPreset(kind, name);
    if (!preset) {
        std::vector<std::string> names;
        for (const core::EffectPreset& known : effectPresets(kind)) {
            names.emplace_back(known.name);
        }
        throw StepSyntaxError(
            std::format("{}: not a preset of a {}: {}", step.verb(), nameOf(kind), name),
            std::move(names), std::string(kEffectsListed));
    }
    if (step.has(5)) {
        throw StepSyntaxError(std::format("block-preset: one preset, not {}", step.rest(4)));
    }
    return setRigBlockPreset(song, track, rig, block, *preset);
}

// block-reset <track> <rig> <block> [parameter...] [factory]
std::unique_ptr<Command> blockResetStep(const Song& song, const Step& step, StepState& state) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const ResetWords words = resetWordsOf(step, 4, kind);
    return resetRigBlock(song, track, rig, block, words.parameters,
                         ownDefaultFor(state, kind, words.factory));
}

// block-kind <track> <rig> <block> <kind>
std::unique_ptr<Command> blockKindStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    (void)rigBlockAt(song, track, rig, block);
    const EffectKind kind = effectKindOf(step, 4);
    if (step.has(5)) {
        throw StepSyntaxError(std::format("block-kind: one kind, not {}", step.rest(4)));
    }
    return changeRigBlockKind(song, track, rig, block, kind);
}

// block-bypass <track> <rig> <block> on|off
std::unique_ptr<Command> blockBypassStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    return bypassRigBlock(song, track, rig, block, onOrOff(step, 4));
}

// block-follow <track> <rig> <block> <parameter> notes|wah|whammy-bar|none (ADR-0427)
std::unique_ptr<Command> blockFollowStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const std::size_t parameter = parameterOf(step, 4, kind);
    const std::string_view word = step.word(5);
    std::optional<LaneSource> source;
    if (word != "none") {
        source = parseName<LaneSource>(word);
        if (!source) {
            std::vector<std::string> lanes = wordsOf({"none"});
            for (const std::string_view name : EnumNames<LaneSource>::kNames) {
                lanes.emplace_back(name);
            }
            throw StepSyntaxError(std::format("block-follow: a lane or none, not {}", word),
                                  std::move(lanes));
        }
    }
    if (step.has(6)) {
        throw StepSyntaxError(std::format("block-follow: one lane, not {}", step.rest(5)));
    }
    return followRigBlockLane(song, track, rig, block, parameter, source);
}

// ---- Macros, snapshots and block lanes (ADR-0410, section 2) ---------------------

// The place and the gradual flag words from `i` on, as effect-change has them.
struct PlaceWords {
    Fraction offset;
    bool gradual = false;
};
PlaceWords placeWords(const Step& step, std::size_t i, bool allowGradual) {
    PlaceWords words;
    for (; step.has(i); ++i) {
        if (step.word(i) == "gradual" && allowGradual) {
            words.gradual = true;
        } else if (step.word(i) == "at" && step.has(i + 1)) {
            words.offset = wholeNotes(step.word(++i));
        } else {
            throw StepSyntaxError(
                std::format("{}: not at <n/d> or gradual: {}", step.verb(), step.word(i)),
                wordsOf({"at", "gradual"}));
        }
    }
    return words;
}

// macro-set <track> <rig> <slot> <name> <value>
std::unique_ptr<Command> macroSetStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const std::uint8_t slot = slotOf(step, 3, kMaxMacros, "macro");
    if (!step.has(5)) {
        throw StepSyntaxError("macro-set: needs a name and a value from 0 to 1");
    }
    const std::string name(step.word(4));
    return setRigMacro(song, track, rig, slot, name, step.decimal(5));
}

// macro-clear <track> <rig> <slot>
std::unique_ptr<Command> macroClearStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    return clearRigMacro(song, track, rig, slotOf(step, 3, kMaxMacros, "macro"));
}

// macro-assign <track> <rig> <slot> <block> <parameter> <from> <to>
std::unique_ptr<Command> macroAssignStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 4);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const std::size_t parameter = parameterOf(step, 5, kind);
    const std::uint8_t slot = slotOf(step, 3, kMaxMacros, "macro");
    const double from = step.decimal(6);
    const double to = step.decimal(7);
    return assignRigMacro(song, track, rig, slot, block, parameter, from, to);
}

// macro-unassign <track> <rig> <slot> <block> <parameter>
std::unique_ptr<Command> macroUnassignStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 4);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const std::size_t parameter = parameterOf(step, 5, kind);
    return unassignRigMacro(song, track, rig, slotOf(step, 3, kMaxMacros, "macro"), block,
                            parameter);
}

// macro-change <track> <rig> <slot> <m> <value|none> [at <n/d>] [gradual]
std::unique_ptr<Command> macroChangeStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const std::uint8_t slot = slotOf(step, 3, kMaxMacros, "macro");
    const std::size_t measure = step.index(4);
    const bool none = step.word(5) == "none";
    const PlaceWords place = placeWords(step, 6, !none);
    return changeRigMacro(song, track, rig, slot, measure, place.offset,
                          none ? std::nullopt : std::optional<double>(step.decimal(5)),
                          place.gradual);
}

// block-change <track> <rig> <block> <parameter> <m> <value|none> [at <n/d>] [gradual]
std::unique_ptr<Command> blockChangeStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const std::size_t parameter = parameterOf(step, 4, kind);
    const std::size_t measure = step.index(5);
    const bool none = step.word(6) == "none";
    const double value = none ? 0.0
                              : parameterValueOf(step, 6, effectParameters(kind)[parameter],
                                                 readingAt(song, measure));
    const PlaceWords place = placeWords(step, 7, !none);
    return changeRigBlock(song, track, rig, block, parameter, measure, place.offset,
                          none ? std::nullopt : std::optional<double>(value), place.gradual);
}

// snapshot-store <track> <rig> <slot> <name>
std::unique_ptr<Command> snapshotStoreStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const std::uint8_t slot = slotOf(step, 3, kMaxSnapshots, "snapshot");
    if (!step.has(4)) {
        throw StepSyntaxError("snapshot-store: a snapshot needs a name");
    }
    return storeRigSnapshot(song, track, rig, slot, step.rest(4));
}

// snapshot-set <track> <rig> <slot> <block> <parameter> <value|none>
// snapshot-set <track> <rig> <slot> macro <macro> <value|none>
// snapshot-set <track> <rig> <slot> switch <block> bypass|play|none
std::unique_ptr<Command> snapshotSetStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const std::uint8_t slot = slotOf(step, 3, kMaxSnapshots, "snapshot");
    const std::string_view what = step.word(4);
    if (what == "macro") {
        const std::uint8_t macro = slotOf(step, 5, kMaxMacros, "macro");
        const bool none = step.word(6) == "none";
        if (step.has(7)) {
            throw StepSyntaxError(std::format("snapshot-set: one value, not {}", step.rest(6)));
        }
        return setRigSnapshotMacro(song, track, rig, slot, macro,
                                   none ? std::nullopt : std::optional<double>(step.decimal(6)));
    }
    if (what == "switch") {
        const RigBlockId block = blockOf(step, 5);
        const std::string_view word = step.word(6);
        if (word != "bypass" && word != "play" && word != "none") {
            throw StepSyntaxError(std::format("snapshot-set: bypass, play or none, not {}", word),
                                  wordsOf({"bypass", "play", "none"}));
        }
        if (step.has(7)) {
            throw StepSyntaxError(std::format("snapshot-set: one word, not {}", step.rest(6)));
        }
        return setRigSnapshotSwitch(song, track, rig, slot, block,
                                    word == "none" ? std::nullopt
                                                   : std::optional<bool>(word == "bypass"));
    }
    const RigBlockId block = blockOf(step, 4);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const std::size_t parameter = parameterOf(step, 5, kind);
    const bool none = step.word(6) == "none";
    const double value =
        none ? 0.0
             : parameterValueOf(step, 6, effectParameters(kind)[parameter], readingAt(song, 0));
    if (step.has(7)) {
        throw StepSyntaxError(std::format("snapshot-set: one value, not {}", step.rest(6)));
    }
    return setRigSnapshotValue(song, track, rig, slot, block, parameter,
                               none ? std::nullopt : std::optional<double>(value));
}

// snapshot-values <track> <rig> <slot> <block> <parameter> <value> [<parameter> <value>]...:
// several values of a block in a snapshot as one step (ADR-0441).
std::unique_ptr<Command> snapshotValuesStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const std::uint8_t slot = slotOf(step, 3, kMaxSnapshots, "snapshot");
    const RigBlockId block = blockOf(step, 4);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const std::span<const EffectParameter> known = effectParameters(kind);
    std::vector<ParameterValue> values;
    for (std::size_t i = 5; step.has(i); i += 2) {
        if (!step.has(i + 1)) {
            throw StepSyntaxError(
                std::format("snapshot-values: {} needs a value after it", step.word(i)));
        }
        const std::size_t parameter = parameterOf(step, i, kind);
        values.push_back(
            {.parameter = parameter,
             .value = parameterValueOf(step, i + 1, known[parameter], readingAt(song, 0))});
    }
    if (values.empty()) {
        throw StepSyntaxError("snapshot-values: needs a parameter and a value");
    }
    return setRigSnapshotValues(song, track, rig, slot, block, values);
}

// snapshot-reset <track> <rig> <slot>: the snapshot keeps its name and holds nothing of its own.
std::unique_ptr<Command> snapshotResetStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    return resetRigSnapshot(song, track, rig, slotOf(step, 3, kMaxSnapshots, "snapshot"));
}

// snapshot-give <track> <rig> <slot> <block> <parameter>: the snapshot's value of
// the parameter becomes the rig's own, for every snapshot that holds none
// (ADR-0441).
std::unique_ptr<Command> snapshotGiveStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const std::uint8_t slot = slotOf(step, 3, kMaxSnapshots, "snapshot");
    const RigBlockId block = blockOf(step, 4);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const std::size_t parameter = parameterOf(step, 5, kind);
    if (step.has(6)) {
        throw StepSyntaxError(std::format("snapshot-give: one parameter, not {}", step.rest(5)));
    }
    return giveRigSnapshotValueToRig(song, track, rig, slot, block, parameter);
}

// snapshot-clear <track> <rig> <slot>
std::unique_ptr<Command> snapshotClearStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    return clearRigSnapshot(song, track, rig, slotOf(step, 3, kMaxSnapshots, "snapshot"));
}

// The bytes of the file at `path`, which a block plays: at most an asset's
// size.
std::vector<std::uint8_t> assetBytesOf(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error) {
        throw std::runtime_error(
            std::format("cannot read {}: {}", ghostnote::files::utf8(path), error.message()));
    }
    if (size > kMaxAssetBytes) {
        throw std::runtime_error(std::format("{} is larger than a block's file may be ({} MiB)",
                                             ghostnote::files::utf8(path), kMaxAssetBytes >> 20U));
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    std::ifstream in(path, std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
        throw std::runtime_error(std::format("cannot read {}", ghostnote::files::utf8(path)));
    }
    return bytes;
}

// The file at `path` as an asset of `kind`, named after it.
std::shared_ptr<const Asset> assetAt(const std::filesystem::path& path, AssetKind kind) {
    std::string extension = ghostnote::files::utf8(path.extension());
    if (!extension.empty()) {
        extension.erase(0, 1);
    }
    std::ranges::transform(extension, extension.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return Asset::make(assetBytesOf(path), {.kind = kind,
                                            .extension = std::move(extension),
                                            .name = ghostnote::files::utf8(path.stem()),
                                            .author = {},
                                            .licence = {}});
}

// file-find <path> (ADR-0447): the file at `path` goes into every block of the
// song that misses it, known by its hash. Another file is refused, with what
// the song misses: block-file gives it to a block on purpose.
std::unique_ptr<Command> fileFindStep(const Song& song, const Step& step) {
    const std::filesystem::path path = step.file();
    const std::vector<core::MissingFile> missing = core::missingFiles(song);
    if (missing.empty()) {
        return nullptr;
    }
    const std::shared_ptr<const Asset> found = assetAt(path, missing.front().file->kind());
    if (auto command = core::findRigFile(song, *found)) {
        return command;
    }
    std::vector<std::string> wanted;
    for (const core::MissingFile& each : missing) {
        std::string one = std::format("{} ({})", each.file->about().name,
                                      core::hexOf(each.file->hash()).substr(0, 12));
        if (std::ranges::find(wanted, one) == wanted.end()) {
            wanted.push_back(std::move(one));
        }
    }
    throw StepSyntaxError(std::format("file-find: {} ({}) is not a file the song misses",
                                      ghostnote::files::utf8(path.filename()),
                                      core::hexOf(found->hash()).substr(0, 12)),
                          std::move(wanted),
                          "block-file <track> <rig> <block> 1|2 <path> gives a block another file");
}

// file-about <track> <rig> <block> 1|2 name|author|licence <text> (ADR-0441): what
// the file in that place is called, who made it or its licence, as the player
// says; empty text clears it. One undo step; the same file in another block keeps
// what it says.
std::unique_ptr<Command> fileAboutStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    const auto place = step.number<std::size_t>(4);
    const std::vector<core::AssetRef>& files = rigBlockAt(song, track, rig, block).files;
    if (place < 1 || place > files.size()) {
        throw StepSyntaxError(
            std::format("file-about: the block has {} files, not {}", files.size(), place));
    }
    core::AssetAbout about = files[place - 1]->about();
    std::string text = step.has(6) ? step.rawRest(6) : std::string();
    if (step.word(5) == "name") {
        about.name = std::move(text);
    } else if (step.word(5) == "author") {
        about.author = std::move(text);
    } else if (step.word(5) == "licence") {
        about.licence = std::move(text);
    } else {
        throw StepSyntaxError("file-about: say name, author or licence",
                              {"name", "author", "licence"},
                              "file-about <track> <rig> <block> 1|2 name|author|licence <text>");
    }
    return core::describeRigBlockFile(song, track, rig, block, place - 1, std::move(about));
}

// block-file <track> <rig> <block> 1|2 <path>|none (ADR-0414): the file a
// block plays in that place, named after the file; none takes it away.
std::unique_ptr<Command> blockFileStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    const EffectKind kind = rigBlockAt(song, track, rig, block).effect.kind;
    const BlockFiles plays = blockFiles(kind);
    if (plays.most == 0) {
        throw StepSyntaxError(std::format("block-file: {} blocks play no file", nameOf(kind)));
    }
    const auto place = step.number<std::size_t>(4);
    if (place < 1 || place > plays.most) {
        throw StepSyntaxError(std::format("block-file: {} blocks play files 1 to {}, not {}",
                                          nameOf(kind), plays.most, place));
    }
    if (!step.namesFile() && step.word(5) == "none") {
        return setRigBlockFile(song, track, rig, block, place - 1, nullptr);
    }
    if (!step.namesFile()) {
        // A cabinet or a capture that comes with the program, named and not
        // carried (ADR-0436, ADR-0521).
        const std::string_view name = step.word(5).substr(std::string_view("builtin:").size());
        const bool capture = plays.kind == AssetKind::Capture;
        std::shared_ptr<const Asset> file = core::builtinFile(name);
        if (!file || file->kind() != plays.kind) {
            std::vector<std::string> names;
            const auto list = [&names](const auto& files) {
                for (const auto& each : files) {
                    names.emplace_back(each.name);
                }
            };
            capture ? list(core::builtinCaptures()) : list(core::builtinCabinets());
            throw StepSyntaxError(std::format("block-file: not a built-in {}: {}",
                                              capture ? "capture" : "cabinet", name),
                                  std::move(names),
                                  "block-file <track> <rig> <block> 1|2 builtin:<name>");
        }
        if (file->missing()) {
            throw std::runtime_error(std::format(
                "block-file: the file of the built-in capture {} is not beside the program", name));
        }
        return setRigBlockFile(song, track, rig, block, place - 1, std::move(file));
    }
    return setRigBlockFile(song, track, rig, block, place - 1, assetAt(step.file(), plays.kind));
}

// The rig that words `first` on name: one that comes with the program
// (builtin:<name>, ADR-0437) or a rig file's (ADR-0414), the files that could
// not be read missing from it (ADR-0447). `form` is the step as written, for
// the messages.
core::Rig rigNamedBy(const Step& step, std::size_t first, std::string_view form) {
    if (step.word(first).starts_with("builtin:") && !step.namesFile()) {
        // A rig that comes with the program (ADR-0437): copied into the track.
        const std::string_view name = step.word(first).substr(std::string_view("builtin:").size());
        const std::optional<std::size_t> found = core::findBuiltinRig(name);
        if (!found) {
            std::vector<std::string> names;
            for (const core::BuiltinRig& each : core::builtinRigs()) {
                names.emplace_back(each.name);
            }
            throw StepSyntaxError(std::format("{}: not a built-in rig: {}", step.verb(), name),
                                  std::move(names), std::string(form));
        }
        return core::builtinRigs()[*found].rig;
    }
    const std::filesystem::path path = step.file();
    auto read = ghostnote::io::openRigFile(path);
    if (!read) {
        throw std::runtime_error(
            std::format("{}: {}", ghostnote::files::utf8(path), read.error().message));
    }
    for (const ghostnote::io::Loss& warning : read->warnings) {
        step.warn(toString(warning));
    }
    return std::move(read->rig);
}

// rig-load <track> <path> (ADR-0414): a rig file's rig, last of the track's.
std::unique_ptr<Command> rigLoadStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    return loadRig(song, track, rigNamedBy(step, 2, "rig-load <track> <path>|builtin:<name>"));
}

// rig-replace <track> <rig> <path>|builtin:<name> (ADR-0441): the rig becomes
// that one, in place, keeping its identifier, so that the changes naming it stay.
std::unique_ptr<Command> rigReplaceStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    return replaceRig(song, track, rig,
                      rigNamedBy(step, 3, "rig-replace <track> <rig> <path>|builtin:<name>"));
}

// rig-order <track> <rig>... (ADR-0441): the track's rigs in this order, each
// named once; the first is the sound from the start.
std::unique_ptr<Command> rigOrderStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    std::vector<RigId> order;
    for (std::size_t i = 2; step.has(i); ++i) {
        order.push_back(rigOf(step, i));
    }
    if (order.empty()) {
        throw StepSyntaxError("rig-order: name the track's rigs in their new order", {},
                              "rig-order <track> <rig>...");
    }
    return reorderRigs(song, track, order);
}

// cable-add <track> <rig> input|<block>[:<port>] <block>[:<port>]
std::unique_ptr<Command> cableAddStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const auto [cable, into] = cableOf(step, 3);
    return addRigCable(song, track, rig, into, cable);
}

// cable-remove <track> <rig> input|<block>[:<port>] <block>[:<port>]
std::unique_ptr<Command> cableRemoveStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const auto [cable, into] = cableOf(step, 3);
    return removeRigCable(song, track, rig, into, cable);
}

// cable-connect <track> <rig> input|<block>[:<port>] <block>[:<port>]
std::unique_ptr<Command> cableConnectStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const auto [cable, into] = cableOf(step, 3);
    return connectRigBlocks(song, track, rig, into, cable);
}

// cable-move <track> <rig> input|<block>[:<port>] <block>[:<port>]
//     from input|<block>[:<port>] | to <block>[:<port>]
std::unique_ptr<Command> cableMoveStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const auto [cable, into] = cableOf(step, 3);
    const std::string_view end = step.word(5);
    if (end == "from" && step.has(6) && !step.has(7)) {
        RigCable source = RigCable::ofInput();
        if (step.word(6) != "input") {
            const auto from = blockPort(step.word(6));
            if (!from) {
                throw StepSyntaxError(std::format("{}: input or a block (and :port), not {}",
                                                  step.verb(), step.word(6)),
                                      wordsOf({"input"}), std::string(kRigsListed));
            }
            source = RigCable::ofBlock(from->first);
            source.fromPort = from->second;
        }
        return moveRigCableSource(song, track, rig, into, cable, source);
    }
    if (end == "to" && step.has(6) && !step.has(7)) {
        const auto to = blockPort(step.word(6));
        if (!to) {
            throw StepSyntaxError(
                std::format("{}: a block (and :port), not {}", step.verb(), step.word(6)), {},
                std::string(kRigsListed));
        }
        return moveRigCableTarget(song, track, rig, into, cable, to->first, to->second);
    }
    throw StepSyntaxError(
        std::format("{}: not from <source> or to <block>: {}", step.verb(), step.rest(5)),
        wordsOf({"from", "to"}));
}

// block-insert <track> <rig> <kind> input|<block>[:<port>] <block>[:<port>]
//     | output
std::unique_ptr<Command> blockInsertStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const EffectKind kind = effectKindOf(step, 3);
    if (step.word(4) == "output" && !step.has(5)) {
        return appendRigBlock(song, track, rig, kind);
    }
    const auto [cable, into] = cableOf(step, 4);
    return insertRigBlockOnCable(song, track, rig, kind, into, cable);
}

// path-add <track> <rig> <first block> <last block>
std::unique_ptr<Command> pathAddStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    return addRigPath(song, track, rig, blockOf(step, 3), blockOf(step, 4));
}

// block-place <track> <rig> <block> <x> <y>|none
std::unique_ptr<Command> blockPlaceStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const RigId rig = rigOf(step, 2);
    const RigBlockId block = blockOf(step, 3);
    if (step.word(4) == "none" && !step.has(5)) {
        return placeRigBlock(song, track, rig, block, std::nullopt);
    }
    const BoardCell cell{.x = step.number<std::int32_t>(4), .y = step.number<std::int32_t>(5)};
    if (step.has(6)) {
        throw StepSyntaxError(std::format("block-place: <x> <y> or none, not {}", step.rest(4)));
    }
    return placeRigBlock(song, track, rig, block, cell);
}

// rig-layout <track> <rig>
std::unique_ptr<Command> rigLayoutStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    return layOutRig(song, track, rigOf(step, 2));
}

// The command of a tempo edit (tempo_edit.hpp), none when nothing changes, or
// the reason it is refused. `bpm` is the one the step gave.
std::unique_ptr<Command> tempoCommand(const Song& song, TempoEditResult result,
                                      std::string_view verb, const TempoPointKey& at,
                                      double bpm = 0) {
    switch (result.status) {
    case TempoEditStatus::InvalidMeasure:
        throw std::out_of_range(std::format("{}: no measure {}", verb, at.measure));
    case TempoEditStatus::InvalidOffset:
        throw StepSyntaxError(
            std::format("{}: at {} is past the measure's {}", verb, at.offset.toString(),
                        song.measureHeader(at.measure).timeSignature.measureLength().toString()));
    case TempoEditStatus::InvalidBpm:
        throw StepSyntaxError(std::format("{}: {} to {} beats per minute, not {}", verb,
                                          Tempo::kMinBpm, Tempo::kMaxBpm, bpm));
    case TempoEditStatus::InvalidBeatUnit:
        throw StepSyntaxError(std::format(
            "{}: a beat is a whole to a sixty-fourth note, with one dot at most", verb));
    default:
        // Nothing to change; a step replaces the point there and moves none.
        return std::move(result.command);
    }
}

// tempo <bpm> [beat <d>]: what the first measure plays, as tempo-from 0
// (ADR-0042), counted in the beat it counts in or the one named (ADR-0231)
std::unique_ptr<Command> tempoStep(const Song& song, const Step& step) {
    const double bpm = step.decimal(1);
    std::optional<Duration> unit;
    if (step.has(2)) {
        if (step.word(2) != "beat" || !step.has(3)) {
            throw StepSyntaxError(std::format("tempo: not beat <d>: {}", step.rest(2)),
                                  wordsOf({"beat"}));
        }
        unit = step.duration(3);
    }
    return tempoCommand(song, planAddTempoPoint(song, {.bpm = bpm, .beatUnit = unit}, true),
                        "tempo", {}, bpm);
}

// tempo-from <m> <bpm|none> [at <n/d>] [beat <d>] [gradual]: a change at the
// start of the measure, or `at` whole notes into it (ADR-0082). One that names
// no beat keeps the change's, a new one counts in the beat in force there
// (ADR-0231), and a gradual change stays one.
std::unique_ptr<Command> tempoFromStep(const Song& song, const Step& step) {
    TempoPointSpec spec{.at = {.measure = step.index(1)}};
    double bpm = 0;
    const bool removing = step.word(2) == "none";
    if (!removing) {
        bpm = step.decimal(2);
        spec.bpm = bpm;
    }
    for (std::size_t i = 3; step.has(i); ++i) {
        if (step.word(i) == "gradual" && !removing) {
            spec.gradual = true;
        } else if (step.word(i) == "at" && step.has(i + 1)) {
            spec.at.offset = wholeNotes(step.word(++i));
        } else if (step.word(i) == "beat" && step.has(i + 1) && !removing) {
            spec.beatUnit = step.duration(++i);
        } else {
            throw StepSyntaxError(
                std::format("tempo-from: not at <n/d>, beat <d> or gradual: {}", step.word(i)),
                wordsOf({"at", "beat", "gradual"}));
        }
    }
    return tempoCommand(
        song, removing ? planRemoveTempoPoint(song, spec.at) : planAddTempoPoint(song, spec, true),
        "tempo-from", spec.at, bpm);
}

// tempo-gradual <m> <on|off> (ADR-0082)
std::unique_ptr<Command> tempoGradualStep(const Song& song, const Step& step) {
    const TempoPointKey at{.measure = step.index(1)};
    const std::string_view value = step.word(2);
    if (value != "on" && value != "off") {
        throw StepSyntaxError(std::format("tempo-gradual: on or off, not {}", value),
                              wordsOf({"on", "off"}));
    }
    return tempoCommand(song, planAddTempoPoint(song, {.at = at, .gradual = value == "on"}, true),
                        "tempo-gradual", at);
}

// feel <m> <none|eighth|sixteenth|dotted-...|scottish-...>: from the measure
// until the next change of the feel (ADR-0104).
std::unique_ptr<Command> feelStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    const std::optional<TripletFeel> feel = parseName<TripletFeel>(step.word(2));
    if (!feel) {
        throw StepSyntaxError(std::format("not a triplet feel: {}", step.word(2)),
                              namesOf<TripletFeel>());
    }
    return changeTripletFeel(song, measure, *feel);
}

// The marks of a measure header (ADR-0123): sign, jump, repeat, ending and
// barline each give the measure exactly what they name of their group of
// marks, keeping the rest of the group; core checks the group and names the
// change. A missing measure is named first.

// sign <m> <segno|coda|fine|to-coda|...>... | none
std::unique_ptr<Command> signStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    NavigationMarks marks = navigationOf(song.measureHeader(measure));
    marks.signs = {};
    if (!step.has(2)) {
        throw StepSyntaxError("sign: expected signs or none");
    }
    if (step.word(2) != "none" || step.has(3)) {
        for (std::size_t i = 2; step.has(i); ++i) {
            const std::optional<NavigationSign> sign = parseName<NavigationSign>(step.word(i));
            if (!sign) {
                throw StepSyntaxError(std::format("not a sign: {}", step.word(i)),
                                      namesOf<NavigationSign>());
            }
            marks.set(*sign, true);
        }
    }
    return changeNavigation(song, measure, marks);
}

// jump <m> <da-capo|dal-segno|dal-segno-segno|none> [al-...]
std::unique_ptr<Command> jumpStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    NavigationMarks marks = navigationOf(song.measureHeader(measure));
    const std::optional<JumpTo> to = parseName<JumpTo>(step.word(2));
    if (!to) {
        throw StepSyntaxError(std::format("not a jump: {}", step.word(2)), namesOf<JumpTo>());
    }
    // The step names the whole jump: without al-... it plays to the end.
    marks.jump = *to;
    marks.jumpThen = JumpThen::End;
    if (step.has(3)) {
        const std::optional<JumpThen> then = parseName<JumpThen>(step.word(3));
        if (!then || marks.jump == JumpTo::None || step.has(4)) {
            throw StepSyntaxError(std::format("jump: not al-fine, al-coda or "
                                              "al-double-coda: {}",
                                              step.word(3)),
                                  namesOf<JumpThen>(JumpThen::End));
        }
        marks.jumpThen = *then;
    }
    return changeNavigation(song, measure, marks);
}

// repeat <m> [start] [end <times>] | none
std::unique_ptr<Command> repeatStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    RepeatMarks marks = repeatsOf(song.measureHeader(measure));
    marks.start = false;
    marks.times = 0;
    if (!step.has(2)) {
        throw StepSyntaxError("repeat: expected start, end <times> or none");
    }
    if (step.word(2) != "none" || step.has(3)) {
        for (std::size_t i = 2; step.has(i); ++i) {
            if (step.word(i) == "start") {
                marks.start = true;
            } else if (step.word(i) == "end") {
                const int times = countOf(step.index(++i));
                checked(step.verb(), [times] { checkRepeatTimes(times); });
                marks.times = times;
            } else {
                throw StepSyntaxError(std::format("not a repeat: {}", step.word(i)),
                                      wordsOf({"start", "end", "none"}));
            }
        }
    }
    return changeRepeats(song, measure, marks);
}

// ending <m> <time>... | none
std::unique_ptr<Command> endingStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    RepeatMarks marks = repeatsOf(song.measureHeader(measure));
    marks.endings = 0;
    if (step.word(2) != "none" || step.has(3)) {
        for (std::size_t i = 2; step.has(i); ++i) {
            const int time = countOf(step.index(i));
            const std::uint8_t bit = checked(step.verb(), [time] { return endingBit(time); });
            marks.endings = static_cast<std::uint8_t>(marks.endings | bit);
        }
    }
    return changeRepeats(song, measure, marks);
}

// barline <m> double|single
std::unique_ptr<Command> barlineStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    (void)song.measureHeader(measure);
    const std::string_view kind = step.word(2);
    if (kind != "double" && kind != "single") {
        throw StepSyntaxError(std::format("barline: expected double or single, not {}", kind),
                              wordsOf({"double", "single"}));
    }
    return changeBarline(song, measure, kind == "double");
}

// section <m> [name]: no name takes it off
std::unique_ptr<Command> sectionStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    if (measure >= song.measureCount()) {
        throw std::out_of_range(std::format("section: no measure {}", measure));
    }
    return changeSection(song, measure, step.has(2) ? step.rest(2) : "");
}

// loop <first> <last> <name>: a named loop (ADR-0197)
std::unique_ptr<Command> loopStep(const Song& song, const Step& step) {
    const std::size_t first = step.index(1);
    const std::size_t last = step.index(2);
    if (first > last || last >= song.measureCount()) {
        throw std::out_of_range(std::format("loop: no measures {} to {}", first, last));
    }
    return saveLoop(song, {.name = step.rest(3), .first = first, .last = last});
}

// unloop <name>
std::unique_ptr<Command> unloopStep(const Song& song, const Step& step) {
    const std::string name = step.rest(1);
    auto remove = removeLoop(song, name);
    if (!remove) {
        throw std::out_of_range(std::format("unloop: no loop named {}", name));
    }
    return remove;
}

// break <m> <system|page|keep|auto> [track <t>] (ADR-0152)
std::unique_ptr<Command> breakStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    const std::string_view name = step.word(2);
    const std::optional<Break> kind = parseName<Break>(name);
    if (!kind) {
        throw StepSyntaxError(std::format("break: {}, not {}", choiceOf<Break>(), name),
                              namesOf<Break>());
    }
    const LayoutScope scope = scopeAt(step, 3);
    if (measure >= song.measureCount()) {
        throw std::out_of_range(std::format("break: no measure {}", measure));
    }
    const std::pair<std::size_t, Break> one{measure, *kind};
    return changeBreaks(song, scope, std::span(&one, 1));
}

// The measures and the measure layouts lock-breaks and unlock-breaks name,
// [<first> <last>] [track <n>] (ADR-0152): measures first to last, every
// measure without them, of the song's measure layouts or the track's.
struct BreakRange {
    std::size_t first = 0;
    std::size_t last = 0;
    LayoutScope scope{};
};

BreakRange breakRangeOf(const Song& song, const Step& step) {
    std::size_t first = 0;
    std::size_t last = song.measureCount() == 0 ? 0 : song.measureCount() - 1;
    std::size_t at = 1;
    if (step.has(1) && step.word(1) != "track") {
        first = step.index(1);
        last = step.index(2);
        at = 3;
    }
    const LayoutScope scope = scopeAt(step, at);
    if (first > last || last >= song.measureCount()) {
        throw std::out_of_range(std::format("{}: no measures {} to {}", step.verb(), first, last));
    }
    return {.first = first, .last = last, .scope = scope};
}

// unlock-breaks [<first> <last>] [track <t>]: the system breaks and keeps of
// the range back to auto, page breaks staying.
std::unique_ptr<Command> unlockBreaksStep(const Song& song, const Step& step) {
    const BreakRange range = breakRangeOf(song, step);
    return unlockBreaks(song, range.scope, range.first, range.last + 1);
}

// measure-spacing <m> <percent|none> [track <t>]
std::unique_ptr<Command> measureSpacingStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(1);
    const unsigned percent =
        step.word(2) == "none" ? MeasureLayout::kDefaultSpacing : step.number<unsigned>(2);
    if (percent < MeasureLayout::kMinSpacing || percent > MeasureLayout::kMaxSpacing) {
        throw std::invalid_argument(std::format("measure-spacing: {} to {} percent, not {}",
                                                MeasureLayout::kMinSpacing,
                                                MeasureLayout::kMaxSpacing, percent));
    }
    const LayoutScope scope = scopeAt(step, 3);
    if (measure >= song.measureCount()) {
        throw std::out_of_range(std::format("measure-spacing: no measure {}", measure));
    }
    const std::pair<std::size_t, std::uint8_t> one{measure, static_cast<std::uint8_t>(percent)};
    return changeMeasureSpacing(song, scope, std::span(&one, 1));
}

// The song's layout settings with the one a layout-settings step names set
// (ADR-0153); the song checks the values.
LayoutSettings layoutSettingsOf(const Song& song, const Step& step) {
    LayoutSettings settings = song.layoutSettings();
    const std::string_view key = step.word(1);
    if (key == "paper") { // a4, letter or <width>x<height> in mm
        const std::string_view value = step.word(2);
        notation::Paper paper;
        if (value == "a4") {
            paper = notation::kA4;
        } else if (value == "letter") {
            paper = notation::kLetter;
        } else {
            const std::size_t by = value.find('x');
            // strtod, as Step::decimal: from_chars for floating point is not on
            // every toolchain yet.
            const auto number = [&](std::string_view part) {
                const std::string text(part);
                char* end = nullptr;
                const double parsed = std::strtod(text.c_str(), &end);
                if (text.empty() || end != text.c_str() + text.size() || !std::isfinite(parsed)) {
                    throw StepSyntaxError(
                        std::format(
                            "layout-settings: paper is a4, letter or <width>x<height>, not {}",
                            value),
                        wordsOf({"a4", "letter"}), "or <width>x<height> in millimetres");
                }
                return parsed;
            };
            if (by == std::string_view::npos) {
                (void)number({}); // throws
            }
            paper = notation::Paper{.width = number(value.substr(0, by)),
                                    .height = number(value.substr(by + 1))};
        }
        settings.paperWidth = paper.width;
        settings.paperHeight = paper.height;
        return settings;
    }
    double* number = nullptr;
    if (key == "staff-space") {
        number = &settings.staffSpace;
    } else if (key == "margin") {
        number = &settings.margin;
    } else if (key == "staff-distance") {
        number = &settings.staffDistance;
    } else if (key == "staff-gap") {
        number = &settings.staffInkGap;
    } else if (key == "system-distance") {
        number = &settings.systemDistance;
    } else if (key == "system-gap") {
        number = &settings.systemInkGap;
    } else if (key == "last-system-fill") {
        number = &settings.lastSystemFill;
    } else if (key == "density") {
        if (step.word(2) == "default") {
            settings.density.reset();
            return settings;
        }
        const int density = step.number<int>(2);
        if (density < LayoutSettings::kMinDensity || density > LayoutSettings::kMaxDensity) {
            throw std::invalid_argument(
                std::format("layout settings: the density must be from {} to {}, not {}",
                            LayoutSettings::kMinDensity, LayoutSettings::kMaxDensity, density));
        }
        settings.density = static_cast<std::uint8_t>(density);
        return settings;
    } else {
        throw StepSyntaxError(
            std::format(
                "layout-settings: paper, staff-space, margin, density, staff-distance, staff-gap, "
                "system-distance, system-gap or last-system-fill, not {}",
                key),
            wordsOf({"paper", "staff-space", "margin", "density", "staff-distance", "staff-gap",
                     "system-distance", "system-gap", "last-system-fill"}));
    }
    *number = step.decimal(2);
    return settings;
}

// layout-settings <key> <value> (ADR-0153)
std::unique_ptr<Command> layoutSettingsStep(const Song& song, const Step& step) {
    return changeLayoutSettings(song, layoutSettingsOf(song, step));
}

std::unique_ptr<Command> titleStep(const Song& song, const Step& step) {
    return changeCredit(song, Credit::Title, step.rest(1));
}

// credit <line> [text]: no text clears the line
std::unique_ptr<Command> creditStep(const Song& song, const Step& step) {
    const std::string_view line = step.word(1);
    const std::optional<Credit> credit = parseName<Credit>(line);
    if (!credit) {
        throw StepSyntaxError(std::format("credit: {}, not {}", choiceOf<Credit>(), line),
                              namesOf<Credit>());
    }
    return changeCredit(song, *credit, step.has(2) ? step.rest(2) : "");
}

// tuning <track> [<preset>|<notes>|none] [capo <n>] [staff <s>] [from <m>] [frets]
std::unique_ptr<Command> tuningStep(const Song& song, const Step& step) {
    Retuning what{.track = step.index(1)};
    std::string notes;
    std::optional<int> capo;
    std::optional<std::size_t> from;
    for (std::size_t i = 2; step.has(i); ++i) {
        const std::string_view word = step.word(i);
        if (word == "capo") {
            capo = step.number<int>(++i);
        } else if (word == "staff") {
            what.staff = step.index(++i);
        } else if (word == "from") {
            from = step.index(++i);
        } else if (word == "frets") {
            what.keep = Retune::Frets;
        } else {
            notes += notes.empty() ? "" : " ";
            notes += word;
        }
    }
    if (from) { // a change from a measure on (ADR-0201)
        if (capo) {
            throw StepSyntaxError("a tuning change keeps the capo");
        }
        if (notes.empty()) {
            throw StepSyntaxError("a tuning change needs a tuning, or none");
        }
        TuningChange change{
            .track = what.track, .staff = what.staff, .measure = *from, .keep = what.keep};
        if (notes != "none") {
            const auto tuning = readTuning(notes);
            if (!tuning) {
                throw StepSyntaxError(tuning.error());
            }
            change.tuning = *tuning;
        }
        return makeTuningChange(song, change);
    }
    const Staff& staff = song.track(what.track).staff(what.staff);
    if (!notes.empty()) {
        const auto tuning = readTuning(notes);
        if (!tuning) {
            throw StepSyntaxError(tuning.error());
        }
        what.tuning = *tuning;
    } else if (staff.tuning()) {
        what.tuning = *staff.tuning(); // only the capo changes
    } else {
        throw std::invalid_argument("the staff has no strings");
    }
    what.capo = capo.value_or(staff.capo());
    return makeRetune(song, what);
}

// note <track> <measure> <string> <fret> <duration>
std::unique_ptr<Command> noteStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    // Under the tuning in force in the measure (ADR-0201).
    const Note note = song.track(track).staff(0).frettedNoteAt(step.index(2), step.number<int>(3),
                                                               step.number<int>(4));
    const Duration duration = step.duration(5);
    return editMeasure(song, track, step.index(2), [&](Measure& measure) {
        measure.voices[0].beats.push_back(Beat{.duration = duration, .notes = {note}});
    });
}

// write <track>[.<staff>] <m> [<measure>]: the measure's content as read
// prints it (ADR-0231), in place of what it holds.
std::unique_ptr<Command> writeStep(const Song& song, const Step& step) {
    const std::string_view name = step.word(1);
    const std::size_t dot = name.find('.');
    const auto number = [&step, name](std::string_view text) {
        std::size_t value = 0;
        const auto* end = text.data() + text.size();
        const auto [at, error] = std::from_chars(text.data(), end, value);
        if (text.empty() || error != std::errc{} || at != end) {
            throw StepSyntaxError(std::format(
                "{}: not a track or a track's staff such as 0 or 0.1: {}", step.verb(), name));
        }
        return value;
    };
    const std::size_t track = number(name.substr(0, dot));
    const std::size_t staff = dot == std::string_view::npos ? 0 : number(name.substr(dot + 1));
    const std::size_t measure = step.index(2);
    if (staff >= song.track(track).staffCount()) {
        throw StepSyntaxError(std::format("write: track {} has no staff {}", track, staff));
    }
    const std::string text = step.has(3) ? step.rawRest(3) : std::string();
    Measure content = parseMeasureText(
        song, StaffMeasure{.track = track, .staff = staff, .measure = measure}, text);
    if (content.clef) {
        content.clef = core::writtenClef(song.track(track).staff(staff).clef(), *content.clef);
    }
    return replaceWrittenMeasure(song, track, staff, measure, std::move(content));
}

// rest <track> <measure> <duration>
std::unique_ptr<Command> restStep(const Song& song, const Step& step) {
    const Duration duration = step.duration(3);
    return editMeasure(song, step.index(1), step.index(2), [&](Measure& measure) {
        measure.voices[0].beats.push_back(Beat{.duration = duration, .notes = {}});
    });
}

// fill <track> <measure>
std::unique_ptr<Command> fillStep(const Song& song, const Step& step) {
    const std::size_t measure = step.index(2);
    const TimeSignature time = song.measureHeader(measure).timeSignature;
    return editMeasure(song, step.index(1), measure, [&](Measure& content) {
        if (!fillWithRests(content.voices[0], time)) {
            throw std::runtime_error("the voice cannot be completed with rests");
        }
    });
}

// transpose <semitones> [measures <m> <n>] [tracks <t>...]
std::unique_ptr<Command> transposeStep(const Song& song, const Step& step) {
    Transposition what{.semitones = step.number<int>(1)};
    for (std::size_t i = 2; step.has(i);) {
        if (step.word(i) == "measures") {
            what.first = step.index(i + 1);
            what.count = step.index(i + 2);
            i += 3;
        } else if (step.word(i) == "tracks") {
            for (++i; step.has(i) && step.word(i) != "measures"; ++i) {
                what.tracks.push_back(step.index(i));
            }
            if (what.tracks.empty()) {
                throw StepSyntaxError("transpose: tracks needs at least one track");
            }
        } else {
            throw StepSyntaxError(
                std::format("transpose: expected measures or tracks: {}", step.word(i)),
                wordsOf({"measures", "tracks"}));
        }
    }
    return makeTranspose(song, what);
}

struct RollOptions {
    std::size_t voice = 0;
    std::size_t staff = 0;
    std::optional<int> string{};
};

int midiOrPitch(const Step& step, std::size_t i) {
    const std::string_view text = step.word(i);
    if (!text.empty() && ((text.front() >= '0' && text.front() <= '9') || text.front() == '-' ||
                          text.front() == '+')) {
        return step.number<int>(i);
    }
    const std::optional<Pitch> pitch = Pitch::parse(text);
    if (!pitch) {
        throw StepSyntaxError(
            std::format("{}: not a pitch (e.g. C#4) or MIDI key (0..127): {}", step.verb(), text));
    }
    return pitch->midiNumber();
}

RollOptions readRollOptions(const Step& step, std::size_t from, bool allowString) {
    RollOptions opts;
    for (std::size_t i = from; step.has(i); ++i) {
        const std::string_view word = step.word(i);
        if (word == "voice") {
            const int v = step.number<int>(++i);
            if (v < 1 || v > static_cast<int>(Measure::kMaxVoices)) {
                throw StepSyntaxError(
                    std::format("{}: voice 1 to {}, not {}", step.verb(), Measure::kMaxVoices, v));
            }
            opts.voice = static_cast<std::size_t>(v - 1);
        } else if (word == "staff") {
            opts.staff = step.index(++i);
        } else if (allowString && word == "string") {
            const int s = step.number<int>(++i);
            if (s < 1 || s > Tuning::kMaxStrings) {
                throw StepSyntaxError(
                    std::format("{}: string 1 to {}, not {}", step.verb(), Tuning::kMaxStrings, s));
            }
            opts.string = s;
        } else {
            if (allowString) {
                throw StepSyntaxError(
                    std::format("{}: expected voice, staff or string: {}", step.verb(), word),
                    wordsOf({"voice", "staff", "string"}));
            }
            throw StepSyntaxError(std::format("{}: expected voice or staff: {}", step.verb(), word),
                                  wordsOf({"voice", "staff"}));
        }
    }
    return opts;
}

std::unique_ptr<Command> takeRollCommand(Entry entry) {
    if (entry.refused) {
        throw std::runtime_error(std::format("refused: {}", nameOf(*entry.refused)));
    }
    return std::move(entry.command);
}

// roll-add <track> <m> <at> <pitch|midi> <duration> [voice <1-4>] [staff <n>] [string <s>]
std::unique_ptr<Command> rollAddStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const std::size_t measure = step.index(2);
    const Fraction offset = wholeNotes(step.word(3));
    const int midi = midiOrPitch(step, 4);
    const Duration duration = step.duration(5);
    const RollOptions opts = readRollOptions(step, 6, true);
    return takeRollCommand(addRollNote(song,
                                       RollPlace{.track = track,
                                                 .staff = opts.staff,
                                                 .measure = measure,
                                                 .voice = opts.voice,
                                                 .offset = offset},
                                       midi, duration, opts.string));
}

// roll-move <track> <m> <beat> <note> <to-m> <to-at> <pitch|midi> [voice <1-4>] [staff <n>]
std::unique_ptr<Command> rollMoveStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const std::size_t measure = step.index(2);
    const std::size_t beat = step.index(3);
    const std::size_t note = step.index(4);
    const std::size_t toMeasure = step.index(5);
    const Fraction toOffset = wholeNotes(step.word(6));
    const int toMidi = midiOrPitch(step, 7);
    const RollOptions opts = readRollOptions(step, 8, false);
    return takeRollCommand(moveRollNote(song,
                                        RollNoteRef{.track = track,
                                                    .staff = opts.staff,
                                                    .measure = measure,
                                                    .voice = opts.voice,
                                                    .beat = beat,
                                                    .note = note},
                                        toMeasure, toOffset, toMidi));
}

// roll-length <track> <m> <beat> <note> <duration> [voice <1-4>] [staff <n>]
std::unique_ptr<Command> rollLengthStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const std::size_t measure = step.index(2);
    const std::size_t beat = step.index(3);
    const std::size_t note = step.index(4);
    const Duration duration = step.duration(5);
    const RollOptions opts = readRollOptions(step, 6, false);
    return takeRollCommand(resizeRollNote(song,
                                          RollNoteRef{.track = track,
                                                      .staff = opts.staff,
                                                      .measure = measure,
                                                      .voice = opts.voice,
                                                      .beat = beat,
                                                      .note = note},
                                          duration));
}

// roll-remove <track> <m> <beat> <note> [voice <1-4>] [staff <n>]
std::unique_ptr<Command> rollRemoveStep(const Song& song, const Step& step) {
    const std::size_t track = step.index(1);
    const std::size_t measure = step.index(2);
    const std::size_t beat = step.index(3);
    const std::size_t note = step.index(4);
    const RollOptions opts = readRollOptions(step, 5, false);
    return takeRollCommand(removeRollNote(song, RollNoteRef{.track = track,
                                                            .staff = opts.staff,
                                                            .measure = measure,
                                                            .voice = opts.voice,
                                                            .beat = beat,
                                                            .note = note}));
}

// ---- Steps that read what the run carries -------------------------------------
// The clipboard, the songs open beside the one edited, the music font, and
// what a step reports (StepState). Each returns the edit it makes, if any.

// lock-breaks [<first> <last>] [track <n>] (ADR-0152): locks the system breaks
// of the range where the song's layout settings put them, laying the song out
// with the run's music font first: the track as notation and tablature, or
// every track.
std::unique_ptr<Command> lockBreaksStep(const Song& song, const Step& step, StepState& state) {
    const auto [first, last, scope] = breakRangeOf(song, step);
    std::vector<std::size_t> tracks;
    if (scope.track) {
        tracks.push_back(*scope.track);
    } else {
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            tracks.push_back(t);
        }
    }
    if (tracks.empty()) {
        throw std::invalid_argument("lock-breaks: the song has no tracks to lay out");
    }
    const notation::EngravingFont* font = state.font;
    std::optional<notation::EngravingFont> loaded;
    if (!font) {
        if (state.fontMetadata.empty()) {
            throw std::invalid_argument("lock-breaks: no music font to lay the song out with");
        }
        auto result = notation::EngravingFont::fromMetadataFile(state.fontMetadata);
        if (!result) {
            throw std::runtime_error(std::format("lock-breaks: {}", result.error().message));
        }
        loaded.emplace(std::move(*result));
        font = &*loaded;
    }
    const std::vector<notation::StaffSelection> staves =
        notation::selectTracks(song, tracks, notation::TrackView::Both);
    // The systems the view of these tracks shows, at the staff space it fits
    // them to (ADR-0171, ADR-0243).
    const std::vector<notation::DisplayList> pages =
        notation::layoutView(song, staves, *font, song.layoutSettings()).pages;
    const MeasureLayouts& current = song.measureLayouts(scope);
    const auto breaks = notation::lockedBreaks(
        pages, first, last + 1, current ? std::span(*current) : std::span<const MeasureLayout>{});
    return changeBreaks(song, scope, breaks, edit_names::kLockSystemBreaks);
}

// reset-layout <first> <last> <room|spacing|breaks|all> [track <t>]
// (ADR-0152): reports what it cleared.
std::unique_ptr<Command> resetLayoutStep(const Song& song, const Step& step, StepState& state) {
    const std::size_t first = step.index(1);
    const std::size_t last = step.index(2);
    const std::string_view what = step.word(3);
    LayoutParts parts;
    if (what == "room") {
        parts.room = true;
    } else if (what == "spacing") {
        parts.spacing = true;
    } else if (what == "breaks") {
        parts.breaks = true;
    } else if (what == "all") {
        parts = LayoutParts::all();
    } else {
        throw StepSyntaxError(
            std::format("reset-layout: room, spacing, breaks or all, not {}", what),
            wordsOf({"room", "spacing", "breaks", "all"}));
    }
    const LayoutScope scope = scopeAt(step, 4);
    if (first > last || last >= song.measureCount()) {
        throw std::out_of_range(std::format("reset-layout: no measures {} to {}", first, last));
    }
    state.cleared = layoutAdjustmentCount(song, scope, first, last + 1, parts);
    return resetLayout(song, scope, first, last + 1, parts);
}

// fill-rests <track> <first> [last]: reports how many voices it filled.
std::unique_ptr<Command> fillRestsStep(const Song& song, const Step& step, StepState& state) {
    const std::size_t track = step.index(1);
    const std::size_t first = step.index(2);
    const std::size_t last = step.has(3) ? step.index(3) : first;
    if (first > last || last >= song.measureCount()) {
        throw std::out_of_range(std::format("fill-rests: no measures {} to {}", first, last));
    }
    RestFill fill = fillRests(song, track, first, last + 1);
    state.restsFilled = StepState::RestsFilled{.filled = fill.filled, .left = fill.left};
    return std::move(fill.command);
}

// copy <m> <n> [track <t> [<count>]] [from <song>]: into the run's clipboard,
// from the song or one open beside it; no edit.
std::unique_ptr<Command> copyStep(const Song& song, const Step& step, StepState& state) {
    // Read in order, so a step missing both names the first.
    const std::size_t first = step.index(1);
    const std::size_t count = step.index(2);
    std::size_t track = 0;
    std::size_t tracks = 0; // every track
    const Song* source = &song;
    for (std::size_t i = 3; step.has(i);) {
        if (step.word(i) == "track") {
            track = step.index(i + 1);
            tracks = 1;
            i += 2;
            if (step.has(i) && step.word(i) != "from") {
                tracks = step.index(i++);
            }
        } else if (step.word(i) == "from") {
            const std::size_t number = step.index(i + 1);
            if (number == 0 || number > state.sources.size()) {
                throw std::out_of_range(
                    std::format("copy: no song {} open beside it ({} with --from)", number,
                                state.sources.size()));
            }
            source = &state.sources[number - 1];
            i += 2;
        } else {
            throw StepSyntaxError(std::format("copy: expected track or from: {}", step.word(i)),
                                  wordsOf({"track", "from"}));
        }
    }
    state.clipboard = copyMeasures(*source, first, count, track, tracks);
    return nullptr;
}

// paste <m> [track <t>] [insert]: what the last copy step copied.
std::unique_ptr<Command> pasteStep(const Song& song, const Step& step, StepState& state) {
    std::size_t track = 0;
    PasteMode mode = PasteMode::Replace;
    for (std::size_t i = 2; step.has(i); ++i) {
        if (step.word(i) == "track") {
            track = step.index(++i);
        } else if (step.word(i) == "insert") {
            mode = PasteMode::Insert;
        } else {
            throw StepSyntaxError(std::format("paste: expected track or insert: {}", step.word(i)),
                                  wordsOf({"track", "insert"}));
        }
    }
    return makePaste(song, state.clipboard, step.index(1), track, mode);
}

// fretting [measures <m> <n>] [tracks <t>...]: reports how many notes it moved
// and how the hand moved before and after (ADR-0196).
std::unique_ptr<Command> frettingStep(const Song& song, const Step& step, StepState& state) {
    Fretting what;
    for (std::size_t i = 1; step.has(i);) {
        if (step.word(i) == "measures") {
            what.first = step.index(i + 1);
            what.count = step.index(i + 2);
            i += 3;
        } else if (step.word(i) == "tracks") {
            for (++i; step.has(i) && step.word(i) != "measures"; ++i) {
                what.tracks.push_back(step.index(i));
            }
            if (what.tracks.empty()) {
                throw StepSyntaxError("fretting: tracks needs at least one track");
            }
        } else {
            throw StepSyntaxError(
                std::format("fretting: expected measures or tracks: {}", step.word(i)),
                wordsOf({"measures", "tracks"}));
        }
    }
    FrettingResult fretted = chooseFrets(song, what);
    state.fretted = StepState::Fretted{
        .moved = fretted.moves.size(), .before = fretted.before, .after = fretted.after};
    return std::move(fretted.command);
}

// ---- Steps that change the session ------------------------------------------
// Keyboard entry across steps (ADR-0021): the caret, its voice, the input
// duration and the typing mode, in the session the app's keys use (ADR-0127).

// right, left, up, down, next-measure and previous-measure.
template <CaretMove Move>
void moveStep(Document& doc, EditSession& session, const Step& /*step*/) {
    const Song& song = doc.song();
    requireCaret(song, session);
    session.move(song, Move);
}

// caret <track> <measure> <beat> [string]
void caretStep(Document& doc, EditSession& session, const Step& step) {
    const Song& song = doc.song();
    const Caret wanted{.track = step.index(1),
                       .measure = step.index(2),
                       .beat = step.index(3),
                       .string = step.has(4) ? step.number<int>(4) : 1};
    if (clampCaret(song, wanted) != wanted) {
        throw std::out_of_range("the song has no such caret position");
    }
    session.place(song, wanted);
}

// voice <1..4>: where typing goes from now on
void voiceStep(Document& doc, EditSession& session, const Step& step) {
    const Song& song = doc.song();
    const int voice = step.number<int>(1);
    if (voice < 1 || voice > static_cast<int>(Measure::kMaxVoices)) {
        throw StepSyntaxError(std::format("voice: 1 to {}, not {}", Measure::kMaxVoices, voice));
    }
    requireCaret(song, session);
    session.setVoice(song, static_cast<std::size_t>(voice - 1));
}

int parseVoiceNumber(const Step& step, std::size_t index, std::string_view verb) {
    const int voice = step.number<int>(index);
    if (voice < 1 || voice > static_cast<int>(Measure::kMaxVoices)) {
        throw StepSyntaxError(std::format("{}: 1 to {}, not {}", verb, Measure::kMaxVoices, voice));
    }
    return voice;
}

// swap-voices <1-4> <1-4>: swaps two voices in the caret's measure
void swapVoicesStep(Document& doc, EditSession& session, const Step& step) {
    const Song& song = doc.song();
    requireCaret(song, session);
    const int a = parseVoiceNumber(step, 1, "swap-voices");
    const int b = parseVoiceNumber(step, 2, "swap-voices");
    (void)session.enter(doc, swapVoices(song, session.caret(), static_cast<std::size_t>(a - 1),
                                        static_cast<std::size_t>(b - 1)));
}

// move-voice <1-4> <1-4>: moves one voice into another in the caret's measure
void moveVoiceStep(Document& doc, EditSession& session, const Step& step) {
    const Song& song = doc.song();
    requireCaret(song, session);
    const int from = parseVoiceNumber(step, 1, "move-voice");
    const int to = parseVoiceNumber(step, 2, "move-voice");
    enterAtCaret(doc, session,
                 moveVoice(song, session.caret(), static_cast<std::size_t>(from - 1),
                           static_cast<std::size_t>(to - 1)),
                 step);
}

// clear-voice: clears all beats of the caret's voice in its measure
void clearVoiceStep(Document& doc, EditSession& session, const Step& /*step*/) {
    const Song& song = doc.song();
    requireCaret(song, session);
    (void)session.enter(doc, clearVoice(song, session.caret()));
}

// typing <insert|overwrite>: what typing a note does on a beat
void typingStep(Document& /*doc*/, EditSession& session, const Step& step) {
    const std::string_view mode = step.word(1);
    if (mode != "insert" && mode != "overwrite") {
        throw StepSyntaxError(std::format("typing: expected insert or overwrite, got {}", mode),
                              wordsOf({"insert", "overwrite"}));
    }
    session.setTyping(mode == "insert" ? TypingMode::Insert : TypingMode::Overwrite);
}

// duration <d>
void durationStep(Document& doc, EditSession& session, const Step& step) {
    const Duration duration = step.duration(1);
    requireCaret(doc.song(), session);
    (void)session.setInput(doc, duration); // a beat takes any duration typing offers
}

void percussionStep(Document& doc, EditSession& session, const Step& step) {
    requireCaret(doc.song(), session);
    const auto track = session.caret().track;
    const auto op = step.word(1);
    if (op == "hit") {
        const auto id = step.number<int>(2);
        if (!isMidi(id)) {
            throw StepSyntaxError("percussion: expected a key from 0 to 127");
        }
        enterAtCaret(doc, session,
                     enterDrum(doc.song(), session.caret(), session.input(), id, false), step);
        return;
    }
    std::unique_ptr<Command> edit;
    const auto flagAt = [&](std::size_t i) {
        const auto v = step.number<int>(i);
        if (v < 0 || v > 1) {
            throw StepSyntaxError("percussion: expected 0 or 1");
        }
        return v != 0;
    };
    if (op == "assign") {
        edit = assignDrumSource(doc.song(), track, step.index(2), step.number<int>(3));
    } else if (op == "brushes") {
        edit = setBrushes(doc.song(), track, flagAt(2));
    } else if (op == "microphone") {
        const int controller = step.number<int>(2);
        const auto level = step.has(3) ? std::optional(step.number<int>(3)) : std::nullopt;
        if (!isMidi(controller) || (level && !isMidi(*level))) {
            throw StepSyntaxError("percussion: expected a controller and a level from 0 to 127");
        }
        edit = mixMicrophone(doc.song(), track, controller, level);
    } else {
        const auto index = step.index(2);
        if (index >= kDrumGroups) {
            throw StepSyntaxError("percussion: unknown group");
        }
        const auto group = static_cast<DrumGroup>(index);
        if (op == "extract") {
            edit = extractDrums(doc.song(), track, group, std::string(drumGroupName(group)));
        } else if (op == "mix") {
            edit = mixDrums(doc.song(), track, group,
                            {.volume = step.number<int>(3),
                             .pan = step.number<int>(4),
                             .mute = flagAt(5),
                             .solo = flagAt(6)});
        } else {
            throw StepSyntaxError(
                "percussion: expected hit, assign, brushes, microphone, mix or extract");
        }
    }
    if (edit) {
        doc.execute(std::move(edit));
    }
}
// drum [key]: the caret's lane, or that piece's
void drumStep(Document& doc, EditSession& session, const Step& step) {
    if (step.has(1)) {
        const int key = step.number<int>(1);
        const auto pieces = drumPieces();
        const auto found = std::ranges::find(pieces, key, &DrumPiece::key);
        if (found == pieces.end()) {
            std::vector<std::string> keys;
            for (const DrumPiece& piece : pieces) {
                keys.push_back(std::to_string(piece.key));
            }
            throw StepSyntaxError(std::format("drum: no lane for key {}", key), std::move(keys),
                                  "ghostnote-cli instruments lists the drum kit's pieces");
        }
        Caret lane = session.caret();
        lane.string = static_cast<int>(found - pieces.begin()) + 1;
        (void)session.enter(doc, Entry{.command = nullptr, .caret = lane});
    }
    enterAtCaret(doc, session, toggleDrum(doc.song(), session.caret(), session.input()), step);
}

// ---- Steps that read the caret ------------------------------------------------
// Each returns what typing it at the session's caret enters (enterAtCaret()).

Entry fretStep(const Song& song, const EditSession& session, const Step& step) {
    return enterFret(song, session.caret(), step.number<int>(1), session.input(), session.typing());
}

// pitch <C..B>[octave] [add] [string <n>]
Entry pitchStep(const Song& song, const EditSession& session, const Step& step) {
    PitchMode mode = PitchMode::Replace;
    StringRules strings;
    std::optional<int> asked;
    for (std::size_t i = 2; step.has(i); ++i) {
        if (step.word(i) == "add") {
            mode = PitchMode::AddToChord;
        } else if (step.word(i) == "string" && step.has(i + 1)) {
            asked = step.number<int>(++i);
            strings.string = *asked;
        } else {
            throw StepSyntaxError(
                std::format("pitch: expected add or string <n>, got {}", step.word(i)),
                wordsOf({"add", "string"}));
        }
    }
    // With an octave, where it is written, as a click puts it (ADR-0200).
    const std::optional<int> written = step.writtenNote(1);
    Entry entry = written ? enterWritten(song, session.caret(), *written, session.input(), mode,
                                         session.typing(), strings)
                          : enterPitch(song, session.caret(), step.noteName(1), session.input(),
                                       mode, session.typing(), strings);
    // A string named here is meant: no other one takes the note in its place.
    if (asked && entry.command != nullptr && entry.caret.string != *asked) {
        return Entry{.command = nullptr, .caret = session.caret(), .refused = Refusal::NoString};
    }
    return entry;
}

// shift <semitones>
Entry shiftStep(const Song& song, const EditSession& session, const Step& step) {
    return shiftPitch(song, session.caret(), step.number<int>(1));
}

// string <up|down>
Entry stringStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string_view side = step.word(1);
    if (side != "up" && side != "down") {
        if (side.empty() || side.front() < '0' || side.front() > '9') {
            throw StepSyntaxError(
                std::format("string: expected up, down or a string, got {}", side),
                wordsOf({"up", "down"}));
        }
        return moveToString(song, session.caret(), step.number<int>(1));
    }
    return moveToString(song, session.caret(),
                        side == "up" ? CaretMove::StringUp : CaretMove::StringDown);
}

// shift-string <up|down>
Entry shiftStringStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string_view side = step.word(1);
    if (side != "up" && side != "down") {
        throw StepSyntaxError(std::format("shift-string: expected up or down, got {}", side),
                              wordsOf({"up", "down"}));
    }
    return shiftNoteString(song, session.caret(), side == "up" ? -1 : 1);
}

Entry deleteStep(const Song& song, const EditSession& session, const Step& /*step*/) {
    return deleteAtCaret(song, session.caret());
}

Entry deleteBeatStep(const Song& song, const EditSession& session, const Step& /*step*/) {
    return deleteBeat(song, session.caret());
}

Entry insertRestStep(const Song& song, const EditSession& session, const Step& /*step*/) {
    return insertRest(song, session.caret(), session.input());
}

// effect <name>: toggled on the caret's notes
Entry effectStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string_view name = step.word(1);
    const std::optional<NoteEffect> effect = parseName<NoteEffect>(name);
    if (!effect) {
        throw StepSyntaxError(std::format("not an effect: {}", name), namesOf<NoteEffect>());
    }
    return toggleEffect(song, session.caret(), *effect);
}

// bend <form> [cents]: on the caret's notes, a step by default
Entry bendStep(const Song& song, const EditSession& session, const Step& step) {
    constexpr int kFullStep = 200;
    const std::string_view name = step.word(1);
    const auto found =
        std::ranges::find_if(kBendForms, [name](const auto& form) { return form.first == name; });
    if (found == kBendForms.end()) {
        throw StepSyntaxError(std::format("not a bend form: {}", name), formNames(kBendForms));
    }
    const int cents = step.has(2) ? step.number<int>(2) : kFullStep;
    return setBend(song, session.caret(), bendCurve(found->second, cents));
}

// The beat effects: each step sets that effect of the caret's beat, its others
// kept.

// strum <down|up|none> [brush|arpeggio|rasgueado] [ticks] [before]
Entry strumStep(const Song& song, const EditSession& session, const Step& step) {
    const auto way = strokeDirection<Strum>(step.verb(), step.word(1));
    const StrumStyle style =
        step.has(2) ? kindOf<StrumStyle>(step.verb(), step.word(2)) : StrumStyle::Brush;
    const int ticks = step.has(3) ? step.number<int>(3) : 0;
    const int before = step.has(4) ? step.number<int>(4) : 0;
    if (ticks < 0 || ticks > StrumTiming::kMaxTicks || before < 0 || before > 100) {
        throw StepSyntaxError(std::format("strum: up to {} ticks and 100 percent before the beat",
                                          StrumTiming::kMaxTicks));
    }
    return setStrum(
        song, session.caret(), way, style,
        {.ticks = static_cast<std::uint16_t>(ticks), .before = static_cast<std::uint8_t>(before)});
}

// scrape <down|up|none>
Entry scrapeStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::pickScrape,
                         strokeDirection<PickScrape>(step.verb(), step.word(1)));
}

// fade <in|out|swell|none>
Entry fadeStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::fade,
                         kindOf<Fade>(step.verb(), step.word(1)));
}

// stress <sf|sfz|fp|none>
Entry stressStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::stress,
                         kindOf<Stress>(step.verb(), step.word(1)));
}

// bowing <pizzicato|arco|none>
Entry bowingStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::pizzicato,
                         kindOf<Pizzicato>(step.verb(), step.word(1)));
}

// bar-vibrato <slight|wide|none>
Entry barVibratoStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::barVibrato,
                         kindOf<Vibrato>(step.verb(), step.word(1)));
}

// <golpe|buzz-roll> <on|none>
Entry markStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string_view word = step.word(1);
    if (word != "none" && word != "on") {
        throw StepSyntaxError(std::format("{}: none, on, not {}", step.verb(), word),
                              wordsOf({"on", "none"}));
    }
    return setBeatEffect(song, session.caret(),
                         step.verb() == "golpe" ? &BeatEffects::golpe : &BeatEffects::buzzRoll,
                         word == "on");
}

// sticking <right|left|none>
Entry stickingStep(const Song& song, const EditSession& session, const Step& step) {
    return setSticking(song, session.caret(), kindOf<Sticking>(step.verb(), step.word(1)));
}

// hat-pedal <0..127|none> [0..127]: where it is, and where it goes as the hat rings
Entry hatPedalStep(const Song& song, const EditSession& session, const Step& step) {
    HatPedal pedal;
    if (step.word(1) != "none") {
        const auto pedalAt = [&step](std::size_t at) {
            const int value = step.number<int>(at);
            if (!isMidi(value)) {
                throw StepSyntaxError(
                    std::format("hat-pedal: 0, open, to {}, shut, not {}", kMidiMax, value));
            }
            return static_cast<std::int8_t>(value);
        };
        pedal.value = pedalAt(1);
        pedal.to = step.has(2) ? pedalAt(2) : std::int8_t{-1};
    }
    return setHatPedal(song, session.caret(), pedal);
}

// palm-mute <1..100|none>: how much of the palm is on the caret's notes
Entry palmMuteStep(const Song& song, const EditSession& session, const Step& step) {
    PalmMute palm;
    if (step.word(1) != "none") {
        const int percent = step.number<int>(1);
        if (percent < 1 || percent > PalmMute::kWhole) {
            throw StepSyntaxError(
                std::format("palm-mute: 1 to {} %, not {}", PalmMute::kWhole, percent));
        }
        palm = PalmMute::of(percent);
    }
    return setPalmMute(song, session.caret(), palm);
}

// pick <down|up|none>
Entry pickStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::pickStroke,
                         strokeDirection<PickStroke>(step.verb(), step.word(1)));
}

// tremolo <8|16|32|none>
Entry tremoloStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::tremoloPicking,
                         tremoloSpeed(step.word(1)));
}

// whammy <dive|dip|pre-dive|return|none> [cents]
Entry whammyStep(const Song& song, const EditSession& session, const Step& step) {
    constexpr int kStepDown = -200;
    const std::string_view name = step.word(1);
    const auto found =
        std::ranges::find_if(kWhammyForms, [name](const auto& form) { return form.first == name; });
    if (found == kWhammyForms.end()) {
        throw StepSyntaxError(std::format("not a whammy-bar form: {}", name),
                              formNames(kWhammyForms));
    }
    return setBeatEffect(song, session.caret(), &BeatEffects::whammyBar,
                         whammyCurve(found->second, step.has(2) ? step.number<int>(2) : kStepDown));
}

// bass <tap|left-tap|slap|pop|none>
Entry bassStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::bassTechnique,
                         kindOf<BassTechnique>(step.verb(), step.word(1)));
}

// hairpin <crescendo|diminuendo|none>
Entry hairpinStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::hairpin,
                         kindOf<Hairpin>(step.verb(), step.word(1)));
}

// fermata <short|normal|long|none>
Entry fermataStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::fermata,
                         kindOf<Fermata>(step.verb(), step.word(1)));
}

// slur <on|none>: to the next beat of its voice
Entry slurStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string_view word = step.word(1);
    if (word != "none" && word != "on") {
        throw StepSyntaxError(std::format("{}: none, on, not {}", step.verb(), word),
                              wordsOf({"on", "none"}));
    }
    return setBeatEffect(song, session.caret(), &BeatEffects::slur, word == "on");
}

// ottava <8va|8vb|15ma|15mb|none> (ADR-0089)
Entry ottavaStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::ottava,
                         kindOf<Ottava>(step.verb(), step.word(1)));
}

// pedal <down|change|none> (ADR-0092)
Entry pedalStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::pedal,
                         kindOf<Pedal>(step.verb(), step.word(1)));
}

// breath <comma|caesura|none>: after the beat (ADR-0095)
Entry breathStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::breath,
                         kindOf<Breath>(step.verb(), step.word(1)));
}

// wah <open|closed|none>: the wah pedal's position from the caret's beat on
// (ADR-0429), a note's or a rest's
Entry wahStep(const Song& song, const EditSession& session, const Step& step) {
    return setBeatEffect(song, session.caret(), &BeatEffects::wah,
                         kindOf<Wah>(step.verb(), step.word(1)));
}

// slide-in <from-below|from-above|none>: the caret's notes
Entry slideInStep(const Song& song, const EditSession& session, const Step& step) {
    return setSlideIn(song, session.caret(), kindOf<SlideIn>(step.verb(), step.word(1)));
}

// slide-out <shift|legato|downwards|upwards|none>
Entry slideOutStep(const Song& song, const EditSession& session, const Step& step) {
    return setSlideOut(song, session.caret(), kindOf<SlideOut>(step.verb(), step.word(1)));
}

// vibrato <slight|wide|none>
Entry vibratoStep(const Song& song, const EditSession& session, const Step& step) {
    return setVibrato(song, session.caret(), kindOf<Vibrato>(step.verb(), step.word(1)));
}

// accent <accent|marcato|none>
Entry accentStep(const Song& song, const EditSession& session, const Step& step) {
    return setAccent(song, session.caret(), kindOf<Accent>(step.verb(), step.word(1)));
}

// ornament <mordent|upper-mordent|turn|inverted-turn|none>
Entry ornamentStep(const Song& song, const EditSession& session, const Step& step) {
    return setOrnament(song, session.caret(), kindOf<Ornament>(step.verb(), step.word(1)));
}

// fingering <finger...> (ADR-0093): one per note from the lowest up, or one
// for all; 1-5 from the thumb, or t and 1-4 on a fretted instrument.
Entry fingeringStep(const Song& song, const EditSession& session, const Step& step) {
    const bool fretted =
        song.track(session.caret().track).instrument().kind == InstrumentKind::Fretted;
    std::vector<Finger> fingers;
    for (std::size_t i = 1; i == 1 || step.has(i); ++i) {
        const std::string_view word = step.word(i);
        const std::optional<Finger> finger =
            word == "none" ? std::optional(Finger::None) : fingerOfText(word, fretted);
        if (!finger) {
            throw StepSyntaxError(std::format("not a finger: {}", word),
                                  wordsOf({"1", "2", "3", "4", "5", "t", "none"}));
        }
        fingers.push_back(*finger);
    }
    return setFingering(song, session.caret(), fingers);
}

// pluck <p|i|m|a|c|none> (ADR-0093)
Entry pluckStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string_view word = step.word(1);
    const std::optional<Finger> finger =
        word == "none" ? std::optional(Finger::None) : pluckOfText(word);
    if (!finger) {
        throw StepSyntaxError(std::format("not a plucking finger: {}", word),
                              wordsOf({"p", "i", "m", "a", "c", "none"}));
    }
    return setPluck(song, session.caret(), *finger);
}

// trill <on|semitones|none> [16|32|64] (ADR-0090)
Entry trillStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string_view what = step.word(1);
    const NoteValue speed = step.has(2) ? trillSpeed(step.word(2)) : NoteValue::ThirtySecond;
    if (what == "none") {
        return setTrill(song, session.caret(), Trill{});
    }
    if (what == "on") { // to the next step of the key
        return setTrillToNextStep(song, session.caret(), speed);
    }
    const int semitones = step.number<int>(1);
    if (semitones == 0 || !Trill::inRange(semitones)) {
        throw StepSyntaxError(std::format("trill: on, none or 1 to {} semitones up or down, not {}",
                                          Trill::kMaxSemitones, what));
    }
    return setTrill(song, session.caret(),
                    Trill{.semitones = static_cast<std::int8_t>(semitones), .speed = speed});
}

// harmonic <natural|artificial|pinch|tapped|semi|none>
Entry harmonicStep(const Song& song, const EditSession& session, const Step& step) {
    return setHarmonic(song, session.caret(), kindOf<HarmonicKind>(step.verb(), step.word(1)));
}

// chord <name> | chord none: the caret's beat (ADR-0080)
Entry chordStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string name = step.rest(1);
    return setChordSymbol(song, session.caret(), name == "none" ? std::string() : name);
}

// clef <name>: from the caret's measure on (ADR-0087); drums keep their clef.
Entry clefStep(const Song& song, const EditSession& session, const Step& step) {
    return setClef(song, session.caret(),
                   kindOf<Clef>(step.verb(), step.word(1), Clef::Percussion));
}

// simile 1 | simile 2 | simile none: measure repeat (ADR-0102)
Entry simileStep(const Song& song, const EditSession& session, const Step& step) {
    return setMeasureRepeat(song, session.caret(), step.word(1) == "none" ? 0 : step.index(1));
}

// text <words> | text none: above the caret's beat (ADR-0081)
Entry textStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string text = step.rest(1);
    return setBeatText(song, session.caret(), text == "none" ? std::string() : text);
}

// room <spaces> | room none: before the caret's beat (ADR-0152)
Entry roomStep(const Song& song, const EditSession& session, const Step& step) {
    int quarters = 0;
    if (step.word(1) != "none") {
        const double spaces = step.decimal(1);
        const double scaled = spaces * 4.0;
        if (std::trunc(scaled) != scaled || !Beat::roomInRange(scaled)) {
            throw StepSyntaxError(
                std::format("room: a multiple of 0.25 from {} to {}, or none, not {}",
                            Beat::kMinRoom / 4.0, Beat::kMaxRoom / 4.0, step.word(1)));
        }
        quarters = static_cast<int>(scaled);
    }
    return setRoom(song, session.caret(), quarters);
}

// lyrics <verse> <measure> <text> | lyrics <verse> none
Entry lyricsStep(const Song& song, const EditSession& session, const Step& step) {
    const std::size_t verse = step.index(1);
    if (verse >= kMaxVerses) {
        throw StepSyntaxError(std::format("lyrics: verse {} past the {}th", verse, kMaxVerses));
    }
    const bool none = step.word(2) == "none" && !step.has(3);
    VerseEntry typed = setVerse(song, session.caret(), verse, none ? 0 : step.index(2),
                                none ? std::string() : step.rawRest(3));
    if (typed.leftover > 0) {
        step.warn(std::format("{} syllable(s) after the last note dropped", typed.leftover));
    }
    return std::move(typed.entry);
}

// lyric <spanish|hyphens> <what> <row> ...: an edit on the lyric sheet of the
// caret's staff (ADR-0480), its rows numbered as `lyrics` prints them.
Entry lyricStep(const Song& song, const EditSession& session, const Step& step) {
    const auto rule = parseName<SyllableRule>(step.word(1));
    if (!rule) {
        throw StepSyntaxError(std::format("lyric: spanish or hyphens, not {}", step.word(1)),
                              namesOf<SyllableRule>());
    }
    const std::string_view what = step.word(2);
    const Caret caret = clampCaret(song, session.caret());
    const LyricSheet sheet(song, caret.track, caret.staff, *rule);
    if (what == "clear") {
        return sheet.clear(caret);
    }
    if (what == "part") {
        const Staff& staff = song.track(caret.track).staff(caret.staff);
        return LyricSheet(song, caret.track, caret.staff,
                          syllableRuleOf(staff, SyllableRule::Spanish))
            .part(*rule, caret);
    }
    const std::size_t row = step.index(3);
    if (row >= sheet.rows().size()) {
        throw StepSyntaxError(
            std::format("lyric: no row {}: the staff has {}", row, sheet.rows().size()));
    }
    const auto syllable = [&] {
        const std::size_t index = step.index(4);
        const std::size_t count = sheet.rows()[row].line.syllables.size();
        if (index >= count) {
            throw StepSyntaxError(
                std::format("lyric: no syllable {}: row {} has {}", index, row, count));
        }
        return index;
    };
    if (what == "line") {
        const std::string text = step.rawRest(4);
        const LyricLine line = sheet.typed(row, text == "none" ? "" : text);
        const std::size_t notes = sheet.notes(row).size();
        const auto left =
            std::ranges::count_if(line.notes, [notes](std::size_t note) { return note >= notes; });
        if (left > 0) {
            step.warn(std::format("{} syllable(s) without a note kept on the last one", left));
        }
        return sheet.type(row, line.text, caret);
    }
    if (what == "move") {
        return sheet.move(row, syllable(), step.index(5), caret);
    }
    if (what == "settle") {
        return sheet.settle(row, caret);
    }
    if (what == "cut") {
        return sheet.cut(row, syllable(), caret);
    }
    if (what == "push") {
        return sheet.pushDown(row, syllable(), caret);
    }
    if (what == "join") {
        return sheet.join(row, caret);
    }
    if (what == "run-on") {
        return sheet.runOn(row, caret);
    }
    if (what == "split-note") {
        return sheet.splitLongest(row, caret);
    }
    if (what == "pour") {
        std::string text = step.rawRest(4);
        std::ranges::replace(text, '/', '\n');
        PouredLyrics poured = sheet.pour(row, text, caret);
        for (const std::string& line : poured.left) {
            step.warn(std::format("no notes for: {}", line));
        }
        return std::move(poured.entry);
    }
    throw StepSyntaxError(std::format("lyric: nothing called {}", what),
                          wordsOf({"line", "move", "settle", "cut", "push", "join", "run-on",
                                   "split-note", "pour", "part", "clear"}));
}

// grace <semitones> [duration] [on] | grace <flam|drag> | grace none
Entry graceStep(const Song& song, const EditSession& session, const Step& step) {
    if (step.word(1) == "none") {
        return removeGraceNotes(song, session.caret());
    }
    if (step.word(1) == "flam" || step.word(1) == "drag") {
        return setGraceNotes(song, session.caret(), step.word(1) == "flam" ? 1 : 2, 0,
                             Duration(NoteValue::Eighth), false);
    }
    Duration duration(NoteValue::Eighth);
    std::size_t next = 2;
    if (step.has(next) && step.word(next) != "on") {
        duration = step.duration(next++);
    }
    const bool onBeat = step.has(next);
    if (onBeat && step.word(next) != "on") {
        throw StepSyntaxError(std::format("grace: expected on, not {}", step.word(next)),
                              wordsOf({"on"}));
    }
    return addGraceNote(song, session.caret(), step.number<int>(1), duration, onBeat);
}

// dynamic [voice] <ppp..fff>: from the caret to the next change.
Entry dynamicStep(const Song& song, const EditSession& session, const Step& step) {
    const bool voice = step.word(1) == "voice";
    const std::string_view name = step.word(voice ? 2 : 1);
    if (step.has(voice ? 3 : 2)) {
        throw StepSyntaxError("dynamic: expected [voice] and one level");
    }
    if (voice && name == "clear") {
        const auto mark = voiceDynamicAt(song, session.caret());
        if (!mark.change) {
            return Entry{.command = nullptr, .caret = session.caret()};
        }
        return setVoiceDynamic(song, session.caret(), mark.previous);
    }
    const std::optional<Dynamic> dynamic = parseName<Dynamic>(name);
    if (!dynamic) {
        throw StepSyntaxError(std::format("not a dynamic: {}", name), namesOf<Dynamic>());
    }
    return voice ? setVoiceDynamic(song, session.caret(), *dynamic)
                 : setDynamic(song, session.caret(), *dynamic);
}

// velocity <1..127|+n|-n|dynamic>: per-note velocity override or offset (ADR-0303)
Entry velocityStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string_view word = step.word(1);
    if (step.has(2)) {
        throw StepSyntaxError(std::format("velocity: expected 1..{}, +n/-n or dynamic", kMidiMax));
    }
    if (word == "dynamic") {
        return setNoteVelocity(song, session.caret(),
                               NoteVelocity{.mode = VelocityMode::Dynamic, .value = 0});
    }
    if (word.starts_with('+') || word.starts_with('-')) {
        const bool negative = word.front() == '-';
        const std::string_view digits = word.substr(1);
        int mag = 0;
        const auto* end = digits.data() + digits.size();
        const auto [ptr, error] =
            !digits.empty() && digits.front() >= '0' && digits.front() <= '9'
                ? std::from_chars(digits.data(), end, mag)
                : std::from_chars_result{digits.data(), std::errc::invalid_argument};
        if (error != std::errc{} || ptr != end || mag > kMidiMax) {
            throw StepSyntaxError(std::format("velocity: offset must be -{} to +{}, not {}",
                                              kMidiMax, kMidiMax, word));
        }
        const int offset = negative ? -mag : mag;
        return setNoteVelocity(
            song, session.caret(),
            NoteVelocity{.mode = VelocityMode::Offset, .value = static_cast<std::int8_t>(offset)});
    }
    int value = 0;
    const auto* end = word.data() + word.size();
    const auto [ptr, error] =
        !word.empty() && word.front() >= '0' && word.front() <= '9'
            ? std::from_chars(word.data(), end, value)
            : std::from_chars_result{word.data(), std::errc::invalid_argument};
    if (error != std::errc{} || ptr != end) {
        throw StepSyntaxError(
            std::format("velocity: 1..{}, +n/-n or dynamic, not {}", kMidiMax, word),
            wordsOf({"dynamic"}));
    }
    if (value < 1 || value > kMidiMax) {
        throw StepSyntaxError(
            std::format("velocity: value must be 1 to {}, not {}", kMidiMax, word));
    }
    return setNoteVelocity(
        song, session.caret(),
        NoteVelocity{.mode = VelocityMode::Value, .value = static_cast<std::int8_t>(value)});
}

// timing start <+n|-n|0> | timing length <1..61440|written> | timing written (ADR-0306)
Entry timingStep(const Song& song, const EditSession& session, const Step& step) {
    const std::string_view sub = step.word(1);
    if (sub == "written") {
        if (step.has(2)) {
            throw StepSyntaxError("timing written takes no arguments");
        }
        return setNoteTiming(song, session.caret(), NoteTiming{});
    }
    if (sub == "start") {
        const std::string_view word = step.word(2);
        if (step.has(3)) {
            throw StepSyntaxError(std::format("timing start: expected -{}..+{}, not {}",
                                              NoteTiming::kMaxStartOffset,
                                              NoteTiming::kMaxStartOffset, step.word(3)));
        }
        const bool hasSign = word.starts_with('+') || word.starts_with('-');
        const std::string_view digits = hasSign ? word.substr(1) : word;
        int mag = 0;
        const auto* end = digits.data() + digits.size();
        const auto [ptr, error] =
            !digits.empty() && digits.front() >= '0' && digits.front() <= '9'
                ? std::from_chars(digits.data(), end, mag)
                : std::from_chars_result{digits.data(), std::errc::invalid_argument};
        if (error != std::errc{} || ptr != end || mag > NoteTiming::kMaxStartOffset) {
            throw StepSyntaxError(std::format("timing start: must be -{} to +{}, not {}",
                                              NoteTiming::kMaxStartOffset,
                                              NoteTiming::kMaxStartOffset, word));
        }
        NoteTiming timing = noteTimingAt(song, session.caret());
        timing.startOffset = static_cast<std::int16_t>(word.starts_with('-') ? -mag : mag);
        return setNoteTiming(song, session.caret(), timing);
    }
    if (sub == "length") {
        const std::string_view word = step.word(2);
        if (step.has(3)) {
            throw StepSyntaxError(std::format("timing length: expected 1..{} or written, not {}",
                                              NoteTiming::kMaxLength, step.word(3)));
        }
        NoteTiming timing = noteTimingAt(song, session.caret());
        if (word == "written") {
            timing.playedLength = 0;
            return setNoteTiming(song, session.caret(), timing);
        }
        int value = 0;
        const auto* end = word.data() + word.size();
        const auto [ptr, error] =
            !word.empty() && word.front() >= '0' && word.front() <= '9'
                ? std::from_chars(word.data(), end, value)
                : std::from_chars_result{word.data(), std::errc::invalid_argument};
        if (error != std::errc{} || ptr != end) {
            throw StepSyntaxError(std::format("timing length: 1..{} or written, not {}",
                                              NoteTiming::kMaxLength, word),
                                  wordsOf({"written"}));
        }
        if (value < 1 || value > NoteTiming::kMaxLength) {
            throw StepSyntaxError(std::format("timing length: must be 1 to {}, not {}",
                                              NoteTiming::kMaxLength, word));
        }
        timing.playedLength = static_cast<std::uint16_t>(value);
        return setNoteTiming(song, session.caret(), timing);
    }
    throw StepSyntaxError(std::format("timing: expected start, length or written, not {}", sub),
                          wordsOf({"start", "length", "written"}));
}

// ---- Steps that move through the undo history ---------------------------------

void undoStep(Document& doc) {
    doc.undo();
}

void redoStep(Document& doc) {
    doc.redo();
}

void saveStep(Document& doc) {
    doc.markSaved();
}

// ---- The declaration of every step (ADR-0218) -------------------------------

// What a step reads besides its words is what its function is given, so each
// kind of step has a function of its own shape:
// - ReadsSong: the song; returns the edit the step makes, null for none.
// - ReadsRun: the song and what the run carries (StepState: the clipboard,
//   the songs open beside the one edited, the music font, the reports);
//   returns the edit, null for none.
// - ReadsCaret: the song and the session's caret, input duration and typing
//   mode; returns what typing at the caret enters, which goes in as typing
//   does (enterAtCaret()).
// - ChangesSession: the document and the session, which it changes: the
//   caret, the voice, the input duration, the typing mode. drum also enters a
//   drum note, at the lane it moves the caret to, as the caret steps do.
// - ChangesHistory: the document's undo history.
using ReadsSong = std::unique_ptr<Command> (*)(const Song&, const Step&);
using ReadsRun = std::unique_ptr<Command> (*)(const Song&, const Step&, StepState&);
using ReadsCaret = Entry (*)(const Song&, const EditSession&, const Step&);
using ChangesSession = void (*)(Document&, EditSession&, const Step&);
using ChangesHistory = void (*)(Document&);

// The sections of the help (ADR-0232), in the order it names them: the
// notation, last, has no step of its own. None is what a declaration that
// names no section has, which does not compile.
enum class Section : std::uint8_t {
    None,
    Song,
    Effects,
    Rigs,
    Measures,
    Layout,
    Notes,
    Caret,
    Techniques,
    History
};

// What `edit --help SECTION` says besides its steps' forms: its name, what
// its steps do and what they share.
struct SectionText {
    std::string_view name;
    std::string_view about;
    std::string_view notes;
};

constexpr std::array<SectionText, 10> kSectionTexts{{
    {.name = "song",
     .about = "the tracks, their sound and tuning, the credits",
     .notes = "Tracks count from 0. <preset> is a name ghostnote-cli instruments lists; "
              "<notes> are open strings from the lowest (D2 A2 D3 G3 B3 E4) or a preset "
              "ghostnote-cli tunings lists. Volume 0 to 1, pan -1 (left) to 1; at <n/d> is "
              "whole notes into the measure."},
    {.name = "effects",
     .about = "the effects on a track, a bus or the master, and what each track sends",
     .notes = "A chain is a track's (from 0), a bus's (reverb, delay) or the master's; its "
              "effects count from 0 in the order the sound goes through them. <kind> and its "
              "parameters as ghostnote-cli effects lists them; a switch takes on or off, a "
              "choice its name. An eq's bands count from 0 to 23; eq-band-add takes the first "
              "free one. A send is how much of the track, after its fader and pan, goes to the "
              "reverb or delay bus: 0 to 1. A preset is one ghostnote-cli presets lists, or a "
              ".ghostpreset file."},
    {.name = "rigs",
     .about = "a track's rigs: their blocks and the cables between them",
     .notes = "A track holds up to 8 rigs, the first its sound from the start; rig-change "
              "plays another from a place on (none takes the change away). Rigs and "
              "blocks go by identifier, as ghostnote-cli rigs lists them. A block is an "
              "effect: <kind> and its parameters as ghostnote-cli effects lists them. The blocks "
              "run in their order: a block with no cable "
              "written takes the block before it (the first, the rig's input), cables only go "
              "forward, several into one block are summed, the last block's output is the "
              "rig's, every block reaches it and at most 4 paths run side by side. block-add "
              "and block-move put a block in front of <block>, taking what it took, or last; "
              "removing a block joins the cables through it. An octaver and a whammy pedal "
              "go at the rig's input, where block-add puts them. block-file reads a cabinet "
              "or capture file (8 MiB at most); file-find gives a file to every block "
              "missing it; file-about words it; rig-load adds a rig file's rig, "
              "as ghostnote-cli rig-save writes one. A macro (slot 0-7, a value 0-1) drives "
              "up to 8 parameters from <from> to <to> (a larger <from> inverts it) and then "
              "has them alone: no lane, snapshot value or block-change of their own. "
              "snapshot-store keeps only what snapshot-set differs from the rig; rig-change "
              "... snapshot <slot> plays it, a change to the rig in force being a light one."},
    {.name = "measures",
     .about = "measures, their time, key and tempo, repeats, endings, signs, sections, loops",
     .notes = "Measures count from 0. <key> as ghostnote-cli keys lists it (\"D major\"); "
              "<d> a duration (4, 8., 8*3:2); at <n/d> is whole notes into the measure. A "
              "new tempo change with no beat counts in the one before it."},
    {.name = "layout",
     .about = "breaks, spacing, room before a beat, the page's settings",
     .notes = "Measures count from 0. track <t> sets the layout of that track's staves "
              "shown alone, and without it the score's. room puts space before the caret's "
              "beat, in staff spaces by quarters (0.25)."},
    {.name = "notes",
     .about = "whole measures: notes, rests, measures written, copy, paste, transpose, frets",
     .notes = "Tracks and measures count from 0, strings from 1 (the highest); durations as "
              "ghostnote-cli rests takes them (4, 8., 8*3:2, breve). write takes a measure as "
              "ghostnote-cli read prints it (edit --help notation). copy keeps the measures "
              "for the paste steps after it in the same call. roll-add, roll-move, roll-length "
              "and roll-remove edit notes on the written grid by measure, whole-note offset (e.g. "
              "1/4), voice 1 to 4, and pitch name (C#4) or MIDI key (60)."},
    {.name = "caret",
     .about = "the caret and what typing enters",
     .notes = "The caret is a track, measure and beat (from 0) and a string (from 1), in "
              "voice 1 to 4. fret, pitch and drum enter a note there in the input duration "
              "(duration sets it), as the keys do; typing insert puts beats in, overwrite "
              "replaces them."},
    {.name = "techniques",
     .about = "marks on a note, beat or measure",
     .notes = "Each acts where the caret is: a note's mark on its note on the caret's "
              "string, a beat's on its beat, clef and simile on its measure, lyrics from its "
              "beat; none takes it away, and effect turns one on or off. lyric edits the rows "
              "ghostnote-cli lyrics prints: words parted by the rules of Spanish or only at "
              "hyphens, a note each."},
    {.name = "history",
     .about = "undo, redo and save",
     .notes = "Every other step that changes the song is one undo step; save marks the song "
              "as saved, as --out does after the last step."},
    {.name = "notation",
     .about = "the measure write takes and ghostnote-cli read prints (ADR-0231)",
     .notes =
         "A measure is its clef, tuning and simile first (clef=bass "
         "tuning=D2,A2,D3,G3,B3,E4 simile=one|two-first|two-second), then its voices "
         "separated by |. In a voice a duration (4, 8., 8*3:2, breve) holds until the next "
         "and a dynamic (ppp to fff) too, from mf; a beat is r for a rest or its notes joined "
         "by +: string:fret on a fretted staff (6:8=A#2 to spell it otherwise), a pitch "
         "elsewhere (C#4, Bb3), a drum's key on drums (d38); its grace notes before it "
         "({8,5:2}, {8,5:2,on} on the beat). A note's marks follow it after /: t h b=bend:200 "
         "b=0:0;60:200 sib sia ss sl sod sou v vw pm x g lr st sti ten ac mc, an ornament's "
         "name, tr=2[:16] hm=natural[:12] fi=1..5 pl=p|i|m|a|c hand=right|left hat=0..127 "
         "vel=1..127|+n|-n "
         "off=+n|-n plen=1..61440, a dynamic. A beat's follow it "
         "in brackets, by commas: pick= strum=down[:arpeggio[:240[@50]]] scrape= tremolo= "
         "whammy= bar= bass= golpe buzz pizz= fade= stress= cresc dim fermata= slur "
         "ottava= pedal= breath= wah= chord=\"Am7\"[:x02010[@5]] text=\"...\" "
         "lyrics=\"Hel\"-;\"Oh\"_/ (/ ends a line) room=, their values as the steps take them. "
         "Example: "
         "write 0 0 4 6:0/pm 8 5:2/h 5:0 4 3:2/b=bend:200[cresc] r"},
}};

// The file a step opens: the words from `word` on, unless `named` says they
// name none.
struct StepFile {
    std::size_t word = 0;
    bool (*named)(std::span<const std::string_view> words) = nullptr;
};

bool notBuiltin(std::span<const std::string_view> words) {
    return words.size() > 1 || !words.front().starts_with("builtin:");
}

bool notBuiltinNorNone(std::span<const std::string_view> words) {
    return words.size() > 1 || (notBuiltin(words) && words.front() != "none");
}

// A preset is told from a preset file (ADR-0457) by its ending.
bool presetFileNamed(std::span<const std::string_view> words) {
    std::string end(words.back());
    std::ranges::transform(end, end.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return end.ends_with(core::kPresetFileExtension);
}

// One step, declared once: its verb, the section of the help it is in, the
// file it opens, the forms of it the help lists (the second empty when it has
// one form) and the function that reads its words and runs it.
struct StepDeclaration {
    std::string_view verb;
    Section section = Section::None;
    StepFile file{};
    StepEffect effect = StepEffect::Edit;
    std::array<std::string_view, 6> forms{};
    std::variant<ReadsSong, ReadsRun, ReadsCaret, ChangesSession, ChangesHistory> run;
};

// Every step, in the order the help lists them. A verb not declared here is
// unknown.
constexpr auto kSteps = std::to_array<StepDeclaration>({
    {.verb = "add-track",
     .section = Section::Song,
     .forms = {"add-track <preset> [at]"},
     .run = &addTrackStep},
    {.verb = "remove-track",
     .section = Section::Song,
     .forms = {"remove-track <i>"},
     .run = &removeTrackStep},
    {.verb = "rename-track",
     .section = Section::Song,
     .forms = {"rename-track <i> [name]"},
     .run = &renameTrackStep},
    {.verb = "short-name",
     .section = Section::Song,
     .forms = {"short-name <i> [name]"},
     .run = &shortNameStep},
    {.verb = "track-icon",
     .section = Section::Song,
     .forms = {"track-icon <i> [key]"},
     .run = &trackIconStep},
    {.verb = "track-colour",
     .section = Section::Song,
     .forms = {"track-colour <i> <#rrggbb>"},
     .run = &trackColourStep},
    {.verb = "playing-style",
     .section = Section::Song,
     .forms = {"playing-style <i> <auto|pick|pick-alternate|pick-down|fingers|"
               "fingers-alternate|hybrid|slap|three-finger|clawhammer|thumb>"},
     .run = &playingStyleStep},
    {.verb = "vary-takes",
     .section = Section::Song,
     .forms = {"vary-takes <i> <on|off>"},
     .run = &trackSwitchStep<&changeVariedTakes>},
    {.verb = "doubled",
     .section = Section::Song,
     .forms = {"doubled <i> <on|off>"},
     .run = &trackSwitchStep<&changeDoubled>},
    {.verb = "human-touch",
     .section = Section::Song,
     .forms = {"human-touch <i> <on|off>"},
     .run = &trackSwitchStep<&changeHumanTouch>},
    {.verb = "smart-articulations",
     .section = Section::Song,
     .forms = {"smart-articulations <i> <on|off>"},
     .run = &trackSwitchStep<&changeSmartArticulations>},
    {.verb = "program",
     .section = Section::Song,
     .forms = {"program <track> <0..127>"},
     .run = &programStep},
    {.verb = "insert-measures",
     .section = Section::Measures,
     .forms = {"insert-measures <at> [n]"},
     .run = &insertMeasuresStep},
    {.verb = "append-measures",
     .section = Section::Measures,
     .forms = {"append-measures <n>"},
     .run = &appendMeasuresStep},
    {.verb = "remove-measures",
     .section = Section::Measures,
     .forms = {"remove-measures <at> [n]"},
     .run = &removeMeasuresStep},
    {.verb = "time", .section = Section::Measures, .forms = {"time <m> <N/D>"}, .run = &timeStep},
    {.verb = "key", .section = Section::Measures, .forms = {"key <m> <key>"}, .run = &keyStep},
    {.verb = "mix",
     .section = Section::Song,
     .forms = {"mix <track> <volume 0..1> <pan -1..1> [mute] [solo] [mono]"},
     .run = &mixStep},
    {.verb = "mix-change",
     .section = Section::Song,
     .forms = {"mix-change <track> <m> <volume|pan|program|reverb-send|delay-send> <value|none> "
               "[at <n/d>] [gradual]"},
     .run = &mixChangeStep},
    {.verb = "effect-add",
     .section = Section::Effects,
     .forms = {"effect-add <track|reverb|delay|master> <kind> [at <n>]"},
     .run = &effectAddStep},
    {.verb = "effect-remove",
     .section = Section::Effects,
     .forms = {"effect-remove <track|reverb|delay|master> <n>"},
     .run = &effectRemoveStep},
    {.verb = "effect-move",
     .section = Section::Effects,
     .forms = {"effect-move <track|reverb|delay|master> <n> <to>"},
     .run = &effectMoveStep},
    {.verb = "effect-bypass",
     .section = Section::Effects,
     .forms = {"effect-bypass <track|reverb|delay|master> <n> on|off"},
     .run = &effectBypassStep},
    {.verb = "effect-set",
     .section = Section::Effects,
     .forms = {"effect-set <track|reverb|delay|master> <n> <parameter> <value|on|off>"},
     .run = &effectSetStep},
    {.verb = "effect-preset",
     .section = Section::Effects,
     .file = {.word = 3, .named = &presetFileNamed},
     .forms = {"effect-preset <track|reverb|delay|master> <n> <preset>"},
     .run = &effectPresetStep},
    {.verb = "chain-preset",
     .section = Section::Effects,
     .file = {.word = 2, .named = &presetFileNamed},
     .forms = {"chain-preset <track|reverb|delay|master> <preset>"},
     .run = &chainPresetStep},
    {.verb = "effect-reset",
     .section = Section::Effects,
     .forms = {"effect-reset <track|reverb|delay|master> <n> [parameter...] [factory]"},
     .run = &effectResetStep},
    {.verb = "effect-macro",
     .section = Section::Effects,
     .forms = {"effect-macro <track|reverb|delay|master> <n> <macro> <position 0..1|0%..100%>"},
     .run = &effectMacroStep},
    {.verb = "effect-change",
     .section = Section::Effects,
     .forms = {"effect-change <track|reverb|delay|master> <n> <parameter> <m> <value|none> "
               "[at <n/d>] [gradual]"},
     .run = &effectChangeStep},
    {.verb = "eq-band-add",
     .section = Section::Effects,
     .forms = {"eq-band-add <track|reverb|delay|master> <n> <shape> <frequency> [gain <dB>] "
               "[q <q>] [slope <12|24|36|48>]"},
     .run = &eqBandAddStep},
    {.verb = "eq-band-set",
     .section = Section::Effects,
     .forms = {"eq-band-set <track|reverb|delay|master> <n> <band> "
               "<shape|frequency|gain|q|slope|bypass> <value> [...]"},
     .run = &eqBandSetStep},
    {.verb = "eq-band-remove",
     .section = Section::Effects,
     .forms = {"eq-band-remove <track|reverb|delay|master> <n> <band>"},
     .run = &eqBandRemoveStep},
    {.verb = "send",
     .section = Section::Effects,
     .forms = {"send <track> reverb|delay <0..1>"},
     .run = &sendStep},
    {.verb = "rig-add",
     .section = Section::Rigs,
     .forms = {"rig-add <track> <name>"},
     .run = &rigAddStep},
    {.verb = "rig-copy",
     .section = Section::Rigs,
     .forms = {"rig-copy <track> <rig> <name>"},
     .run = &rigCopyStep},
    {.verb = "rig-rename",
     .section = Section::Rigs,
     .forms = {"rig-rename <track> <rig> <name>"},
     .run = &rigRenameStep},
    {.verb = "rig-trim",
     .section = Section::Rigs,
     .forms = {"rig-trim <track> <rig> <dB>"},
     .run = &rigTrimStep},
    {.verb = "rig-remove",
     .section = Section::Rigs,
     .forms = {"rig-remove <track> <rig>"},
     .run = &rigRemoveStep},
    {.verb = "rig-change",
     .section = Section::Rigs,
     .forms = {"rig-change <track> <m> <rig|none> [at <n/d>] [snapshot <slot>]"},
     .run = &rigChangeStep},
    {.verb = "block-add",
     .section = Section::Rigs,
     .forms = {"block-add <track> <rig> <kind> [before <block>|last]"},
     .run = &blockAddStep},
    {.verb = "block-remove",
     .section = Section::Rigs,
     .forms = {"block-remove <track> <rig> <block>"},
     .run = &blockRemoveStep},
    {.verb = "block-move",
     .section = Section::Rigs,
     .forms = {"block-move <track> <rig> <block> before <block>|last",
               "block-move <track> <rig> <block> onto input|<block>[:<port>] <block>[:<port>]"},
     .run = &blockMoveStep},
    {.verb = "block-set",
     .section = Section::Rigs,
     .forms = {"block-set <track> <rig> <block> <parameter> <value|on|off>"},
     .run = &blockSetStep},
    {.verb = "block-values",
     .section = Section::Rigs,
     .forms = {"block-values <track> <rig> <block> <parameter> <value|on|off> [<parameter> "
               "<value|on|off>...]"},
     .run = &blockValuesStep},
    {.verb = "block-macro",
     .section = Section::Rigs,
     .forms = {"block-macro <track> <rig> <block> <macro> <position 0..1|0%..100%>"},
     .run = &blockMacroStep},
    {.verb = "block-preset",
     .section = Section::Rigs,
     .forms = {"block-preset <track> <rig> <block> <preset>"},
     .run = &blockPresetStep},
    {.verb = "block-reset",
     .section = Section::Rigs,
     .forms = {"block-reset <track> <rig> <block> [parameter...] [factory]"},
     .run = &blockResetStep},
    {.verb = "block-kind",
     .section = Section::Rigs,
     .forms = {"block-kind <track> <rig> <block> <kind>"},
     .run = &blockKindStep},
    {.verb = "block-follow",
     .section = Section::Rigs,
     .forms = {"block-follow <track> <rig> <block> <parameter> notes|wah|whammy-bar|none"},
     .run = &blockFollowStep},
    {.verb = "block-change",
     .section = Section::Rigs,
     .forms = {"block-change <track> <rig> <block> <parameter> <m> <value|none> [at <n/d>] "
               "[gradual]"},
     .run = &blockChangeStep},
    {.verb = "macro-set",
     .section = Section::Rigs,
     .forms = {"macro-set <track> <rig> <slot 0..7> <name> <0..1>"},
     .run = &macroSetStep},
    {.verb = "macro-clear",
     .section = Section::Rigs,
     .forms = {"macro-clear <track> <rig> <slot>"},
     .run = &macroClearStep},
    {.verb = "macro-assign",
     .section = Section::Rigs,
     .forms = {"macro-assign <track> <rig> <slot> <block> <parameter> <from> <to>"},
     .run = &macroAssignStep},
    {.verb = "macro-unassign",
     .section = Section::Rigs,
     .forms = {"macro-unassign <track> <rig> <slot> <block> <parameter>"},
     .run = &macroUnassignStep},
    {.verb = "macro-change",
     .section = Section::Rigs,
     .forms = {"macro-change <track> <rig> <slot> <m> <0..1|none> [at <n/d>] [gradual]"},
     .run = &macroChangeStep},
    {.verb = "snapshot-store",
     .section = Section::Rigs,
     .forms = {"snapshot-store <track> <rig> <slot 0..7> <name>"},
     .run = &snapshotStoreStep},
    {.verb = "snapshot-set",
     .section = Section::Rigs,
     .forms = {"snapshot-set <track> <rig> <slot> <block> <parameter> <value|none>",
               "snapshot-set <track> <rig> <slot> macro <macro> <0..1|none>",
               "snapshot-set <track> <rig> <slot> switch <block> bypass|play|none"},
     .run = &snapshotSetStep},
    {.verb = "snapshot-values",
     .section = Section::Rigs,
     .forms = {"snapshot-values <track> <rig> <slot> <block> <parameter> <value> ..."},
     .run = &snapshotValuesStep},
    {.verb = "snapshot-reset",
     .section = Section::Rigs,
     .forms = {"snapshot-reset <track> <rig> <slot>"},
     .run = &snapshotResetStep},
    {.verb = "snapshot-give",
     .section = Section::Rigs,
     .forms = {"snapshot-give <track> <rig> <slot> <block> <parameter>"},
     .run = &snapshotGiveStep},
    {.verb = "snapshot-clear",
     .section = Section::Rigs,
     .forms = {"snapshot-clear <track> <rig> <slot>"},
     .run = &snapshotClearStep},
    {.verb = "block-bypass",
     .section = Section::Rigs,
     .forms = {"block-bypass <track> <rig> <block> on|off"},
     .run = &blockBypassStep},
    {.verb = "block-file",
     .section = Section::Rigs,
     .file = {.word = 5, .named = &notBuiltinNorNone},
     .forms = {"block-file <track> <rig> <block> 1|2 <path>|builtin:<name>|none"},
     .run = &blockFileStep},
    {.verb = "file-find",
     .section = Section::Rigs,
     .file = {.word = 1},
     .forms = {"file-find <path>"},
     .run = &fileFindStep},
    {.verb = "file-about",
     .section = Section::Rigs,
     .forms = {"file-about <track> <rig> <block> 1|2 name|author|licence [<text>]"},
     .run = &fileAboutStep},
    {.verb = "rig-load",
     .section = Section::Rigs,
     .file = {.word = 2, .named = &notBuiltin},
     .forms = {"rig-load <track> <path>|builtin:<name>"},
     .run = &rigLoadStep},
    {.verb = "rig-replace",
     .section = Section::Rigs,
     .file = {.word = 3, .named = &notBuiltin},
     .forms = {"rig-replace <track> <rig> <path>|builtin:<name>"},
     .run = &rigReplaceStep},
    {.verb = "rig-order",
     .section = Section::Rigs,
     .forms = {"rig-order <track> <rig>..."},
     .run = &rigOrderStep},
    {.verb = "cable-add",
     .section = Section::Rigs,
     .forms = {"cable-add <track> <rig> input|<block>[:<port>] <block>[:<port>]"},
     .run = &cableAddStep},
    {.verb = "cable-remove",
     .section = Section::Rigs,
     .forms = {"cable-remove <track> <rig> input|<block>[:<port>] <block>[:<port>]"},
     .run = &cableRemoveStep},
    {.verb = "cable-connect",
     .section = Section::Rigs,
     .forms = {"cable-connect <track> <rig> input|<block>[:<port>] <block>[:<port>]"},
     .run = &cableConnectStep},
    {.verb = "cable-move",
     .section = Section::Rigs,
     .forms = {"cable-move <track> <rig> input|<block>[:<port>] <block>[:<port>] from "
               "input|<block>[:<port>]",
               "cable-move <track> <rig> input|<block>[:<port>] <block>[:<port>] to "
               "<block>[:<port>]"},
     .run = &cableMoveStep},
    {.verb = "block-insert",
     .section = Section::Rigs,
     .forms = {"block-insert <track> <rig> <kind> input|<block>[:<port>] <block>[:<port>]",
               "block-insert <track> <rig> <kind> output"},
     .run = &blockInsertStep},
    {.verb = "path-add",
     .section = Section::Rigs,
     .forms = {"path-add <track> <rig> <first block> <last block>"},
     .run = &pathAddStep},
    {.verb = "block-place",
     .section = Section::Rigs,
     .forms = {"block-place <track> <rig> <block> <x> <y>|none"},
     .run = &blockPlaceStep},
    {.verb = "rig-layout",
     .section = Section::Rigs,
     .forms = {"rig-layout <track> <rig>"},
     .run = &rigLayoutStep},
    {.verb = "tempo",
     .section = Section::Measures,
     .forms = {"tempo <bpm> [beat <d>]"},
     .run = &tempoStep},
    {.verb = "tempo-from",
     .section = Section::Measures,
     .forms = {"tempo-from <m> <bpm|none> [at <n/d>] [beat <d>] [gradual]"},
     .run = &tempoFromStep},
    {.verb = "tempo-gradual",
     .section = Section::Measures,
     .forms = {"tempo-gradual <m> <on|off>"},
     .run = &tempoGradualStep},
    {.verb = "feel",
     .section = Section::Measures,
     .forms = {"feel <m> <none|eighth|sixteenth|dotted-eighth|dotted-sixteenth|scottish-eighth|"
               "scottish-sixteenth>"},
     .run = &feelStep},
    {.verb = "sign",
     .section = Section::Measures,
     .forms = {"sign <m> <segno|segno-segno|coda|double-coda|fine|to-coda|to-double-coda>...",
               "sign <m> none"},
     .run = &signStep},
    {.verb = "jump",
     .section = Section::Measures,
     .forms =
         {"jump <m> <da-capo|dal-segno|dal-segno-segno|none> [al-fine|al-coda|al-double-coda]"},
     .run = &jumpStep},
    {.verb = "repeat",
     .section = Section::Measures,
     .forms = {"repeat <m> [start] [end <times>]", "repeat <m> none"},
     .run = &repeatStep},
    {.verb = "ending",
     .section = Section::Measures,
     .forms = {"ending <m> <time>...", "ending <m> none"},
     .run = &endingStep},
    {.verb = "barline",
     .section = Section::Measures,
     .forms = {"barline <m> <double|single>"},
     .run = &barlineStep},
    {.verb = "section",
     .section = Section::Measures,
     .forms = {"section <m> [name]"},
     .run = &sectionStep},
    {.verb = "loop",
     .section = Section::Measures,
     .forms = {"loop <first> <last> <name>"},
     .run = &loopStep},
    {.verb = "unloop",
     .section = Section::Measures,
     .forms = {"unloop <name>"},
     .run = &unloopStep},
    {.verb = "break",
     .section = Section::Layout,
     .forms = {"break <m> <system|page|keep|auto> [track <t>]"},
     .run = &breakStep},
    {.verb = "lock-breaks",
     .section = Section::Layout,
     .forms = {"lock-breaks [<first> <last>] [track <t>]"},
     .run = &lockBreaksStep},
    {.verb = "unlock-breaks",
     .section = Section::Layout,
     .forms = {"unlock-breaks [<first> <last>] [track <t>]"},
     .run = &unlockBreaksStep},
    {.verb = "measure-spacing",
     .section = Section::Layout,
     .forms = {"measure-spacing <m> <percent 50..200|none> [track <t>]"},
     .run = &measureSpacingStep},
    {.verb = "reset-layout",
     .section = Section::Layout,
     .forms = {"reset-layout <first> <last> <room|spacing|breaks|all> [track <t>]"},
     .run = &resetLayoutStep},
    {.verb = "layout-settings",
     .section = Section::Layout,
     .forms = {"layout-settings <staff-space|margin|density|staff-distance|staff-gap|"
               "system-distance|system-gap|last-system-fill> <value>",
               "layout-settings density default",
               "layout-settings paper <a4|letter|<width>x<height>>"},
     .run = &layoutSettingsStep},
    {.verb = "title", .section = Section::Song, .forms = {"title <text>"}, .run = &titleStep},
    {.verb = "credit",
     .section = Section::Song,
     .forms = {"credit <title|subtitle|artist|album|words|music|copyright|transcriber|notes> "
               "[text]"},
     .run = &creditStep},
    {.verb = "tuning",
     .section = Section::Song,
     .forms = {"tuning <track> [<preset>|<notes>|none] [capo <n>] [staff <s>] [from <m>] [frets]"},
     .run = &tuningStep},
    {.verb = "note",
     .section = Section::Notes,
     .forms = {"note <track> <m> <string> <fret> <duration>"},
     .run = &noteStep},
    {.verb = "write",
     .section = Section::Notes,
     .forms = {"write <track>[.<staff>] <m> [<measure>]"},
     .run = &writeStep},
    {.verb = "rest",
     .section = Section::Notes,
     .forms = {"rest <track> <m> <duration>"},
     .run = &restStep},
    {.verb = "fill", .section = Section::Notes, .forms = {"fill <track> <m>"}, .run = &fillStep},
    {.verb = "fill-rests",
     .section = Section::Notes,
     .forms = {"fill-rests <track> <first> [last]"},
     .run = &fillRestsStep},
    {.verb = "copy",
     .section = Section::Notes,
     .forms = {"copy <m> <n> [track <t> [<count>]] [from <song>]"},
     .run = &copyStep},
    {.verb = "paste",
     .section = Section::Notes,
     .forms = {"paste <m> [track <t>] [insert]"},
     .run = &pasteStep},
    {.verb = "transpose",
     .section = Section::Notes,
     .forms = {"transpose <semitones> [measures <m> <n>] [tracks <t>...]"},
     .run = &transposeStep},
    {.verb = "fretting",
     .section = Section::Notes,
     .forms = {"fretting [measures <m> <n>] [tracks <t>...]"},
     .run = &frettingStep},
    {.verb = "roll-add",
     .section = Section::Notes,
     .forms = {"roll-add <track> <m> <at> <pitch|midi> <duration> [voice <1-4>] [staff <n>] "
               "[string <s>]"},
     .run = &rollAddStep},
    {.verb = "roll-move",
     .section = Section::Notes,
     .forms = {"roll-move <track> <m> <beat> <note> <to-m> <to-at> <pitch|midi> [voice <1-4>] "
               "[staff <n>]"},
     .run = &rollMoveStep},
    {.verb = "roll-length",
     .section = Section::Notes,
     .forms = {"roll-length <track> <m> <beat> <note> <duration> [voice <1-4>] [staff <n>]"},
     .run = &rollLengthStep},
    {.verb = "roll-remove",
     .section = Section::Notes,
     .forms = {"roll-remove <track> <m> <beat> <note> [voice <1-4>] [staff <n>]"},
     .run = &rollRemoveStep},
    {.verb = "caret",
     .section = Section::Caret,
     .forms = {"caret <track> <m> <beat> [string]"},
     .run = &caretStep},
    {.verb = "voice", .section = Section::Caret, .forms = {"voice <1-4>"}, .run = &voiceStep},
    {.verb = "swap-voices",
     .section = Section::Caret,
     .forms = {"swap-voices <1-4> <1-4>"},
     .run = &swapVoicesStep},
    {.verb = "move-voice",
     .section = Section::Caret,
     .forms = {"move-voice <1-4> <1-4>"},
     .run = &moveVoiceStep},
    {.verb = "clear-voice",
     .section = Section::Caret,
     .forms = {"clear-voice"},
     .run = &clearVoiceStep},
    {.verb = "right",
     .section = Section::Caret,
     .forms = {"right"},
     .run = &moveStep<CaretMove::NextBeat>},
    {.verb = "left",
     .section = Section::Caret,
     .forms = {"left"},
     .run = &moveStep<CaretMove::PreviousBeat>},
    {.verb = "up",
     .section = Section::Caret,
     .forms = {"up"},
     .run = &moveStep<CaretMove::StringUp>},
    {.verb = "down",
     .section = Section::Caret,
     .forms = {"down"},
     .run = &moveStep<CaretMove::StringDown>},
    {.verb = "next-measure",
     .section = Section::Caret,
     .forms = {"next-measure"},
     .run = &moveStep<CaretMove::NextMeasure>},
    {.verb = "previous-measure",
     .section = Section::Caret,
     .forms = {"previous-measure"},
     .run = &moveStep<CaretMove::PreviousMeasure>},
    {.verb = "typing",
     .section = Section::Caret,
     .forms = {"typing <insert|overwrite>"},
     .run = &typingStep},
    {.verb = "fret", .section = Section::Caret, .forms = {"fret <n>"}, .run = &fretStep},
    {.verb = "pitch",
     .section = Section::Caret,
     .forms = {"pitch <C|D|E|F|G|A|B>[octave] [add] [string <n>]"},
     .run = &pitchStep},
    {.verb = "shift", .section = Section::Caret, .forms = {"shift <semitones>"}, .run = &shiftStep},
    {.verb = "string",
     .section = Section::Caret,
     .forms = {"string <up|down|n>"},
     .run = &stringStep},
    {.verb = "shift-string",
     .section = Section::Caret,
     .forms = {"shift-string <up|down>"},
     .run = &shiftStringStep},
    {.verb = "duration",
     .section = Section::Caret,
     .forms = {"duration <d>"},
     .run = &durationStep},
    {.verb = "delete", .section = Section::Caret, .forms = {"delete"}, .run = &deleteStep},
    {.verb = "delete-beat",
     .section = Section::Caret,
     .forms = {"delete-beat"},
     .run = &deleteBeatStep},
    {.verb = "insert-rest",
     .section = Section::Caret,
     .forms = {"insert-rest"},
     .run = &insertRestStep},
    {.verb = "percussion",
     .section = Section::Caret,
     .forms = {"percussion hit <id>", "percussion extract <group>",
               "percussion mix <group> <volume> <pan> <mute> <solo>", "percussion brushes <0|1>",
               "percussion microphone <controller> [level]", "percussion assign <source> <id>"},
     .run = &percussionStep},
    {.verb = "drum", .section = Section::Caret, .forms = {"drum [key]"}, .run = &drumStep},
    {.verb = "effect",
     .section = Section::Techniques,
     .forms = {"effect <tie|legato|slide|bend|vibrato|palm-mute|dead-note|let-ring|harmonic|"
               "ghost|accent|staccato|tenuto|staccatissimo>"},
     .run = &effectStep},
    {.verb = "bend",
     .section = Section::Techniques,
     .forms = {"bend <none|bend|release|pre-bend|pre-release> [cents]"},
     .run = &bendStep},
    {.verb = "strum",
     .section = Section::Techniques,
     .forms = {"strum <down|up|none> [brush|arpeggio|rasgueado] [ticks] [percent before]"},
     .run = &strumStep},
    {.verb = "scrape",
     .section = Section::Techniques,
     .forms = {"scrape <down|up|none>"},
     .run = &scrapeStep},
    {.verb = "golpe",
     .section = Section::Techniques,
     .forms = {"golpe <on|none>"},
     .run = &markStep},
    {.verb = "buzz-roll",
     .section = Section::Techniques,
     .forms = {"buzz-roll <on|none>"},
     .run = &markStep},
    {.verb = "sticking",
     .section = Section::Techniques,
     .forms = {"sticking <right|left|none>"},
     .run = &stickingStep},
    {.verb = "hat-pedal",
     .section = Section::Techniques,
     .forms = {"hat-pedal <0..127|none> [0..127]"},
     .run = &hatPedalStep},
    {.verb = "palm-mute",
     .section = Section::Techniques,
     .forms = {"palm-mute <1..100|none>"},
     .run = &palmMuteStep},
    {.verb = "bowing",
     .section = Section::Techniques,
     .forms = {"bowing <pizzicato|arco|none>"},
     .run = &bowingStep},
    {.verb = "bar-vibrato",
     .section = Section::Techniques,
     .forms = {"bar-vibrato <slight|wide|none>"},
     .run = &barVibratoStep},
    {.verb = "fade",
     .section = Section::Techniques,
     .forms = {"fade <in|out|swell|none>"},
     .run = &fadeStep},
    {.verb = "stress",
     .section = Section::Techniques,
     .forms = {"stress <sf|sfz|fp|none>"},
     .run = &stressStep},
    {.verb = "pick",
     .section = Section::Techniques,
     .forms = {"pick <down|up|none>"},
     .run = &pickStep},
    {.verb = "tremolo",
     .section = Section::Techniques,
     .forms = {"tremolo <8|16|32|none>"},
     .run = &tremoloStep},
    {.verb = "whammy",
     .section = Section::Techniques,
     .forms = {"whammy <dive|dip|pre-dive|return|none> [cents]"},
     .run = &whammyStep},
    {.verb = "bass",
     .section = Section::Techniques,
     .forms = {"bass <tap|left-tap|slap|pop|none>"},
     .run = &bassStep},
    {.verb = "grace",
     .section = Section::Techniques,
     .forms = {"grace <semitones> [duration] [on]", "grace <flam|drag>", "grace none"},
     .run = &graceStep},
    {.verb = "dynamic",
     .section = Section::Techniques,
     .forms = {"dynamic <ppp|pp|p|mp|mf|f|ff|fff>",
               "dynamic voice <ppp|pp|p|mp|mf|f|ff|fff|clear>"},
     .run = &dynamicStep},
    {.verb = "velocity",
     .section = Section::Techniques,
     .forms = {"velocity <1..127|+n|-n|dynamic>"},
     .run = &velocityStep},
    {.verb = "timing",
     .section = Section::Techniques,
     .forms = {"timing start <+n|-n|0>", "timing length <1..61440|written>", "timing written"},
     .run = &timingStep},
    {.verb = "hairpin",
     .section = Section::Techniques,
     .forms = {"hairpin <crescendo|diminuendo|none>"},
     .run = &hairpinStep},
    {.verb = "fermata",
     .section = Section::Techniques,
     .forms = {"fermata <short|normal|long|none>"},
     .run = &fermataStep},
    {.verb = "slur", .section = Section::Techniques, .forms = {"slur <on|none>"}, .run = &slurStep},
    {.verb = "ottava",
     .section = Section::Techniques,
     .forms = {"ottava <8va|8vb|15ma|15mb|none>"},
     .run = &ottavaStep},
    {.verb = "pedal",
     .section = Section::Techniques,
     .forms = {"pedal <down|change|none>"},
     .run = &pedalStep},
    {.verb = "breath",
     .section = Section::Techniques,
     .forms = {"breath <comma|caesura|none>"},
     .run = &breathStep},
    {.verb = "wah",
     .section = Section::Techniques,
     .forms = {"wah <open|closed|none>"},
     .run = &wahStep},
    {.verb = "chord",
     .section = Section::Techniques,
     .forms = {"chord <name|none>"},
     .run = &chordStep},
    {.verb = "text",
     .section = Section::Techniques,
     .forms = {"text <words|none>"},
     .run = &textStep},
    {.verb = "room", .section = Section::Layout, .forms = {"room <spaces|none>"}, .run = &roomStep},
    {.verb = "lyrics",
     .section = Section::Techniques,
     .forms = {"lyrics <verse> <measure> <text>", "lyrics <verse> none"},
     .run = &lyricsStep},
    {.verb = "lyric",
     .section = Section::Techniques,
     .forms = {"lyric <spanish|hyphens> line <row> <text|none>",
               "lyric <spanish|hyphens> move <row> <syllable> <note>",
               "lyric <spanish|hyphens> <settle|join|run-on|split-note> <row>",
               "lyric <spanish|hyphens> <cut|push> <row> <syllable>",
               "lyric <spanish|hyphens> pour <row> <line / line ...>",
               "lyric <spanish|hyphens> <part|clear>"},
     .run = &lyricStep},
    {.verb = "clef",
     .section = Section::Techniques,
     .forms = {"clef <treble|treble-8vb|bass|bass-8vb|alto|tenor>"},
     .run = &clefStep},
    {.verb = "simile",
     .section = Section::Techniques,
     .forms = {"simile <1|2|none>"},
     .run = &simileStep},
    {.verb = "slide-in",
     .section = Section::Techniques,
     .forms = {"slide-in <from-below|from-above|none>"},
     .run = &slideInStep},
    {.verb = "slide-out",
     .section = Section::Techniques,
     .forms = {"slide-out <shift|legato|downwards|upwards|none>"},
     .run = &slideOutStep},
    {.verb = "vibrato",
     .section = Section::Techniques,
     .forms = {"vibrato <slight|wide|none>"},
     .run = &vibratoStep},
    {.verb = "accent",
     .section = Section::Techniques,
     .forms = {"accent <accent|marcato|none>"},
     .run = &accentStep},
    {.verb = "trill",
     .section = Section::Techniques,
     .forms = {"trill <on|semitones|none> [16|32|64]"},
     .run = &trillStep},
    {.verb = "ornament",
     .section = Section::Techniques,
     .forms = {"ornament <mordent|upper-mordent|turn|inverted-turn|none>"},
     .run = &ornamentStep},
    {.verb = "fingering",
     .section = Section::Techniques,
     .forms = {"fingering <1|2|3|4|5|t|none>..."},
     .run = &fingeringStep},
    {.verb = "pluck",
     .section = Section::Techniques,
     .forms = {"pluck <p|i|m|a|c|none>"},
     .run = &pluckStep},
    {.verb = "harmonic",
     .section = Section::Techniques,
     .forms = {"harmonic <natural|artificial|pinch|tapped|semi|none>"},
     .run = &harmonicStep},
    {.verb = "undo",
     .section = Section::History,
     .effect = StepEffect::Undo,
     .forms = {"undo"},
     .run = &undoStep},
    {.verb = "redo",
     .section = Section::History,
     .effect = StepEffect::Redo,
     .forms = {"redo"},
     .run = &redoStep},
    {.verb = "save",
     .section = Section::History,
     .effect = StepEffect::Save,
     .forms = {"save"},
     .run = &saveStep},
});

// Whether `form` is a form of `verb`: its first word.
constexpr bool formOf(std::string_view verb, std::string_view form) {
    return form.starts_with(verb) && (form.size() == verb.size() || form[verb.size()] == ' ');
}

// Whether each verb is declared once, with at least one form and its section,
// and every form is one of its step's verb: a verb declared twice would never
// run its second declaration, and a form of another verb would show in the
// help under it.
constexpr bool declaredOnce() {
    for (std::size_t i = 0; i < kSteps.size(); ++i) {
        const StepDeclaration& step = kSteps[i];
        if (step.verb.empty() || step.forms[0].empty() || step.section == Section::None) {
            return false;
        }
        for (const std::string_view form : step.forms) {
            if (!form.empty() && !formOf(step.verb, form)) {
                return false;
            }
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (kSteps[j].verb == step.verb) {
                return false;
            }
        }
    }
    return true;
}
static_assert(declaredOnce(), "each verb declared once, with its section and forms of it");

constexpr std::size_t formCount() {
    std::size_t count = 0;
    for (const StepDeclaration& step : kSteps) {
        for (const std::string_view form : step.forms) {
            if (!form.empty()) {
                ++count;
            }
        }
    }
    return count;
}

// The forms of every step, in the order of the declarations.
constexpr auto allForms() {
    std::array<std::string_view, formCount()> forms{};
    std::size_t next = 0;
    for (const StepDeclaration& step : kSteps) {
        for (const std::string_view form : step.forms) {
            if (!form.empty()) {
                forms[next++] = form;
            }
        }
    }
    return forms;
}

constexpr auto kStepForms = allForms();

// The verb of every step, in the order of the declarations.
constexpr auto allVerbs() {
    std::array<std::string_view, kSteps.size()> verbs{};
    for (std::size_t i = 0; i < kSteps.size(); ++i) {
        verbs[i] = kSteps[i].verb;
    }
    return verbs;
}

constexpr auto kStepVerbs = allVerbs();

// A step's forms as a hint says them: "sign <m> <...>... or sign <m> none".
std::string formsOf(const StepDeclaration& step) {
    std::string forms;
    for (const std::string_view form : step.forms) {
        if (!form.empty()) {
            if (!forms.empty()) {
                forms += " or ";
            }
            forms += form;
        }
    }
    return forms;
}

// Gives a declared step's function what its kind reads, then makes the edit it
// returns, enters what it types at the caret, or lets it change the session or
// the history itself.
struct RunDeclared {
    Document& doc;
    const Step& step;
    StepState& state;

    void operator()(ReadsSong run) const { execute(run(doc.song(), step)); }
    void operator()(ReadsRun run) const { execute(run(doc.song(), step, state)); }
    void operator()(ReadsCaret run) const {
        Entry entry = run(doc.song(), state.session, step);
        step.requireNoMore();
        enterAtCaret(doc, state.session, std::move(entry), step);
    }
    // These act as they read: a word left over still fails the run.
    void operator()(ChangesSession run) const {
        run(doc, state.session, step);
        step.requireNoMore();
    }
    // These take no words.
    void operator()(ChangesHistory run) const {
        step.requireNoMore();
        run(doc);
    }

    void execute(std::unique_ptr<Command> change) const {
        step.requireNoMore();
        if (change) {
            doc.execute(std::move(change));
        }
    }
};

// Tells `step` the file its words name.
void declareFile(Step& step, const StepDeclaration& declared) {
    const std::span<const std::string_view> words = step.peek(declared.file.word);
    step.declareFile(declared.file.word,
                     declared.file.word > 0 && !words.empty() &&
                         (declared.file.named == nullptr || declared.file.named(words)));
}

} // namespace

std::span<const std::string_view> stepForms() noexcept {
    return kStepForms;
}

std::span<const std::string_view> stepVerbs() noexcept {
    return kStepVerbs;
}

const std::vector<StepSection>& stepSections() {
    static const std::vector<StepSection> sections = [] {
        std::vector<StepSection> all;
        all.reserve(kSectionTexts.size());
        for (const SectionText& text : kSectionTexts) {
            all.push_back(StepSection{.name = text.name,
                                      .about = text.about,
                                      .notes = text.notes,
                                      .verbs = {},
                                      .forms = {}});
        }
        for (const StepDeclaration& step : kSteps) {
            // The texts start at Song, after None.
            StepSection& section = all[static_cast<std::size_t>(step.section) - 1];
            section.verbs.push_back(step.verb);
            for (const std::string_view form : step.forms) {
                if (!form.empty()) {
                    section.forms.push_back(form);
                }
            }
        }
        return all;
    }();
    return sections;
}

StepAccess stepAccess(std::string_view text) {
    Step step(text);
    const auto it = std::ranges::find(kSteps, step.verb(), &StepDeclaration::verb);
    if (it == kSteps.end()) {
        return {};
    }
    StepAccess access{.effect = it->effect};
    declareFile(step, *it);
    if (step.namesFile()) {
        access.path = step.rawRest(it->file.word);
    }
    if (step.verb() == "insert-measures" || step.verb() == "append-measures") {
        const std::size_t count = step.verb() == "insert-measures" ? 2 : 1;
        access.measuresAdded = step.has(count) ? step.index(count) : 1;
    }
    if (step.verb() == "copy") {
        for (std::size_t j = 3; step.has(j); ++j) {
            if (step.word(j) == "from") {
                access.usesSources = true;
                break;
            }
        }
    }
    return access;
}

void runStep(core::Document& doc, std::string_view text, StepState& state) {
    Step step(text, &state.warnings);
    const auto declared = std::ranges::find(kSteps, step.verb(), &StepDeclaration::verb);
    if (declared == kSteps.end()) {
        throw StepSyntaxError(std::format("unknown step: {}", step.verb()),
                              nearestNames(step.verb(), kStepVerbs),
                              "ghostnote-cli edit --help lists the steps");
    }
    declareFile(step, *declared);
    try {
        std::visit(RunDeclared{.doc = doc, .step = step, .state = state}, declared->run);
    } catch (StepSyntaxError& error) {
        // The step's right form first, then what else the error says.
        std::string hint = formsOf(*declared);
        if (!error.hint().empty()) {
            (hint += "; ") += error.hint();
        }
        error.setHint(std::move(hint));
        throw;
    }
    // Undo, removals and other edits can take the caret's beat away.
    state.session.songChanged(doc.song());
}

} // namespace ghostnote::steps

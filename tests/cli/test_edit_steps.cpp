// SPDX-License-Identifier: AGPL-3.0-or-later
// The steps of `ghostnote-cli edit` run against a song: what each does to it, and
// whether a step it cannot take is malformed (a StepSyntaxError, exit 2) or
// rejected by the song (any other exception, exit 1).
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/staff_size.hpp>
#include <ghostnote/steps/edit_steps.hpp>
#include <ghostnote/steps/names.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <initializer_list>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::Message;
using ghostnote::core::BeatEffects;
using ghostnote::core::Document;
using ghostnote::core::Hairpin;
using ghostnote::core::JumpThen;
using ghostnote::core::JumpTo;
using ghostnote::core::PlayingStyle;
using ghostnote::core::Song;
using ghostnote::core::Strum;
using ghostnote::core::Tempo;
using ghostnote::steps::runStep;
using ghostnote::steps::stepForms;
using ghostnote::steps::StepState;
using ghostnote::steps::StepSyntaxError;

namespace {

/// A document and what its steps carry from one to the next.
struct Run {
    Document doc;
    StepState state;
};

/// `steps` run in order on a new song.
Run runSteps(std::initializer_list<std::string_view> steps) {
    Run run;
    for (const std::string_view step : steps) {
        runStep(run.doc, step, run.state);
    }
    return run;
}

/// How a step fails.
enum class Failure { None, Syntax, Rejected };

Failure failureOf(Run& run, std::string_view step) {
    try {
        runStep(run.doc, step, run.state);
    } catch (const StepSyntaxError&) {
        return Failure::Syntax;
    } catch (const std::exception&) {
        return Failure::Rejected;
    }
    return Failure::None;
}

/// The error a malformed step throws; none for a step that runs or that the
/// song rejects.
std::optional<StepSyntaxError> syntaxErrorOf(Run& run, std::string_view step) {
    try {
        runStep(run.doc, step, run.state);
    } catch (const StepSyntaxError& error) {
        return error;
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return std::nullopt;
}

bool holds(const std::vector<std::string>& names, std::string_view name) {
    return std::ranges::find(names, name) != names.end();
}

} // namespace

TEST_CASE("Edit steps: repeats, endings and barlines change the measure's header", "[cli][edit]") {
    const Run base = runSteps({"add-track electric-guitar", "append-measures 3"});
    Run run = runSteps({"add-track electric-guitar", "append-measures 3", "repeat 0 start",
                        "repeat 1 end 3", "ending 1 1 2", "barline 2 double"});
    Song expected = base.doc.song();
    expected.measureHeader(0).repeatStart = true;
    expected.measureHeader(1).repeatTimes = 3;
    expected.measureHeader(1).alternateEndings = 0b011;
    expected.measureHeader(2).doubleBar = true;
    CHECK(run.doc.song() == expected);
    CHECK(run.doc.undoName() == "Change barline");
    runStep(run.doc, "undo", run.state);
    CHECK(run.doc.undoName() == "Change repeats");

    // A step that changes nothing adds no undo step.
    const std::size_t steps = run.doc.undoCount();
    runStep(run.doc, "ending 1 2 1", run.state);
    CHECK(run.doc.undoCount() == steps);
}

TEST_CASE("Edit steps: a jump step names the whole jump", "[cli][edit]") {
    Run run = runSteps({"add-track electric-guitar", "append-measures 3", "sign 0 segno",
                        "jump 2 dal-segno al-coda"});
    CHECK(run.doc.song().measureHeader(0).segno);
    CHECK(run.doc.song().measureHeader(2).jumpThen == JumpThen::Coda);
    CHECK(run.doc.undoName() == "Change navigation marks");
    // Without al-... the music plays to the end; the signs stay.
    runStep(run.doc, "jump 2 da-capo", run.state);
    CHECK(run.doc.song().measureHeader(2).jump == JumpTo::Start);
    CHECK(run.doc.song().measureHeader(2).jumpThen == JumpThen::End);
    CHECK(run.doc.song().measureHeader(0).segno);
}

TEST_CASE("Edit steps: a beat effect step changes that effect only", "[cli][edit]") {
    const Run run = runSteps({"add-track electric-guitar", "append-measures 1", "caret 0 0 0",
                              "fret 3", "strum down", "hairpin crescendo"});
    const BeatEffects& effects =
        run.doc.song().track(0).staff(0).measure(0).voices[0].beats.at(0).effects;
    CHECK(effects.strum == Strum::Down);
    CHECK(effects.hairpin == Hairpin::Crescendo);
    CHECK(run.doc.undoName() == "Change beat effects");
}

TEST_CASE("Edit steps: malformed steps and steps the song rejects fail apart", "[cli][edit]") {
    Run run = runSteps({"add-track electric-guitar", "append-measures 1"});
    const Song before = run.doc.song();

    // Malformed: exit 2, with the reason after the step's verb.
    CHECK_THROWS_MATCHES(runStep(run.doc, "repeat 0 end 1", run.state), StepSyntaxError,
                         Message("repeat: a section plays 2 to 255 times, not 1"));
    CHECK_THROWS_MATCHES(runStep(run.doc, "ending 0 9", run.state), StepSyntaxError,
                         Message("ending: times through are 1 to 8, not 9"));
    CHECK_THROWS_MATCHES(runStep(run.doc, "jump 0 none al-coda", run.state), StepSyntaxError,
                         Message("jump: not al-fine, al-coda or al-double-coda: al-coda"));
    CHECK_THROWS_MATCHES(runStep(run.doc, "explode 2", run.state), StepSyntaxError,
                         Message("unknown step: explode"));
    for (const std::string_view step :
         {"sign 0 dolce", "barline 0 triple", "strum sideways", "voice 5", "repeat 0", ""}) {
        CHECK(failureOf(run, step) == Failure::Syntax);
    }

    // Rejected by the song: exit 1.
    for (const std::string_view step :
         {"repeat 4 start", "barline 4 double", "remove-track 3", "caret 0 5 0", "paste 0"}) {
        CAPTURE(step);
        CHECK(failureOf(run, step) == Failure::Rejected);
    }
    CHECK(run.doc.song() == before);

    Run empty;
    CHECK(failureOf(empty, "undo") == Failure::Rejected);
    CHECK(failureOf(empty, "fret 3") == Failure::Rejected);
}

TEST_CASE("Edit steps: a malformed step says how it is written and the words allowed",
          "[cli][edit]") {
    // ADR-0230: the step's forms, then what else puts it right; the words
    // allowed where it has another.
    Run run = runSteps({"add-track electric-guitar", "append-measures 1", "caret 0 0 0"});

    const auto missing = syntaxErrorOf(run, "note 0 0 6 3");
    REQUIRE(missing);
    CHECK(std::string_view(missing->what()) == "note: missing argument 5");
    CHECK(missing->hint() == "note <track> <m> <string> <fret> <duration>");
    CHECK(missing->valid().empty());

    const auto sign = syntaxErrorOf(run, "sign 0");
    REQUIRE(sign);
    CHECK(sign->hint().starts_with("sign <m> <segno|"));
    CHECK(sign->hint().ends_with(">... or sign <m> none"));

    const auto strum = syntaxErrorOf(run, "strum sideways");
    REQUIRE(strum);
    CHECK(strum->hint() ==
          "strum <down|up|none> [brush|arpeggio|rasgueado] [ticks] [percent before]");
    CHECK(strum->valid() == std::vector<std::string>{"none", "down", "up"});

    const auto clef = syntaxErrorOf(run, "clef soprano");
    REQUIRE(clef);
    CHECK(holds(clef->valid(), "treble-8vb"));
    CHECK_FALSE(holds(clef->valid(), "percussion")); // drums keep their clef

    const auto tuning = syntaxErrorOf(run, "tuning 0 lute");
    REQUIRE(tuning);
    CHECK(tuning->hint().starts_with("tuning <track> [<preset>|<notes>|none]"));
    CHECK(tuning->hint().ends_with("; a tuning is a preset (ghostnote-cli tunings lists them), or "
                                   "the open strings from the lowest, such as \"D2 A2 D3 G3 B3 "
                                   "E4\""));
    CHECK(holds(tuning->valid(), "guitar-drop-d"));

    const auto preset = syntaxErrorOf(run, "add-track guitar");
    REQUIRE(preset);
    CHECK(preset->valid() == ghostnote::steps::instrumentPresetIds());

    const auto key = syntaxErrorOf(run, "key 0 H major");
    REQUIRE(key);
    CHECK(key->valid() == ghostnote::steps::keyNames());

    const auto duration = syntaxErrorOf(run, "duration 3");
    REQUIRE(duration);
    CHECK(duration->hint().starts_with("duration <d>; a duration is 1, 2, 4, 8"));

    // An unknown verb: the nearest verbs, and where every step is listed.
    const auto unknown = syntaxErrorOf(run, "fret-number 3");
    REQUIRE(unknown);
    CHECK(unknown->hint() == "ghostnote-cli edit --help lists the steps");
    CHECK(holds(unknown->valid(), "fret"));
    CHECK(syntaxErrorOf(run, "explode")->valid().empty());

    // Every verb the help lists, and only those.
    for (const std::string_view verb : ghostnote::steps::stepVerbs()) {
        CAPTURE(verb);
        CHECK(std::ranges::count_if(stepForms(), [verb](std::string_view form) {
                  return form.starts_with(verb) &&
                         (form.size() == verb.size() || form[verb.size()] == ' ');
              }) >= 1);
    }
}

namespace {

// The words of a step's forms: what stands between spaces, brackets, bars and
// dots ("<down|up|none>" holds down, up and none).
std::set<std::string, std::less<>> formWords(std::string_view verb) {
    std::set<std::string, std::less<>> words;
    for (const std::string_view form : stepForms()) {
        if (!form.starts_with(verb) || (form.size() > verb.size() && form[verb.size()] != ' ')) {
            continue;
        }
        std::string word;
        for (const char c : form) {
            if (std::string_view(" <>|[].").contains(c)) {
                if (!word.empty()) {
                    words.insert(word);
                }
                word.clear();
            } else {
                word += c;
            }
        }
        if (!word.empty()) {
            words.insert(word);
        }
    }
    return words;
}

} // namespace

TEST_CASE("Edit steps: every name a step takes is in its forms or listed by a command",
          "[cli][edit]") {
    // ADR-0230: where a step names something, the help spells the names
    // allowed there, or its failure names the command that lists them
    // (instruments, keys, tunings, effects). Each step is tried with a word no step
    // takes in each of its first places, the places before it zero, and in
    // the places after a name it takes.
    std::vector<std::string> steps;
    for (const std::string_view verb : ghostnote::steps::stepVerbs()) {
        std::string step(verb);
        for (int place = 1; place <= 4; ++place) {
            steps.push_back(step + " zzz");
            step += " 0";
        }
    }
    for (const char* step :
         {"jump 0 da-capo zzz", "mix-change 0 0 volume 0.5 zzz", "layout-settings paper zzz",
          "break 0 system zzz", "reset-layout 0 0 all zzz", "copy 0 1 zzz", "paste 0 zzz",
          "transpose 1 zzz", "mix 0 0.5 0 zzz", "pitch C4 zzz", "repeat 0 start zzz",
          "tuning 0 guitar from zzz", "drum 56"}) {
        steps.emplace_back(step);
    }
    std::size_t named = 0;
    for (const std::string& step : steps) {
        Run run = runSteps({"add-track electric-guitar", "add-track drum-kit", "append-measures 2",
                            "caret 0 0 0", "fret 3"});
        if (step.starts_with("drum")) {
            runStep(run.doc, "caret 1 0 0", run.state);
        }
        const auto error = syntaxErrorOf(run, step);
        if (!error || error->valid().empty()) {
            continue;
        }
        ++named;
        const std::string_view verb = std::string_view(step).substr(0, step.find(' '));
        const auto words = formWords(verb);
        const bool listed = error->hint().contains("ghostnote-cli instruments") ||
                            error->hint().contains("ghostnote-cli keys") ||
                            error->hint().contains("ghostnote-cli tunings") ||
                            error->hint().contains("ghostnote-cli effects") ||
                            error->hint().contains("ghostnote-cli presets");
        for (const std::string& name : error->valid()) {
            CAPTURE(step, name, error->hint());
            CHECK((words.contains(name) || listed));
        }
    }
    CHECK(named > 60); // the steps that name something were reached
}

// ---- The session the steps share with the app (ADR-0127) -----------------------

TEST_CASE("Edit steps: the help lists every step there is, and only those", "[cli][edit]") {
    // A step whose verb no form starts with is unknown, so every step that
    // runs is listed; and each verb listed runs as a step, if not bare.
    for (const std::string_view form : stepForms()) {
        CAPTURE(form);
        const std::string_view verb = form.substr(0, form.find(' '));
        Run run;
        try {
            runStep(run.doc, verb, run.state);
        } catch (const std::exception& error) {
            CHECK_FALSE(std::string_view(error.what()).starts_with("unknown step"));
        }
    }
}

TEST_CASE("Edit steps: the help by sections holds every step once, in the table's order",
          "[cli][edit][help]") {
    // ADR-0232: edit --help SECTION lists a section's forms; together the
    // sections list every form, each once, in the order of the declarations.
    const auto& sections = ghostnote::steps::stepSections();
    std::vector<std::string_view> names;
    std::vector<std::string_view> forms;
    std::vector<std::string_view> verbs;
    for (const auto& section : sections) {
        CAPTURE(section.name);
        names.push_back(section.name);
        CHECK_FALSE(section.about.empty());
        CHECK_FALSE(section.notes.empty());
        CHECK(section.verbs.empty() == section.forms.empty());
        forms.insert(forms.end(), section.forms.begin(), section.forms.end());
        verbs.insert(verbs.end(), section.verbs.begin(), section.verbs.end());
        // A section's forms are in the order the help always lists them.
        auto at = stepForms().begin();
        for (const std::string_view form : section.forms) {
            const auto found = std::find(at, stepForms().end(), form);
            CHECK(found != stepForms().end());
            at = found;
        }
    }
    CHECK(names == std::vector<std::string_view>{"song", "effects", "rigs", "measures", "layout",
                                                 "notes", "caret", "techniques", "history",
                                                 "notation"});
    std::ranges::sort(forms);
    std::vector<std::string_view> all(stepForms().begin(), stepForms().end());
    std::ranges::sort(all);
    CHECK(forms == all);
    std::ranges::sort(verbs);
    std::vector<std::string_view> known(ghostnote::steps::stepVerbs().begin(),
                                        ghostnote::steps::stepVerbs().end());
    std::ranges::sort(known);
    CHECK(verbs == known);
    CHECK(sections.back().verbs.empty()); // the notation has no step of its own
}

TEST_CASE("Edit steps: the notation section's example is a measure the write step takes",
          "[cli][edit][help]") {
    const std::string_view notes = ghostnote::steps::stepSections().back().notes;
    const auto example = notes.find("Example: ");
    REQUIRE(example != std::string_view::npos);
    const std::string_view step = notes.substr(example + 9);
    CAPTURE(step);
    Run run = runSteps({"add-track electric-guitar", "append-measures 1"});
    runStep(run.doc, step, run.state);
    CHECK(run.doc.undoName() == "Write measure");
    const auto& beats = run.doc.song().track(0).staff(0).measure(0).voices[0].beats;
    CHECK(beats.size() == 5);
    CHECK(ghostnote::core::validate(run.doc.song()).empty()); // the measure adds up
}

// ---- What the steps do now, kept while they move (candidate 7) ---------------
// docs/architecture-review.md, candidate 7: the steps are to be declared in one
// place. These tests hold what that move must keep: what each verb does with
// no words after it, and how long what a step reports lasts. The forms
// themselves are held by src/cli/README.md, which writes each out as the help
// lists it (cli.readme_names_what_is_declared).

TEST_CASE("Edit steps: each verb with no words after it fails or runs as it always has",
          "[cli][edit]") {
    // On a guitar track of two measures, the caret on its first beat: most
    // verbs miss their first word, a few miss a later one, the moves and some
    // edits run, and three are rejected. The same with every compiler: copy
    // read its first two words as the arguments of one call, whose order C++
    // leaves open, and named the second with MSVC and GCC, the first with Clang.
    const std::map<std::string_view, std::string_view> missingLater{
        {"mix", "mix: missing argument 2"},
        {"rest", "rest: missing argument 3"},
        {"fill", "fill: missing argument 2"},
        {"playing-style", "playing-style: missing argument 2"},
        {"vary-takes", "vary-takes: missing argument 2"},
        {"doubled", "doubled: missing argument 2"},
        {"human-touch", "human-touch: missing argument 2"},
        {"smart-articulations", "smart-articulations: missing argument 2"},
    };
    const std::set<std::string_view> run{"unlock-breaks",
                                         "fretting",
                                         "right",
                                         "left",
                                         "up",
                                         "down",
                                         "next-measure",
                                         "previous-measure",
                                         "clear-voice",
                                         "delete",
                                         "delete-beat",
                                         "insert-rest",
                                         "undo",
                                         "save"};
    const std::map<std::string_view, std::string_view> rejected{
        {"drum", "refused: needs-drums"},
        {"redo", "Document: nothing to redo"},
    };
    std::set<std::string_view> verbs;
    for (const std::string_view form : stepForms()) {
        verbs.insert(form.substr(0, form.find(' ')));
    }
    CHECK(verbs.size() == 180);
    CHECK(verbs.contains("track-icon"));
    for (const std::string_view verb : verbs) {
        CAPTURE(verb);
        Run song = runSteps({"add-track electric-guitar", "append-measures 2", "caret 0 0 0"});
        std::string message;
        Failure failure = Failure::None;
        try {
            runStep(song.doc, verb, song.state);
        } catch (const StepSyntaxError& error) {
            failure = Failure::Syntax;
            message = error.what();
        } catch (const std::exception& error) {
            failure = Failure::Rejected;
            message = error.what();
        }
        if (run.contains(verb)) {
            CHECK(failure == Failure::None);
        } else if (verb == "lock-breaks") {
            // It lays the song out with the music font the edit subcommand
            // gives the run, and a run without one cannot.
            CHECK(failure == Failure::Rejected);
        } else if (const auto found = rejected.find(verb); found != rejected.end()) {
            CHECK(failure == Failure::Rejected);
            CHECK(message == found->second);
        } else {
            const auto later = missingLater.find(verb);
            CHECK(failure == Failure::Syntax);
            CHECK(message == (later != missingLater.end()
                                  ? std::string(later->second)
                                  : std::format("{}: missing argument 1", verb)));
        }
    }
}

TEST_CASE("Edit steps: what a step reports lasts until a step of its kind runs again",
          "[cli][edit]") {
    // The edit subcommand prints what the last reset-layout cleared, what the
    // last fill-rests filled and what the last fretting moved, however many
    // steps came after it.
    Run run = runSteps({"add-track electric-guitar", "append-measures 2", "caret 0 0 0", "fret 3"});
    CHECK_FALSE(run.state.cleared);
    CHECK_FALSE(run.state.restsFilled);
    CHECK_FALSE(run.state.fretted);

    runStep(run.doc, "measure-spacing 0 150", run.state);
    runStep(run.doc, "reset-layout 0 1 all", run.state);
    REQUIRE(run.state.cleared);
    CHECK(run.state.cleared->spacing == 1);
    CHECK(run.state.cleared->room == 0);
    CHECK(run.state.cleared->breaks == 0);
    runStep(run.doc, "fill-rests 0 0", run.state);
    REQUIRE(run.state.restsFilled);
    CHECK(run.state.restsFilled->filled == 1);
    CHECK(run.state.restsFilled->left == 0);
    // Reported even when it moves nothing, and so is a reset that clears nothing.
    runStep(run.doc, "fretting", run.state);
    REQUIRE(run.state.fretted);
    CHECK(run.state.fretted->moved == 0);

    // Other steps, an undo among them, leave each report as it was.
    runStep(run.doc, "fret 5", run.state);
    runStep(run.doc, "undo", run.state);
    REQUIRE(run.state.cleared);
    CHECK(run.state.cleared->spacing == 1);
    REQUIRE(run.state.restsFilled);
    CHECK(run.state.restsFilled->filled == 1);
    CHECK(run.state.fretted);

    // A step of the same kind replaces it, even when it changes nothing.
    const std::size_t undoCount = run.doc.undoCount();
    runStep(run.doc, "reset-layout 0 1 all", run.state);
    runStep(run.doc, "fill-rests 0 1", run.state);
    CHECK(run.doc.undoCount() == undoCount);
    REQUIRE(run.state.cleared);
    CHECK(run.state.cleared->spacing == 0);
    REQUIRE(run.state.restsFilled);
    CHECK(run.state.restsFilled->filled == 0);
}

TEST_CASE("Edit steps: what was copied stays for every paste after it", "[cli][edit]") {
    // The copy step keeps its measures in the run's clipboard: steps after it,
    // an undo among them, leave it, and each paste uses it again.
    Run run = runSteps({"add-track electric-guitar", "append-measures 3", "caret 0 0 0", "fret 3",
                        "copy 0 1", "caret 0 1 0", "fret 7", "undo", "paste 1", "paste 2"});
    const Song& song = run.doc.song();
    CHECK(song.track(0).staff(0).measure(1) == song.track(0).staff(0).measure(0));
    CHECK(song.track(0).staff(0).measure(2) == song.track(0).staff(0).measure(0));
}

TEST_CASE("Edit steps: the song's tempo keeps the beat it counts in", "[cli][edit]") {
    // ADR-0042: in 6/8 counted in dotted quarters, "tempo" and "tempo-from 0"
    // set the dotted quarters a minute, as the app's measure popup does.
    const ghostnote::core::Duration dottedQuarter(ghostnote::core::NoteValue::Quarter, 1);
    Song song;
    song.appendMeasures(2);
    song.setStartTempo(Tempo(60, dottedQuarter));
    Document doc(song);
    StepState state;
    runStep(doc, "tempo 80", state);
    CHECK(doc.song().startTempo() == Tempo(80, dottedQuarter));
    runStep(doc, "tempo-from 0 70", state);
    CHECK(doc.song().startTempo() == Tempo(70, dottedQuarter));
    CHECK(doc.song().measureHeader(0).tempoChanges.empty());
    runStep(doc, "tempo-from 0 none", state); // the first measure always has one
    CHECK(doc.song().startTempo() == Tempo(70, dottedQuarter));
}

TEST_CASE("Edit steps: the input duration follows the beat the caret moves to", "[cli][edit]") {
    using ghostnote::core::Duration;
    using ghostnote::core::NoteValue;
    Run run = runSteps({"add-track electric-guitar", "append-measures 2", "duration 8", "fret 3",
                        "right", "duration 2", "fret 5"});
    CHECK(run.state.session.input() == Duration(NoteValue::Half));
    // Back on the eighth, typing uses eighths again, as the app's keys do.
    runStep(run.doc, "left", run.state);
    CHECK(run.state.session.input() == Duration(NoteValue::Eighth));
    runStep(run.doc, "insert-rest", run.state);
    const auto& beats = run.doc.song().track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() == 3);
    CHECK(beats[0].isRest());
    CHECK(beats[0].duration == Duration(NoteValue::Eighth));

    // A caret step follows the beat it names too, and the free slot leaves
    // the input as it was.
    runStep(run.doc, "caret 0 0 2", run.state);
    CHECK(run.state.session.input() == Duration(NoteValue::Half));
    runStep(run.doc, "next-measure", run.state);
    CHECK(run.state.session.input() == Duration(NoteValue::Half));
    runStep(run.doc, "fret 7", run.state);
    CHECK(run.doc.song().track(0).staff(0).measure(1).voices[0].beats.at(0).duration ==
          Duration(NoteValue::Half));
}

TEST_CASE("Edit steps: the caret is inside the song after every step", "[cli][edit]") {
    using ghostnote::core::Caret;
    Run run = runSteps({"add-track electric-guitar", "append-measures 3", "caret 0 2 0", "fret 3",
                        "remove-measures 1 2"});
    CHECK(run.state.session.caret() == Caret{});
    runStep(run.doc, "undo", run.state);
    runStep(run.doc, "caret 0 2 0", run.state);
    CHECK(run.state.session.caret() == Caret{.measure = 2});
    // A caret the song does not have is refused, and the caret stays.
    CHECK(failureOf(run, "caret 0 9 0") == Failure::Rejected);
    CHECK(failureOf(run, "caret 0 2 5") == Failure::Rejected);
    CHECK(run.state.session.caret() == Caret{.measure = 2});
}

TEST_CASE("Edit steps: a song with no place for a caret refuses the entry steps", "[cli][edit]") {
    Run run = runSteps({});
    for (const std::string_view step : {"right", "voice 2", "duration 8", "fret 3", "delete"}) {
        INFO(step);
        CHECK(failureOf(run, step) == Failure::Rejected);
    }
    CHECK_FALSE(run.doc.canUndo());
}

TEST_CASE("Edit steps: a strum says how it goes and the marks of a beat go on and off",
          "[cli][edit]") {
    using namespace ghostnote::core;
    Run run = runSteps({"add-track electric-guitar", "append-measures 1", "fret 5", "string down",
                        "fret 5", "strum up arpeggio 90 25", "golpe on", "stress fp", "fade out"});
    const auto effects = [&run] {
        return run.doc.song().track(0).staff(0).measure(0).voices[0].beats[0].effects;
    };
    CHECK(effects().strum == Strum::Up);
    CHECK(effects().strumStyle == StrumStyle::Arpeggio);
    CHECK(effects().strumTiming == StrumTiming{.ticks = 90, .before = 25});
    CHECK(effects().golpe);
    CHECK(effects().stress == Stress::Fortepiano);
    CHECK(effects().fade == Fade::Out);
    for (const std::string_view step : {"strum none", "golpe none", "stress none", "fade none"}) {
        runStep(run.doc, step, run.state);
    }
    CHECK(effects() == BeatEffects{});
    CHECK(failureOf(run, "strum down brush 481") == Failure::Syntax);
    CHECK(failureOf(run, "strum down loudly") == Failure::Syntax);
    CHECK(failureOf(run, "fade sideways") == Failure::Syntax);
}

TEST_CASE("Edit steps: a track takes another name, or none", "[cli][edit]") {
    Run run = runSteps({"add-track electric-guitar", "add-track electric-bass",
                        "rename-track 1 Bass, with a pick"});
    CHECK(run.doc.song().track(1).name() == "Bass, with a pick");
    CHECK(run.doc.undoName() == "Rename track");
    // The name it has adds no undo step.
    const std::size_t steps = run.doc.undoCount();
    runStep(run.doc, "rename-track 1 Bass, with a pick", run.state);
    CHECK(run.doc.undoCount() == steps);
    runStep(run.doc, "rename-track 1", run.state);
    CHECK(run.doc.song().track(1).name().empty());
    CHECK(failureOf(run, "rename-track 2 Nobody") == Failure::Rejected);
    CHECK(failureOf(run, "rename-track") == Failure::Syntax);
    runStep(run.doc, "short-name 1 Bs.", run.state);
    CHECK(run.doc.song().track(1).shortName() == "Bs.");
    runStep(run.doc, "short-name 1", run.state);
    CHECK(run.doc.song().track(1).shortName().empty());
    CHECK(failureOf(run, "short-name 2 Bs.") == Failure::Rejected);
    runStep(run.doc, "track-icon 1 bass_body_jazz", run.state);
    CHECK(run.doc.song().track(1).icon() == "bass_body_jazz");
    runStep(run.doc, "track-icon 1", run.state);
    CHECK(run.doc.song().track(1).icon().empty());
    CHECK(failureOf(run, "track-icon 2 missing") == Failure::Rejected);
    runStep(run.doc, "playing-style 1 slap", run.state);
    CHECK(run.doc.song().track(1).playingStyle() == PlayingStyle::Slap);
    runStep(run.doc, "playing-style 1 auto", run.state);
    CHECK(run.doc.song().track(1).playingStyle() == PlayingStyle::Auto);
    CHECK(failureOf(run, "playing-style 1 clawhammer") == Failure::Rejected);
    CHECK(failureOf(run, "playing-style 1 fast") == Failure::Syntax);
    CHECK(failureOf(run, "playing-style 1 drummer") == Failure::Syntax);
    CHECK(failureOf(run, "playing-style 2 pick") == Failure::Rejected);
    CHECK(run.doc.song().track(0).variedTakes());
    runStep(run.doc, "vary-takes 0 off", run.state);
    CHECK_FALSE(run.doc.song().track(0).variedTakes());
    runStep(run.doc, "undo", run.state);
    CHECK(run.doc.song().track(0).variedTakes());
    CHECK(failureOf(run, "vary-takes 0 maybe") == Failure::Syntax);
    CHECK(failureOf(run, "vary-takes 2 off") == Failure::Rejected);
    CHECK_FALSE(run.doc.song().track(0).doubled());
    runStep(run.doc, "doubled 0 on", run.state);
    CHECK(run.doc.song().track(0).doubled());
    runStep(run.doc, "undo", run.state);
    CHECK_FALSE(run.doc.song().track(0).doubled());
    CHECK(failureOf(run, "doubled 0 maybe") == Failure::Syntax);
    CHECK(failureOf(run, "doubled 2 on") == Failure::Rejected);
    runStep(run.doc, "mix 0 0.5 -0.25 mono", run.state);
    CHECK(run.doc.song().track(0).mix() ==
          ghostnote::core::TrackMix{.volume = 0.5, .pan = -0.25, .mono = true});
    runStep(run.doc, "undo", run.state);
    CHECK_FALSE(run.doc.song().track(0).mix().mono);
    CHECK(failureOf(run, "mix 0 0.5 0 stereo") == Failure::Syntax);
    CHECK_FALSE(run.doc.song().track(0).humanTouch());
    runStep(run.doc, "human-touch 0 on", run.state);
    CHECK(run.doc.song().track(0).humanTouch());
    runStep(run.doc, "undo", run.state);
    CHECK_FALSE(run.doc.song().track(0).humanTouch());
    CHECK(failureOf(run, "human-touch 0 maybe") == Failure::Syntax);
    CHECK(failureOf(run, "human-touch 0 on now") == Failure::Syntax);
    CHECK(failureOf(run, "human-touch 2 on") == Failure::Rejected);
    CHECK_FALSE(run.doc.song().track(0).smartArticulations());
    runStep(run.doc, "smart-articulations 0 on", run.state);
    CHECK(run.doc.song().track(0).smartArticulations());
    runStep(run.doc, "undo", run.state);
    CHECK_FALSE(run.doc.song().track(0).smartArticulations());
    CHECK(failureOf(run, "smart-articulations 0 maybe") == Failure::Syntax);
    CHECK(failureOf(run, "smart-articulations 2 on") == Failure::Rejected);
}

namespace {

/// `tracks` guitar tracks of `measures` measures, eight eighth notes of two
/// strings in each.
Song guitarTracks(int tracks, std::size_t measures) {
    using namespace ghostnote::core;
    Song song;
    const auto* preset = findInstrumentPreset("electric-guitar");
    for (int t = 0; t < tracks; ++t) {
        song.addTrack(Track::fromPreset(*preset));
    }
    song.appendMeasures(measures);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        Staff& staff = song.track(t).staff(0);
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            auto& beats = staff.measure(m).voices[0].beats;
            for (int b = 0; b < 8; ++b) {
                beats.push_back(
                    Beat{.duration = Duration(NoteValue::Eighth),
                         .notes = {staff.frettedNote(6, b % 5), staff.frettedNote(5, b % 5)}});
            }
        }
    }
    return song;
}

/// The measures a system break comes before in `breaks`.
std::vector<std::size_t>
systemStarts(const std::vector<std::pair<std::size_t, ghostnote::core::Break>>& breaks) {
    std::vector<std::size_t> starts;
    for (const auto& [measure, kind] : breaks) {
        if (kind == ghostnote::core::Break::System) {
            starts.push_back(measure);
        }
    }
    return starts;
}

} // namespace

// lock-breaks keeps the systems as the view of the tracks shows them: the
// view of many tracks lays them out at a smaller staff space (ADR-0171), so
// more measures share a system there than on a part's pages (ADR-0243).
TEST_CASE("Edit steps: lock-breaks locks the systems the view of its tracks shows", "[cli][edit]") {
    using ghostnote::core::Break;
    using ghostnote::core::LayoutScope;
    const Song song = guitarTracks(8, 48);
    const auto metadata = std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.json";
    const auto font = ghostnote::notation::EngravingFont::fromMetadataFile(metadata);
    REQUIRE(font);
    std::vector<std::size_t> every(song.trackCount());
    std::iota(every.begin(), every.end(), std::size_t{0});
    const auto staves =
        ghostnote::notation::selectTracks(song, every, ghostnote::notation::TrackView::Both);
    const ghostnote::notation::FittedPages view =
        ghostnote::notation::layoutView(song, staves, *font, song.layoutSettings());
    const std::vector<std::size_t> shown =
        systemStarts(ghostnote::notation::lockedBreaks(view.pages, 0, song.measureCount()));
    // At the song's own staff space the systems break elsewhere.
    REQUIRE(view.staffSpace < song.layoutSettings().staffSpace);
    REQUIRE(systemStarts(ghostnote::notation::lockedBreaks(
                ghostnote::notation::layoutPages(
                    song, staves, *font, ghostnote::notation::pageOptions(song.layoutSettings())),
                0, song.measureCount())) != shown);

    Run run{.doc = Document(song), .state = {}};
    run.state.fontMetadata = metadata;
    runStep(run.doc, "lock-breaks", run.state);
    const auto& locked = run.doc.song().measureLayouts(LayoutScope::song());
    REQUIRE(locked);
    std::vector<std::size_t> starts;
    for (std::size_t m = 0; m < locked->size(); ++m) {
        if ((*locked)[m].breakBefore == Break::System) {
            starts.push_back(m);
        }
    }
    CHECK(starts == shown);
}

TEST_CASE("Edit steps: tempo with a beat updates an offset-0 change at measure 0", "[cli][edit]") {
    using ghostnote::core::Duration;
    using ghostnote::core::NoteValue;
    const Duration dottedQuarter(NoteValue::Quarter, 1);
    const Duration dottedEighth(NoteValue::Eighth, 1);

    Run run = runSteps(
        {"add-track electric-guitar", "append-measures 3", "tempo-from 1 90", "remove-measures 0"});
    REQUIRE(run.doc.song().tempoAt(0) == Tempo(90));
    // It is the song's tempo from then on, with no change written over it.
    runStep(run.doc, "tempo 120 beat 4.", run.state);
    CHECK(run.doc.song().tempoAt(0) == Tempo(120, dottedQuarter));
    CHECK(run.doc.song().startTempo() == Tempo(120, dottedQuarter));
    CHECK(run.doc.song().measureHeader(0).tempoChanges.empty());
    CHECK(run.doc.undoName() == "Change tempo");

    const std::size_t afterDotted = run.doc.undoCount();
    runStep(run.doc, "tempo 120 beat 4.", run.state);
    CHECK(run.doc.undoCount() == afterDotted);

    // The same number in another beat is another tempo.
    runStep(run.doc, "tempo 120 beat 4", run.state);
    CHECK(run.doc.song().tempoAt(0) == Tempo(120));
    CHECK(run.doc.undoCount() == afterDotted + 1);

    runStep(run.doc, "tempo-from 0 100 beat 8.", run.state);
    CHECK(run.doc.song().tempoAt(0) == Tempo(100, dottedEighth));
    const std::size_t afterEighth = run.doc.undoCount();
    runStep(run.doc, "tempo-from 0 100 beat 8.", run.state);
    CHECK(run.doc.undoCount() == afterEighth);
}

TEST_CASE("Edit steps: no-op steps leave undo count at zero and the document unmodified",
          "[cli][edit]") {
    Run run = runSteps({"add-track electric-guitar", "add-track drum-kit", "append-measures 2",
                        "title Etude", "rename-track 0 Guitar", "note 0 1 6 3 1"});
    run.doc.markSaved();

    // Reconstruct a clean saved document at undo count 0 to verify undo.count == 0.
    Run clean{.doc = Document(run.doc.song()), .state = {}};
    clean.doc.markSaved();
    REQUIRE(clean.doc.undoCount() == 0);
    REQUIRE_FALSE(clean.doc.isModified());

    for (const std::string_view step :
         {"title Etude", "credit title Etude", "rename-track 0 Guitar", "program 0 27",
          "mix 0 0.8 0", "tempo 120", "tempo 120 beat 4", "tempo-from 0 120", "tempo-from 0 none",
          "insert-measures 0 0", "insert-measures 2 0", "append-measures 0", "remove-measures 0 0",
          "remove-measures 2 0", "fill 0 0", "fill 0 1"}) {
        CAPTURE(step);
        runStep(clean.doc, step, clean.state);
        CHECK(clean.doc.undoCount() == 0);
        CHECK_FALSE(clean.doc.isModified());
    }

    // Invalid bounds and drum programs still reject cleanly, even with count 0 or equal program.
    const std::string drumSame =
        std::format("program 1 {}", clean.doc.song().track(1).instrument().midiProgram);
    const std::array<std::string_view, 6> rejected{
        drumSame,
        "program 0 128",
        "insert-measures 9 0",
        "remove-measures 9 0",
        "remove-measures 1 5",
        "mix 0 1.5 0",
    };
    for (const std::string_view bad : rejected) {
        CAPTURE(bad);
        CHECK(failureOf(clean, bad) == Failure::Rejected);
    }
    CHECK(clean.doc.undoCount() == 0);
    CHECK_FALSE(clean.doc.isModified());
}

TEST_CASE("Edit steps: piano roll steps edit notes, shift strings, and leave no-ops undo-free",
          "[cli][edit][piano-roll]") {
    Run run = runSteps({"add-track electric-guitar", "add-track piano", "append-measures 2"});

    // Add note by pitch name on guitar with string option, then MIDI integer on piano staff 1.
    runStep(run.doc, "roll-add 0 0 0 E3 4 string 5", run.state);
    CHECK(run.doc.undoName() == "Add note");
    runStep(run.doc, "roll-add 1 0 1/2 48 4 voice 2 staff 1", run.state);
    CHECK(run.doc.song()
              .track(1)
              .staff(1)
              .measure(0)
              .voices[1]
              .beats[1]
              .notes[0]
              .pitch.midiNumber() == 48);

    // Move and resize on guitar, then no-ops leave undo count unchanged.
    runStep(run.doc, "roll-move 0 0 0 0 0 1/4 G3", run.state);
    CHECK(run.doc.undoName() == "Move note");
    runStep(run.doc, "roll-length 0 0 1 0 2", run.state);
    CHECK(run.doc.undoName() == "Resize note");

    const std::size_t undoBeforeNoop = run.doc.undoCount();
    runStep(run.doc, "roll-move 0 0 1 0 0 1/4 G3", run.state);
    runStep(run.doc, "roll-length 0 0 1 0 2", run.state);
    CHECK(run.doc.undoCount() == undoBeforeNoop);

    // shift-string operates at session caret and updates caret.string.
    runStep(run.doc, "caret 0 0 1 5", run.state);
    runStep(run.doc, "shift-string up", run.state);
    CHECK(run.doc.undoName() == "Move note to another string");
    CHECK(run.state.session.caret().string == 4);
    runStep(run.doc, "shift-string down", run.state);
    CHECK(run.state.session.caret().string == 5);

    // Remove leaves rests in place.
    runStep(run.doc, "roll-remove 0 0 1 0", run.state);
    CHECK(run.doc.undoName() == "Delete note");
    CHECK(run.doc.song().track(0).staff(0).measure(0).voices[0].beats[1].isRest());

    // Refusals and syntax errors.
    CHECK(failureOf(run, "roll-add 0 0 0 128 4") == Failure::Rejected);
    CHECK(failureOf(run, "roll-remove 0 0 1 0") == Failure::Rejected);
    CHECK(failureOf(run, "shift-string sideways") == Failure::Syntax);
    CHECK(failureOf(run, "roll-add 0 0 0 C4 4 voice 5") == Failure::Syntax);
    CHECK(failureOf(run, "roll-add 0 0 0 H4 4") == Failure::Syntax);
}

TEST_CASE("Edit steps: velocity sets explicit values, relative offsets, and dynamic resets",
          "[cli][edit][velocity]") {
    using ghostnote::core::NoteVelocity;
    using ghostnote::core::VelocityMode;

    Run run =
        runSteps({"add-track electric-guitar", "append-measures 1", "caret 0 0 0 6", "fret 3"});
    const auto noteVel = [&]() {
        return run.doc.song()
            .track(0)
            .staff(0)
            .measure(0)
            .voices[0]
            .beats[0]
            .notes[0]
            .effects.velocity;
    };

    runStep(run.doc, "velocity 110", run.state);
    CHECK(run.doc.undoName() == "Change note velocity");
    CHECK(noteVel() == NoteVelocity{.mode = VelocityMode::Value, .value = 110});

    // No-op leaves undo count unchanged.
    const std::size_t after110 = run.doc.undoCount();
    runStep(run.doc, "velocity 110", run.state);
    CHECK(run.doc.undoCount() == after110);

    runStep(run.doc, "velocity +15", run.state);
    CHECK(noteVel() == NoteVelocity{.mode = VelocityMode::Offset, .value = 15});

    runStep(run.doc, "velocity -10", run.state);
    CHECK(noteVel() == NoteVelocity{.mode = VelocityMode::Offset, .value = -10});

    runStep(run.doc, "velocity +0", run.state);
    CHECK(noteVel() == NoteVelocity{.mode = VelocityMode::Offset, .value = 0});

    runStep(run.doc, "velocity dynamic", run.state);
    CHECK(noteVel() == NoteVelocity{});

    const std::size_t afterDyn = run.doc.undoCount();
    runStep(run.doc, "velocity dynamic", run.state);
    CHECK(run.doc.undoCount() == afterDyn);

    // Syntax failures and invalid ranges.
    for (const std::string_view bad :
         {"velocity 0", "velocity 128", "velocity +128", "velocity -128", "velocity +",
          "velocity -", "velocity +-5", "velocity loud", "velocity 110 extra"}) {
        CAPTURE(bad);
        CHECK(failureOf(run, bad) == Failure::Syntax);
    }

    // Nothing at caret warns and leaves song/undo unchanged (ADR-0123).
    runStep(run.doc, "caret 0 0 0 1", run.state);
    runStep(run.doc, "velocity 90", run.state);
    CHECK(run.doc.undoCount() == afterDyn);
}

TEST_CASE("Edit steps: timing sets start offsets, played lengths, and resets to written",
          "[cli][edit][timing]") {
    using ghostnote::core::NoteTiming;

    Run run =
        runSteps({"add-track electric-guitar", "append-measures 1", "caret 0 0 0 6", "fret 3"});
    const auto noteTiming = [&]() {
        return run.doc.song()
            .track(0)
            .staff(0)
            .measure(0)
            .voices[0]
            .beats[0]
            .notes[0]
            .effects.timing;
    };

    runStep(run.doc, "timing start +120", run.state);
    CHECK(run.doc.undoName() == "Change note timing");
    CHECK(noteTiming() == NoteTiming{.startOffset = 120, .playedLength = 0});

    // No-op leaves undo count unchanged.
    const std::size_t afterStart = run.doc.undoCount();
    runStep(run.doc, "timing start +120", run.state);
    CHECK(run.doc.undoCount() == afterStart);

    // timing length preserves startOffset.
    runStep(run.doc, "timing length 480", run.state);
    CHECK(noteTiming() == NoteTiming{.startOffset = 120, .playedLength = 480});

    // timing start preserves playedLength.
    runStep(run.doc, "timing start -60", run.state);
    CHECK(noteTiming() == NoteTiming{.startOffset = -60, .playedLength = 480});

    // timing length written resets playedLength while preserving startOffset.
    runStep(run.doc, "timing length written", run.state);
    CHECK(noteTiming() == NoteTiming{.startOffset = -60, .playedLength = 0});

    // timing start 0 resets startOffset while preserving playedLength.
    runStep(run.doc, "timing length 960", run.state);
    runStep(run.doc, "timing start 0", run.state);
    CHECK(noteTiming() == NoteTiming{.startOffset = 0, .playedLength = 960});

    // timing written resets both.
    runStep(run.doc, "timing start +30", run.state);
    runStep(run.doc, "timing written", run.state);
    CHECK(noteTiming() == NoteTiming{});

    const std::size_t afterReset = run.doc.undoCount();
    runStep(run.doc, "timing written", run.state);
    CHECK(run.doc.undoCount() == afterReset);

    // Tied continuation preserves attack's other field when updating one component.
    runStep(run.doc, "timing start +90", run.state);
    runStep(run.doc, "caret 0 0 1 6", run.state);
    runStep(run.doc, "fret 3", run.state);
    runStep(run.doc, "effect tie", run.state);
    runStep(run.doc, "timing length 720", run.state);
    CHECK(noteTiming() == NoteTiming{.startOffset = 90, .playedLength = 720});
    CHECK(run.doc.song().track(0).staff(0).measure(0).voices[0].beats[1].notes[0].effects.timing ==
          NoteTiming{});

    // Syntax failures and invalid ranges.
    for (const std::string_view bad :
         {"timing", "timing foo", "timing written extra", "timing start", "timing start +7681",
          "timing start -7681", "timing start +", "timing start +-5", "timing start fast",
          "timing start 10 extra", "timing length", "timing length 0", "timing length 61441",
          "timing length -10", "timing length fast", "timing length 480 extra"}) {
        CAPTURE(bad);
        CHECK(failureOf(run, bad) == Failure::Syntax);
    }

    // Nothing at caret warns and leaves undo unchanged.
    const std::size_t beforeMiss = run.doc.undoCount();
    runStep(run.doc, "caret 0 0 0 1", run.state);
    runStep(run.doc, "timing start +40", run.state);
    CHECK(run.doc.undoCount() == beforeMiss);
}

TEST_CASE("Edit steps: a word the step does not take is refused, not ignored", "[cli][edit]") {
    Run run = runSteps({"add-track electric-guitar", "add-track piano", "append-measures 2"});
    const Song before = run.doc.song();

    CHECK_THROWS_MATCHES(runStep(run.doc, "remove-track 1 2", run.state), StepSyntaxError,
                         Message("remove-track: unexpected 2"));
    // The word too many is the one named, not one that was right.
    CHECK_THROWS_MATCHES(runStep(run.doc, "barline 0 double single", run.state), StepSyntaxError,
                         Message("barline: unexpected single"));
    CHECK_THROWS_MATCHES(runStep(run.doc, "tempo 120 beat 4 8", run.state), StepSyntaxError,
                         Message("tempo: unexpected 8"));
    for (const std::string_view step :
         {"append-measures 1 3", "append-measures 1 nan", "time 0 3/4 zzz", "rest 0 0 4 banana",
          "fill 0 0 0", "caret 0 0 0 1 1", "right 2", "delete 1", "harmonic natural 12",
          "grace flam 8", "grace 2 32 on 1", "grace 2 8 16", "grace 2 on on", "undo 2",
          "save now"}) {
        CAPTURE(step);
        CHECK(failureOf(run, step) == Failure::Syntax);
    }
    // Nothing was done on the way to the refusal.
    CHECK(run.doc.song() == before);
}

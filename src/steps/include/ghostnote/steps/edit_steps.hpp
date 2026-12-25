// SPDX-License-Identifier: AGPL-3.0-or-later
// The steps of `ghostnote-cli edit`: each declared once in a table of
// edit_steps.cpp (ADR-0218), parsed and run against a document as an undoable
// edit (ADR-0005). The edit subcommand reads them from its arguments and prints
// the result; tests run them directly. See ADR-0452 for its dependencies.
#pragma once

#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/edit_session.hpp>
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/steps/values.hpp>

#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::notation {
class EngravingFont;
}

namespace ghostnote::steps {

/// A step that is not well formed (as opposed to one the song rejects): the
/// edit subcommand exits with 2 for it and with 1 for any other exception.
/// It says how to put the step right (ADR-0230): the words allowed where it
/// has another, and the step's forms.
class StepSyntaxError : public std::invalid_argument {
public:
    explicit StepSyntaxError(const std::string& message, std::vector<std::string> valid = {},
                             std::string hint = {})
        : std::invalid_argument(message), valid_(std::move(valid)), hint_(std::move(hint)) {}

    /// What reading a value from the step's words found wrong.
    explicit StepSyntaxError(const Failure& failure)
        : StepSyntaxError(failure.message, failure.valid, failure.hint) {}

    /// The words allowed where the step has another, or, where they are many
    /// (the verbs), the nearest of them; empty when no word was wrong.
    [[nodiscard]] const std::vector<std::string>& valid() const noexcept { return valid_; }

    /// How the step is written: its forms as the help lists them, then what
    /// else would put it right ("<notes> are open strings..."); runStep() puts
    /// the forms first.
    [[nodiscard]] const std::string& hint() const noexcept { return hint_; }
    void setHint(std::string hint) { hint_ = std::move(hint); }

private:
    std::vector<std::string> valid_;
    std::string hint_;
};

/// What a run of steps carries from one step to the next.
struct StepState {
    /// Keyboard entry across steps (ADR-0021): the caret and the input
    /// duration, in the session the app's keys use too (ADR-0127).
    core::EditSession session;
    /// What the last copy step copied. The copy and paste steps name their
    /// measures and tracks, so they do not use the session's selection.
    core::MeasureClip clipboard;
    /// Songs open beside the one edited, numbered from 1, that a copy step
    /// copies from with `from <song>` (ADR-0160).
    std::vector<core::Song> sources;
    /// The SMuFL metadata of the music font the steps that lay the song out
    /// (lock-breaks) use; the edit subcommand sets the one shipped with it.
    std::filesystem::path fontMetadata;
    const notation::EngravingFont* font = nullptr;
    /// The player's presets folder, when the steps may use their own defaults
    /// (ADR-0457): effect-reset and block-reset put an effect of a kind that
    /// has one back to it, unless the step says `factory`. Empty (the steps
    /// of a chat, a script that gave none): the kind's own values.
    std::filesystem::path presets;
    std::vector<std::string> warnings{};
    /// What the last reset-layout step cleared, which edit reports.
    std::optional<core::LayoutAdjustmentCount> cleared;
    /// How many short voices the last fill-rests step filled, and how many it
    /// left short because rests cannot write their gap; edit reports them.
    struct RestsFilled {
        std::size_t filled = 0;
        std::size_t left = 0;
    };
    std::optional<RestsFilled> restsFilled;
    /// How many notes the last fretting step moved, and how the hand moved
    /// over them before and after (ADR-0196); edit reports them.
    struct Fretted {
        std::size_t moved = 0;
        core::HandMoves before;
        core::HandMoves after;
    };
    std::optional<Fretted> fretted;
};

enum class StepEffect { Edit, Undo, Redo, Save };
struct StepAccess {
    StepEffect effect = StepEffect::Edit;
    std::string path{};
    bool usesSources = false;
    /// How many measures insert-measures or append-measures says to add; none
    /// for another step. So a caller can refuse a count before the edit runs.
    std::optional<std::size_t> measuresAdded{};
};
/// Uses the step parser itself. No files are opened and no edit is made.
[[nodiscard]] StepAccess stepAccess(std::string_view text);

/// Every form of step runStep() runs, from the steps' declarations in their
/// order, as the edit subcommand's help lists them: the verb, then what it
/// takes ("time <m> <N/D>"). A step whose verb no form starts with is unknown.
[[nodiscard]] std::span<const std::string_view> stepForms() noexcept;

/// Every verb runStep() knows, in the order of the declarations.
[[nodiscard]] std::span<const std::string_view> stepVerbs() noexcept;

/// A section of the steps' help (ADR-0232): `edit --help SECTION` prints its
/// steps' forms and what they share, `edit --help` the sections and their
/// verbs. Each step is in one section, declared with it.
struct StepSection {
    std::string_view name;
    std::string_view about;              // what its steps do, a line
    std::string_view notes;              // how they count, what they share
    std::vector<std::string_view> verbs; // in the order of the declarations
    std::vector<std::string_view> forms; // the same
};

/// Every section, in the order the help names them; the last, notation, has
/// no step: it is the measure the write step takes.
[[nodiscard]] const std::vector<StepSection>& stepSections();

/// Runs one step, its words separated by spaces ("repeat 1 end 3"), on `doc`,
/// then brings the caret back into the song. Throws StepSyntaxError for a
/// malformed step, its hint the step's forms (or, for an unknown verb, where
/// the steps are listed, its valid() the nearest verbs), and what the song's
/// edits throw for one it rejects.
void runStep(core::Document& doc, std::string_view text, StepState& state);

} // namespace ghostnote::steps

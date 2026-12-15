// SPDX-License-Identifier: AGPL-3.0-or-later
// Per-string open-tuning editor session, keyboard row navigation, audition
// helpers, staged Apply/Cancel and validated paste (Milestone 9D, IT-06).
#pragma once

#include <ghostnote/core/names.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/tuning.hpp>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// String ordering assumed when pasting whitespace-separated pitch text.
enum class StringPasteOrder {
    LowestToHighest,
    HighestToLowest,
};

template <>
struct EnumNames<StringPasteOrder> {
    static constexpr std::array<std::string_view, 2> kNames{{
        "lowest-to-highest",
        "highest-to-lowest",
    }};
};
static_assert(namesEnd(StringPasteOrder::HighestToLowest));

/// One numbered physical string row in the editor (1 = top tab line .. N = lowest).
struct OpenStringRow {
    int stringNumber = 1;
    Pitch pitch{};
    bool modified = false;

    friend bool operator==(const OpenStringRow&, const OpenStringRow&) = default;
};

/// Result of validating and pasting open-string text.
struct OpenStringPasteResult {
    bool ok = false;
    std::string error{};
};

/// Stateful per-string tuning editor: edits are staged without mutating
/// `originalTuning()` until apply(), partial/malformed pastes leave every row
/// untouched, and physical string order 1..N is preserved even when pitches cross.
class OpenStringEditorSession {
public:
    explicit OpenStringEditorSession(const Tuning& tuning = Tuning::standardGuitar());

    /// Resets the session from `tuning` (`stringCount()` rows, focus on string 1).
    void open(const Tuning& tuning);

    [[nodiscard]] int stringCount() const noexcept { return static_cast<int>(staged_.size()); }
    [[nodiscard]] const Tuning& originalTuning() const noexcept { return originalTuning_; }
    [[nodiscard]] Tuning stagedTuning() const;
    [[nodiscard]] bool hasStagedChanges() const noexcept;
    [[nodiscard]] int focusedString() const noexcept { return focusedString_; }

    /// Returns rows in physical string order (1..stringCount()), never sorted by pitch.
    [[nodiscard]] std::vector<OpenStringRow> rows() const;

    bool setStringPitch(int stringNumber, Step step, int alter, int octave);
    bool setStringStep(int stringNumber, Step step);
    bool setStringAlter(int stringNumber, int alter);
    bool setStringOctave(int stringNumber, int octave);
    bool stepSemitones(int stringNumber, int semitones,
                       SpellingPreference preference = SpellingPreference::Sharps);

    bool setFocusedString(int stringNumber) noexcept;
    int focusNextString() noexcept;
    int focusPreviousString() noexcept;

    [[nodiscard]] std::optional<Pitch> auditionPitch(int stringNumber) const noexcept;
    [[nodiscard]] std::optional<int> auditionMidi(int stringNumber, int capo = 0) const noexcept;

    /// Validates all tokens and exact string count before mutating any row.
    [[nodiscard]] OpenStringPasteResult pasteText(std::string_view text, StringPasteOrder order);

    /// Commits staged pitches as the new `originalTuning()` and returns it.
    Tuning apply();

    /// Discards staged changes and restores `originalTuning()`.
    void cancel();

private:
    bool validString(int stringNumber) const noexcept;

    Tuning originalTuning_ = Tuning::standardGuitar();
    std::vector<Pitch> staged_{};
    int focusedString_ = 1;
};

} // namespace ghostnote::core

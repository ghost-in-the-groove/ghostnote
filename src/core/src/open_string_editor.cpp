// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/open_string_editor.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

namespace {

constexpr bool isAsciiSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

constexpr int stepSemitoneOffset(Step step) noexcept {
    constexpr std::array<int, 7> kOffsets{0, 2, 4, 5, 7, 9, 11};
    return kOffsets[static_cast<std::size_t>(step)];
}

std::optional<Pitch> tryMakePitch(Step step, int alter, int octave) noexcept {
    if (alter < Pitch::kMinAlter || alter > Pitch::kMaxAlter) {
        return std::nullopt;
    }
    const int midi = (octave + 1) * kSemitonesPerOctave + stepSemitoneOffset(step) + alter;
    if (!isMidi(midi)) {
        return std::nullopt;
    }
    return Pitch(step, alter, octave);
}

} // namespace

OpenStringEditorSession::OpenStringEditorSession(const Tuning& tuning) {
    open(tuning);
}

void OpenStringEditorSession::open(const Tuning& tuning) {
    originalTuning_ = tuning;
    staged_.clear();
    staged_.reserve(static_cast<std::size_t>(tuning.stringCount()));
    for (int s = 1; s <= tuning.stringCount(); ++s) {
        staged_.push_back(tuning.openString(s));
    }
    focusedString_ = 1;
}

Tuning OpenStringEditorSession::stagedTuning() const {
    return Tuning(std::span<const Pitch>(staged_.data(), staged_.size()));
}

bool OpenStringEditorSession::hasStagedChanges() const noexcept {
    for (int s = 1; s <= stringCount(); ++s) {
        if (staged_[static_cast<std::size_t>(s - 1)] != originalTuning_.openString(s)) {
            return true;
        }
    }
    return false;
}

std::vector<OpenStringRow> OpenStringEditorSession::rows() const {
    std::vector<OpenStringRow> out;
    out.reserve(staged_.size());
    for (int s = 1; s <= stringCount(); ++s) {
        const Pitch& current = staged_[static_cast<std::size_t>(s - 1)];
        OpenStringRow row;
        row.stringNumber = s;
        row.pitch = current;
        row.modified = (current != originalTuning_.openString(s));
        out.push_back(row);
    }
    return out;
}

bool OpenStringEditorSession::validString(int stringNumber) const noexcept {
    return stringNumber >= 1 && stringNumber <= stringCount();
}

bool OpenStringEditorSession::setStringPitch(int stringNumber, Step step, int alter, int octave) {
    if (!validString(stringNumber)) {
        return false;
    }
    const std::optional<Pitch> candidate = tryMakePitch(step, alter, octave);
    if (!candidate) {
        return false;
    }
    staged_[static_cast<std::size_t>(stringNumber - 1)] = *candidate;
    return true;
}

bool OpenStringEditorSession::setStringStep(int stringNumber, Step step) {
    if (!validString(stringNumber)) {
        return false;
    }
    const Pitch& cur = staged_[static_cast<std::size_t>(stringNumber - 1)];
    return setStringPitch(stringNumber, step, cur.alter(), cur.octave());
}

bool OpenStringEditorSession::setStringAlter(int stringNumber, int alter) {
    if (!validString(stringNumber)) {
        return false;
    }
    const Pitch& cur = staged_[static_cast<std::size_t>(stringNumber - 1)];
    return setStringPitch(stringNumber, cur.step(), alter, cur.octave());
}

bool OpenStringEditorSession::setStringOctave(int stringNumber, int octave) {
    if (!validString(stringNumber)) {
        return false;
    }
    const Pitch& cur = staged_[static_cast<std::size_t>(stringNumber - 1)];
    return setStringPitch(stringNumber, cur.step(), cur.alter(), octave);
}

bool OpenStringEditorSession::stepSemitones(int stringNumber, int semitones,
                                            SpellingPreference preference) {
    if (!validString(stringNumber)) {
        return false;
    }
    const int targetMidi =
        staged_[static_cast<std::size_t>(stringNumber - 1)].midiNumber() + semitones;
    if (!isMidi(targetMidi)) {
        return false;
    }
    staged_[static_cast<std::size_t>(stringNumber - 1)] = Pitch::fromMidi(targetMidi, preference);
    return true;
}

bool OpenStringEditorSession::setFocusedString(int stringNumber) noexcept {
    if (!validString(stringNumber)) {
        return false;
    }
    focusedString_ = stringNumber;
    return true;
}

int OpenStringEditorSession::focusNextString() noexcept {
    focusedString_ = std::min(stringCount(), focusedString_ + 1);
    return focusedString_;
}

int OpenStringEditorSession::focusPreviousString() noexcept {
    focusedString_ = std::max(1, focusedString_ - 1);
    return focusedString_;
}

std::optional<Pitch> OpenStringEditorSession::auditionPitch(int stringNumber) const noexcept {
    if (!validString(stringNumber)) {
        return std::nullopt;
    }
    return staged_[static_cast<std::size_t>(stringNumber - 1)];
}

std::optional<int> OpenStringEditorSession::auditionMidi(int stringNumber,
                                                         int capo) const noexcept {
    if (!validString(stringNumber) || capo < 0 || capo > Tuning::kMaxFret) {
        return std::nullopt;
    }
    const int midi = staged_[static_cast<std::size_t>(stringNumber - 1)].midiNumber() + capo;
    if (!isMidi(midi)) {
        return std::nullopt;
    }
    return midi;
}

OpenStringPasteResult OpenStringEditorSession::pasteText(std::string_view text,
                                                         StringPasteOrder order) {
    std::vector<Pitch> parsed;
    parsed.reserve(static_cast<std::size_t>(stringCount()));
    std::size_t pos = 0;
    while (pos < text.size()) {
        while (pos < text.size() && isAsciiSpace(text[pos])) {
            ++pos;
        }
        const std::size_t start = pos;
        while (pos < text.size() && !isAsciiSpace(text[pos])) {
            ++pos;
        }
        if (start == pos) {
            break;
        }
        const std::string_view token = text.substr(start, pos - start);
        const std::optional<Pitch> pitch = Pitch::parse(token);
        if (!pitch) {
            return OpenStringPasteResult{
                .ok = false,
                .error = "Malformed pitch token '" + std::string(token) + "' in pasted tuning.",
            };
        }
        parsed.push_back(*pitch);
    }

    if (static_cast<int>(parsed.size()) != stringCount()) {
        return OpenStringPasteResult{
            .ok = false,
            .error = "Expected " + std::to_string(stringCount()) + " open string pitches, got " +
                     std::to_string(parsed.size()) + ".",
        };
    }

    if (order == StringPasteOrder::LowestToHighest) {
        std::ranges::reverse(parsed);
    }
    staged_ = std::move(parsed);
    return OpenStringPasteResult{.ok = true, .error = {}};
}

Tuning OpenStringEditorSession::apply() {
    originalTuning_ = stagedTuning();
    return originalTuning_;
}

void OpenStringEditorSession::cancel() {
    open(originalTuning_);
}

} // namespace ghostnote::core

// SPDX-License-Identifier: AGPL-3.0-or-later
// What the window says when something of core or io fails: the one place that
// turns their typed reasons into the interface's language. What an exception
// says is worded in failure_text.cpp, with the QML module's words for an edit;
// the rest in failure_words.cpp, which the models below it use.
#pragma once

#include <ghostnote/core/loss.hpp>
#include <ghostnote/core/personal_library.hpp>

#include <QString>
#include <QStringList>

#include <cstdint>
#include <exception>
#include <span>
#include <string_view>

namespace ghostnote::io {
struct FormatError;
}

namespace ghostnote::app {

/// What was being done when something failed with only words for a reason.
/// The audio output is framed by its own listener.
enum class Attempt : std::uint8_t {
    ReadFile,
    SaveFile,
    DeleteFile,
    OpenInput,
};

/// What to tell the player of `failure`, in the interface's language: the
/// reason it carries by type (core::Refused, core::UnplayableNote,
/// core::RigRefused, a song with no room, a file that could not be read or
/// written), or for the rest a sentence that ends with the English words of
/// what().
[[nodiscard]] QString failureText(const std::exception& failure);

/// What to tell the player of a file a reader refused: its kind of problem in
/// the interface's language. A damaged file keeps the reader's words after it,
/// as they say where the damage is.
[[nodiscard]] QString failureText(const io::FormatError& failure);

/// What could not be done, in the interface's language, then the `words` of
/// whoever tried (the system's, mostly).
[[nodiscard]] QString failureText(Attempt attempt, std::string_view words);

/// Why a personal library kept nothing, in the interface's language. `name` is
/// the one asked for, empty when there is none; `words` are the library's own,
/// shown only for an entry it found not valid.
[[nodiscard]] QString failureText(core::PersonalLibraryError error, const QString& name,
                                  std::string_view words);

/// What a file lost, in the interface's language: each phrase and the words of
/// core that go in it, English for one with no translation. Names of tracks and
/// files stay as they are.
[[nodiscard]] QString lossText(const core::Loss& loss);
[[nodiscard]] QStringList lossTexts(std::span<const core::Loss> losses);

} // namespace ghostnote::app

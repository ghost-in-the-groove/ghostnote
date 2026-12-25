// SPDX-License-Identifier: AGPL-3.0-or-later
// What ScoreDocument and CaretEditor both need: the model's text for the
// interface, and what kind of staff a caret is on.
#pragma once

#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>

#include <QCoreApplication>
#include <QString>

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <string>
#include <string_view>

namespace ghostnote::app {

/// Text of the model, which is UTF-8, as the interface's.
[[nodiscard]] inline QString qstring(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

[[nodiscard]] inline QString workerError(std::exception_ptr failure) {
    try {
        std::rethrow_exception(failure);
    } catch (const std::exception& error) {
        if (*error.what() != '\0') {
            return qstring(error.what());
        }
    } catch (...) {
        // A worker can throw a type without an error message.
    }
    return QCoreApplication::translate("JobLane", "The worker job failed.");
}

/// A pitch's letter and accidentals with music signs: "C♯", "E♭".
[[nodiscard]] inline QString pitchName(const core::Pitch& pitch) {
    constexpr std::string_view kLetters = "CDEFGAB";
    QString text(QChar::fromLatin1(kLetters[static_cast<std::size_t>(pitch.step())]));
    for (int i = 0; i < pitch.alter(); ++i) {
        text += QChar(0x266F);
    }
    for (int i = 0; i > pitch.alter(); --i) {
        text += QChar(0x266D);
    }
    return text;
}

/// With music signs and the octave: "B1", "F♯2", "E♭4". For text a person
/// reads; core's Pitch::toString() is the one that can be parsed back.
[[nodiscard]] inline QString pitchText(const core::Pitch& pitch) {
    return pitchName(pitch) + QString::number(pitch.octave());
}

/// 1 for a whole note, 2 for a half note... 64.
[[nodiscard]] inline int denominatorOf(core::NoteValue value) {
    const auto steps = static_cast<int>(value) - static_cast<int>(core::NoteValue::Whole);
    return steps < 0 ? 0 : 1 << steps;
}

/// A name as the core writes it and the text the interface shows for it,
/// marked for translation.
struct Translation {
    std::string_view key;
    const char* text;
};

/// The text of `key` in `table`, translated in `context`; `fallback` as the
/// core writes it for a name the table lacks.
template <std::size_t N>
[[nodiscard]] QString translated(const char* context, const std::array<Translation, N>& table,
                                 std::string_view key, std::string_view fallback) {
    const auto found = std::ranges::find(table, key, &Translation::key);
    return found == table.end() ? qstring(fallback)
                                : QCoreApplication::translate(context, found->text);
}

/// The name of a key in the interface's language, "F# minor".
[[nodiscard]] inline QString keyName(const core::KeySignature& key) {
    // Core names keys in English ("F# minor"): the tonic is the first word.
    const std::string english = key.toString();
    const QString tonic = qstring(std::string_view(english).substr(0, english.find(' ')));
    return (key.mode() == core::KeyMode::Minor
                ? QCoreApplication::translate("ghostnote::app::ScoreDocument", "%1 minor")
                : QCoreApplication::translate("ghostnote::app::ScoreDocument", "%1 major"))
        .arg(tonic);
}

/// The name of a kit piece or a stroke of core's catalogue (percussion.hpp),
/// translated: the names are literals, listed for it in percussion_editor.cpp.
[[nodiscard]] inline QString drumSoundName(std::string_view name) {
    return QCoreApplication::translate("ghostnote::app::PercussionEditor", name.data());
}

/// Whether the caret's staff has strings, so that digits type frets on it;
/// false for a caret on a track or a staff the song does not have.
[[nodiscard]] inline bool onStrings(const core::Song& song, const core::Caret& caret) {
    if (caret.track >= song.trackCount()) {
        return false;
    }
    const core::Track& track = song.track(caret.track);
    return caret.staff < track.staffCount() && track.staff(caret.staff).isFretted();
}

/// Whether the caret is on a drum staff, where its string is a lane
/// (ADR-0035); false for a caret on a track or a staff the song does not have.
[[nodiscard]] inline bool onDrumStaff(const core::Song& song, const core::Caret& caret) {
    if (caret.track >= song.trackCount()) {
        return false;
    }
    const core::Track& track = song.track(caret.track);
    return caret.staff < track.staffCount() &&
           track.staff(caret.staff).clef() == core::Clef::Percussion;
}

} // namespace ghostnote::app

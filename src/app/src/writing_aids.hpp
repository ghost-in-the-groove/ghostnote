// SPDX-License-Identifier: AGPL-3.0-or-later
// How the score helps the one who writes on it (ADR-0503).
#pragma once

#include <ghostnote/core/entry.hpp>

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// The choices of Settings, Editor, Help as you write, as WindowState keeps
/// them (preferences.hpp says which values each takes). The defaults are the
/// guided mode.
struct WritingAids {
    Q_GADGET
    QML_VALUE_TYPE(writingAids)
    /// Whether a click writes: the second where a note is marked on the staff,
    /// one on a gap of the piano roll. Off, clicks only choose and mark.
    Q_PROPERTY(bool mouse MEMBER mouse)
    /// Whether the tablature shows the number a note marked on the staff would
    /// have. One of a string asked for shows all the same.
    Q_PROPERTY(bool preview MEMBER preview)
    /// Whether the status bar shows the keys that do something with that note.
    Q_PROPERTY(bool keys MEMBER keys)
    /// "all", "important" (nothing written, or notes lost) or "none".
    Q_PROPERTY(QString notices MEMBER notices)
    /// Which notes a drag moves: the "chosen" ones, "any" or "never" one.
    Q_PROPERTY(QString drag MEMBER drag)
    /// The string proposed: the easiest for the "hand", or the "caret"'s.
    Q_PROPERTY(QString string MEMBER string)
    /// With that string taken: "avoid", "regroup" or "replace".
    Q_PROPERTY(QString taken MEMBER taken)
    /// Over a chord: "point" (a place pointed at joins it and a letter takes
    /// its place), "replace" or "join".
    Q_PROPERTY(QString chord MEMBER chord)
    /// What a digit is on the staff: the note's "string", or a "fret".
    Q_PROPERTY(QString digits MEMBER digits)
    /// Whether writing on the staff goes on to the next beat.
    Q_PROPERTY(bool advance MEMBER advance)

public:
    bool mouse = false;
    bool preview = true;
    bool keys = true;
    QString notices = QStringLiteral("all");
    QString drag = QStringLiteral("chosen");
    QString string = QStringLiteral("hand");
    QString taken = QStringLiteral("avoid");
    QString chord = QStringLiteral("point");
    QString digits = QStringLiteral("string");
    bool advance = true;

    [[nodiscard]] core::StringRules strings() const {
        return {.proposal = string == QLatin1StringView("caret") ? core::StringProposal::Caret
                                                                 : core::StringProposal::Hand,
                .taken = taken == QLatin1StringView("regroup")   ? core::TakenString::Regroup
                         : taken == QLatin1StringView("replace") ? core::TakenString::Replace
                                                                 : core::TakenString::Avoid};
    }
    friend bool operator==(const WritingAids&, const WritingAids&) = default;
};

} // namespace ghostnote::app

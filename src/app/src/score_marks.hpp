// SPDX-License-Identifier: AGPL-3.0-or-later
// The colours of what is marked over the score and never in it (ADR-0491): the
// measure one is in, the caret, what is selected and playback. The reader gives
// each a colour and how strong its wash is, apart for dark and light pages;
// what is not chosen is worked out from the page.
#pragma once

#include "themes.hpp"
#include <QColor>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace ghostnote::app {

enum class ScoreMark : std::uint8_t { Measure, Caret, Selection, Playback };
inline constexpr std::array<std::string_view, 4> kScoreMarkNames{"measure", "caret", "selection",
                                                                 "playback"};

/// How one mark is drawn on a page.
struct MarkLook {
    Q_GADGET
    /// The swatch it takes, "accent" for the theme's own, or "#rrggbb".
    Q_PROPERTY(QString id MEMBER id)
    /// The one it has until the reader chooses.
    Q_PROPERTY(QString first MEMBER first)
    Q_PROPERTY(QColor colour MEMBER colour)
    /// The same as a line or a word over the paper.
    Q_PROPERTY(QColor edge MEMBER edge)
    /// What is written on the colour as a solid fill.
    Q_PROPERTY(QColor text MEMBER text)
    /// The colour at its strength: what lies over the music.
    Q_PROPERTY(QColor wash MEMBER wash)
    /// How strong the wash is, in hundredths, and whether the reader said so.
    Q_PROPERTY(int strength MEMBER strength)
    Q_PROPERTY(bool ownStrength MEMBER ownStrength)
    /// Why it may be hard to tell, in words; empty when it is not.
    Q_PROPERTY(QString warning MEMBER warning)

public:
    QString id;
    QString first;
    QColor colour;
    QColor edge;
    QColor text;
    QColor wash;
    int strength = 0;
    bool ownStrength = false;
    QString warning;

    friend bool operator==(const MarkLook&, const MarkLook&) = default;
};

/// What the reader chose, kept as text: "dark.caret=coral@40;light.selection=#1d5a96".
/// What cannot be read is left out.
struct MarkChoices {
    struct Choice {
        QString colour; ///< a swatch's id or "#rrggbb"; empty for the first one
        std::optional<int> strength;

        friend bool operator==(const Choice&, const Choice&) = default;
    };
    static constexpr int kLeast = 2;
    static constexpr int kMost = 80;

    /// By the kind of page (0 light, 1 dark) and the mark.
    std::array<std::array<Choice, kScoreMarkNames.size()>, 2> of{};

    [[nodiscard]] Choice& at(ScoreMark mark, bool dark) {
        return of[dark ? 1 : 0][static_cast<std::size_t>(mark)];
    }
    [[nodiscard]] const Choice& at(ScoreMark mark, bool dark) const {
        return of[dark ? 1 : 0][static_cast<std::size_t>(mark)];
    }
    [[nodiscard]] static MarkChoices parse(const QString& text);
    [[nodiscard]] QString toString() const;
};

/// The marks for QML, as functions of what was chosen and of the page: the
/// window's state keeps the choice and Theme.qml the looks.
class ScoreMarks : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    /// The four marks on `page`, by name. `measureShown` says whether the
    /// measure has a wash of its own, for the warnings.
    Q_INVOKABLE [[nodiscard]] static QVariantMap
    looks(const QString& choices, bool dark, const PageColours& page, bool measureShown = true);
    [[nodiscard]] static MarkLook look(const MarkChoices& choices, ScoreMark mark, bool dark,
                                       const PageColours& page);

    /// The colours to choose from on `page`: `id`, `name` and `colour`; the
    /// theme's accent as well where it is not the violet among them.
    Q_INVOKABLE [[nodiscard]] static QVariantList swatches(bool dark, const PageColours& page);

    /// `choices` with another colour or strength for a mark on one kind of
    /// page, or without what was chosen for it. Anything unknown changes nothing.
    Q_INVOKABLE [[nodiscard]] static QString withColour(const QString& choices, const QString& mark,
                                                        bool dark, const QString& colour);
    Q_INVOKABLE [[nodiscard]] static QString
    withStrength(const QString& choices, const QString& mark, bool dark, int strength);
    Q_INVOKABLE [[nodiscard]] static QString without(const QString& choices, const QString& mark,
                                                     bool dark);
    /// Whether the reader chose anything for it on that kind of page.
    Q_INVOKABLE [[nodiscard]] static bool chosen(const QString& choices, const QString& mark,
                                                 bool dark);
};

} // namespace ghostnote::app

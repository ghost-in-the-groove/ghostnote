// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_marks.hpp"

#include "track_colours.hpp"
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace ghostnote::app {

namespace {

struct Swatch {
    const char* id;
    const char* name;
    QRgb onLight;
    QRgb onDark;
};

// Grey is the ink of the page, whatever it is; teal is the beat's, and violet
// the accent of the first theme.
constexpr std::array<Swatch, 7> kSwatches{{
    {"grey", QT_TRANSLATE_NOOP("ghostnote::app::ScoreMarks", "Grey"), 0x000000, 0xe7e5ec},
    {"blue", QT_TRANSLATE_NOOP("ghostnote::app::ScoreMarks", "Blue"), 0x0079c2, 0x4db5ff},
    {"violet", QT_TRANSLATE_NOOP("ghostnote::app::ScoreMarks", "Violet"), 0x6c4cf5, 0x9275ff},
    {"teal", QT_TRANSLATE_NOOP("ghostnote::app::ScoreMarks", "Teal"), 0x007368, 0x58dec9},
    {"green", QT_TRANSLATE_NOOP("ghostnote::app::ScoreMarks", "Green"), 0x3b7d12, 0x7ccf5b},
    {"yellow", QT_TRANSLATE_NOOP("ghostnote::app::ScoreMarks", "Yellow"), 0xf2c200, 0xe6c84a},
    {"coral", QT_TRANSLATE_NOOP("ghostnote::app::ScoreMarks", "Coral"), 0xf41f46, 0xfb5763},
}};
const QString kAccent = QStringLiteral("accent");

// What a mark is at first: its colour and its strength on light and dark pages.
struct First {
    const char* colour;
    int onLight;
    int onDark;
};
constexpr std::array<First, kScoreMarkNames.size()> kFirst{{
    {"grey", 7, 9},
    {"accent", 19, 30},
    {"blue", 14, 18},
    {"teal", 14, 23},
}};
// Two marks closer than this are taken for each other, and a colour of less
// contrast with the paper than this hardly shows.
constexpr double kAlike = 0.09;
constexpr double kFaint = 1.3;
// What a line or a word of the colour keeps with the paper.
constexpr double kEdgeContrast = 4.0;

const Swatch* swatch(QStringView id) {
    for (const Swatch& each : kSwatches) {
        if (id == QLatin1StringView(each.id)) {
            return &each;
        }
    }
    return nullptr;
}

QColor swatchColour(const Swatch& of, bool dark, const PageColours& page) {
    return &of == kSwatches.data() ? page.ink : QColor::fromRgb(dark ? of.onDark : of.onLight);
}

std::optional<ScoreMark> markNamed(QStringView name) {
    for (std::size_t i = 0; i < kScoreMarkNames.size(); ++i) {
        if (name == QLatin1StringView(kScoreMarkNames[i].data(),
                                      static_cast<qsizetype>(kScoreMarkNames[i].size()))) {
            return static_cast<ScoreMark>(i);
        }
    }
    return std::nullopt;
}

bool isColour(const QString& text) {
    return text == kAccent || swatch(text) != nullptr ||
           (text.size() == 7 && text.startsWith(QLatin1Char('#')) && QColor(text).isValid());
}

QColor mixed(const QColor& from, const QColor& to, double share) {
    const auto channel = [share](int a, int b) {
        return static_cast<int>(std::lround(a + (b - a) * share));
    };
    return {channel(from.red(), to.red()), channel(from.green(), to.green()),
            channel(from.blue(), to.blue())};
}

QColor colourOf(const QString& id, bool dark, const PageColours& page) {
    if (id == kAccent) {
        return page.accent;
    }
    const Swatch* of = swatch(id);
    return of != nullptr ? swatchColour(*of, dark, page) : QColor(id);
}

// Whether the theme's accent is the violet of the swatches, which stands for it.
bool accentIsViolet(bool dark, const PageColours& page) {
    return page.accent == swatchColour(*swatch(u"violet"), dark, page);
}

// The colour a mark has until one is chosen. A blue selection would be taken for
// the caret where the theme's accent is a blue or a cyan: the violet, there.
QString firstColour(ScoreMark mark, bool dark, const PageColours& page) {
    if (mark == ScoreMark::Selection) {
        const std::optional<double> hue = colourHue(page.accent);
        if (hue && *hue > 190.0 && *hue < 270.0) {
            return QStringLiteral("violet");
        }
    }
    const QString first = QLatin1StringView(kFirst[static_cast<std::size_t>(mark)].colour);
    return first == kAccent && accentIsViolet(dark, page) ? QStringLiteral("violet") : first;
}

QString titleOf(ScoreMark mark) {
    switch (mark) {
    case ScoreMark::Measure:
        return ScoreMarks::tr("the measure you are in");
    case ScoreMark::Caret:
        return ScoreMarks::tr("the caret");
    case ScoreMark::Selection:
        return ScoreMarks::tr("what is selected");
    case ScoreMark::Playback:
        return ScoreMarks::tr("playback");
    }
    return {};
}

QString edited(const QString& choices, const QString& mark, bool dark, const auto& change) {
    MarkChoices all = MarkChoices::parse(choices);
    if (const auto which = markNamed(mark)) {
        change(all.at(*which, dark));
    }
    return all.toString();
}

} // namespace

MarkChoices MarkChoices::parse(const QString& text) {
    MarkChoices choices;
    for (const QString& entry : text.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const qsizetype equals = entry.indexOf(QLatin1Char('='));
        const qsizetype dot = entry.indexOf(QLatin1Char('.'));
        if (dot < 0 || equals < dot) {
            continue;
        }
        const QStringView page = QStringView(entry).first(dot);
        const auto mark = markNamed(QStringView(entry).sliced(dot + 1, equals - dot - 1));
        if (!mark || (page != QLatin1StringView("dark") && page != QLatin1StringView("light"))) {
            continue;
        }
        const QStringList value = entry.sliced(equals + 1).split(QLatin1Char('@'));
        Choice& choice = choices.at(*mark, page == QLatin1StringView("dark"));
        if (isColour(value.front())) {
            choice.colour = value.front();
        }
        bool number = false;
        const int strength = value.size() > 1 ? value[1].toInt(&number) : 0;
        if (number && strength >= kLeast && strength <= kMost) {
            choice.strength = strength;
        }
    }
    return choices;
}

QString MarkChoices::toString() const {
    QStringList entries;
    for (const bool dark : {true, false}) {
        for (std::size_t i = 0; i < kScoreMarkNames.size(); ++i) {
            const Choice& choice = at(static_cast<ScoreMark>(i), dark);
            if (choice == Choice{}) {
                continue;
            }
            QString entry = (dark ? QStringLiteral("dark.") : QStringLiteral("light.")) +
                            QLatin1StringView(kScoreMarkNames[i].data(),
                                              static_cast<qsizetype>(kScoreMarkNames[i].size())) +
                            QLatin1Char('=') + choice.colour;
            if (choice.strength) {
                entry += QLatin1Char('@') + QString::number(*choice.strength);
            }
            entries.append(entry);
        }
    }
    return entries.join(QLatin1Char(';'));
}

MarkLook ScoreMarks::look(const MarkChoices& choices, ScoreMark mark, bool dark,
                          const PageColours& page) {
    const MarkChoices::Choice& choice = choices.at(mark, dark);
    const First& first = kFirst[static_cast<std::size_t>(mark)];
    const QString firstId = firstColour(mark, dark, page);
    MarkLook result;
    result.first = firstId;
    result.id = choice.colour.isEmpty() ? firstId : choice.colour;
    if (result.id == kAccent && accentIsViolet(dark, page)) {
        result.id = QStringLiteral("violet");
    }
    result.colour = colourOf(result.id, dark, page);
    result.ownStrength = choice.strength.has_value();
    if (choice.strength) {
        result.strength = *choice.strength;
    } else {
        // As far from the paper as the first colour at the first strength, so
        // that any colour chosen stands out as much.
        const auto away = [&page](const QColor& colour, int strength) {
            return colourDistance(page.paper, mixed(page.paper, colour, strength / 100.0));
        };
        const int usual = dark ? first.onDark : first.onLight;
        result.strength = usual;
        if (result.id != firstId) {
            const double wanted = away(colourOf(firstId, dark, page), usual);
            int strength = 4;
            while (strength < 60 && away(result.colour, strength) < wanted) {
                ++strength;
            }
            result.strength = strength;
        }
    }
    result.wash = result.colour;
    result.wash.setAlphaF(static_cast<float>(result.strength) / 100.0F);
    if (result.colour == page.accent) {
        result.edge = page.accentInk;
    } else {
        result.edge = result.colour;
        for (int step = 1; step <= 20 && colourContrast(result.edge, page.paper) < kEdgeContrast;
             ++step) {
            result.edge = mixed(result.colour, page.ink, step / 20.0);
        }
    }
    const QColor night(0x11, 0x11, 0x16);
    const QColor white(0xff, 0xff, 0xff);
    result.text =
        colourContrast(night, result.colour) > colourContrast(white, result.colour) ? night : white;
    return result;
}

QVariantMap ScoreMarks::looks(const QString& choices, bool dark, const PageColours& page,
                              bool measureShown) {
    const MarkChoices all = MarkChoices::parse(choices);
    std::array<MarkLook, kScoreMarkNames.size()> marks;
    for (std::size_t i = 0; i < marks.size(); ++i) {
        marks[i] = look(all, static_cast<ScoreMark>(i), dark, page);
    }
    QVariantMap result;
    for (std::size_t i = 0; i < marks.size(); ++i) {
        MarkLook& mark = marks[i];
        if (colourContrast(mark.colour, page.paper) < kFaint) {
            mark.warning = tr("Hardly shows on this page");
        } else {
            for (std::size_t other = 0; other < marks.size(); ++other) {
                const bool shown =
                    measureShown || static_cast<ScoreMark>(other) != ScoreMark::Measure;
                if (other != i && shown &&
                    colourDistance(mark.colour, marks[other].colour) < kAlike) {
                    mark.warning = tr("Looks like %1").arg(titleOf(static_cast<ScoreMark>(other)));
                    break;
                }
            }
        }
        result.insert(QLatin1StringView(kScoreMarkNames[i].data(),
                                        static_cast<qsizetype>(kScoreMarkNames[i].size())),
                      QVariant::fromValue(mark));
    }
    return result;
}

QVariantList ScoreMarks::swatches(bool dark, const PageColours& page) {
    QVariantList list;
    const auto add = [&list](const QString& id, const QString& name, const QColor& colour) {
        list.append(QVariantMap{{QStringLiteral("id"), id},
                                {QStringLiteral("name"), name},
                                {QStringLiteral("colour"), colour.name()}});
    };
    if (!accentIsViolet(dark, page)) {
        add(kAccent, tr("The theme's"), page.accent);
    }
    for (const Swatch& each : kSwatches) {
        add(QLatin1StringView(each.id), tr(each.name), swatchColour(each, dark, page));
    }
    return list;
}

QString ScoreMarks::withColour(const QString& choices, const QString& mark, bool dark,
                               const QString& colour) {
    return edited(choices, mark, dark, [&colour](MarkChoices::Choice& choice) {
        if (isColour(colour)) {
            choice.colour = colour;
        }
    });
}

QString ScoreMarks::withStrength(const QString& choices, const QString& mark, bool dark,
                                 int strength) {
    return edited(choices, mark, dark, [strength](MarkChoices::Choice& choice) {
        choice.strength = std::clamp(strength, MarkChoices::kLeast, MarkChoices::kMost);
    });
}

QString ScoreMarks::without(const QString& choices, const QString& mark, bool dark) {
    return edited(choices, mark, dark, [](MarkChoices::Choice& choice) { choice = {}; });
}

bool ScoreMarks::chosen(const QString& choices, const QString& mark, bool dark) {
    const auto which = markNamed(mark);
    return which && MarkChoices::parse(choices).at(*which, dark) != MarkChoices::Choice{};
}

} // namespace ghostnote::app

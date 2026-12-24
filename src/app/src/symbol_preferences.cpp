// SPDX-License-Identifier: AGPL-3.0-or-later
#include "symbol_preferences.hpp"

#include <QStringList>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>
#include <utility>

namespace ghostnote::app {

namespace {

using notation::SymbolColour;
using notation::SymbolColours;
using notation::SymbolDrawings;
using notation::SymbolKind;

// The id of a palette of the reader's own: "own:" and its name.
const QString kOwn = QStringLiteral("own:");

QString latin1(std::string_view text) {
    return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
}

QString title(SymbolKind kind) {
    switch (kind) {
    case SymbolKind::Vibrato:
        return SymbolPreferences::tr("Vibrato");
    case SymbolKind::Bend:
        return SymbolPreferences::tr("Bends");
    case SymbolKind::Whammy:
        return SymbolPreferences::tr("Whammy bar");
    case SymbolKind::Legato:
        return SymbolPreferences::tr("Hammer-ons and pull-offs");
    case SymbolKind::Slide:
        return SymbolPreferences::tr("Slides");
    case SymbolKind::Tie:
        return SymbolPreferences::tr("Tied notes");
    case SymbolKind::Ornament:
        return SymbolPreferences::tr("Trills and mordents");
    case SymbolKind::PalmMute:
        return SymbolPreferences::tr("Palm mute");
    case SymbolKind::LetRing:
        return SymbolPreferences::tr("Let ring");
    case SymbolKind::Harmonic:
        return SymbolPreferences::tr("Named harmonics");
    case SymbolKind::Articulation:
        return SymbolPreferences::tr("Accents and staccato");
    case SymbolKind::Stroke:
        return SymbolPreferences::tr("Pick strokes, strums and playing signs");
    }
    return {};
}

QString allOf(SymbolKind kind) {
    switch (kind) {
    case SymbolKind::Vibrato:
        return SymbolPreferences::tr("All vibratos");
    case SymbolKind::Bend:
        return SymbolPreferences::tr("All bends");
    case SymbolKind::Whammy:
        return SymbolPreferences::tr("All whammy bar marks");
    case SymbolKind::Legato:
        return SymbolPreferences::tr("All hammer-ons and pull-offs");
    case SymbolKind::Slide:
        return SymbolPreferences::tr("All slides");
    case SymbolKind::Tie:
        return SymbolPreferences::tr("All tied notes");
    case SymbolKind::Ornament:
        return SymbolPreferences::tr("All trills and mordents");
    case SymbolKind::PalmMute:
        return SymbolPreferences::tr("All palm mutes");
    case SymbolKind::LetRing:
        return SymbolPreferences::tr("All let rings");
    case SymbolKind::Harmonic:
        return SymbolPreferences::tr("All named harmonics");
    case SymbolKind::Articulation:
        return SymbolPreferences::tr("All accents and staccatos");
    case SymbolKind::Stroke:
        return SymbolPreferences::tr("All pick strokes, strums and playing signs");
    }
    return {};
}

// The name of a drawing: those of one symbol are told apart by the symbol.
QString drawingName(std::string_view symbol, std::string_view drawing) {
    struct Named {
        std::string_view symbol;
        std::string_view drawing;
        const char* name;
    };
    static constexpr std::array<Named, 19> kNames{{
        {"vibrato", "string",
         QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "On the string")},
        {"vibrato", "above", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Wave above")},
        {"bend", "height",
         QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "As high as it bends")},
        {"bend", "level", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "One height")},
        {"legato", "letter",
         QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Letter and arc")},
        {"legato", "arc", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Arc alone")},
        {"slide", "straight", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Straight")},
        {"slide", "curved", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Curved")},
        {"tie", "number", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Number and arc")},
        {"tie", "arc", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Arc alone")},
        {"ornament", "fret",
         QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "With the frets")},
        {"ornament", "sign", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Sign alone")},
        {"palm-mute", "bar", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Bar")},
        {"palm-mute", "dashes", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Dashes")},
        {"palm-mute", "sleeve", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Sleeve")},
        {"let-ring", "line", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Line")},
        {"let-ring", "arcs", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Arcs")},
        {"stroke", "signs", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Signs")},
        {"stroke", "arrows", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Arrows")},
    }};
    const auto found = std::ranges::find_if(kNames, [&](const Named& named) {
        return named.symbol == symbol && named.drawing == drawing;
    });
    return found != kNames.end() ? SymbolPreferences::tr(found->name) : latin1(drawing);
}

struct Told {
    std::string_view id;
    const char* name;
    const char* about = "";
};

// The colours and the palettes, in the order the core lists them.
constexpr std::array<Told, notation::kSymbolToneNames.size()> kTones{{
    {"notes", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "As the notes")},
    {"grey", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Grey")},
    {"blue", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Blue")},
    {"green", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Green")},
    {"amber", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Amber")},
    {"red", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Red")},
    {"pink", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Pink")},
}};
constexpr std::array<Told, notation::kSymbolPalettes.size()> kPalettes{{
    {"notes", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "As the notes"),
     QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences",
                       "Every symbol in the ink of the notes.")},
    {"family", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "By family"),
     QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences",
                       "Blue moves the pitch, amber mutes and green lets ring.")},
    {"two-inks", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Two inks"),
     QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences",
                       "The music in one ink and every symbol in blue.")},
    {"varied", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Varied"),
     QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences",
                       "A colour for each technique, to find them at a "
                       "glance.")},
    {"warm", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Warm"),
     QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Ambers, reds and pinks.")},
    {"cold", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Cold"),
     QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Blues and greens.")},
    {"blue-amber", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Without red or green"),
     QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences",
                       "Blue and amber, for eyes that confuse red and green.")},
    {"grey", QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences", "Grey"),
     QT_TRANSLATE_NOOP("ghostnote::app::SymbolPreferences",
                       "The symbols step back and the notes stand out.")},
}};

template <std::size_t kCount>
consteval bool sameOrder(const std::array<Told, kCount>& told, auto nameAt) {
    for (std::size_t i = 0; i < kCount; ++i) {
        if (told[i].id != nameAt(i)) {
            return false;
        }
    }
    return true;
}
static_assert(sameOrder(kTones, [](std::size_t i) { return notation::kSymbolToneNames[i]; }));
static_assert(sameOrder(kPalettes,
                        [](std::size_t i) { return notation::kSymbolPalettes[i].name; }));

// What a palette's card shows of it.
constexpr std::array kShownInPalette{SymbolKind::Vibrato, SymbolKind::Bend, SymbolKind::PalmMute,
                                     SymbolKind::LetRing, SymbolKind::Stroke};

QStringList shownColours(const SymbolColours& colours) {
    QStringList shown;
    for (const SymbolKind kind : kShownInPalette) {
        shown.append(QString::fromStdString(colours[kind].toString()));
    }
    return shown;
}

} // namespace

WindowState* SymbolPreferences::state() const {
    return state_;
}

void SymbolPreferences::setState(WindowState* state) {
    if (state == state_) {
        return;
    }
    if (state_ != nullptr) {
        disconnect(state_, nullptr, this, nullptr);
    }
    state_ = state;
    if (state_ != nullptr) {
        connect(state_, &WindowState::symbolsChanged, this, &SymbolPreferences::changed);
    }
    emit stateChanged();
    emit changed();
}

SymbolDrawings SymbolPreferences::drawings() const {
    return state_ ? SymbolDrawings::parse(state_->symbolDrawings().toStdString())
                        .value_or(SymbolDrawings{})
                  : SymbolDrawings{};
}

SymbolColours SymbolPreferences::colours() const {
    return state_ ? SymbolColours::parse(state_->symbolColours().toStdString())
                        .value_or(SymbolColours{})
                  : SymbolColours{};
}

void SymbolPreferences::write(const SymbolDrawings& drawings) {
    if (state_) {
        state_->setProperty("symbolDrawings", QString::fromStdString(drawings.toString()));
    }
}

void SymbolPreferences::write(const SymbolColours& colours) {
    if (state_) {
        state_->setProperty("symbolColours", QString::fromStdString(colours.toString()));
    }
}

// A line for each: its name, a tab and its colours. A line that cannot be read
// is left out.
std::vector<SymbolPreferences::Own> SymbolPreferences::ownPalettes() const {
    std::vector<Own> palettes;
    if (!state_) {
        return palettes;
    }
    for (const QString& line :
         state_->symbolPalettes().split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const qsizetype tab = line.indexOf(QLatin1Char('\t'));
        const auto colours =
            tab > 0 ? SymbolColours::parse(line.sliced(tab + 1).toStdString()) : std::nullopt;
        if (colours && palettes.size() < static_cast<std::size_t>(kMostPalettes)) {
            palettes.push_back(Own{.name = line.first(tab), .colours = *colours});
        }
    }
    return palettes;
}

void SymbolPreferences::writePalettes(const std::vector<Own>& palettes) {
    QStringList lines;
    for (const Own& own : palettes) {
        lines.append(own.name + QLatin1Char('\t') + QString::fromStdString(own.colours.toString()));
    }
    if (state_) {
        state_->setProperty("symbolPalettes", lines.join(QLatin1Char('\n')));
    }
}

QVariantMap SymbolPreferences::symbol(const QString& id) const {
    const QVariantList all = symbols();
    for (const QVariant& each : all) {
        const QVariantMap entry = each.toMap();
        if (entry.value(QStringLiteral("id")) == id) {
            return entry;
        }
    }
    return {};
}

QVariantList SymbolPreferences::symbols() const {
    const SymbolDrawings drawn = drawings();
    const SymbolColours coloured = colours();
    QVariantList entries;
    for (const SymbolKind kind : notation::kSymbolKinds) {
        const std::string_view name = notation::symbolName(kind);
        const std::string_view chosen = drawn.chosen(name);
        QVariantList choices;
        for (const notation::SymbolChoice& choice : notation::kSymbolChoices) {
            if (choice.symbol == name) {
                for (const std::string_view drawing : choice.drawings()) {
                    choices.append(
                        QVariantMap{{QStringLiteral("id"), latin1(drawing)},
                                    {QStringLiteral("name"), drawingName(name, drawing)}});
                }
            }
        }
        entries.append(QVariantMap{
            {QStringLiteral("id"), latin1(name)},
            {QStringLiteral("title"), title(kind)},
            {QStringLiteral("all"), allOf(kind)},
            {QStringLiteral("drawing"), latin1(chosen)},
            {QStringLiteral("drawings"), choices},
            {QStringLiteral("colour"), QString::fromStdString(coloured[kind].toString())},
            {QStringLiteral("isDefault"),
             coloured[kind] == SymbolColour{} && chosen == SymbolDrawings{}.chosen(name)}});
    }
    return entries;
}

QVariantList SymbolPreferences::tones() const {
    QVariantList entries;
    for (const Told& tone : kTones) {
        entries.append(QVariantMap{{QStringLiteral("id"), latin1(tone.id)},
                                   {QStringLiteral("name"), tr(tone.name)}});
    }
    return entries;
}

QVariantList SymbolPreferences::palettes() const {
    QVariantList entries;
    const auto add = [&](const QString& id, const QString& name, const QString& about, bool own,
                         const SymbolColours& colours) {
        entries.append(QVariantMap{{QStringLiteral("id"), id},
                                   {QStringLiteral("name"), name},
                                   {QStringLiteral("about"), about},
                                   {QStringLiteral("own"), own},
                                   {QStringLiteral("colours"), shownColours(colours)}});
    };
    for (std::size_t i = 0; i < kPalettes.size(); ++i) {
        add(latin1(kPalettes[i].id), tr(kPalettes[i].name), tr(kPalettes[i].about), false,
            notation::kSymbolPalettes[i].colours);
    }
    for (const Own& own : ownPalettes()) {
        add(kOwn + own.name, own.name, tr("A palette of your own."), true, own.colours);
    }
    return entries;
}

QString SymbolPreferences::palette() const {
    const SymbolColours now = colours();
    for (const notation::SymbolPalette& ready : notation::kSymbolPalettes) {
        if (ready.colours == now) {
            return latin1(ready.name);
        }
    }
    for (const Own& own : ownPalettes()) {
        if (own.colours == now) {
            return kOwn + own.name;
        }
    }
    return {};
}

bool SymbolPreferences::isDefault() const {
    return drawings() == SymbolDrawings{} && colours() == SymbolColours{};
}

void SymbolPreferences::setDrawing(const QString& symbol, const QString& drawing) {
    SymbolDrawings next = drawings();
    if (next.choose(symbol.toStdString(), drawing.toStdString())) {
        write(next);
    }
}

void SymbolPreferences::setColour(const QString& symbol, const QString& colour) {
    SymbolColours next = colours();
    if (next.choose(symbol.toStdString(), colour.toStdString())) {
        write(next);
    }
}

void SymbolPreferences::reset(const QString& symbol) {
    const std::string name = symbol.toStdString();
    setDrawing(symbol, latin1(SymbolDrawings{}.chosen(name)));
    setColour(symbol, QStringLiteral("notes"));
}

void SymbolPreferences::resetAll() {
    write(SymbolDrawings{});
    write(SymbolColours{});
}

std::optional<SymbolColours> SymbolPreferences::coloursOf(const QString& palette) const {
    for (const notation::SymbolPalette& ready : notation::kSymbolPalettes) {
        if (palette == latin1(ready.name)) {
            return ready.colours;
        }
    }
    for (const Own& own : ownPalettes()) {
        if (palette == kOwn + own.name) {
            return own.colours;
        }
    }
    return std::nullopt;
}

QString SymbolPreferences::colouring(const QString& palette) const {
    const auto colours = coloursOf(palette);
    return colours ? QString::fromStdString(colours->toString()) : QString();
}

void SymbolPreferences::usePalette(const QString& id) {
    if (const auto chosen = coloursOf(id)) {
        write(*chosen);
    }
}

bool SymbolPreferences::keepPalette(const QString& name) {
    const QString called = name.simplified().left(kLongestName).trimmed();
    if (called.isEmpty() || !state_) {
        return false;
    }
    std::vector<Own> palettes = ownPalettes();
    const auto same = std::ranges::find(palettes, called, &Own::name);
    if (same != palettes.end()) {
        same->colours = colours();
    } else if (palettes.size() < static_cast<std::size_t>(kMostPalettes)) {
        palettes.push_back(Own{.name = called, .colours = colours()});
    } else {
        return false;
    }
    writePalettes(palettes);
    return true;
}

void SymbolPreferences::removePalette(const QString& id) {
    std::vector<Own> palettes = ownPalettes();
    if (std::erase_if(palettes, [&](const Own& own) { return id == kOwn + own.name; }) > 0) {
        writePalettes(palettes);
    }
}

QColor SymbolPreferences::shown(const QString& colour, const QColor& paper, const QColor& ink) {
    const auto chosen = SymbolColour::parse(colour.toStdString());
    const auto rgb = chosen ? chosen->on(paper.rgb() & 0xffffffU) : std::nullopt;
    return rgb ? QColor::fromRgb(*rgb) : ink;
}

} // namespace ghostnote::app

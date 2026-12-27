// SPDX-License-Identifier: AGPL-3.0-or-later
// The symbols as the reader draws and colours them (ADR-0476): what Settings
// and a symbol's menu show, what they change, and the samples they draw.
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/symbol_colours.hpp>
#include <ghostnote/notation/symbol_drawings.hpp>

#include "score_document.hpp"
#include "score_sample.hpp"
#include "score_style_settings.hpp"
#include "songs_to_edit.hpp"
#include "symbol_preferences.hpp"
#include "symbol_sample.hpp"
#include "window_state.hpp"
#include <QColor>
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QVariantList>
#include <QVariantMap>
#include <QWindow>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <string>
#include <string_view>

using ghostnote::app::ScoreDocument;
using ghostnote::app::ScoreStyleSettings;
using ghostnote::app::SymbolPreferences;
using ghostnote::app::SymbolSample;
using ghostnote::app::symbolSample;
using ghostnote::app::WindowState;
using ghostnote::app::testing::SongToEdit;
using ghostnote::notation::kSymbolChoices;
using ghostnote::notation::kSymbolKinds;
using ghostnote::notation::kSymbolPalettes;
using ghostnote::notation::Role;
using ghostnote::notation::SymbolColours;
using ghostnote::notation::SymbolDrawings;
using ghostnote::notation::SymbolKind;
using ghostnote::notation::symbolKind;
using ghostnote::notation::symbolName;

namespace {

QString value(const QVariant& entry, const char* key) {
    return entry.toMap().value(QLatin1String(key)).toString();
}

// Whether anything of `sample` is part of `kind`.
bool shows(const SymbolSample& sample, SymbolKind kind) {
    const auto of = [kind](const auto& item) {
        return symbolKind(item.role) == kind;
    };
    return std::ranges::any_of(sample.list.lines, of) ||
           std::ranges::any_of(sample.list.glyphs, of) ||
           std::ranges::any_of(sample.list.texts, of) ||
           std::ranges::any_of(sample.list.curves, of) ||
           std::ranges::any_of(sample.list.polygons, of);
}

} // namespace

TEST_CASE("Symbol preferences: every symbol and drawing has a name, and changing one is kept",
          "[app][symbols]") {
    WindowState state;
    SymbolPreferences preferences;
    CHECK(preferences.symbols().size() == static_cast<qsizetype>(kSymbolKinds.size()));
    preferences.setState(&state);
    int changed = 0;
    QObject::connect(&preferences, &SymbolPreferences::changed, [&changed] { ++changed; });
    CHECK(preferences.isDefault());
    CHECK(preferences.palette() == QStringLiteral("notes"));

    std::set<QString> titles;
    for (const QVariant& symbol : preferences.symbols()) {
        titles.insert(value(symbol, "title"));
        CHECK_FALSE(value(symbol, "all").isEmpty());
        CHECK(value(symbol, "colour") == QStringLiteral("notes"));
        std::set<QString> names;
        const QVariantList drawings = symbol.toMap().value(QStringLiteral("drawings")).toList();
        CHECK(drawings.size() != 1); // one drawing is no choice
        for (const QVariant& drawing : drawings) {
            CHECK(value(drawing, "name") != value(drawing, "id"));
            names.insert(value(drawing, "name"));
        }
        CHECK(names.size() == static_cast<std::size_t>(drawings.size()));
    }
    CHECK(titles.size() == kSymbolKinds.size());

    preferences.setDrawing(QStringLiteral("palm-mute"), QStringLiteral("sleeve"));
    CHECK(changed == 1);
    CHECK(state.symbolDrawings() == QStringLiteral("palm-mute=sleeve"));
    preferences.setColour(QStringLiteral("palm-mute"), QStringLiteral("#A8261D"));
    CHECK(state.symbolColours() == QStringLiteral("palm-mute=#a8261d"));
    CHECK(preferences.palette().isEmpty());
    const QVariantMap mute = preferences.symbol(QStringLiteral("palm-mute"));
    CHECK(value(mute, "drawing") == QStringLiteral("sleeve"));
    CHECK_FALSE(mute.value(QStringLiteral("isDefault")).toBool());
    CHECK(preferences.symbol(QStringLiteral("loud")).isEmpty());

    // What is not known changes nothing.
    preferences.setDrawing(QStringLiteral("palm-mute"), QStringLiteral("cloud"));
    preferences.setColour(QStringLiteral("palm-mute"), QStringLiteral("mauve"));
    preferences.setDrawing(QStringLiteral("whammy"), QStringLiteral("bar"));
    CHECK(changed == 2);

    preferences.setColour(QStringLiteral("bend"), QStringLiteral("blue"));
    preferences.reset(QStringLiteral("palm-mute"));
    CHECK(state.symbolDrawings().isEmpty());
    CHECK(state.symbolColours() == QStringLiteral("bend=blue"));
    preferences.resetAll();
    CHECK(preferences.isDefault());
}

TEST_CASE("Symbol preferences: palettes, ready and of the reader's own", "[app][symbols]") {
    WindowState state;
    SymbolPreferences preferences;
    preferences.setState(&state);
    CHECK(preferences.palettes().size() == static_cast<qsizetype>(kSymbolPalettes.size()));
    for (const QVariant& palette : preferences.palettes()) {
        CHECK_FALSE(value(palette, "about").isEmpty());
        preferences.usePalette(value(palette, "id"));
        CHECK(preferences.palette() == value(palette, "id"));
    }
    preferences.usePalette(QStringLiteral("sunset"));
    CHECK(preferences.palette() == QStringLiteral("grey")); // the last there is

    preferences.usePalette(QStringLiteral("family"));
    preferences.setColour(QStringLiteral("slide"), QStringLiteral("#7a5cff"));
    CHECK(preferences.palette().isEmpty());
    CHECK_FALSE(preferences.keepPalette(QStringLiteral("  \t ")));
    CHECK(preferences.keepPalette(QStringLiteral("  My\tstage \n lights  ")));
    const QString mine = QStringLiteral("own:My stage lights");
    CHECK(preferences.palette() == mine);
    CHECK(preferences.palettes().last().toMap().value(QStringLiteral("own")).toBool());
    const QString colours = state.symbolColours();

    preferences.resetAll();
    CHECK(state.symbolColours().isEmpty());
    preferences.usePalette(mine);
    CHECK(state.symbolColours() == colours);
    // The same name keeps the new colours in its place.
    preferences.setColour(QStringLiteral("slide"), QStringLiteral("green"));
    CHECK(preferences.keepPalette(QStringLiteral("My stage lights")));
    CHECK(preferences.palettes().size() == static_cast<qsizetype>(kSymbolPalettes.size()) + 1);
    CHECK(preferences.palette() == mine);
    preferences.removePalette(QStringLiteral("notes")); // a ready one stays
    preferences.removePalette(mine);
    CHECK(preferences.palettes().size() == static_cast<qsizetype>(kSymbolPalettes.size()));
    CHECK(state.symbolPalettes().isEmpty());

    // No more than a page of them, and what cannot be read is left out.
    for (int i = 0; i < SymbolPreferences::kMostPalettes; ++i) {
        CHECK(preferences.keepPalette(QString::number(i)));
    }
    CHECK_FALSE(preferences.keepPalette(QStringLiteral("one more")));
    state.setProperty("symbolPalettes", QStringLiteral("Fine\tvibrato=blue\nno tab\nBad\tmauve\n"));
    CHECK(preferences.palettes().size() == static_cast<qsizetype>(kSymbolPalettes.size()) + 1);
}

TEST_CASE("Symbol preferences: kept with the window, and handed to its pages", "[app][symbols]") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QString file = folder.filePath(QStringLiteral("window.ini"));
    {
        WindowState state;
        state.setSettingsFile(file);
        state.setRemember(true);
        SymbolPreferences preferences;
        preferences.setState(&state);
        preferences.setDrawing(QStringLiteral("vibrato"), QStringLiteral("above"));
        preferences.usePalette(QStringLiteral("warm"));
        preferences.setColour(QStringLiteral("tie"), QStringLiteral("blue"));
        REQUIRE(preferences.keepPalette(QStringLiteral("Mía")));
        state.save();
    }
    QWindow window;
    WindowState state;
    state.setSettingsFile(file);
    state.setAppWindow(&window);
    state.setRemember(true);
    SymbolPreferences preferences;
    preferences.setState(&state);
    CHECK(state.symbolDrawings() == QStringLiteral("vibrato=above"));
    CHECK(preferences.palette() == QStringLiteral("own:Mía"));
    CHECK(ScoreStyleSettings::forWindow(&window)->symbols() ==
          SymbolColours::parse(state.symbolColours().toStdString()));
    // Kept text that cannot be read is as at first.
    state.setProperty("symbolColours", QStringLiteral("vibrato=mauve"));
    CHECK(ScoreStyleSettings::forWindow(&window)->symbols() == SymbolColours{});
    CHECK(preferences.palette() == QStringLiteral("notes"));
}

TEST_CASE("Symbol preferences: a colour is shown as it reads on the page", "[app][symbols]") {
    const QColor white(Qt::white);
    const QColor dark(0x27, 0x26, 0x2e);
    CHECK(SymbolPreferences::shown(QStringLiteral("notes"), white, Qt::black) == QColor(Qt::black));
    CHECK(SymbolPreferences::shown(QStringLiteral("blue"), white, Qt::black) !=
          SymbolPreferences::shown(QStringLiteral("blue"), dark, Qt::white));
    CHECK(SymbolPreferences::shown(QStringLiteral("nothing"), white, Qt::red) == QColor(Qt::red));
}

TEST_CASE("Symbol samples: each shows its symbol, and each drawing another picture",
          "[app][symbols]") {
    const auto* font = ScoreDocument::musicFont();
    REQUIRE(font != nullptr);
    const SymbolSample all = symbolSample("", {}, *font);
    for (const SymbolKind kind : kSymbolKinds) {
        const std::string name(symbolName(kind));
        INFO(name);
        const SymbolSample sample = symbolSample(name, {}, *font);
        CHECK(shows(sample, kind));
        CHECK(shows(all, kind));
        CHECK(std::ranges::none_of(sample.list.glyphs, [](const auto& glyph) {
            return glyph.role == Role::Clef || glyph.role == Role::TimeSignature;
        }));
        CHECK(std::ranges::all_of(sample.list.texts, [&](const auto& text) { // "P.M." whole
            return symbolKind(text.role) != kind || text.origin.x > sample.left;
        }));
        CHECK(std::ranges::none_of(sample.list.texts,
                                   [](const auto& text) { return text.role == Role::Tempo; }));
        CHECK(sample.right > sample.left);
        CHECK(sample.right <= sample.list.width);
    }
    for (const auto& choice : kSymbolChoices) {
        const SymbolSample first = symbolSample(choice.symbol, {}, *font);
        for (const std::string_view drawing : choice.drawings().subspan(1)) {
            INFO(choice.symbol << " as " << drawing);
            SymbolDrawings drawings;
            REQUIRE(drawings.choose(choice.symbol, drawing));
            CHECK_FALSE(symbolSample(choice.symbol, drawings, *font).list == first.list);
        }
    }
}

TEST_CASE("Score document: another drawing of a symbol lays the pages out, not the song",
          "[app][symbols]") {
    SongToEdit opened("guitar-techniques.gp");
    ScoreDocument& score = opened.score;
    const auto first = *score.page(0);
    const int kept = score.layoutsKept();
    int changed = 0;
    QObject::connect(&score, &ScoreDocument::symbolDrawingsChanged, [&changed] { ++changed; });

    score.setSymbolDrawings(QStringLiteral("palm-mute=sleeve,vibrato=above"));
    CHECK(score.symbolDrawings() == QStringLiteral("vibrato=above,palm-mute=sleeve"));
    REQUIRE(opened.laidOut());
    CHECK_FALSE(*score.page(0) == first);
    CHECK(opened.unchanged());
    CHECK_FALSE(score.canUndo());

    // Back to the first drawings: those pages were kept.
    score.setSymbolDrawings(QStringLiteral("no such thing"));
    CHECK(score.symbolDrawings().isEmpty());
    REQUIRE(opened.laidOut());
    CHECK(*score.page(0) == first);
    CHECK(score.layoutsKept() == kept + 1);
    CHECK(changed == 2);

    // Chosen before a song is there: it opens drawn so.
    ScoreDocument next;
    next.setSymbolDrawings(QStringLiteral("palm-mute=sleeve,vibrato=above"));
    CHECK(next.symbolDrawings() == QStringLiteral("vibrato=above,palm-mute=sleeve"));
}

TEST_CASE("Score document: the strokes of the playing style show when asked for (ADR-0495)",
          "[app][symbols]") {
    SongToEdit opened("guitar-techniques.gp");
    ScoreDocument& score = opened.score;
    const auto plain = *score.page(0);
    CHECK_FALSE(score.playedStrokes());
    score.setPlayedStrokes(true);
    REQUIRE(opened.laidOut());
    const auto marked = *score.page(0);
    CHECK_FALSE(marked == plain);
    CHECK(opened.unchanged());
    CHECK_FALSE(score.canUndo());
    // Another drawing of the symbols leaves them there.
    score.setSymbolDrawings(QStringLiteral("palm-mute=sleeve"));
    REQUIRE(opened.laidOut());
    CHECK(score.playedStrokes());
    score.setSymbolDrawings(QString());
    REQUIRE(opened.laidOut());
    CHECK(*score.page(0) == marked);
    score.setPlayedStrokes(false);
    REQUIRE(opened.laidOut());
    CHECK(*score.page(0) == plain);
}

TEST_CASE("Score samples: each is laid out once, and shows what it is for", "[app][symbols]") {
    using ghostnote::app::scoreSample;
    CHECK(scoreSample("nothing", "both", "") == nullptr);
    for (const char* name : {"face", "style", "symbols", "voices", "gaps", "page", "width"}) {
        CAPTURE(name);
        const auto sample = scoreSample(name, "both", "");
        REQUIRE(sample != nullptr);
        CHECK(sample->area.width() > 0.0);
        CHECK(sample->area.height() > 0.0);
        CHECK_FALSE(sample->list.measures.empty());
        CHECK(scoreSample(name, "both", "") == sample); // shared while it shows
        CHECK(sample->gap.isEmpty() == (std::string_view(name) != "gaps"));
    }
    CHECK(scoreSample("page", "both", "")->list.systems.size() > 2);
    // Every step of the measures' width shows, by about what it says (ADR-0505).
    const auto usual = scoreSample("width", "both", "", true, 100);
    CHECK(usual->list.systems.size() == 1);
    for (const int percent : {80, 95, 105, 140}) {
        CAPTURE(percent);
        const double width = scoreSample("width", "both", "", true, percent)->area.width();
        const double grown = (width / usual->area.width()) - 1.0;
        CHECK(grown / ((percent / 100.0) - 1.0) > 0.6);
    }
    for (const SymbolKind kind : kSymbolKinds) {
        const std::string name(symbolName(kind));
        INFO(name);
        const auto sample = scoreSample(name, "tab", "");
        REQUIRE(sample != nullptr);
        // The thumbnail of a drawing is the same sample without its metre.
        const auto bare = scoreSample(name, "tab", "", false);
        REQUIRE(bare != nullptr);
        CHECK(bare->area == sample->area);
        CHECK(bare->list.glyphs.size() + 2 == sample->list.glyphs.size());
    }
}

// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QColor>
#include <QMetaProperty>
#include <QSet>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <themes.hpp>

#include <algorithm>
#include <cmath>
#include <string>

using ghostnote::app::PageColours;
using ghostnote::app::PageStyle;
using ghostnote::app::Theme;
using ghostnote::app::ThemeColours;
using ghostnote::app::Themes;

namespace {

// WCAG 2's relative luminance and contrast ratio.
double luminance(const QColor& colour) {
    // QColor gives a channel as a float.
    const auto channel = [](float channelValue) {
        const auto value = static_cast<double>(channelValue);
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(colour.redF()) + 0.7152 * channel(colour.greenF()) +
           0.0722 * channel(colour.blueF());
}

double contrast(const QColor& one, const QColor& other) {
    const double a = luminance(one);
    const double b = luminance(other);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

// `colour` at `alpha` over `ground`, as Qt.alpha() draws it.
QColor over(const QColor& colour, float alpha, const QColor& ground) {
    const auto mix = [alpha](float top, float bottom) {
        return alpha * top + (1 - alpha) * bottom;
    };
    return QColor::fromRgbF(mix(colour.redF(), ground.redF()),
                            mix(colour.greenF(), ground.greenF()),
                            mix(colour.blueF(), ground.blueF()));
}

// The colour named `name` of a gadget's, ThemeColours or PageColours.
template <typename Colours>
QColor colour(const Colours& colours, const char* name) {
    const int at = Colours::staticMetaObject.indexOfProperty(name);
    REQUIRE(at >= 0);
    return Colours::staticMetaObject.property(at).readOnGadget(&colours).template value<QColor>();
}

// Every colour a gadget has is there and opaque, so that a colour added to
// it is one every theme or page must give.
template <typename Colours>
void checkEveryColour(const Colours& colours) {
    const QMetaObject& meta = Colours::staticMetaObject;
    for (int at = meta.propertyOffset(); at < meta.propertyCount(); ++at) {
        const QMetaProperty property = meta.property(at);
        INFO(property.name());
        const QVariant value = property.readOnGadget(&colours);
        REQUIRE(property.metaType() == QMetaType::fromType<QColor>());
        CHECK(value.value<QColor>().isValid());
        CHECK(value.value<QColor>().alpha() == 255);
    }
}

struct Pair {
    const char* text;
    const char* ground;
    double least;
};

// Counts what `themes` says has changed.
struct Changes {
    explicit Changes(Themes& themes) {
        QObject::connect(&themes, &Themes::changed, &themes, [this] { ++count; });
    }
    int count = 0;
};

} // namespace

TEST_CASE("Themes: every theme gives every colour", "[app][themes]") {
    const auto themes = Themes::all();
    REQUIRE_FALSE(themes.empty());
    QSet<QString> ids;
    for (const Theme& theme : themes) {
        INFO(theme.id.toStdString());
        CHECK_FALSE(theme.id.isEmpty());
        CHECK_FALSE(QString::fromUtf8(theme.name).isEmpty());
        CHECK_FALSE(ids.contains(theme.id));
        ids.insert(theme.id);
        CHECK(Themes::find(theme.id) == &theme);
        checkEveryColour(theme.colours);
        // Its own page, of its kind.
        const PageStyle* page = Themes::findPage(theme.page);
        REQUIRE(page != nullptr);
        CHECK(page->dark == theme.dark);
    }
    // The light themes first, each kind's default first of its kind.
    CHECK_FALSE(themes.front().dark);
    CHECK(std::ranges::is_sorted(themes, {}, [](const Theme& theme) { return theme.dark; }));
    CHECK(themes.back().dark);
    CHECK(Themes::find(u"nothing") == nullptr);
}

TEST_CASE("Themes: every page gives every colour", "[app][themes]") {
    const auto pages = Themes::pageStyles();
    REQUIRE_FALSE(pages.empty());
    QSet<QString> ids;
    for (const PageStyle& page : pages) {
        INFO(page.id.toStdString());
        CHECK_FALSE(page.id.isEmpty());
        CHECK_FALSE(QString::fromUtf8(page.name).isEmpty());
        CHECK_FALSE(ids.contains(page.id));
        ids.insert(page.id);
        CHECK(Themes::findPage(page.id) == &page);
        checkEveryColour(page.colours);
    }
    CHECK(Themes::findPage(u"nothing") == nullptr);
    CHECK(Themes::findPage(QString()) == nullptr);
}

TEST_CASE("Themes: what is on each page reads against it", "[app][themes]") {
    // The ink at 7 to 1, the staves' lines at 4 (ADR-0174); the lines and
    // the words drawn over the page, the caret, the cursor, the note a click
    // puts, at 4.5, and what is written on the accent's fill; the gaps'
    // marks at 3.
    const Pair pairs[] = {
        {"ink", "paper", 7.0},         {"staff", "paper", 4.0},   {"accentInk", "paper", 4.5},
        {"accentText", "accent", 4.5}, {"warning", "paper", 3.0},
    };
    for (const PageStyle& page : Themes::pageStyles()) {
        INFO(page.id.toStdString());
        for (const Pair& pair : pairs) {
            INFO(std::string(pair.text) + " on " + pair.ground);
            CHECK(contrast(colour(page.colours, pair.text), colour(page.colours, pair.ground)) >=
                  pair.least);
        }
        // A dark page has light ink.
        CHECK(page.dark == (luminance(page.colours.ink) > luminance(page.colours.paper)));
    }
}

TEST_CASE("Themes: each theme's colours read against what they lie on", "[app][themes]") {
    // Text at 7 to 1 (WCAG's AAA), what explains or is written on a fill at
    // 4.5, hues and what is a shape or a short bold word on a hue at 3
    // (WCAG's non-text contrast).
    const Pair pairs[] = {
        {"ink", "desk", 7.0},          {"ink", "bar", 7.0},
        {"ink", "surface", 7.0},       {"pearl", "night", 7.0},
        {"inkSoft", "bar", 4.5},       {"inkSoft", "surface", 4.5},
        {"lilac", "night", 4.5},       {"accentText", "accent", 4.5},
        {"accentInk", "bar", 4.5},     {"accentInk", "surface", 4.5},
        {"dangerInk", "surface", 4.5}, {"dangerInk", "dangerSurface", 4.5},
        {"warning", "surface", 4.5},   {"tintText", "solo", 4.5},
        {"tintText", "danger", 4.5},   {"success", "surface", 3.0},
        {"successInk", "bar", 4.5},    {"successInk", "surface", 4.5},
    };
    for (const Theme& theme : Themes::all()) {
        INFO(theme.id.toStdString());
        for (const Pair& pair : pairs) {
            INFO(std::string(pair.text) + " on " + pair.ground);
            CHECK(contrast(colour(theme.colours, pair.text), colour(theme.colours, pair.ground)) >=
                  pair.least);
        }
        // The tuner's arc and ticks, Theme.gauge: inkSoft at 70 per cent, a
        // scale to be read from a metre at 3 to 1 on the panel it is in.
        for (const QColor& ground : {theme.colours.bar, theme.colours.surface}) {
            CHECK(contrast(over(theme.colours.inkSoft, 0.7F, ground), ground) >= 3.0);
        }
        // The surfaces come nearer as they lighten, and the theme's own page
        // stays the brightest of them in both kinds (ADR-0114).
        const ThemeColours& colours = theme.colours;
        CHECK(luminance(colours.desk) <= luminance(colours.bar));
        CHECK(luminance(colours.bar) <= luminance(colours.surface));
        CHECK(luminance(colours.surface) <= luminance(Themes::findPage(theme.page)->colours.paper));
        // A dark theme writes light on dark, a light one dark on light.
        CHECK(theme.dark == (luminance(colours.ink) > luminance(colours.surface)));
    }
}

TEST_CASE("Themes: the window is light or dark as the system is, until told", "[app][themes]") {
    Themes themes;
    themes.setSystemDark(false);
    CHECK(themes.appearance() == QStringLiteral("system"));
    CHECK(themes.lightTheme() == QStringLiteral("ghostnote-light"));
    CHECK(themes.darkTheme() == QStringLiteral("ghostnote-dark"));
    CHECK_FALSE(themes.dark());
    CHECK(themes.current() == QStringLiteral("ghostnote-light"));
    CHECK(themes.colours() == Themes::find(u"ghostnote-light")->colours);

    Changes changes(themes);
    themes.setSystemDark(true);
    CHECK(changes.count == 1);
    CHECK(themes.dark());
    CHECK(themes.current() == QStringLiteral("ghostnote-dark"));
    CHECK(themes.colours() == Themes::find(u"ghostnote-dark")->colours);

    // Light whatever the system is.
    themes.setAppearance(QStringLiteral("light"));
    CHECK(changes.count == 2);
    CHECK_FALSE(themes.dark());
    themes.setSystemDark(false);
    themes.setSystemDark(true);
    CHECK(changes.count == 2);
    CHECK(themes.current() == QStringLiteral("ghostnote-light"));

    themes.setAppearance(QStringLiteral("dark"));
    CHECK(themes.dark());
    themes.setAppearance(QStringLiteral("system"));
    themes.setSystemDark(false);
    CHECK_FALSE(themes.dark());
}

TEST_CASE("Themes: a theme chosen shows, and is kept for its kind", "[app][themes]") {
    Themes themes;
    themes.setSystemDark(false);

    // A dark theme chosen in a light window makes it dark.
    CHECK(themes.choose(QStringLiteral("high-contrast")));
    CHECK(themes.appearance() == QStringLiteral("dark"));
    CHECK(themes.darkTheme() == QStringLiteral("high-contrast"));
    CHECK(themes.lightTheme() == QStringLiteral("ghostnote-light"));
    CHECK(themes.current() == QStringLiteral("high-contrast"));

    // A light one makes it light again, and the dark one stays kept.
    CHECK(themes.choose(QStringLiteral("sepia")));
    CHECK(themes.appearance() == QStringLiteral("light"));
    CHECK(themes.current() == QStringLiteral("sepia"));
    CHECK(themes.darkTheme() == QStringLiteral("high-contrast"));

    // Following the system, each kind shows its own.
    themes.setAppearance(QStringLiteral("system"));
    themes.setSystemDark(false);
    CHECK(themes.current() == QStringLiteral("sepia"));
    themes.setSystemDark(true);
    CHECK(themes.current() == QStringLiteral("high-contrast"));

    // A theme of the kind the system shows keeps following it.
    CHECK(themes.choose(QStringLiteral("ghostnote-dark")));
    CHECK(themes.appearance() == QStringLiteral("system"));
    CHECK(themes.current() == QStringLiteral("ghostnote-dark"));

    // No theme of that name: nothing changes.
    Changes changes(themes);
    CHECK_FALSE(themes.choose(QStringLiteral("nothing")));
    CHECK(changes.count == 0);
    CHECK(themes.current() == QStringLiteral("ghostnote-dark"));
}

TEST_CASE("Themes: only what it knows is taken", "[app][themes]") {
    Themes themes;
    themes.setAppearance(QStringLiteral("sideways"));
    CHECK(themes.appearance() == QStringLiteral("system"));

    // A theme of the other kind, or none, is the kind's default: a theme kept
    // in the settings that is gone gives the default.
    themes.setLightTheme(QStringLiteral("sepia"));
    CHECK(themes.lightTheme() == QStringLiteral("sepia"));
    themes.setLightTheme(QStringLiteral("high-contrast"));
    CHECK(themes.lightTheme() == QStringLiteral("ghostnote-light"));
    themes.setDarkTheme(QStringLiteral("high-contrast"));
    themes.setDarkTheme(QString());
    CHECK(themes.darkTheme() == QStringLiteral("ghostnote-dark"));
    themes.setDarkTheme(QStringLiteral("gone"));
    CHECK(themes.darkTheme() == QStringLiteral("ghostnote-dark"));

    // The menus' lists: each kind's themes in order, by id and name.
    const QVariantList light = Themes::lightThemes();
    const QVariantList dark = Themes::darkThemes();
    REQUIRE(light.size() == 2);
    REQUIRE(dark.size() == 2);
    CHECK(light[0].toMap()[QStringLiteral("id")] == QStringLiteral("ghostnote-light"));
    CHECK(light[0].toMap()[QStringLiteral("name")] == QStringLiteral("Ghost Daylight"));
    CHECK(light[1].toMap()[QStringLiteral("name")] == QStringLiteral("Sepia"));
    CHECK(dark[0].toMap()[QStringLiteral("id")] == QStringLiteral("ghostnote-dark"));
    CHECK(dark[0].toMap()[QStringLiteral("name")] == QStringLiteral("Ghost Midnight"));
    CHECK(dark[1].toMap()[QStringLiteral("id")] == QStringLiteral("high-contrast"));
    CHECK(dark[1].toMap()[QStringLiteral("name")] == QStringLiteral("High contrast"));
}

TEST_CASE("Themes: the page is the theme's own, or the one chosen for its kind", "[app][themes]") {
    Themes themes;
    themes.setSystemDark(false);
    CHECK(themes.lightThemePage().isEmpty());
    CHECK(themes.darkThemePage().isEmpty());
    CHECK(themes.currentPage() == QStringLiteral("white"));
    CHECK_FALSE(themes.pageDark());
    CHECK(themes.page() == Themes::findPage(u"white")->colours);
    CHECK(luminance(themes.page().staff) > luminance(themes.page().ink));
    themes.choose(QStringLiteral("sepia"));
    CHECK(themes.currentPage() == QStringLiteral("cream"));

    // A page chosen for the light themes shows in each of them.
    Changes changes(themes);
    themes.setLightThemePage(QStringLiteral("black"));
    CHECK(changes.count == 1);
    CHECK(themes.lightThemePage() == QStringLiteral("black"));
    CHECK(themes.currentPage() == QStringLiteral("black"));
    CHECK(themes.pageDark());
    CHECK(themes.page() == Themes::findPage(u"black")->colours);
    themes.choose(QStringLiteral("ghostnote-light"));
    CHECK(themes.currentPage() == QStringLiteral("black"));
    themes.setLightThemePage(QStringLiteral("black"));
    CHECK(changes.count == 2);

    // The dark themes keep their own until one is chosen for them.
    themes.setAppearance(QStringLiteral("dark"));
    CHECK(themes.currentPage() == QStringLiteral("dark"));
    themes.choose(QStringLiteral("high-contrast"));
    CHECK(themes.currentPage() == QStringLiteral("black"));
    themes.setDarkThemePage(QStringLiteral("white"));
    CHECK(themes.currentPage() == QStringLiteral("white"));
    CHECK_FALSE(themes.pageDark());
    themes.setDarkThemePage(QString());
    CHECK(themes.currentPage() == QStringLiteral("black"));

    // A page that is none, as one kept in the settings that is gone, is the
    // theme's own.
    themes.setDarkThemePage(QStringLiteral("white"));
    themes.setDarkThemePage(QStringLiteral("gone"));
    CHECK(themes.darkThemePage().isEmpty());
    CHECK(themes.currentPage() == QStringLiteral("black"));

    // The menus' list: every page in order, by id and name.
    const QVariantList pages = Themes::pages();
    REQUIRE(pages.size() == 4);
    CHECK(pages[0].toMap()[QStringLiteral("id")] == QStringLiteral("white"));
    CHECK(pages[1].toMap()[QStringLiteral("name")] == QStringLiteral("Cream"));
    CHECK(pages[3].toMap()[QStringLiteral("id")] == QStringLiteral("black"));
}

TEST_CASE("Themes: palettes are independent per theme and restore by id", "[app][themes]") {
    Themes themes;
    for (const auto& theme : Themes::all()) {
        REQUIRE(themes.choose(theme.id));
        const auto choices = themes.palettes();
        REQUIRE(choices.size() == 4);
        CHECK(themes.colours() == theme.colours);
        for (const auto& choice : choices) {
            themes.setPalette(choice.toMap().value(QStringLiteral("id")).toString());
            const auto c = themes.colours();
            checkEveryColour(c);
            CHECK(contrast(c.ink, c.surface) >= 7.0);
            CHECK(contrast(c.accentText, c.accent) >= 4.5);
            CHECK(contrast(c.accentInk, c.bar) >= 4.5);
        }
        CHECK_FALSE(themes.colours() == theme.colours);
    }
    Themes reopened;
    reopened.setPaletteChoices(themes.paletteChoices());
    for (const auto& theme : Themes::all()) {
        REQUIRE(reopened.choose(theme.id));
        CHECK_FALSE(reopened.colours() == theme.colours);
        reopened.setPalette(QString());
        CHECK(reopened.colours() == theme.colours);
    }
}

// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QColor>
#include <QMetaProperty>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSet>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <themes.hpp>
#include <track_colours.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

using ghostnote::app::kTrackColourContrast;
using ghostnote::app::PageColours;
using ghostnote::app::PageStyle;
using ghostnote::app::shownTrackColour;
using ghostnote::app::Theme;
using ghostnote::app::ThemeColours;
using ghostnote::app::Themes;
using ghostnote::app::trackPalettes;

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

struct MeasuredSummary {
    double inkSurface = 0.0;
    double inkBar = 0.0;
    double inkSoftSurface = 0.0;
    double inkSoftBar = 0.0;
    double pearlNight = 0.0;
    double pearlSoftNight = 0.0;
    double lilacNight = 0.0;
    double accentText = 0.0;
    double accentInkSurface = 0.0;
    double accentInkBar = 0.0;
    double accentInkWash = 0.0;
    double dangerInkSurface = 0.0;
    double dangerInkBar = 0.0;
    double dangerInkDangerSurface = 0.0;
    double successInkSurface = 0.0;
    double successInkWash = 0.0;
    double warningSurface = 0.0;
    double tintDanger = 0.0;
    double tintSolo = 0.0;
    double gaugeMin = 0.0;
    double lineMin = 0.0;
    double disabledMin = 0.0;
    double trackMin = 0.0;
};

// Check every contrast pair and structural invariant of a resolved ThemeColours
// (either a base theme or one of its palettes), and return its measured summary.
MeasuredSummary checkThemeColours(const ThemeColours& colours, bool dark, bool highContrast,
                                  bool checkPageBrightest, const QString& ownPageId,
                                  const std::string& label) {
    INFO(label);
    const double textMin = highContrast ? 7.0 : 4.5;
    const double graphicMin = highContrast ? 4.5 : 3.0;
    const Pair pairs[] = {
        {"ink", "desk", 7.0},
        {"ink", "bar", 7.0},
        {"ink", "surface", 7.0},
        {"ink", "dangerSurface", 7.0},
        {"pearl", "night", 7.0},
        {"inkSoft", "bar", textMin},
        {"inkSoft", "surface", textMin},
        {"lilac", "night", textMin},
        {"accentText", "accent", textMin},
        {"accentInk", "bar", textMin},
        {"accentInk", "surface", textMin},
        {"dangerInk", "surface", textMin},
        {"dangerInk", "bar", textMin},
        {"dangerInk", "dangerSurface", textMin},
        {"warning", "surface", textMin},
        {"warning", "bar", textMin},
        {"tintText", "solo", textMin},
        {"tintText", "danger", textMin},
        {"success", "surface", highContrast ? 7.0 : 3.0},
        {"success", "bar", highContrast ? 7.0 : 3.0},
        {"successInk", "bar", textMin},
        {"successInk", "surface", textMin},
        {"accent", "bar", highContrast ? 7.0 : 3.0},
        {"accent", "surface", highContrast ? 7.0 : 3.0},
        {"danger", "bar", 3.0},
        {"danger", "surface", 3.0},
    };
    for (const Pair& pair : pairs) {
        const double ratio = contrast(colour(colours, pair.text), colour(colours, pair.ground));
        INFO(std::string(pair.text) + " on " + pair.ground + " = " + std::to_string(ratio));
        CHECK(ratio >= pair.least);
    }

    // Command bar quiet text (pearlSoft = pearl at 62 % over night).
    const double pearlSoftRatio =
        contrast(over(colours.pearl, 0.62F, colours.night), colours.night);
    INFO("pearlSoft on night = " << pearlSoftRatio);
    CHECK(pearlSoftRatio >= textMin);

    // The tuner's arc and ticks (Theme.gauge: inkSoft at 70 %) on panels and cards.
    const double gaugeBar = contrast(over(colours.inkSoft, 0.7F, colours.bar), colours.bar);
    const double gaugeSurface =
        contrast(over(colours.inkSoft, 0.7F, colours.surface), colours.surface);
    INFO("gauge on bar = " << gaugeBar << ", on surface = " << gaugeSurface);
    CHECK(gaugeBar >= graphicMin);
    CHECK(gaugeSurface >= graphicMin);

    // Selection and chosen chips (accentWash: accentInk at 22 % dark / 13 % light),
    // hover (ink at 7 %) and pressed (ink at 14 %), and tuner in-tune badge
    // (successWash: success at 22 % dark / 16 % light).
    const float accentAlpha = dark ? 0.22F : 0.13F;
    const float successAlpha = dark ? 0.22F : 0.16F;
    double accentWashMin = 21.0;
    double successWashMin = 21.0;
    for (const QColor& ground : {colours.bar, colours.surface}) {
        const QColor accentWash = over(colours.accentInk, accentAlpha, ground);
        const double aiWash = contrast(colours.accentInk, accentWash);
        const double inkWash = contrast(colours.ink, accentWash);
        INFO("accentInk on accentWash = " << aiWash << ", ink on accentWash = " << inkWash);
        CHECK(aiWash >= 4.5);
        CHECK(inkWash >= (highContrast ? 7.0 : 4.5));
        accentWashMin = std::min(accentWashMin, aiWash);

        const QColor successWash = over(colours.success, successAlpha, ground);
        const double siWash = contrast(colours.successInk, successWash);
        const double inkSuccessWash = contrast(colours.ink, successWash);
        INFO("successInk on successWash = " << siWash);
        CHECK(siWash >= 4.5);
        CHECK(inkSuccessWash >= 7.0);
        successWashMin = std::min(successWashMin, siWash);

        const double inkHover = contrast(colours.ink, over(colours.ink, 0.07F, ground));
        const double inkPressed = contrast(colours.ink, over(colours.ink, 0.14F, ground));
        CHECK(inkHover >= 7.0);
        CHECK(inkPressed >= 7.0);
    }

    // Disabled controls drop to 38 %, never further (docs/interface.md).
    const double disabledBar = contrast(over(colours.ink, 0.38F, colours.bar), colours.bar);
    const double disabledSurface =
        contrast(over(colours.ink, 0.38F, colours.surface), colours.surface);
    const double disabledMin = std::min(disabledBar, disabledSurface);
    INFO("disabled (38%) min = " << disabledMin);
    CHECK(disabledMin >= 2.0);

    // Borders and hinting marks; High contrast requires non-text 3:1 on hairlines and faint marks.
    const double lineBar = contrast(colours.line, colours.bar);
    const double lineSurface = contrast(colours.line, colours.surface);
    const double lineMin = std::min(lineBar, lineSurface);
    if (highContrast) {
        INFO("high-contrast line min = " << lineMin);
        CHECK(lineMin >= 3.0);
        CHECK(contrast(colours.faint, colours.bar) >= 3.0);
        CHECK(contrast(colours.faint, colours.surface) >= 3.0);
    }

    // Track colours adapted for this theme (ADR-0419).
    double trackMin = 21.0;
    for (const QVariant& entry : trackPalettes()) {
        for (const QVariant& hex : entry.toMap().value(QStringLiteral("colours")).toList()) {
            const QColor shown = shownTrackColour(QColor(hex.toString()), colours);
            const double onSurface = contrast(shown, colours.surface);
            const double onTintText = contrast(shown, colours.tintText);
            CHECK(onSurface >= kTrackColourContrast);
            CHECK(onTintText >= kTrackColourContrast);
            trackMin = std::min({trackMin, onSurface, onTintText});
        }
    }

    // The surfaces come nearer as they lighten, and the theme's own page
    // stays the brightest of them in both kinds (ADR-0114).
    CHECK(luminance(colours.desk) <= luminance(colours.bar));
    CHECK(luminance(colours.bar) <= luminance(colours.surface));
    if (checkPageBrightest) {
        CHECK(luminance(colours.surface) <= luminance(Themes::findPage(ownPageId)->colours.paper));
    }
    // A dark theme writes light on dark, a light one dark on light.
    CHECK(dark == (luminance(colours.ink) > luminance(colours.surface)));

    return {
        .inkSurface = contrast(colours.ink, colours.surface),
        .inkBar = contrast(colours.ink, colours.bar),
        .inkSoftSurface = contrast(colours.inkSoft, colours.surface),
        .inkSoftBar = contrast(colours.inkSoft, colours.bar),
        .pearlNight = contrast(colours.pearl, colours.night),
        .pearlSoftNight = pearlSoftRatio,
        .lilacNight = contrast(colours.lilac, colours.night),
        .accentText = contrast(colours.accentText, colours.accent),
        .accentInkSurface = contrast(colours.accentInk, colours.surface),
        .accentInkBar = contrast(colours.accentInk, colours.bar),
        .accentInkWash = accentWashMin,
        .dangerInkSurface = contrast(colours.dangerInk, colours.surface),
        .dangerInkBar = contrast(colours.dangerInk, colours.bar),
        .dangerInkDangerSurface = contrast(colours.dangerInk, colours.dangerSurface),
        .successInkSurface = contrast(colours.successInk, colours.surface),
        .successInkWash = successWashMin,
        .warningSurface = contrast(colours.warning, colours.surface),
        .tintDanger = contrast(colours.tintText, colours.danger),
        .tintSolo = contrast(colours.tintText, colours.solo),
        .gaugeMin = std::min(gaugeBar, gaugeSurface),
        .lineMin = lineMin,
        .disabledMin = disabledMin,
        .trackMin = trackMin,
    };
}

// Counts what `themes` says has changed.
struct Changes {
    explicit Changes(Themes& themes) {
        QObject::connect(&themes, &Themes::changed, &themes, [this] { ++count; });
    }
    int count = 0;
};

} // namespace

TEST_CASE("Themes: menu swatches match their source without switching themes", "[app][themes]") {
    for (const auto& entry : Themes::lightThemes() + Themes::darkThemes()) {
        const auto row = entry.toMap();
        const auto* theme = Themes::find(row.value(QStringLiteral("id")).toString());
        REQUIRE(theme);
        const auto samples = row.value(QStringLiteral("samples")).toList();
        REQUIRE(samples.size() == 5);
        CHECK(samples.at(1).value<QColor>() == theme->colours.surface);
    }
    for (const auto& entry : Themes::pages()) {
        const auto row = entry.toMap();
        const auto* page = Themes::findPage(row.value(QStringLiteral("id")).toString());
        REQUIRE(page);
        const auto samples = row.value(QStringLiteral("samples")).toList();
        REQUIRE(samples.size() == 4);
        CHECK(samples.front().value<QColor>() == page->colours.paper);
    }
}

TEST_CASE("Themes: how a theme, a palette and a page would look is told without choosing them",
          "[app][themes]") {
    const auto look = Themes::look(QStringLiteral("ghostnote-dark"), QString(), QString());
    CHECK(look.value(QStringLiteral("dark")).toBool());
    const auto* dark = Themes::find(QStringLiteral("ghostnote-dark"));
    REQUIRE(dark);
    const auto surface = [](const QVariantMap& of) {
        return of.value(QStringLiteral("colours")).value<ghostnote::app::ThemeColours>().surface;
    };
    CHECK(surface(look) == dark->colours.surface);
    CHECK(Themes::look(QStringLiteral("no theme"), QString(), QString()).isEmpty());

    // What is chosen looks as its own look says.
    Themes themes;
    themes.choose(QStringLiteral("sepia"));
    const QString palette = themes.palettes().at(1).toMap().value(QStringLiteral("id")).toString();
    CHECK(surface(Themes::look(QStringLiteral("sepia"), palette, QString())) !=
          themes.colours().surface);
    themes.setPalette(palette);
    CHECK(surface(Themes::look(QStringLiteral("sepia"), palette, QString())) ==
          themes.colours().surface);
}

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
    // marks at 3; the playback cursor (Theme.playbackInk) at 4.5.
    const Pair pairs[] = {
        {"ink", "paper", 7.0},         {"staff", "paper", 4.0},   {"accentInk", "paper", 4.5},
        {"accentText", "accent", 4.5}, {"warning", "paper", 3.0}, {"accent", "paper", 3.0},
    };
    const QColor veil(QColor::fromRgbF(0.07F, 0.06F, 0.03F));
    std::printf("\n[Page Contrast Summary (WCAG 2.1)]\n");
    for (const PageStyle& page : Themes::pageStyles()) {
        INFO(page.id.toStdString());
        const bool isBlack = page.id == QStringLiteral("black");
        for (const Pair& pair : pairs) {
            const double ratio =
                contrast(colour(page.colours, pair.text), colour(page.colours, pair.ground));
            INFO(std::string(pair.text) + " on " + pair.ground + " = " + std::to_string(ratio));
            CHECK(ratio >= pair.least);
            if (isBlack) {
                CHECK(ratio >= 7.0);
            }
        }
        const QColor playbackInk =
            page.dark ? QColor(QStringLiteral("#58dec9")) : QColor(QStringLiteral("#007368"));
        const double playbackRatio = contrast(playbackInk, page.colours.paper);
        INFO("playbackInk on paper = " << playbackRatio);
        CHECK(playbackRatio >= (isBlack ? 7.0 : 4.5));

        // A dark page has light ink.
        CHECK(page.dark == (luminance(page.colours.ink) > luminance(page.colours.paper)));

        const double inkPaper = contrast(page.colours.ink, page.colours.paper);
        const double staffPaper = contrast(page.colours.staff, page.colours.paper);
        const double accentInkPaper = contrast(page.colours.accentInk, page.colours.paper);
        const double accentTextAccent = contrast(page.colours.accentText, page.colours.accent);
        const double warningPaper = contrast(page.colours.warning, page.colours.paper);
        std::printf("  %-8s | ink=%.2f staff=%.2f accentInk=%.2f accentText=%.2f "
                    "warning=%.2f playback=%.2f\n",
                    page.id.toUtf8().constData(), inkPaper, staffPaper, accentInkPaper,
                    accentTextAccent, warningPaper, playbackRatio);

        // Light pages viewed in a dark theme sit under pageVeil (16% dark dimming).
        if (!page.dark) {
            const QColor veiled = over(veil, 0.16F, page.colours.paper);
            const double veiledInk = contrast(page.colours.ink, veiled);
            const double veiledStaff = contrast(page.colours.staff, veiled);
            const double veiledAccentInk = contrast(page.colours.accentInk, veiled);
            const double veiledWarning = contrast(page.colours.warning, veiled);
            const double veiledPlayback = contrast(playbackInk, veiled);
            INFO("veiled: ink=" << veiledInk << " staff=" << veiledStaff << " accentInk="
                                << veiledAccentInk << " warning=" << veiledWarning);
            CHECK(veiledInk >= 7.0);
            CHECK(veiledStaff >= 3.5);
            CHECK(veiledAccentInk >= 4.5);
            CHECK(veiledWarning >= 3.0);
            CHECK(veiledPlayback >= 3.0);
            std::printf(
                "    veiled | ink=%.2f staff=%.2f accentInk=%.2f warning=%.2f playback=%.2f\n",
                veiledInk, veiledStaff, veiledAccentInk, veiledWarning, veiledPlayback);
        }
    }
}

TEST_CASE("Themes: each theme's colours read against what they lie on", "[app][themes]") {
    // Text at 7 to 1 (WCAG's AAA), what explains or is written on a fill at
    // 4.5, hues and what is a shape or a short bold word on a hue at 3
    // (WCAG's non-text contrast), and High contrast held to 7:1 on text and
    // 3:1 on hairlines.
    std::printf("\n[Theme & Palette Contrast Summary (WCAG 2.1)]\n");
    for (const Theme& theme : Themes::all()) {
        const bool isHighContrast = theme.id == QStringLiteral("high-contrast");
        const MeasuredSummary s = checkThemeColours(theme.colours, theme.dark, isHighContrast, true,
                                                    theme.page, theme.id.toStdString());
        std::printf(
            "  %-15s %-11s | ink/surf=%.2f ink/bar=%.2f soft/surf=%.2f soft/bar=%.2f "
            "pearl/night=%.2f pSoft=%.2f lilac=%.2f accTxt=%.2f accInk/surf=%.2f accInk/bar=%.2f "
            "accWash=%.2f dngInk/surf=%.2f dngInk/bar=%.2f dngInk/dngS=%.2f sucInk/surf=%.2f "
            "sucWash=%.2f warn=%.2f tint/dng=%.2f tint/solo=%.2f gauge=%.2f line=%.2f dis=%.2f "
            "trk=%.2f\n",
            theme.id.toUtf8().constData(), "(default)", s.inkSurface, s.inkBar, s.inkSoftSurface,
            s.inkSoftBar, s.pearlNight, s.pearlSoftNight, s.lilacNight, s.accentText,
            s.accentInkSurface, s.accentInkBar, s.accentInkWash, s.dangerInkSurface, s.dangerInkBar,
            s.dangerInkDangerSurface, s.successInkSurface, s.successInkWash, s.warningSurface,
            s.tintDanger, s.tintSolo, s.gaugeMin, s.lineMin, s.disabledMin, s.trackMin);
    }
}

TEST_CASE("Themes: the voice chosen reads on the command bar of every theme", "[app][themes]") {
    // The bar is dark in the light themes too.
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(
        "import QtQuick\nimport Ghostnote.App\n"
        "QtObject { property var hues: [2, 3, 4].map(voice => Theme.voiceHue(voice, false)) }",
        QUrl(QStringLiteral("hues.qml")));
    const std::unique_ptr<QObject> object(component.create());
    INFO(component.errorString().toStdString());
    REQUIRE(object);
    const QVariantList hues = object->property("hues").toList();
    REQUIRE(hues.size() == 3);
    Themes themes;
    for (const Theme& theme : Themes::all()) {
        REQUIRE(themes.choose(theme.id));
        for (const QVariant& choice : themes.palettes()) {
            const QString palette = choice.toMap().value(QStringLiteral("id")).toString();
            themes.setPalette(palette);
            const ThemeColours colours = themes.colours();
            QVariantList written = hues;
            written.append(colours.lilac); // the first voice's
            for (const QVariant& each : written) {
                const auto hue = each.value<QColor>();
                INFO(theme.id.toStdString()
                     << "/" << palette.toStdString() << " " << hue.name().toStdString());
                // On the wash of itself that marks the voice (EntryBar.qml).
                CHECK(contrast(hue, over(hue, 0.14F, colours.night)) >= 4.5);
            }
        }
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
    std::printf("\n[Palette Contrast Summary (WCAG 2.1)]\n");
    for (const auto& theme : Themes::all()) {
        REQUIRE(themes.choose(theme.id));
        const bool isHighContrast = theme.id == QStringLiteral("high-contrast");
        const auto choices = themes.palettes();
        REQUIRE(choices.size() == 4);
        CHECK(themes.colours() == theme.colours);
        for (const auto& choice : choices) {
            const QString paletteId = choice.toMap().value(QStringLiteral("id")).toString();
            themes.setPalette(paletteId);
            const auto c = themes.colours();
            checkEveryColour(c);
            const std::string label = theme.id.toStdString() + "/" +
                                      (paletteId.isEmpty() ? "default" : paletteId.toStdString());
            const MeasuredSummary s =
                checkThemeColours(c, theme.dark, isHighContrast, false, theme.page, label);

            // Own-page accent overrides when a palette is active (Themes::page()).
            const PageColours page = themes.page();
            const double pageAccentInk = contrast(page.accentInk, page.paper);
            const double pageAccentText = contrast(page.accentText, page.accent);
            const double pageAccent = contrast(page.accent, page.paper);
            INFO(label << " own-page accentInk=" << pageAccentInk
                       << " accentText=" << pageAccentText);
            CHECK(pageAccentInk >= (isHighContrast ? 7.0 : 4.5));
            CHECK(pageAccentText >= (isHighContrast ? 7.0 : 4.5));
            CHECK(pageAccent >= (isHighContrast ? 7.0 : 3.0));

            if (!paletteId.isEmpty()) {
                std::printf(
                    "  %-15s %-11s | ink/surf=%.2f ink/bar=%.2f soft/surf=%.2f soft/bar=%.2f "
                    "pearl/night=%.2f pSoft=%.2f lilac=%.2f accTxt=%.2f accInk/surf=%.2f "
                    "accInk/bar=%.2f accWash=%.2f gauge=%.2f line=%.2f dis=%.2f trk=%.2f "
                    "pgAccInk=%.2f\n",
                    theme.id.toUtf8().constData(), paletteId.toUtf8().constData(), s.inkSurface,
                    s.inkBar, s.inkSoftSurface, s.inkSoftBar, s.pearlNight, s.pearlSoftNight,
                    s.lilacNight, s.accentText, s.accentInkSurface, s.accentInkBar, s.accentInkWash,
                    s.gaugeMin, s.lineMin, s.disabledMin, s.trackMin, pageAccentInk);
            }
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

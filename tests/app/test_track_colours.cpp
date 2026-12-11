// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's colour as the window shows it in each theme, and the palettes it
// is chosen from (ADR-0419).
#include <QColor>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <themes.hpp>
#include <track_colours.hpp>

#include <algorithm>
#include <cmath>
#include <string>

using ghostnote::app::kTrackColourContrast;
using ghostnote::app::shownTrackColour;
using ghostnote::app::Theme;
using ghostnote::app::Themes;
using ghostnote::app::trackPalettes;

namespace {

// WCAG 2's contrast ratio.
double contrast(const QColor& one, const QColor& other) {
    const auto luminance = [](const QColor& colour) {
        const auto channel = [](float channelValue) {
            const auto value = static_cast<double>(channelValue);
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * channel(colour.redF()) + 0.7152 * channel(colour.greenF()) +
               0.0722 * channel(colour.blueF());
    };
    const double a = luminance(one);
    const double b = luminance(other);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

// Every colour of every palette, and the far corners of the colours.
QList<QColor> everyColour() {
    QList<QColor> colours{QColor(Qt::white),        QColor(Qt::black),
                          QColor(0xff, 0xff, 0x00), QColor(0x00, 0x00, 0x80),
                          QColor(0x00, 0xff, 0xff), QColor(0x80, 0x80, 0x80)};
    for (const QVariant& palette : trackPalettes()) {
        for (const QVariant& hex : palette.toMap().value(QStringLiteral("colours")).toList()) {
            colours.append(QColor(hex.toString()));
        }
    }
    return colours;
}

} // namespace

TEST_CASE("Track colours: every colour shows readable in every theme") {
    for (const Theme& theme : Themes::all()) {
        INFO(theme.id.toStdString());
        for (const QColor& colour : everyColour()) {
            INFO(colour.name().toStdString());
            const QColor shown = shownTrackColour(colour, theme.colours);
            CHECK(contrast(shown, theme.colours.surface) >= kTrackColourContrast);
            CHECK(contrast(shown, theme.colours.tintText) >= kTrackColourContrast);
            // Shown again, it stays: a colour that reads is shown as it is.
            CHECK(shownTrackColour(shown, theme.colours) == shown);
        }
    }
}

TEST_CASE("Track colours: a colour keeps its hue as it is brought to a theme") {
    for (const Theme& theme : Themes::all()) {
        INFO(theme.id.toStdString());
        for (const QVariant& hex : trackPalettes().at(0).toMap().value("colours").toList()) {
            const QColor colour(hex.toString());
            INFO(colour.name().toStdString());
            const QColor shown = shownTrackColour(colour, theme.colours);
            if (colour.hsvSaturationF() < 0.3F) {
                continue; // a grey's hue is not worth keeping
            }
            const float turn = std::abs(shown.hsvHueF() - colour.hsvHueF());
            CHECK(std::min(turn, 1.0F - turn) < 0.04F);
        }
    }
    // An invalid colour shows as the accent.
    const Theme& first = Themes::all().front();
    CHECK(shownTrackColour(QColor(), first.colours) == first.colours.accent);
}

TEST_CASE("Track colours: the palettes give named colours as the song keeps them") {
    const QVariantList palettes = trackPalettes();
    REQUIRE(palettes.size() == 6);
    for (const QVariant& entry : palettes) {
        const QVariantMap palette = entry.toMap();
        INFO(palette.value("name").toString().toStdString());
        CHECK_FALSE(palette.value("name").toString().isEmpty());
        const QVariantList colours = palette.value("colours").toList();
        CHECK(colours.size() >= 8);
        for (const QVariant& hex : colours) {
            CHECK(hex.toString().size() == 7);
            CHECK(QColor(hex.toString()).isValid());
        }
    }
    // The first is the colours the added tracks take, in their order.
    CHECK(palettes.at(0).toMap().value("colours").toList().at(0).toString() ==
          QStringLiteral("#1f9e93"));
}

TEST_CASE("Track colours: the window's follow the song's and the theme") {
    Themes themes;
    themes.setSystemDark(false);
    themes.setAppearance(QStringLiteral("light"));
    int changed = 0;
    QObject::connect(&themes, &Themes::trackColoursChanged, [&changed] { ++changed; });
    // A yellow too light for a light surface shows darker, the same hue.
    themes.setSongColours({QColor(0xff, 0xd3, 0x19), QColor(0x1f, 0x9e, 0x93)});
    REQUIRE(themes.trackColours().size() == 2);
    const QColor light = themes.trackColours().at(0);
    CHECK(light.lightnessF() < QColor(0xff, 0xd3, 0x19).lightnessF());
    CHECK(changed == 1);
    // The same colours again change nothing.
    themes.setSongColours({QColor(0xff, 0xd3, 0x19), QColor(0x1f, 0x9e, 0x93)});
    CHECK(changed == 1);
    // A dark theme shows them anew.
    themes.setAppearance(QStringLiteral("dark"));
    CHECK(changed == 2);
    CHECK(themes.trackColours().at(0) != light);
    CHECK(themes.trackColours().at(0) ==
          shownTrackColour(QColor(0xff, 0xd3, 0x19), themes.colours()));
    // Each palette comes with its colours as the theme shows them.
    const QVariantMap first = themes.trackPalettes().at(0).toMap();
    CHECK(first.value("shown").toList().size() == first.value("colours").toList().size());
}

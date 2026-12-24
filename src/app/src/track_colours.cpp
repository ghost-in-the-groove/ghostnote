// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_colours.hpp"

#include <ghostnote/core/colour.hpp>

#include <QCoreApplication>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <numbers>

namespace ghostnote::app {

namespace {

struct Lab {
    double lightness = 0.0;
    double a = 0.0;
    double b = 0.0;
};

// A channel as QColor gives it, a float.
double linear(float encodedChannel) {
    const auto channel = static_cast<double>(encodedChannel);
    return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
}

double encoded(double channel) {
    return channel <= 0.0031308 ? channel * 12.92 : 1.055 * std::pow(channel, 1.0 / 2.4) - 0.055;
}

// sRGB to OKLab and back (Björn Ottosson's matrices).
Lab labOf(const QColor& colour) {
    const double r = linear(colour.redF());
    const double g = linear(colour.greenF());
    const double b = linear(colour.blueF());
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return {.lightness = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
            .a = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            .b = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s};
}

// The linear red, green and blue of `lab`, which may lie outside 0 to 1.
std::array<double, 3> linearOf(const Lab& lab) {
    const double l = std::pow(lab.lightness + 0.3963377774 * lab.a + 0.2158037573 * lab.b, 3);
    const double m = std::pow(lab.lightness - 0.1055613458 * lab.a - 0.0638541728 * lab.b, 3);
    const double s = std::pow(lab.lightness - 0.0894841775 * lab.a - 1.2914855480 * lab.b, 3);
    return {4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
            -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
            -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s};
}

bool inGamut(const std::array<double, 3>& rgb) {
    constexpr double kSlack = 1e-4;
    return std::ranges::all_of(rgb, [](double c) { return c >= -kSlack && c <= 1.0 + kSlack; });
}

// `lab` at its lightness, its chroma lowered until sRGB holds it.
QColor colourOf(Lab lab) {
    if (!inGamut(linearOf(lab))) {
        double low = 0.0;
        double high = 1.0;
        for (int step = 0; step < 20; ++step) {
            const double scale = (low + high) / 2.0;
            const Lab trial{.lightness = lab.lightness, .a = lab.a * scale, .b = lab.b * scale};
            (inGamut(linearOf(trial)) ? low : high) = scale;
        }
        lab.a *= low;
        lab.b *= low;
    }
    const std::array<double, 3> rgb = linearOf(lab);
    const auto channel = [](double c) {
        return std::clamp(encoded(std::clamp(c, 0.0, 1.0)), 0.0, 1.0);
    };
    return QColor::fromRgbF(static_cast<float>(channel(rgb[0])),
                            static_cast<float>(channel(rgb[1])),
                            static_cast<float>(channel(rgb[2])));
}

double luminance(const QColor& colour) {
    return 0.2126 * linear(colour.redF()) + 0.7152 * linear(colour.greenF()) +
           0.0722 * linear(colour.blueF());
}

bool reads(const QColor& colour, const ThemeColours& theme) {
    return colourContrast(colour, theme.surface) >= kTrackColourContrast &&
           colourContrast(colour, theme.tintText) >= kTrackColourContrast;
}

QStringList hexes(std::initializer_list<std::uint32_t> values) {
    QStringList list;
    list.reserve(static_cast<qsizetype>(values.size()));
    for (const std::uint32_t value : values) {
        list.append(QStringLiteral("#%1").arg(value, 6, 16, QLatin1Char('0')));
    }
    return list;
}

QVariantMap palette(const char* name, const QStringList& colours) {
    return {{QStringLiteral("name"), QString::fromLatin1(name)},
            {QStringLiteral("colours"), colours}};
}

} // namespace

double colourContrast(const QColor& one, const QColor& other) {
    const double a = luminance(one);
    const double b = luminance(other);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

double colourDistance(const QColor& one, const QColor& other) {
    const Lab a = labOf(one);
    const Lab b = labOf(other);
    return std::hypot(a.lightness - b.lightness, a.a - b.a, a.b - b.b);
}

std::optional<double> colourHue(const QColor& colour) {
    constexpr double kGrey = 0.04; // the least chroma that reads as a colour
    const Lab lab = labOf(colour);
    if (std::hypot(lab.a, lab.b) < kGrey) {
        return std::nullopt;
    }
    const double degrees = std::atan2(lab.b, lab.a) * 180.0 / std::numbers::pi;
    return degrees < 0.0 ? degrees + 360.0 : degrees;
}

QColor shownTrackColour(const QColor& stored, const ThemeColours& theme) {
    if (!stored.isValid()) {
        return theme.accent;
    }
    const QColor opaque = stored.toRgb();
    if (reads(opaque, theme)) {
        return opaque;
    }
    // It has two grounds, the surface and the tint text written on its fill,
    // and what reads on both may lie on either side of one of them (a white
    // on a light surface crosses it to read): the lightnesses that read are
    // looked for on a coarse scale, and the nearest to its own is narrowed
    // down toward it.
    const Lab lab = labOf(opaque);
    const auto at = [&lab](double lightness) {
        return colourOf({.lightness = lightness, .a = lab.a, .b = lab.b});
    };
    constexpr int kSteps = 100;
    constexpr double kStep = 1.0 / kSteps;
    double best = -1.0;
    for (int step = 0; step <= kSteps; ++step) {
        const double lightness = step * kStep;
        if (std::abs(lightness - lab.lightness) < std::abs(best - lab.lightness) &&
            reads(at(lightness), theme)) {
            best = lightness;
        }
    }
    if (best < 0.0) {
        return theme.accent; // no lightness of this hue reads here
    }
    // Between it and a step nearer its own lightness, which does not read.
    double inside = best;
    double outside = std::abs(best - lab.lightness) < kStep
                         ? lab.lightness
                         : best + (lab.lightness > best ? kStep : -kStep);
    for (int step = 0; step < 16; ++step) {
        const double middle = (inside + outside) / 2.0;
        (reads(at(middle), theme) ? inside : outside) = middle;
    }
    return at(inside);
}

QVariantList trackPalettes() {
    QStringList added;
    for (const core::Colour& colour : core::trackColours()) {
        added.append(QString::fromStdString(colour.hex()));
    }
    // Names in English, translated by Themes::trackPalettes().
    return {
        palette(QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Ghostnote"), added),
        palette(QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Vivid"),
                hexes({0xe6194b, 0xf58231, 0xffd319, 0x3cb44b, 0x2ec4b6, 0x42a5f5, 0x4363d8,
                       0x7b2cbf, 0xc2185b, 0xf032e6, 0x9a6324, 0x607d8b})),
        palette(QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Pastel"),
                hexes({0xf4a6a6, 0xf7c59f, 0xf6e7a1, 0xc5e3a5, 0xa8e0d1, 0xa8d8e8, 0xa9b8f0,
                       0xcdb4f0, 0xf0b4dc, 0xe8c8b0, 0xd4d4aa, 0xc8ccd4})),
        palette(QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Earth"),
                hexes({0x8c5a3c, 0xb07d48, 0xc9a66b, 0xa0522d, 0x7d8c4a, 0x5a7d5a, 0x6b8e7f,
                       0x4a6b7d, 0x5d5a7d, 0x7d5a6b, 0x9c6b5a, 0x8a8170})),
        palette(QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Neon"),
                hexes({0xff3864, 0xff6b1a, 0xff9e00, 0xf5ff00, 0x9dff00, 0x39ff14, 0x00ff9f,
                       0x00f5ff, 0x3d7bff, 0xb026ff, 0xff2fd6, 0xff5ea0})),
        palette(QT_TRANSLATE_NOOP("ghostnote::app::Themes", "Colour-blind safe"),
                hexes({0xe69f00, 0x56b4e9, 0x009e73, 0xf0e442, 0x0072b2, 0xd55e00, 0xcc79a7,
                       0x999999})),
    };
}

} // namespace ghostnote::app

// SPDX-License-Identifier: AGPL-3.0-or-later
// How a track's colour shows in a theme, and the palettes it is chosen from
// (ADR-0419).
#pragma once

#include "themes.hpp"
#include <QColor>
#include <QVariantList>

namespace ghostnote::app {

/// The least contrast a track's colour keeps with the theme's surface, and
/// with the text written on its fill (WCAG's for graphics).
inline constexpr double kTrackColourContrast = 3.0;

/// `stored` as it shows in a theme: itself when it reads at
/// kTrackColourContrast on the theme's surface and under its tint text, else
/// the nearest colour of the same hue that does, only its perceptual
/// lightness (OKLab) moved, and its chroma lowered where that lightness
/// cannot hold it. An invalid colour shows as the accent.
[[nodiscard]] QColor shownTrackColour(const QColor& stored, const ThemeColours& theme);

/// The palettes the track colour picker offers, each a map of "name" (in
/// English, translated in the context of Themes) and "colours" ("#rrggbb", as
/// stored):
/// the added tracks' colours first, then vivid, pastel, earth, neon and one
/// for colour blindness (Okabe and Ito's).
[[nodiscard]] QVariantList trackPalettes();

} // namespace ghostnote::app

// SPDX-License-Identifier: AGPL-3.0-or-later
// Draws notation display lists with QPainter (ADR-0015).
#pragma once

#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/score_style.hpp>
#include <ghostnote/notation/symbol_colours.hpp>

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QPainter>
#include <QString>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace ghostnote::app {

/// The fonts a score is painted with: the bytes of their font files.
struct ScoreFonts {
    QByteArray music;  ///< the SMuFL music font (Bravura.otf)
    QByteArray text;   ///< the sans-serif text font (Arimo.ttf); empty: the system's
    QByteArray italic; ///< its italic (Arimo-Italic.ttf); empty: the system's
    QByteArray bold;   ///< its bold (Arimo-Bold.ttf); empty: the system's

    /// Bravura.otf, Arimo.ttf, Arimo-Italic.ttf and Arimo-Bold.ttf from
    /// `directory` (a folder or a resource prefix such as ":/fonts"); missing
    /// files stay empty.
    [[nodiscard]] static ScoreFonts fromDirectory(const QString& directory);
};

/// What a score is painted in: its ink on its paper. Black on white for print
/// and by default; the window's dark theme can turn them round (ADR-0114).
struct ScoreColours {
    QColor paper{Qt::white};
    QColor ink{Qt::black};
    /// The lines of the staves, of notation and of tablature: the ink unless
    /// set. On a dark page they are dimmer than the notes and the fret
    /// numbers they carry (ADR-0174).
    QColor staff{};
    /// When 1..4, items owned by another voice (1..4) are painted in a softer
    /// opaque ink; 0 paints every voice in full ink.
    int activeVoice = 0;
    /// While no voice is dimmed, the inks of voices 2 to 4, each its hue on
    /// the page, so that every voice shows apart; an invalid one, as by
    /// default, leaves its voice in the ink. Voice 1 and what the voices
    /// share stay in the ink.
    std::array<QColor, 3> voiceInks{};
    /// The colours the reader chose for the symbols (ADR-0476): one with a
    /// colour has it whatever its voice, but in a voice that is dimmed.
    notation::SymbolColours symbols{};
    /// What the marks only tried are painted in (notation::kTriedVoice): the
    /// ink unless set.
    QColor tried{};
    /// Whether the number each system starts with is painted: not where the
    /// view numbers every measure in a row of its own.
    bool measureNumbers = true;
    friend bool operator==(const ScoreColours&, const ScoreColours&) = default;
};

/// Paints display lists: glyphs of the music font and text as outlines, lines,
/// beams, curves and polygons as shapes, in the order the SVG writer uses.
/// Painting works the same on every platform, without a screen and on any
/// thread: each thread keeps a bounded cache of its own font objects and glyph
/// outlines, and copies share the font bytes.
class ScorePainter {
public:
    static constexpr std::size_t kMaxThreadCacheFaces = 32;

    explicit ScorePainter(ScoreFonts fonts);

    /// Whether the music font could be read.
    [[nodiscard]] bool isValid() const;

    /// Number of font/size outline caches held on the calling thread.
    [[nodiscard]] static std::size_t threadCacheSize();

    /// Paints `list` with one staff space `scale` pixels long, its (0, 0) at
    /// the painter's origin, in the ink of `colours`; what clears the lines
    /// behind a text takes their paper.
    void paint(QPainter& painter, const notation::DisplayList& list, double scale,
               const ScoreColours& colours = {}, notation::ScoreStyle style = {}) const;

    /// `list` on the paper of `colours`, from its top (0 for a page) to its
    /// bottom, at `scale` pixels per staff space and `devicePixelRatio` device
    /// pixels per pixel.
    [[nodiscard]] QImage render(const notation::DisplayList& list, double scale,
                                double devicePixelRatio = 1.0, const ScoreColours& colours = {},
                                notation::ScoreStyle style = {}) const;

    /// Like `render()`, stopping before allocation, between passes, or inside
    /// a pass if `ticket.load(std::memory_order_acquire) != expected` and
    /// returning a null image.
    [[nodiscard]] QImage render(const notation::DisplayList& list, double scale,
                                double devicePixelRatio, const ScoreColours& colours,
                                notation::ScoreStyle style,
                                const std::atomic<std::uint64_t>& ticket,
                                std::uint64_t expected) const;

private:
    ScoreFonts fonts_;
    std::uint64_t id_ = 0;
};

} // namespace ghostnote::app

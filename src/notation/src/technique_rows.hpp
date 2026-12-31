// SPDX-License-Identifier: AGPL-3.0-or-later
// The marks of a guitar's techniques in rows over a staff, rows sharing a
// height where their marks do not meet (ADR-0476).
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/symbol_drawings.hpp>

#include "layout_common.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::notation::detail {

/// The rows of marks over a staff, from the staff upwards.
enum class Row : std::uint8_t {
    Ink, ///< what the staff itself draws over its top line: takes room, draws nothing
    Articulation,
    Bend,
    Whammy,
    Vibrato,
    Ornament,
    PalmMute,
    LetRing,
    Harmonic,
    Fade,
    Bass,
    Scrape,
    Stroke,
    Golpe,
    Rasgueado,
    Bow, ///< "pizz." and "arco"
    Wah,
    Tremolo,
    Fermata
};
inline constexpr std::size_t kRowCount = static_cast<std::size_t>(Row::Fermata) + 1;

/// "1", "½", "1¼": `cents` in tones to the nearest quarter, for bends and the
/// whammy bar; empty under an eighth of a tone.
[[nodiscard]] std::string toneText(int cents);

/// Draws one stroke waving from `from` to `to` (one y), `amplitude` high either
/// side and `period` long, in whole half waves.
void waveLine(DisplayList& list, Point from, Point to, double amplitude, double period,
              CurveItem pen);

/// Where a mark is written: its column's centre and where its notes end, its
/// measure and its voice.
struct MarkPlace {
    double centre = 0.0;
    double end = 0.0;
    std::size_t measure = 0;
    std::uint8_t voice = 0;

    /// The same place for a mark of voice `whose`, 0 for one several share.
    [[nodiscard]] MarkPlace of(std::uint8_t whose) const noexcept {
        MarkPlace place = *this;
        place.voice = whose;
        return place;
    }
};

/// Collects the marks of a line of music column by column. Each row has one
/// baseline along the line, as low as the marks under it allow: a "P.M." and a
/// vibrato that do not meet are written at one height.
class TechniqueRows {
public:
    TechniqueRows(const EngravingFont& font, const SymbolDrawings& drawings)
        : font_(font), drawings_(drawings) {}

    /// The marks of the column at `place`; columns come in time order, rests
    /// included. Ornaments, harmonics with a fret of their own and the vibrato
    /// of the tablature's strings come apart, below.
    void column(const ColumnTechniques& marks, const MarkPlace& place);

    /// Whether column() has anything to do with `marks`: marks to add or runs
    /// to end.
    [[nodiscard]] bool wants(const ColumnTechniques& marks) const noexcept {
        return marks.any() || palmMute_.open || letRing_.open || whammyRun_;
    }

    /// How far a bend goes, over the note, where the staff cannot write it.
    void bend(int cents, const MarkPlace& place);

    /// The wave of a vibrato over the staff.
    void vibrato(core::Vibrato vibrato, const MarkPlace& place) {
        wave(Row::Vibrato, vibrato, place.centre, Role::Vibrato, place);
    }

    /// The sign of a trill, a mordent or a turn with `frets`, the other notes',
    /// over it when there are any; a trill waves on to where its note ends.
    void ornament(Glyph sign, std::string frets, const MarkPlace& place);
    /// The frets alone, in parentheses, where a standard staff has the sign.
    void otherFrets(const std::string& frets, const MarkPlace& place);

    /// "A.H." and the like, and the fret the other hand touches over it when it
    /// is not empty.
    void harmonic(core::HarmonicKind kind, std::string node, const MarkPlace& place);

    /// A glyph centred at `centre`, `lift` over the bottom of its row.
    void sign(Row row, Glyph glyph, double centre, const MarkPlace& place, Role role,
              double scale = 1.0, double lift = 0.2);

    /// Keeps room in `row` between `left` and `right` for ink `height` high,
    /// starting `bottom` over the bottom of the row.
    void reserve(Row row, double left, double right, double height, double bottom = 0.0);
    /// What `row` draws, its y from the bottom of the row.
    [[nodiscard]] DisplayList& ink(Row row) { return items_[static_cast<std::size_t>(row)]; }

    [[nodiscard]] bool empty() const noexcept;

    /// Ends the open runs, stacks the rows over `top` (negative above the
    /// staff) and moves their marks into `list`. A palm mute or let ring that
    /// `next`, the marks the next line starts with, goes on with is cut at
    /// `end`, the end of the line, without its closing (ADR-0190).
    void place(DisplayList& list, double top, double end, const ColumnTechniques& next = {});

    /// The bottom of `row` once placed.
    [[nodiscard]] double bottom(Row row) const { return bottom_[static_cast<std::size_t>(row)]; }

private:
    struct Span {
        double left = 0.0;
        double right = 0.0;
        double height = 0.0;
        double bottom = 0.0; // over the row's own, where it went over another
    };

    struct Run {
        bool open = false;
        double from = 0.0; // the centre of its first column
        double last = 0.0; // and of its last
        double to = 0.0;   // where the notes of its last column end
        std::size_t measure = 0;
        std::size_t lastMeasure = 0;
        std::uint8_t voice = 0; // of its columns, 0 when they are of several
        // Of a palm mute: how much of the palm is on at its first column and at its last, and
        // whether any presses less than all of it.
        core::PalmMute palm{};
        core::PalmMute lastPalm{};
        bool partial = false;
    };

    struct PendingTrill {
        double from = 0.0; // where its wave starts
        MarkPlace place;
    };

    static void extend(Run& run, const MarkPlace& place);
    // The strokes a playing style decides, in the row of the written ones.
    void styled(const ColumnTechniques& marks, const MarkPlace& place);
    // A wave from a little before `start`, `over` the bottom of its row.
    void wave(Row row, core::Vibrato vibrato, double start, Role role, const MarkPlace& place,
              double over = 0.0);
    [[nodiscard]] static double waveEnd(double start, const MarkPlace& place);
    double barName(const MarkPlace& place, double baseline);
    void closePalmMute(bool cut, double end);
    void closeLetRing(bool cut, double end);
    void settleTrill(double limit);
    void whammy(const core::BendCurve& curve, const MarkPlace& place);
    void tremolo(int strokes, const MarkPlace& place);
    void barVibrato(core::Vibrato vibrato, const MarkPlace& place);
    // How far over the bottom of `row` a mark `height` high goes so as not to
    // meet the one of the column before: over it, or on the row once more where
    // that one went over another. Rows with one mark a column.
    [[nodiscard]] double stepOver(Row row, double left, double right, double height) const;
    // Italic words from a little left of the column's centre.
    void words(Row row, std::string content, const MarkPlace& place);
    void text(Row row, std::string content, Point origin, double size, const MarkPlace& place,
              TextAlign align = TextAlign::Centre, TextFace face = TextFace::Bold);
    // How high the row over `spans` has to start; then the skyline takes it.
    [[nodiscard]] double liftOver(std::span<const Span> spans) const;
    void raise(std::span<const Span> spans, double lift);

    const EngravingFont& font_;
    SymbolDrawings drawings_;
    std::array<DisplayList, kRowCount> items_{}; // y from the bottom of the row
    std::array<std::vector<Span>, kRowCount> spans_{};
    std::array<double, kRowCount> bottom_{};
    std::vector<Span> skyline_; // apart and in order, the height of what is under
    Run palmMute_;
    Run letRing_;
    std::optional<PendingTrill> trill_;
    bool named_ = false;         // "P.M." is written on the line
    std::size_t namedUntil_ = 0; // the last measure of the run before
    bool whammyRun_ = false;     // the last column had a whammy bar
    int whammyDepth_ = 0;        // the last figure of the whammy bar, in cents
    core::HarmonicKind harmonic_ = core::HarmonicKind::None; // the last one named
    // Where the last label of each kind ends.
    static constexpr double kNowhere = -1e9;
    double whammyRight_ = kNowhere;
    double fretsRight_ = kNowhere;    // of ornaments
    double harmonicRight_ = kNowhere; // of the names
    double nodeRight_ = kNowhere;     // of the frets over them
    double letRingRight_ = kNowhere;  // of the words
};

/// Tablature of a fretted staff; `alone` when no standard notation of the staff
/// shows, and `rhythm` when its stems do.
[[nodiscard]] std::unique_ptr<StaffWriter>
makeTabWriter(const core::Song& song, std::size_t track, std::size_t staff,
              const EngravingFont& font, bool alone, bool rhythm, const SymbolDrawings& drawings);

} // namespace ghostnote::notation::detail

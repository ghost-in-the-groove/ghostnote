// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's written tempo walked once (ADR-0388): where each measure's
// seconds go, with its gradual changes (ADR-0082) and its fermatas (ADR-0085),
// for the sequence (ADR-0017) and the recording's sync map (ADR-0381,
// ADR-0392).
#pragma once

#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::core {

/// The tempo of every written measure of a song, times a speed, as segments:
/// from an offset (in whole notes, as a double) on, the speed in whole notes
/// a second holds, or moves by a slope per whole note after a gradual change
/// (ADR-0082). What a fermata holds runs its stretch times slower (ADR-0085).
/// Exact offsets are converted once, so equal positions give equal seconds.
/// Made in one pass over the song; a measure's seconds are then read from its
/// few segments.
class TempoMap {
public:
    /// The tempo of `song` played at `speed` (1 for the written tempo, 0.5
    /// for half as fast).
    explicit TempoMap(const Song& song, double speed = 1.0);

    /// How fast it is played: 1 for the written tempo.
    [[nodiscard]] double speed() const noexcept { return speed_; }

    /// Seconds from the start of measure `m` to `offset` whole notes into it;
    /// past its end, its last tempo goes on. A change exactly at `offset`
    /// starts after it.
    [[nodiscard]] double secondsInto(std::size_t m, double offset) const noexcept;

    /// The inverse of secondsInto(): the whole notes `seconds` after the start
    /// of measure `m` are at; past its end, its last tempo goes on.
    [[nodiscard]] double wholesInto(std::size_t m, double seconds) const noexcept;

    /// The seconds at which each measure starts, as written (every measure
    /// once, no repeat), and then where the song ends: one more than the
    /// measures. A measure takes no time less than none.
    [[nodiscard]] std::vector<double> measureStarts(const Song& song) const;

    /// Plays the measures of `order` (Song::playOrder()) one after another
    /// from 0 s: calls `visit(measure, start, end)` for each, in seconds, and
    /// returns where the last ends. What the sequence's played measures are
    /// made of, and the recording's sync map's at the written tempo (ADR-0392).
    template <class Visit>
    double forEachPlayedMeasure(const Song& song, std::span<const std::size_t> order,
                                Visit&& visit) const {
        double seconds = 0.0;
        for (const std::size_t m : order) {
            const double end =
                seconds +
                secondsInto(m, song.measureHeader(m).timeSignature.measureLength().toDouble());
            visit(m, seconds, end);
            seconds = end;
        }
        return seconds;
    }

    struct Segment {
        double offset = 0.0;
        double seconds = 0.0; ///< from the start of the measure
        double speed = 0.0;   ///< whole notes a second at `offset`
        double slope = 0.0;   ///< change of speed per whole note
        double stretch = 1.0; ///< of the fermatas holding it: the written speed is speed * stretch
        friend bool operator==(const Segment&, const Segment&) = default;
    };

    /// The tempo segments of measure `m`, in order.
    [[nodiscard]] std::span<const Segment> segments(std::size_t m) const noexcept {
        return std::span(segments_).subspan(first_[m], first_[m + 1] - first_[m]);
    }

    /// Equal when every measure takes the same seconds in the same way.
    friend bool operator==(const TempoMap&, const TempoMap&) = default;

private:
    [[nodiscard]] double speedOf(const Tempo& tempo) const {
        return tempo.wholesPerSecond() * speed_;
    }

    // Cuts the segments of measure m (the last ones) where its holds start and
    // end; a held stretch runs slower: speed and slope divided by its stretch.
    void hold(std::size_t m, const std::vector<FermataHold>& holds);

    double speed_ = 1.0;
    std::vector<Segment> segments_;
    std::vector<std::size_t> first_; // first segment of each measure
};

} // namespace ghostnote::core

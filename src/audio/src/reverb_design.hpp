// SPDX-License-Identifier: AGPL-3.0-or-later
// The reverb's design (ADR-0345): the lengths of its lines for each type and
// space, and the absorbent filter that gives each line the decay set at the
// low, middle and high frequencies (Jot). Shared by the processor and by
// reverbDecay(), which tells the display what the filters make of the decay.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include <array>
#include <cstddef>
#include <span>

namespace ghostnote::audio::detail {

/// The feedback delay network's lines (room and hall).
inline constexpr std::size_t kReverbLines = 16;

/// The plate's tank (Dattorro, 1997), at the rate it was drawn for: two
/// halves, each a modulated allpass, a delay, an allpass and a delay.
inline constexpr double kPlateRate = 29761.0;
struct PlateHalf {
    double modulated = 0.0; ///< the modulated allpass's samples
    double first = 0.0;     ///< the first delay's
    double allpass = 0.0;   ///< the second allpass's
    double second = 0.0;    ///< the second delay's
};
inline constexpr std::array<PlateHalf, 2> kPlateHalves{{
    {.modulated = 672.0, .first = 4453.0, .allpass = 1800.0, .second = 3720.0},
    {.modulated = 908.0, .first = 4217.0, .allpass = 2656.0, .second = 3163.0},
}};

/// The size a space (0 to 100 %) gives the lines: 0.5 to 1.5 times their
/// length.
[[nodiscard]] constexpr double reverbSize(double space) noexcept {
    return 0.5 + (space / 100.0);
}

/// The length of line `line` of a room's or a hall's network at size 1, in
/// ms: spread geometrically over the type's span, each group of four holding
/// short and long ones.
[[nodiscard]] double reverbLineMs(core::ReverbType type, std::size_t line) noexcept;

/// The decay set at the low, middle and high frequencies, in seconds, and
/// the two frequencies between them, in Hz.
struct ReverbDecays {
    double low = 1.0;
    double mid = 1.0;
    double high = 1.0;
    double lowFrequency = 250.0;
    double highFrequency = 4000.0;
};

/// The decays a reverb's `values` set.
[[nodiscard]] ReverbDecays reverbDecays(std::span<const double> values) noexcept;

/// A second-order section: (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2).
struct Section {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
};

/// The absorbent filter of a line `samples` long at `rate` (Jot and Chaigne,
/// 1991): its gain at 0 Hz, between the two frequencies and at the top is
/// what that many samples lose in a decay of `decays`' low, middle and high
/// times (60 dB over the time), a first-order low shelf and high shelf
/// between them; the whole times `scale`.
[[nodiscard]] Section absorbentFilter(double samples, const ReverbDecays& decays, double rate,
                                      double scale) noexcept;

/// The magnitude of `section` at `frequency` Hz at `rate`, in dB.
[[nodiscard]] double sectionDb(const Section& section, double frequency, double rate) noexcept;

/// The gain `samples` keep at `rate` in a decay of `seconds` (60 dB over
/// the time).
[[nodiscard]] double decayGain(double samples, double seconds, double rate) noexcept;

/// Half of the plate's tank at `size` and `rate`: its delays' samples (times
/// the size) and its two allpasses' (as drawn).
struct PlateLoop {
    double delays = 0.0;
    double modulated = 0.0;
    double allpass = 0.0;
};
[[nodiscard]] PlateLoop plateLoop(std::size_t half, double size, double rate) noexcept;

/// Two second-order sections in a row: a low shelf and a high shelf.
struct Shelves {
    Section low{};
    Section high{};
};

/// The magnitude of `shelves` at `frequency` Hz at `rate`, in dB.
[[nodiscard]] double shelvesDb(const Shelves& shelves, double frequency, double rate) noexcept;

/// The absorbent filter of a half of the plate's tank's two delays (each of
/// its allpasses has its own, absorbentFilter() for its delay, inside its
/// loop, so that the sound it holds decays as the rest). The delays are long
/// (a third of a second), so they lose much a pass: second-order shelves
/// (Bristow-Johnson's, a slope of 1) keep the bands apart where first-order
/// ones would reach far into the middle.
[[nodiscard]] Shelves plateFilter(const PlateLoop& loop, const ReverbDecays& decays,
                                  double rate) noexcept;

/// The loops a reverb decays through, in samples: each line of a network,
/// or each half of the plate's tank; `count` of them.
struct ReverbLoops {
    std::array<double, kReverbLines> samples{};
    std::size_t count = 0;
};

/// The loops of a reverb of `type` at `size` and `rate` (a plate's
/// allpasses as drawn, its delays times the size).
[[nodiscard]] ReverbLoops reverbLoops(core::ReverbType type, double size, double rate) noexcept;

} // namespace ghostnote::audio::detail

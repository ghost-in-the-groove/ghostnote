// SPDX-License-Identifier: AGPL-3.0-or-later
// A colour as red, green and blue, and the colours tracks take when they are
// added (ADR-0419).
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ghostnote::core {

class Song;

/// A colour as 8-bit red, green and blue, as files store it. How it shows is
/// the window's business: each theme adapts it so that it reads on its
/// surfaces.
struct Colour {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;

    /// "#rrggbb", in lower case.
    [[nodiscard]] std::string hex() const;
    /// From "#rrggbb" or "rrggbb", in either case; none for anything else.
    [[nodiscard]] static std::optional<Colour> parse(std::string_view text) noexcept;

    friend constexpr bool operator==(Colour, Colour) noexcept = default;
};

/// The colours added tracks take, in order (ADR-0419): twelve hues far apart,
/// of a middle lightness that every theme can adapt.
[[nodiscard]] std::span<const Colour> trackColours() noexcept;

/// The colour a track added to `song` takes: the first of trackColours() that
/// no track of it has, or, once each is taken, the one the track count
/// reaches going round them.
[[nodiscard]] Colour nextTrackColour(const Song& song) noexcept;

} // namespace ghostnote::core

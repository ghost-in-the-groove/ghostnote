// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/colour.hpp>
#include <ghostnote/core/song.hpp>

#include <array>
#include <charconv>
#include <cstddef>
#include <format>
#include <system_error>

namespace ghostnote::core {

namespace {

constexpr Colour rgb(std::uint32_t value) noexcept {
    return {.red = static_cast<std::uint8_t>((value >> 16U) & 0xffU),
            .green = static_cast<std::uint8_t>((value >> 8U) & 0xffU),
            .blue = static_cast<std::uint8_t>(value & 0xffU)};
}

// Teal, orange, pink, green, blue and gold first, as the window showed
// tracks before they had colours of their own; then red, slate, violet,
// cyan, olive and brown.
constexpr std::array kTrackColours{rgb(0x1f9e93), rgb(0xe07b24), rgb(0xd6558f), rgb(0x5c9e2e),
                                   rgb(0x2f7fd0), rgb(0xc9a21a), rgb(0xd0584a), rgb(0x6b7a90),
                                   rgb(0x8a62c9), rgb(0x1fa3c7), rgb(0x8f9a2a), rgb(0xa8703c)};

} // namespace

std::string Colour::hex() const {
    return std::format("#{:02x}{:02x}{:02x}", red, green, blue);
}

std::optional<Colour> Colour::parse(std::string_view text) noexcept {
    if (text.starts_with('#')) {
        text.remove_prefix(1);
    }
    if (text.size() != 6) {
        return std::nullopt;
    }
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return rgb(value);
}

std::span<const Colour> trackColours() noexcept {
    return kTrackColours;
}

Colour nextTrackColour(const Song& song) noexcept {
    for (const Colour& colour : kTrackColours) {
        bool taken = false;
        for (std::size_t t = 0; t < song.trackCount() && !taken; ++t) {
            taken = song.track(t).colour() == colour;
        }
        if (!taken) {
            return colour;
        }
    }
    return kTrackColours[song.trackCount() % kTrackColours.size()];
}

} // namespace ghostnote::core

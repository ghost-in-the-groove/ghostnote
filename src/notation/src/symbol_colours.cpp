// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/symbol_colours.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace ghostnote::notation {

namespace {

// The tones on light and on dark paper, each at least 4.5:1 from the papers of
// the application's themes.
struct Inks {
    std::uint32_t light;
    std::uint32_t dark;
};
constexpr std::array<Inks, kSymbolToneNames.size()> kInks{{{0, 0},
                                                           {0x4d4d4d, 0xb0aeb7},
                                                           {0x1d5a96, 0x9ccbf5},
                                                           {0x1d6b34, 0x8fd9a0},
                                                           {0x8a4600, 0xf7b267},
                                                           {0xa8261d, 0xff9f94},
                                                           {0xa3195b, 0xf5a3c7}}};
constexpr std::uint32_t kFaint = 0x808080; // of what is seen on request (ADR-0495)
constexpr double kReadable = 4.5;          // the contrast of a text that can be read (WCAG 2)

constexpr std::array<double, 3> channels(std::uint32_t rgb) noexcept {
    return {static_cast<double>((rgb >> 16U) & 0xffU), static_cast<double>((rgb >> 8U) & 0xffU),
            static_cast<double>(rgb & 0xffU)};
}

double luminance(const std::array<double, 3>& rgb) noexcept {
    const auto linear = [](double channel) {
        const double value = channel / 255.0;
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(rgb[0]) + 0.7152 * linear(rgb[1]) + 0.0722 * linear(rgb[2]);
}

double ratio(double a, double b) noexcept {
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

} // namespace

double contrast(std::uint32_t a, std::uint32_t b) noexcept {
    return ratio(luminance(channels(a)), luminance(channels(b)));
}

std::optional<std::uint32_t> SymbolColour::on(std::uint32_t paper) const noexcept {
    if (tone == SymbolTone::Notes) {
        return std::nullopt;
    }
    const double under = luminance(channels(paper));
    // The paper white reads better on than black does.
    const bool dark = ratio(under, 1.0) > ratio(under, 0.0);
    if (tone != SymbolTone::Own) {
        const Inks& inks = kInks[static_cast<std::size_t>(tone)];
        return dark ? inks.dark : inks.light;
    }
    std::array<double, 3> ink = channels(rgb);
    const double end = dark ? 255.0 : 0.0;
    constexpr int kSteps = 60; // enough to reach the end from anywhere
    for (int i = 0; i < kSteps && ratio(luminance(ink), under) < kReadable; ++i) {
        for (double& channel : ink) {
            channel += (end - channel) * 0.06;
        }
    }
    std::uint32_t result = 0;
    for (const double channel : ink) {
        result = (result << 8U) | static_cast<std::uint32_t>(std::lround(channel));
    }
    return result;
}

std::string SymbolColour::toString() const {
    return tone == SymbolTone::Own ? std::format("#{:06x}", rgb)
                                   : std::string(kSymbolToneNames[static_cast<std::size_t>(tone)]);
}

std::optional<SymbolColour> SymbolColour::parse(std::string_view text) {
    if (text.starts_with('#')) {
        text.remove_prefix(1);
        std::uint32_t rgb = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), rgb, 16);
        if (text.size() != 6 || error != std::errc{} || end != text.data() + text.size()) {
            return std::nullopt;
        }
        return SymbolColour{.tone = SymbolTone::Own, .rgb = rgb};
    }
    const auto found = std::ranges::find(kSymbolToneNames, text);
    if (found == kSymbolToneNames.end()) {
        return std::nullopt;
    }
    return SymbolColour{.tone = static_cast<SymbolTone>(found - kSymbolToneNames.begin())};
}

std::optional<std::uint32_t> SymbolColours::onPaper(Role role) const {
    if (role == Role::PlayedStroke) {
        return kFaint;
    }
    const std::optional<SymbolKind> kind = symbolKind(role);
    return kind ? (*this)[*kind].on(0xffffff) : std::nullopt;
}

bool SymbolColours::choose(std::string_view symbol, std::string_view colour) {
    const auto kind = std::ranges::find(kSymbolKindNames, symbol);
    const std::optional<SymbolColour> chosen = SymbolColour::parse(colour);
    if (kind == kSymbolKindNames.end() || !chosen) {
        return false;
    }
    of[static_cast<std::size_t>(kind - kSymbolKindNames.begin())] = *chosen;
    return true;
}

std::string SymbolColours::toString() const {
    std::string text;
    for (std::size_t kind = 0; kind < kSymbolKindCount; ++kind) {
        if (of[kind].tone != SymbolTone::Notes) {
            text += std::format("{}{}={}", text.empty() ? "" : ",", kSymbolKindNames[kind],
                                of[kind].toString());
        }
    }
    return text;
}

std::optional<SymbolColours> SymbolColours::parse(std::string_view text) {
    if (const auto palette = std::ranges::find(kSymbolPalettes, text, &SymbolPalette::name);
        palette != kSymbolPalettes.end()) {
        return palette->colours;
    }
    SymbolColours colours;
    while (!text.empty()) {
        const std::string_view choice = text.substr(0, text.find(','));
        text.remove_prefix(std::min(text.size(), choice.size() + 1));
        const std::size_t equals = choice.find('=');
        if (equals == std::string_view::npos ||
            !colours.choose(choice.substr(0, equals), choice.substr(equals + 1))) {
            return std::nullopt;
        }
    }
    return colours;
}

} // namespace ghostnote::notation

// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_pages.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace ghostnote::app {

namespace {

using Rows = std::vector<std::vector<std::string_view>>;

// A page as the table below names it: its tab, null for the first, and its
// parameters by name, row by row.
struct Named {
    const char* title = nullptr;
    Rows rows;
};

QString pageTitle(const char* text) {
    return QCoreApplication::translate("ghostnote::app::EffectPages", text);
}

// The pages chosen by hand; what none of them names goes to pages after them.
std::vector<Named> namedPages(core::EffectKind kind) {
    using K = core::EffectKind;
    switch (kind) {
    case K::Utility:
        return {{nullptr, {{"gain", "width", "mono-below"}, {"mono", "phase", "swap"}}}};
    case K::Compressor:
        return {{nullptr,
                 {{"threshold", "ratio", "attack", "release"}, {"makeup", "mix", "character"}}},
                {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Shape"),
                 {{"knee", "range", "hold"}, {"auto-release", "auto-makeup", "oversample"}}},
                {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Listens to"),
                 {{"sidechain-hp", "link"}, {"lookahead", "listen"}}},
                {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Colour"),
                 {{"colour", "colour-drive"}, {"colour-place", "colour-link"}}}};
    case K::Limiter:
        return {{nullptr, {{"gain", "ceiling", "release"}, {"auto-release", "true-peak"}}}};
    case K::Multiband:
        return {{nullptr,
                 {{"low-gain", "mid-gain", "high-gain"},
                  {"depth", "low-crossover", "high-crossover", "mix"}}},
                {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Bands"),
                 {{"low-threshold", "mid-threshold", "high-threshold"},
                  {"low-ratio", "mid-ratio", "high-ratio"}}},
                {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Timing"),
                 {{"attack", "release"}, {"bands"}}}};
    case K::TransientShaper:
        return {
            {nullptr, {{"attack", "sustain", "output", "mix"}, {"speed", "lows", "link", "clip"}}}};
    case K::Saturation:
        return {
            {nullptr, {{"drive", "tone", "output", "mix"}, {"style", "match"}}},
            {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Fine"),
             {{"low-cut", "high-cut", "dynamics"}, {"clean", "oversampling"}}},
            {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Split"),
             {{"bands", "solo"}, {"low-split", "high-split", "mid-mute"}}},
            {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Bands"),
             {{"low-drive", "low-style", "low-mute"}, {"high-drive", "high-style", "high-mute"}}}};
    case K::Overdrive:
    case K::Distortion:
    case K::Fuzz:
        return {{nullptr, {{"drive", "tone", "level", "starve"}}}};
    case K::Amp:
        return {
            {nullptr, {{"gain", "bass", "middle", "treble"}, {"presence", "master", "voicing"}}}};
    case K::Reverb:
        return {{nullptr, {{"decay", "pre-delay", "mix"}, {"brightness", "space", "type"}}},
                {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Room"),
                 {{"distance", "width", "modulation"}, {"low-cut", "high-cut", "pre-delay-note"}}},
                {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Decay"),
                 {{"low-decay", "high-decay"}, {"low-crossover", "high-crossover"}}}};
    case K::Delay:
        return {{nullptr, {{"time-note", "feedback", "mix"}, {"high-cut", "mode", "character"}}},
                {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Fine"),
                 {{"time", "width", "low-cut", "glide"}, {"drive", "wow", "duck", "release"}}}};
    case K::Chorus:
        return {{nullptr, {{"rate", "depth", "mix"}, {"rate-note", "delay", "width"}}}};
    case K::Flanger:
        return {{nullptr, {{"rate", "depth", "feedback", "mix"}, {"rate-note", "delay", "width"}}}};
    case K::Phaser:
        return {{nullptr,
                 {{"rate", "depth", "feedback", "mix"}, {"rate-note", "stages", "width", "vibe"}}}};
    case K::Tremolo:
        return {{nullptr, {{"rate", "depth", "width"}, {"rate-note", "shape"}}}};
    case K::Rotary:
        return {{nullptr, {{"slow", "fast", "ramp", "depth"}, {"speed", "mix"}}},
                {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Speakers"),
                 {{"crossover", "balance", "width"}}}};
    case K::Wah:
        return {{nullptr, {{"position", "resonance", "mix"}, {"mode", "low", "high"}}},
                {QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Envelope"),
                 {{"sensitivity", "attack", "release", "lag"}}}};
    case K::Volume:
        return {{nullptr, {{"position", "taper"}}}};
    case K::Octaver:
        return {{nullptr, {{"dry", "first-level", "second-level"}, {"first", "second"}}}};
    case K::Whammy:
        return {{nullptr, {{"position", "level", "dry"}, {"heel", "toe"}}}};
    case K::Gate:
        return {{nullptr,
                 {{"threshold", "hysteresis", "range", "mode"}, {"attack", "hold", "release"}}}};
    case K::Equalizer: // a page a band, below
    case K::Cabinet:
    case K::Capture:
    case K::Split:
    case K::Mix:
        break;
    }
    return {};
}

} // namespace

std::vector<EffectPage> effectPages(core::EffectKind kind) {
    const std::span<const core::EffectParameter> parameters = core::effectParameters(kind);
    std::vector<bool> placed(parameters.size(), false);
    std::vector<EffectPage> pages;
    const auto place = [&](std::vector<std::size_t>& row, std::string_view name) {
        if (const std::optional<std::size_t> at = core::parameterIndex(kind, name)) {
            placed[*at] = true;
            row.push_back(*at);
        }
    };
    for (const Named& named : namedPages(kind)) {
        EffectPage page{.title = named.title != nullptr ? pageTitle(named.title) : QString()};
        for (const auto& names : named.rows) {
            std::vector<std::size_t> row;
            for (const std::string_view name : names) {
                place(row, name);
            }
            if (!row.empty()) {
                page.rows.push_back(std::move(row));
            }
        }
        pages.push_back(std::move(page));
    }
    // A band's own values over what is the whole equaliser's, which stays in
    // its place from one band to another. Its switch is not a knob: the band's
    // own button turns it off.
    const core::RepeatedParameters repeated = core::repeatedParameters(kind);
    if (kind == core::EffectKind::Equalizer) {
        using P = core::EqParameter;
        for (std::size_t g = 0; g < repeated.count; ++g) {
            EffectPage page{
                .title = pageTitle(QT_TRANSLATE_NOOP("ghostnote::app::EffectPages", "Band %1"))
                             .arg(static_cast<int>(g + 1)),
                .group = static_cast<int>(g),
                .rows = {{P::of(g, P::kFrequency), P::of(g, P::kGain), P::of(g, P::kQ),
                          P::of(g, P::kShape)},
                         {P::of(g, P::kSlope), P::kOutput, P::kWarmth, P::kAutoGain}}};
            for (const auto& row : page.rows) {
                for (const std::size_t p : row) {
                    placed[p] = true;
                }
            }
            placed[P::of(g, P::kBypass)] = true;
            pages.push_back(std::move(page));
        }
    }
    // Whatever is left, a parameter added to a kind later among it.
    std::vector<std::size_t> left;
    for (std::size_t p = 0; p < parameters.size(); ++p) {
        if (!placed[p]) {
            left.push_back(p);
        }
    }
    for (std::size_t at = 0; at < left.size();) {
        EffectPage page{.title = pages.empty() ? QString()
                                               : pageTitle(QT_TRANSLATE_NOOP(
                                                     "ghostnote::app::EffectPages", "More"))};
        while (at < left.size() && page.rows.size() < kPageRows) {
            const std::size_t end = std::min(left.size(), at + kPageColumns);
            page.rows.emplace_back(left.begin() + static_cast<std::ptrdiff_t>(at),
                                   left.begin() + static_cast<std::ptrdiff_t>(end));
            at = end;
        }
        pages.push_back(std::move(page));
    }
    return pages;
}

std::optional<std::size_t> mainParameter(core::EffectKind kind) {
    if (kind == core::EffectKind::Equalizer) {
        return std::nullopt;
    }
    const auto parameters = core::effectParameters(kind);
    const std::vector<EffectPage> pages = effectPages(kind);
    for (const auto& row :
         pages.empty() ? std::vector<std::vector<std::size_t>>{} : pages.front().rows) {
        for (const std::size_t at : row) {
            if (parameters[at].choices.empty() &&
                parameters[at].unit != core::ParameterUnit::Switch) {
                return at;
            }
        }
    }
    return std::nullopt;
}

} // namespace ghostnote::app

// SPDX-License-Identifier: AGPL-3.0-or-later
// How an effect's full view groups its parameters (ADR-0413).
#include "effect_view.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::app {

namespace {

QString sectionTitle(const char* text) {
    return QCoreApplication::translate("ghostnote::app::EffectView", text);
}

// A section of the view as the table below names it: a title (null for the
// main one), whether it is for the expert, and its parameters by name.
struct Named {
    const char* title = nullptr;
    bool expert = false;
    std::vector<std::string_view> names;
};

// The sections each kind shows before the groups it repeats and "More".
std::vector<Named> namedSections(core::EffectKind kind) {
    using K = core::EffectKind;
    switch (kind) {
    case K::Utility:
        return {{.title = nullptr, .expert = false, .names = {"gain", "width", "mono"}}};
    case K::Equalizer:
        return {{.title = nullptr, .expert = false, .names = {"output", "warmth"}}};
    case K::Compressor:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"threshold", "ratio", "attack", "release", "makeup", "mix"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Shape"),
                 .expert = true,
                 .names = {"knee", "range", "character", "hold", "auto-release", "auto-makeup"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Side chain"),
                 .expert = true,
                 .names = {"link", "sidechain-hp", "lookahead", "oversample", "listen"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Colour"),
                 .expert = true,
                 .names = {"colour", "colour-drive", "colour-place", "colour-link"}}};
    case K::Saturation:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"drive", "style", "tone", "mix", "output"}}};
    case K::Reverb:
        return {
            {.title = nullptr,
             .expert = false,
             .names = {"type", "space", "decay", "pre-delay", "brightness", "mix"}},
            {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Room"),
             .expert = true,
             .names = {"pre-delay-note", "distance", "width", "low-cut", "high-cut", "modulation"}},
            {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Decay by frequency"),
             .expert = true,
             .names = {"low-decay", "high-decay", "low-crossover", "high-crossover"}}};
    case K::Delay:
        return {
            {.title = nullptr, .expert = false, .names = {"time", "time-note", "feedback", "mix"}}};
    case K::TransientShaper:
        return {
            {.title = nullptr, .expert = false, .names = {"attack", "sustain", "output", "mix"}}};
    case K::Limiter:
        return {{.title = nullptr, .expert = false, .names = {"gain", "ceiling", "release"}}};
    case K::Multiband:
        return {{.title = nullptr,
                 .expert = false,
                 .names = {"bands", "depth", "low-crossover", "high-crossover", "mix"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Low band"),
                 .expert = true,
                 .names = {"low-threshold", "low-ratio", "low-gain"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Middle band"),
                 .expert = true,
                 .names = {"mid-threshold", "mid-ratio", "mid-gain"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "High band"),
                 .expert = true,
                 .names = {"high-threshold", "high-ratio", "high-gain"}},
                {.title = QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Timing"),
                 .expert = true,
                 .names = {"attack", "release"}}};
    case K::Overdrive:
    case K::Distortion:
    case K::Fuzz:
        return {{.title = nullptr, .expert = false, .names = {"drive", "tone", "level", "starve"}}};
    }
    return {};
}

} // namespace

std::vector<EffectSection> effectSections(core::EffectKind kind) {
    const std::span<const core::EffectParameter> parameters = core::effectParameters(kind);
    std::vector<bool> placed(parameters.size(), false);
    std::vector<EffectSection> sections;
    const auto take = [&](EffectSection section) {
        if (!section.parameters.empty()) {
            sections.push_back(std::move(section));
        }
    };
    for (const Named& named : namedSections(kind)) {
        EffectSection section{.title =
                                  named.title != nullptr ? sectionTitle(named.title) : QString(),
                              .expert = named.expert,
                              .group = -1,
                              .parameters = {}};
        for (const std::string_view name : named.names) {
            const std::optional<std::size_t> place = core::parameterIndex(kind, name);
            if (place && !placed[*place]) {
                placed[*place] = true;
                section.parameters.push_back(*place);
            }
        }
        take(std::move(section));
    }
    // The groups it repeats, each its own section.
    const core::RepeatedParameters repeated = core::repeatedParameters(kind);
    for (std::size_t g = 0; g < repeated.count; ++g) {
        EffectSection section{
            .title =
                repeated.prefix == "band"
                    ? sectionTitle(QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "Band %1"))
                          .arg(static_cast<int>(g + 1))
                    : QStringLiteral("%1 %2")
                          .arg(QString::fromUtf8(repeated.prefix.data(),
                                                 static_cast<qsizetype>(repeated.prefix.size())))
                          .arg(static_cast<int>(g + 1)),
            .expert = true,
            .group = static_cast<int>(g),
            .parameters = {}};
        const std::size_t first = repeated.first + (g * repeated.size);
        for (std::size_t p = first; p < first + repeated.size && p < parameters.size(); ++p) {
            if (!placed[p]) {
                placed[p] = true;
                section.parameters.push_back(p);
            }
        }
        take(std::move(section));
    }
    EffectSection more{.title =
                           sectionTitle(QT_TRANSLATE_NOOP("ghostnote::app::EffectView", "More")),
                       .expert = true,
                       .group = -1,
                       .parameters = {}};
    for (std::size_t p = 0; p < parameters.size(); ++p) {
        if (!placed[p]) {
            more.parameters.push_back(p);
        }
    }
    // A kind with no main parameters named shows its first ones as its main.
    if (sections.empty() || !sections.front().title.isEmpty()) {
        more.title.clear();
        more.expert = false;
        sections.insert(sections.begin(), std::move(more));
    } else {
        take(std::move(more));
    }
    return sections;
}

} // namespace ghostnote::app

// SPDX-License-Identifier: AGPL-3.0-or-later
// How the effects panel shows an effect's parameters where there is no room
// for all of them at once (ADR-0484): pages of two rows at most, what is
// turned most on the first one, so that a page never scrolls and never
// changes height. Apart from Qt Quick, so that it is tested without a window.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include <QString>

#include <cstddef>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// A page of an effect's controls.
struct EffectPage {
    /// Its tab's name; empty for the first, which holds what is turned most.
    QString title;
    /// For a kind that repeats a group (an equaliser's bands): which of them it
    /// shows, from 0; -1 for a page that shows the whole effect.
    int group = -1;
    /// Its parameters by their places in core::effectParameters(), row by row.
    std::vector<std::vector<std::size_t>> rows{};

    friend bool operator==(const EffectPage&, const EffectPage&) = default;
};

/// The most rows a page has, and the most controls a row.
inline constexpr std::size_t kPageRows = 2;
inline constexpr std::size_t kPageColumns = 4;

/// The pages of `kind`. Every parameter is on one of them; an equaliser has a
/// page a band, each with what is the whole effect's beside it.
[[nodiscard]] std::vector<EffectPage> effectPages(core::EffectKind kind);

/// The parameter that says most of an effect of `kind` where only one fits: the
/// first of its first page that is a quantity. None for an equaliser, whose
/// bands say it together, nor for a kind with nothing but choices.
[[nodiscard]] std::optional<std::size_t> mainParameter(core::EffectKind kind);

} // namespace ghostnote::app

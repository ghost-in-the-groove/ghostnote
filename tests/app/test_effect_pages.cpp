// SPDX-License-Identifier: AGPL-3.0-or-later
// The pages of an effect's controls (ADR-0484): each parameter on one of them,
// none longer than a panel shows without scrolling.
#include <ghostnote/core/mix_effects.hpp>

#include "effect_pages.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <vector>

namespace {

using ghostnote::app::EffectPage;
using ghostnote::app::effectPages;
using ghostnote::core::EffectKind;

constexpr std::size_t kKinds = ghostnote::core::EnumNames<EffectKind>::kNames.size();

std::vector<std::size_t> placesOf(const EffectPage& page) {
    std::vector<std::size_t> places;
    for (const auto& row : page.rows) {
        places.insert(places.end(), row.begin(), row.end());
    }
    return places;
}

} // namespace

TEST_CASE("Effect pages: every parameter is on a page, and no page overflows", "[app][effects]") {
    for (std::size_t k = 0; k < kKinds; ++k) {
        const auto kind = static_cast<EffectKind>(k);
        CAPTURE(std::string(ghostnote::core::nameOf(kind)));
        const auto pages = effectPages(kind);
        const auto parameters = ghostnote::core::effectParameters(kind);
        std::multiset<std::size_t> shown;
        for (const EffectPage& page : pages) {
            CHECK(!page.rows.empty());
            CHECK(page.rows.size() <= ghostnote::app::kPageRows);
            for (const auto& row : page.rows) {
                CHECK(!row.empty());
                CHECK(row.size() <= ghostnote::app::kPageColumns);
            }
            for (const std::size_t place : placesOf(page)) {
                CHECK(place < parameters.size());
                shown.insert(place);
            }
        }
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            CAPTURE(std::string(parameters[p].name));
            if (kind == EffectKind::Equalizer) {
                // A band's switch is its own button; what is the whole
                // equaliser's is on every band's page.
                const bool button = std::string(parameters[p].name).ends_with("-bypass");
                CHECK((button ? shown.count(p) == 0 : shown.count(p) >= 1));
            } else {
                CHECK(shown.count(p) == 1);
            }
        }
    }
}

TEST_CASE("Effect pages: the first has no tab's name, the rest do", "[app][effects]") {
    for (std::size_t k = 0; k < kKinds; ++k) {
        const auto kind = static_cast<EffectKind>(k);
        const auto pages = effectPages(kind);
        if (pages.empty()) {
            continue;
        }
        for (std::size_t i = 0; i < pages.size(); ++i) {
            CHECK(pages[i].title.isEmpty() == (i == 0 && pages[i].group < 0));
        }
    }
}

TEST_CASE("Effect pages: an equaliser has one a band, with the output on each", "[app][effects]") {
    using P = ghostnote::core::EqParameter;
    const auto pages = effectPages(EffectKind::Equalizer);
    REQUIRE(pages.size() == 24);
    for (std::size_t band = 0; band < pages.size(); ++band) {
        CHECK(pages[band].group == static_cast<int>(band));
        CHECK(pages[band].rows.front().front() == P::of(band, P::kFrequency));
        const auto places = placesOf(pages[band]);
        CHECK(std::ranges::count(places, P::kOutput) == 1);
    }
}

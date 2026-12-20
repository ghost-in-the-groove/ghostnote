// SPDX-License-Identifier: AGPL-3.0-or-later
// Every macro core declares has a display name: a macro without one would show
// its raw key on the card, untranslated.
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "effect_view.hpp"
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>

TEST_CASE("app.effect_macro_names: every macro of every effect kind has a display name",
          "[app][effects]") {
    using ghostnote::core::EffectKind;
    const auto last = static_cast<std::uint8_t>(EffectKind::Whammy);
    for (std::uint8_t i = 0; i <= last; ++i) {
        const auto kind = static_cast<EffectKind>(i);
        for (const auto& macro : ghostnote::core::effectMacros(kind)) {
            const QString shown = ghostnote::app::formatEffectMacroName(macro.name);
            INFO("kind " << static_cast<int>(i) << ", macro " << std::string(macro.name));
            CHECK(shown !=
                  QString::fromUtf8(macro.name.data(), static_cast<qsizetype>(macro.name.size())));
        }
    }
}

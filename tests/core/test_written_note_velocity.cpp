// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/effects.hpp>

#include <catch2/catch_test_macros.hpp>

using ghostnote::core::Accent;
using ghostnote::core::accentedVelocity;
using ghostnote::core::applyNoteVelocity;
using ghostnote::core::Dynamic;
using ghostnote::core::dynamicVelocity;
using ghostnote::core::kDynamicStep;
using ghostnote::core::NoteEffects;
using ghostnote::core::NoteVelocity;
using ghostnote::core::VelocityMode;
using ghostnote::core::writtenNoteVelocity;

namespace {

NoteEffects effectsOf(Dynamic dynamic, Accent accent = Accent::None, bool ghost = false,
                      NoteVelocity velocity = {}) {
    NoteEffects fx;
    fx.dynamic = dynamic;
    fx.accent = accent;
    fx.ghost = ghost;
    fx.velocity = velocity;
    return fx;
}

int velocityOf(const NoteEffects& fx) {
    return writtenNoteVelocity(dynamicVelocity(fx.dynamic), fx);
}

} // namespace

TEST_CASE("A dynamic step is the velocity between mf and f", "[core][performance]") {
    CHECK(kDynamicStep == 16);
    CHECK(dynamicVelocity(Dynamic::F) - dynamicVelocity(Dynamic::MF) == kDynamicStep);
}

TEST_CASE("A plain written note sounds at its dynamic", "[core][performance]") {
    for (const auto dynamic : {Dynamic::PPP, Dynamic::PP, Dynamic::P, Dynamic::MP, Dynamic::MF,
                               Dynamic::F, Dynamic::FF, Dynamic::FFF}) {
        CHECK(velocityOf(effectsOf(dynamic)) == dynamicVelocity(dynamic));
    }
}

TEST_CASE("Accents and ghosting move a note by dynamic steps", "[core][performance]") {
    CHECK(velocityOf(effectsOf(Dynamic::MF, Accent::Accent)) == 80 + kDynamicStep);
    CHECK(velocityOf(effectsOf(Dynamic::MF, Accent::Marcato)) == 80 + 2 * kDynamicStep);
    CHECK(velocityOf(effectsOf(Dynamic::MF, Accent::None, true)) == 80 - 2 * kDynamicStep);
    // They add up before the range is applied.
    CHECK(velocityOf(effectsOf(Dynamic::MF, Accent::Marcato, true)) == 80);
    CHECK(velocityOf(effectsOf(Dynamic::MF, Accent::Accent, true)) == 80 - kDynamicStep);
    static_assert(accentedVelocity(100, Accent::Accent, false) == 116);
    static_assert(accentedVelocity(100, Accent::None, false) == 100);
}

TEST_CASE("A written note's velocity is brought into range before its offset",
          "[core][performance]") {
    const NoteVelocity offset{.mode = VelocityMode::Offset, .value = -10};
    const NoteVelocity raise{.mode = VelocityMode::Offset, .value = 10};
    // fff + marcato = 159 -> 127, then -10 (not 159 - 10 -> 127).
    CHECK(velocityOf(effectsOf(Dynamic::FFF, Accent::Marcato, false, offset)) == 117);
    // ppp ghost = -16 -> 1, then +10 (not -16 + 10 -> 1).
    CHECK(velocityOf(effectsOf(Dynamic::PPP, Accent::None, true, raise)) == 11);
    // The offset is brought into range as well.
    CHECK(velocityOf(effectsOf(Dynamic::PPP, Accent::None, false,
                               {.mode = VelocityMode::Offset, .value = -127})) == 1);
    CHECK(velocityOf(effectsOf(Dynamic::FFF, Accent::None, false,
                               {.mode = VelocityMode::Offset, .value = 127})) == 127);
    // The range applies to an accent alone, too.
    CHECK(velocityOf(effectsOf(Dynamic::FFF, Accent::Accent)) == 127);
    CHECK(velocityOf(effectsOf(Dynamic::PPP, Accent::None, true)) == 1);
}

TEST_CASE("A fixed velocity replaces whatever the note would sound at", "[core][performance]") {
    const NoteVelocity value{.mode = VelocityMode::Value, .value = 42};
    CHECK(velocityOf(effectsOf(Dynamic::FFF, Accent::Marcato, false, value)) == 42);
    CHECK(velocityOf(effectsOf(Dynamic::PPP, Accent::None, true, value)) == 42);
    CHECK(writtenNoteVelocity(120, effectsOf(Dynamic::MF, Accent::Accent, false, value)) == 42);
    static_assert(applyNoteVelocity(10, {.mode = VelocityMode::Value, .value = 127}) == 127);
    static_assert(applyNoteVelocity(10, {.mode = VelocityMode::Value, .value = 1}) == 1);
}

TEST_CASE("A velocity applied alone keeps accents and ghosting out of it", "[core][performance]") {
    CHECK(applyNoteVelocity(80, {}) == 80);
    CHECK(applyNoteVelocity(80, {.mode = VelocityMode::Offset, .value = 20}) == 100);
    CHECK(applyNoteVelocity(120, {.mode = VelocityMode::Offset, .value = 20}) == 127);
    CHECK(applyNoteVelocity(5, {.mode = VelocityMode::Offset, .value = -20}) == 1);
    // A velocity out of range from the caller comes back sounding.
    CHECK(applyNoteVelocity(0, {}) == 1);
    CHECK(applyNoteVelocity(200, {}) == 127);
}

TEST_CASE("A hairpin's velocity is the base the rule starts from", "[core][performance]") {
    // The base is what the caller decides: here 100, as a crescendo has ramped
    // an mf note to it.
    CHECK(writtenNoteVelocity(100, effectsOf(Dynamic::MF)) == 100);
    CHECK(writtenNoteVelocity(100, effectsOf(Dynamic::MF, Accent::Accent)) == 100 + kDynamicStep);
    CHECK(writtenNoteVelocity(120, effectsOf(Dynamic::MF, Accent::Marcato)) == 127);
    CHECK(writtenNoteVelocity(30, effectsOf(Dynamic::MF, Accent::None, true)) == 1);
}

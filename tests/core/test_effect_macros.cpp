// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect's macros (ADR-0413, ADR-0417): the table of each kind, a
// position read from the parameters a macro moves, what moving one sets and
// the one edit that sets them.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/parameter_scale.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Approx;
using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::effectMacros;
using ghostnote::core::effectParameters;
using ghostnote::core::EqParameter;
using ghostnote::core::EqShape;
using ghostnote::core::faceMacros;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::Macro;
using ghostnote::core::macroApplies;
using ghostnote::core::macroDefaultPosition;
using ghostnote::core::macroPosition;
using ghostnote::core::macroValues;
using ghostnote::core::MacroValues;
using ghostnote::core::parameterIndex;
using ghostnote::core::parameterShare;
using ghostnote::core::ParameterValue;
using ghostnote::core::parameterValueAt;
using ghostnote::core::setEffectMacro;
using ghostnote::core::setEffectParameters;
using ghostnote::core::Song;
using ghostnote::core::Track;

namespace {

constexpr EffectKind kKinds[] = {
    EffectKind::Utility,         EffectKind::Equalizer,  EffectKind::Compressor,
    EffectKind::Saturation,      EffectKind::Reverb,     EffectKind::Delay,
    EffectKind::TransientShaper, EffectKind::Limiter,    EffectKind::Multiband,
    EffectKind::Overdrive,       EffectKind::Distortion, EffectKind::Fuzz,
};

void apply(Effect& effect, const MacroValues& set) {
    for (const ParameterValue& one : set.span()) {
        effect.values[one.parameter] = one.value;
    }
}

Effect withValue(EffectKind kind, std::string_view name, double value) {
    Effect effect = Effect::of(kind);
    const auto at = parameterIndex(kind, name);
    REQUIRE(at.has_value());
    effect.values[*at] = value;
    return effect;
}

Song oneTrack() {
    Song song;
    const auto* guitar = findInstrumentPreset("electric-guitar");
    REQUIRE(guitar != nullptr);
    song.addTrack(Track::fromPreset(*guitar));
    song.appendMeasures(1);
    return song;
}

} // namespace

TEST_CASE("macros: every kind has its table, and a card shows four at most", "[core][effects]") {
    for (const EffectKind kind : kKinds) {
        CAPTURE(ghostnote::core::nameOf(kind));
        const auto macros = effectMacros(kind);
        CHECK(macros.size() >= 3);
        const Effect effect = Effect::of(kind);
        const auto face = faceMacros(effect);
        CHECK(face.count >= 3);
        CHECK(face.count <= ghostnote::core::kMostMacros);
        // The names on one card differ.
        std::set<std::string> names;
        for (std::size_t i = 0; i < face.count; ++i) {
            CHECK(names.insert(std::string(macros[face.places[i]].name)).second);
        }
    }
}

TEST_CASE("macros: the ADR's names", "[core][effects]") {
    const auto namesOf = [](EffectKind kind) {
        std::vector<std::string> names;
        const Effect effect = Effect::of(kind);
        const auto face = faceMacros(effect);
        for (std::size_t i = 0; i < face.count; ++i) {
            names.emplace_back(effectMacros(kind)[face.places[i]].name);
        }
        return names;
    };
    using V = std::vector<std::string>;
    CHECK(namesOf(EffectKind::Equalizer) == V{"low", "middle", "high", "air"});
    CHECK(namesOf(EffectKind::Compressor) == V{"amount", "speed", "output", "mix"});
    CHECK(namesOf(EffectKind::Saturation) == V{"drive", "tone", "output", "mix"});
    CHECK(namesOf(EffectKind::Reverb) == V{"space", "decay", "brightness", "mix"});
    CHECK(namesOf(EffectKind::Delay) == V{"time", "feedback", "tone", "mix"});
    CHECK(namesOf(EffectKind::Limiter) == V{"ceiling", "gain", "release"});
    CHECK(namesOf(EffectKind::TransientShaper) == V{"attack", "sustain", "output", "mix"});
    CHECK(namesOf(EffectKind::Utility) == V{"gain", "width", "lows-in-mono"});
    CHECK(namesOf(EffectKind::Overdrive) == V{"drive", "tone", "level"});
    CHECK(namesOf(EffectKind::Fuzz) == V{"drive", "tone", "level", "starve"});
    // Multiband: the depth and a gain a band; the high band's is not heard
    // with two.
    CHECK(namesOf(EffectKind::Multiband) == V{"depth", "low", "mid", "high"});
    Effect two = Effect::of(EffectKind::Multiband);
    two.values[ghostnote::core::MultibandParameter::kBands] = 0.0;
    const auto face = faceMacros(two);
    REQUIRE(face.count == 3);
    CHECK(effectMacros(EffectKind::Multiband)[face.places[2]].name == "mid");
}

TEST_CASE("macros: every move names a parameter its kind has, within its range",
          "[core][effects]") {
    for (const EffectKind kind : kKinds) {
        CAPTURE(ghostnote::core::nameOf(kind));
        const auto parameters = effectParameters(kind);
        for (const Macro& macro : effectMacros(kind)) {
            CAPTURE(macro.name);
            REQUIRE_FALSE(macro.moves.empty());
            for (const auto& move : macro.moves) {
                REQUIRE(move.parameter < parameters.size());
                CHECK(parameters[move.parameter].allows(move.from));
                CHECK(parameters[move.parameter].allows(move.to));
                CHECK(move.from != move.to);
            }
            for (const auto& setting : macro.setup) {
                REQUIRE(setting.parameter < parameters.size());
                CHECK(parameters[setting.parameter].allows(setting.value));
            }
        }
    }
}

TEST_CASE("macros: a position set reads back, whatever the scale of the lead", "[core][effects]") {
    for (const EffectKind kind : kKinds) {
        CAPTURE(ghostnote::core::nameOf(kind));
        const Effect start = Effect::of(kind);
        for (const std::size_t place : faceMacros(start).places) {
            if (place >= effectMacros(kind).size()) {
                continue;
            }
            const Macro& macro = effectMacros(kind)[place];
            CAPTURE(macro.name);
            const auto& lead = effectParameters(kind)[macro.moves.front().parameter];
            const bool whole = lead.unit == ghostnote::core::ParameterUnit::Choice ||
                               lead.unit == ghostnote::core::ParameterUnit::Switch;
            for (const double position : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                Effect moved = start;
                apply(moved, macroValues(moved, macro, position));
                if (whole) {
                    // A choice rounds to its nearest value: it reads back
                    // within half a step.
                    const double steps =
                        std::abs(macro.moves.front().to - macro.moves.front().from);
                    CHECK(macroPosition(moved, macro) ==
                          Approx(position).margin(0.5 / steps + 1e-9));
                } else {
                    CHECK(macroPosition(moved, macro) == Approx(position).margin(1e-9));
                }
            }
        }
    }
}

TEST_CASE("macros: the ends are the ranges, and the middle is on the parameter's own scale",
          "[core][effects]") {
    // A frequency moves by octaves, as a lane and a knob show it.
    const Effect delay = Effect::of(EffectKind::Delay);
    const auto tone = effectMacros(EffectKind::Delay)[3];
    REQUIRE(tone.name == "tone");
    const auto low = macroValues(delay, tone, 0.0);
    const auto high = macroValues(delay, tone, 1.0);
    const auto middle = macroValues(delay, tone, 0.5);
    REQUIRE(low.count == 1);
    CHECK(low.values[0].value == Approx(1500.0));
    CHECK(high.values[0].value == Approx(20000.0));
    CHECK(middle.values[0].value == Approx(std::sqrt(1500.0 * 20000.0)).epsilon(1e-6));
    // The same value a lane's scale puts half way.
    const auto& spec = effectParameters(EffectKind::Delay)[tone.moves.front().parameter];
    const double a = parameterShare(spec, 1500.0);
    const double b = parameterShare(spec, 20000.0);
    CHECK(middle.values[0].value == Approx(parameterValueAt(spec, (a + b) / 2)));
}

TEST_CASE("macros: a position outside 0 to 1 is held, and not a number is the first end",
          "[core][effects]") {
    const Effect saturation = Effect::of(EffectKind::Saturation);
    const Macro& drive = effectMacros(EffectKind::Saturation)[0];
    CHECK(macroValues(saturation, drive, -3.0).values[0].value == Approx(0.0));
    CHECK(macroValues(saturation, drive, 7.0).values[0].value == Approx(36.0));
    CHECK(
        macroValues(saturation, drive, std::numeric_limits<double>::quiet_NaN()).values[0].value ==
        Approx(0.0));
}

TEST_CASE("macros: a macro keeps no value, the lead parameter says where it stands",
          "[core][effects]") {
    const Macro& amount = effectMacros(EffectKind::Compressor)[0];
    Effect effect = Effect::of(EffectKind::Compressor);
    const std::size_t threshold = *parameterIndex(EffectKind::Compressor, "threshold");
    const std::size_t ratio = *parameterIndex(EffectKind::Compressor, "ratio");
    const auto& ratioSpec = effectParameters(EffectKind::Compressor)[ratio];

    // The threshold edited in the full view moves the macro.
    effect.values[threshold] = -20.0;
    CHECK(macroPosition(effect, amount) == Approx(0.5));
    effect.values[threshold] = 0.0;
    CHECK(macroPosition(effect, amount) == Approx(0.0));
    // Beyond its ends it is held at them.
    effect.values[threshold] = -60.0;
    CHECK(macroPosition(effect, amount) == Approx(1.0));

    // The ratio, which the macro moves too, does not say where it is.
    effect = Effect::of(EffectKind::Compressor);
    const double before = macroPosition(effect, amount);
    effect.values[ratio] = 20.0;
    CHECK(macroPosition(effect, amount) == Approx(before));
    // A move puts them all where the position says.
    apply(effect, macroValues(effect, amount, 0.5));
    CHECK(effect.values[threshold] == Approx(-20.0));
    CHECK(effect.values[ratio] < 20.0);
    const double middle = 0.5 * (parameterShare(ratioSpec, 2.0) + parameterShare(ratioSpec, 10.0));
    CHECK(effect.values[ratio] == Approx(parameterValueAt(ratioSpec, middle)));
}

TEST_CASE("macros: the default position of a kind is where its defaults put it",
          "[core][effects]") {
    const Macro& output = effectMacros(EffectKind::Compressor)[2];
    CHECK(macroDefaultPosition(EffectKind::Compressor, output) == Approx(0.5));
    const Macro& mix = effectMacros(EffectKind::Compressor)[3];
    CHECK(macroDefaultPosition(EffectKind::Compressor, mix) == Approx(1.0));
}

TEST_CASE("macros: the equaliser's macros take a band nobody has used, and leave the others",
          "[core][effects]") {
    using Eq = EqParameter;
    Effect eq = Effect::of(EffectKind::Equalizer);
    const auto macros = effectMacros(EffectKind::Equalizer);
    // Free bands: each macro applies and sets the band's shape with its gain.
    const MacroValues first = macroValues(eq, macros[0], 1.0);
    REQUIRE(first.count == 3);
    CHECK(first.values[0] == ParameterValue{Eq::of(0, Eq::kShape), 2.0});
    CHECK(first.values[1] == ParameterValue{Eq::of(0, Eq::kFrequency), 100.0});
    CHECK(first.values[2].parameter == Eq::of(0, Eq::kGain));
    CHECK(first.values[2].value == Approx(12.0));
    apply(eq, first);
    CHECK(eq.values[Eq::of(0, Eq::kShape)] == static_cast<double>(EqShape::LowShelf));
    // Taken: the shape is there, so the next move sets the gain alone.
    const MacroValues again = macroValues(eq, macros[0], 0.5);
    REQUIRE(again.count == 1);
    CHECK(again.values[0].value == Approx(0.0));
    CHECK(macroPosition(eq, macros[0]) == Approx(1.0));

    // A band the user made another shape is no macro's.
    Effect used = Effect::of(EffectKind::Equalizer);
    used.values[Eq::of(1, Eq::kShape)] = static_cast<double>(EqShape::Notch);
    CHECK_FALSE(macroApplies(used, macros[1]));
    CHECK(macroValues(used, macros[1], 0.5).count == 0);
    const auto face = faceMacros(used);
    REQUIRE(face.count == 3);
    CHECK(macros[face.places[0]].name == "low");
    CHECK(macros[face.places[1]].name == "high");
    CHECK(macros[face.places[2]].name == "air");
}

TEST_CASE("macros: a delay's time is its note while it has one, its milliseconds otherwise",
          "[core][effects]") {
    const auto macros = effectMacros(EffectKind::Delay);
    const Effect synced = Effect::of(EffectKind::Delay);
    const auto face = faceMacros(synced);
    REQUIRE(face.count == 4);
    const Macro& time = macros[face.places[0]];
    CHECK(time.moves.front().parameter == ghostnote::core::DelayParameter::kTimeNote);
    CHECK(macroPosition(synced, time) > 0.0);
    CHECK(macroPosition(synced, time) < 1.0);
    Effect moved = synced;
    apply(moved, macroValues(moved, time, 0.0));
    CHECK(moved.values[ghostnote::core::DelayParameter::kTimeNote] ==
          static_cast<double>(ghostnote::core::TempoSync::ThirtySecond));

    Effect free = withValue(EffectKind::Delay, "time-note", 0.0);
    const auto freeFace = faceMacros(free);
    REQUIRE(freeFace.count == 4);
    const Macro& ms = macros[freeFace.places[0]];
    CHECK(ms.name == "time");
    CHECK(ms.moves.front().parameter == ghostnote::core::DelayParameter::kTime);
    apply(free, macroValues(free, ms, 1.0));
    CHECK(free.values[ghostnote::core::DelayParameter::kTime] == Approx(1200.0));
    CHECK(*ghostnote::core::findMacro(free, "time") == freeFace.places[0]);
}

TEST_CASE("macros: setEffectParameters is one edit, held to what the parameters allow",
          "[core][effects]") {
    Song song = oneTrack();
    const ChainPlace place = ChainPlace::ofTrack(0);
    song.setEffects(place, {Effect::of(EffectKind::Utility), Effect::of(EffectKind::Compressor)});
    const Song before = song;

    const std::vector<ParameterValue> set{{0, 6.0}, {3, 150.0}, {5, 9999.0}};
    auto edit = setEffectParameters(song, place, 0, set);
    REQUIRE(edit != nullptr);
    CHECK(edit->name() == "Change effect");
    edit->apply(song);
    CHECK(song.effects(place)[0].values[0] == 6.0);
    CHECK(song.effects(place)[0].values[3] == 150.0);
    CHECK(song.effects(place)[0].values[5] == 500.0); // held to its range
    CHECK(song.effects(place)[1] == before.effects(place)[1]);
    edit->revert(song);
    CHECK(song == before);

    // Nothing changes: no edit.
    CHECK(setEffectParameters(song, place, 0, std::vector<ParameterValue>{{0, 0.0}}) == nullptr);
    CHECK(setEffectParameters(song, place, 0, {}) == nullptr);
    // A place the kind lacks, or an effect the chain lacks.
    CHECK_THROWS_AS(setEffectParameters(song, place, 0, std::vector<ParameterValue>{{99, 1.0}}),
                    std::out_of_range);
    CHECK_THROWS_AS(setEffectParameters(song, place, 5, set), std::out_of_range);
    CHECK(song == before);
}

TEST_CASE("macros: a macro moved is one step, and undo puts every parameter back",
          "[core][effects]") {
    Song song = oneTrack();
    const ChainPlace place = ChainPlace::ofBus(Bus::Master);
    song.setEffects(place, {Effect::of(EffectKind::Compressor)});
    const Song before = song;

    auto edit = setEffectMacro(song, place, 0, 0, 1.0); // amount, all the way
    REQUIRE(edit != nullptr);
    edit->apply(song);
    const Effect& moved = song.effects(place)[0];
    CHECK(moved.values[ghostnote::core::CompressorParameter::kThreshold] == Approx(-40.0));
    CHECK(moved.values[ghostnote::core::CompressorParameter::kRatio] == Approx(10.0));
    CHECK(macroPosition(moved, effectMacros(EffectKind::Compressor)[0]) == Approx(1.0));
    edit->revert(song);
    CHECK(song == before);

    // At the position it already is: nothing to do.
    const double here =
        macroPosition(song.effects(place)[0], effectMacros(EffectKind::Compressor)[0]);
    auto same = setEffectMacro(song, place, 0, 0, here);
    // (the ratio may differ from the macro's curve, so only the lead is kept)
    if (same != nullptr) {
        same->apply(song);
        CHECK(macroPosition(song.effects(place)[0], effectMacros(EffectKind::Compressor)[0]) ==
              Approx(here));
    }
    CHECK(setEffectMacro(song, place, 0, 3, 0.5) != nullptr);
    CHECK_THROWS_AS(setEffectMacro(song, place, 0, 9, 0.5), std::out_of_range);
    CHECK_THROWS_AS(setEffectMacro(song, place, 4, 0, 0.5), std::out_of_range);
}

TEST_CASE("macros: one that does not apply changes nothing", "[core][effects]") {
    Song song = oneTrack();
    const ChainPlace place = ChainPlace::ofTrack(0);
    Effect two = Effect::of(EffectKind::Multiband);
    two.values[ghostnote::core::MultibandParameter::kBands] = 0.0;
    song.setEffects(place, {two});
    // The high band's gain, with two bands.
    CHECK(setEffectMacro(song, place, 0, 3, 1.0) == nullptr);
}

TEST_CASE("macros: the lead's value at a position is what a card writes beside the knob",
          "[core][effects]") {
    const Macro& output = effectMacros(EffectKind::Compressor)[2];
    CHECK(ghostnote::core::macroLeadValue(EffectKind::Compressor, output, 0.0) == Approx(-12.0));
    CHECK(ghostnote::core::macroLeadValue(EffectKind::Compressor, output, 0.5) == Approx(0.0));
    CHECK(ghostnote::core::macroLeadValue(EffectKind::Compressor, output, 9.0) == Approx(12.0));
}

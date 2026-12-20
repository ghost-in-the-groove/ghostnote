// SPDX-License-Identifier: AGPL-3.0-or-later
// The parts of an effect's full view that are not Qt Quick (ADR-0413): a
// knob's value written and typed back, every unit of every kind; the sections
// of each kind's view; the decibel scale every display shares; and a knob's
// arc, pointer and edge as geometry.
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>

#include "decibel_scale.hpp"
#include "effect_view.hpp"
#include "knob_geometry.hpp"
#include "mix_lane.hpp"
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

using ghostnote::app::ArcMesh;
using ghostnote::app::DecibelScale;
using ghostnote::app::effectSections;
using ghostnote::app::effectShare;
using ghostnote::app::effectValueAt;
using ghostnote::app::formatEffectValue;
using ghostnote::app::KnobSweep;
using ghostnote::app::parseEffectValue;
using ghostnote::core::EffectKind;
using ghostnote::core::EffectParameter;
using ghostnote::core::ParameterUnit;

// Every kind there is: a new one is held to what these tests ask of the others.
std::vector<EffectKind> allKinds() {
    std::vector<EffectKind> kinds;
    for (std::size_t k = 0; k < ghostnote::core::kEnumCount<EffectKind>; ++k) {
        kinds.push_back(static_cast<EffectKind>(k));
    }
    return kinds;
}
const std::vector<EffectKind> kKinds = allKinds();

// The values a knob of `parameter` is tried at: its ends, its default and a
// few points between.
std::vector<double> valuesOf(const EffectParameter& parameter) {
    std::vector<double> values{parameter.min, parameter.max, parameter.initial};
    if (parameter.unit != ParameterUnit::Switch && parameter.unit != ParameterUnit::Choice) {
        for (const double share : {0.13, 0.37, 0.5, 0.81}) {
            values.push_back(effectValueAt(parameter, share));
        }
    }
    return values;
}

} // namespace

TEST_CASE("effect values: what a knob writes reads back as the same value written",
          "[app][effects]") {
    for (const EffectKind kind : kKinds) {
        for (const EffectParameter& parameter : ghostnote::core::effectParameters(kind)) {
            for (const double value : valuesOf(parameter)) {
                const QString written = formatEffectValue(parameter, value);
                INFO(std::string(parameter.name)
                     << " " << value << " written " << written.toStdString());
                const std::optional<double> read = parseEffectValue(parameter, written);
                REQUIRE(read.has_value());
                // Written again, it is written the same: the formatting rounds,
                // the typing never moves it further.
                CHECK(formatEffectValue(parameter, *read) == written);
                if (parameter.unit == ParameterUnit::Switch ||
                    parameter.unit == ParameterUnit::Choice || std::isinf(value)) {
                    CHECK(*read == value);
                }
            }
        }
    }
}

TEST_CASE("effect values: a knob's travel and its value are each other's inverse",
          "[app][effects]") {
    for (const EffectKind kind : kKinds) {
        for (const EffectParameter& parameter : ghostnote::core::effectParameters(kind)) {
            if (parameter.unit == ParameterUnit::Switch ||
                parameter.unit == ParameterUnit::Choice || std::isinf(parameter.max)) {
                continue;
            }
            INFO(std::string(parameter.name));
            CHECK(effectShare(parameter, parameter.min) == Catch::Approx(0.0).margin(1e-9));
            CHECK(effectShare(parameter, parameter.max) == Catch::Approx(1.0).margin(1e-9));
            const double middle = effectValueAt(parameter, 0.5);
            CHECK(effectShare(parameter, middle) == Catch::Approx(0.5).margin(0.01));
        }
    }
}

TEST_CASE("effect values: text that writes no value of the unit is refused", "[app][effects]") {
    const EffectParameter& gain = ghostnote::core::effectParameters(EffectKind::Utility)[0];
    CHECK_FALSE(parseEffectValue(gain, QStringLiteral("loud")).has_value());
    CHECK_FALSE(parseEffectValue(gain, QStringLiteral("6 Hz")).has_value());
    CHECK_FALSE(parseEffectValue(gain, QString()).has_value());
    // Out of range, a value typed is clamped into it, as a knob turns no
    // further.
    CHECK(parseEffectValue(gain, QStringLiteral("100 dB")) == gain.max);
    CHECK(parseEffectValue(gain, QStringLiteral("-6 dB")) == -6.0);
}

TEST_CASE("effect values: each kind's view shows every parameter once", "[app][effects]") {
    for (const EffectKind kind : kKinds) {
        const std::size_t count = ghostnote::core::effectParameters(kind).size();
        std::vector<int> seen(count, 0);
        const auto sections = effectSections(kind);
        REQUIRE_FALSE(sections.empty());
        // The first section is the one always open.
        CHECK_FALSE(sections.front().expert);
        // Only the first, under the header, goes untitled.
        CHECK(sections.front().title.isEmpty());
        for (std::size_t i = 1; i < sections.size(); ++i) {
            CHECK_FALSE(sections[i].title.isEmpty());
        }
        for (const auto& section : sections) {
            CHECK_FALSE(section.parameters.empty());
            for (const std::size_t place : section.parameters) {
                REQUIRE(place < count);
                ++seen[place];
            }
        }
        for (std::size_t place = 0; place < count; ++place) {
            INFO(std::string(ghostnote::core::effectParameters(kind)[place].name));
            CHECK(seen[place] == 1);
        }
    }
}

TEST_CASE("decibel scale: the same ticks and range everywhere", "[app][effects]") {
    const auto ticks = DecibelScale::ticks();
    REQUIRE(ticks.size() >= 2);
    CHECK(ticks.front().decibels == DecibelScale::kTop);
    CHECK(ticks.back().decibels == DecibelScale::kBottom);
    for (std::size_t i = 1; i < ticks.size(); ++i) {
        CHECK(ticks[i].decibels < ticks[i - 1].decibels);
    }
    CHECK(DecibelScale::share(DecibelScale::kBottom) == 0.0);
    CHECK(DecibelScale::share(DecibelScale::kTop) == 1.0);
    CHECK(DecibelScale::share(-100.0) == 0.0);
    CHECK(DecibelScale::share(std::numeric_limits<double>::quiet_NaN()) == 0.0);
    CHECK(DecibelScale::decibelsAt(DecibelScale::share(-27.0)) == Catch::Approx(-27.0));
    CHECK(DecibelScale::label(6.0) == QStringLiteral("+6"));
    CHECK(DecibelScale::label(0.0) == QStringLiteral("0"));
    CHECK(DecibelScale::label(-12.0) == QStringLiteral("-12"));
}

TEST_CASE("decibel scale: its ticks as lines on device pixels", "[app][effects]") {
    const auto ticks = DecibelScale::ticks();
    const std::vector<float> vertical = DecibelScale::tickLines(201.0, 8.0, true, 1.0);
    REQUIRE(vertical.size() == ticks.size() * 4);
    // The top tick (+6) at the top, the bottom one (-60) at the bottom, each
    // on the middle of a pixel; labelled ticks reach across, the others half.
    CHECK(vertical[1] == 0.5f);
    CHECK(vertical[vertical.size() - 1] == 200.5f);
    CHECK(vertical[2] == 8.0f);
    CHECK(vertical[6] == 4.0f);
    // Across, the other way: -60 at the left.
    const std::vector<float> across = DecibelScale::tickLines(201.0, 8.0, false, 2.0);
    REQUIRE(across.size() == ticks.size() * 4);
    CHECK(across[across.size() - 4] == 0.25f);
    CHECK(DecibelScale::tickLines(1.0, 8.0, true, 1.0).empty());
}

TEST_CASE("knob: its arc as antialiased triangles inside its square", "[app][effects]") {
    ArcMesh mesh;
    KnobSweep::appendArc(mesh, 44.0, 3.0, 0.0, 1.0);
    // 270 degrees, a step every 6: 45 steps, four rings, six indices a band.
    CHECK(mesh.vertices.size() == 46u * 4u);
    CHECK(mesh.indices.size() == 45u * 18u);
    for (const auto& vertex : mesh.vertices) {
        CHECK(vertex.x >= -0.001f);
        CHECK(vertex.x <= 44.001f);
        CHECK(vertex.y >= -0.001f);
        CHECK(vertex.y <= 44.001f);
    }
    for (const std::uint16_t index : mesh.indices) {
        CHECK(index < mesh.vertices.size());
    }
    // Its least value at the lower left, the feather clear, the core opaque.
    CHECK(mesh.vertices[0].x < 22.0f);
    CHECK(mesh.vertices[0].y > 22.0f);
    CHECK(mesh.vertices[0].alpha == 0.0f);
    CHECK(mesh.vertices[1].alpha == 1.0f);

    // A second arc appended goes on after the first, its own triangles.
    const std::size_t before = mesh.vertices.size();
    KnobSweep::appendArc(mesh, 44.0, 3.0, 0.5, 0.25);
    CHECK(mesh.vertices.size() > before);
    CHECK(mesh.indices.back() < mesh.vertices.size());

    // Nothing for no length, or no room.
    ArcMesh none;
    KnobSweep::appendArc(none, 44.0, 3.0, 0.4, 0.4);
    KnobSweep::appendArc(none, 0.5, 3.0, 0.0, 1.0);
    CHECK(none.vertices.empty());
    CHECK(none.indices.empty());
}

TEST_CASE("knob: its pointer as a disc, its edge as a ring", "[app][effects]") {
    // A disc: a feathered edge round one middle point.
    ArcMesh disc;
    KnobSweep::appendRing(disc, 10.0f, 20.0f, 2.5f, 0.0f);
    REQUIRE(disc.vertices.size() == (12u * 2u) + 1u);
    CHECK(disc.indices.size() == 12u * (6u + 3u));
    CHECK(disc.vertices.back().x == 10.0f);
    CHECK(disc.vertices.back().y == 20.0f);
    CHECK(disc.vertices.back().alpha == 1.0f);
    for (const auto& vertex : disc.vertices) {
        const float out = std::hypot(vertex.x - 10.0f, vertex.y - 20.0f);
        CHECK(out <= 3.0f + 0.001f);
    }
    // Half a pixel past its edge is clear, half a pixel in is opaque.
    CHECK(disc.vertices[0].alpha == 0.0f);
    CHECK(std::hypot(disc.vertices[0].x - 10.0f, disc.vertices[0].y - 20.0f) ==
          Catch::Approx(3.0f));
    CHECK(disc.vertices[1].alpha == 1.0f);
    CHECK(std::hypot(disc.vertices[1].x - 10.0f, disc.vertices[1].y - 20.0f) ==
          Catch::Approx(2.0f));
    for (const std::uint16_t index : disc.indices) {
        CHECK(index < disc.vertices.size());
    }

    // A ring two pixels wide: four rings of vertices, a segment every three
    // pixels of its edge, appended after what was there.
    ArcMesh ring = disc;
    KnobSweep::appendRing(ring, 25.0f, 25.0f, 25.0f, 23.0f);
    const std::size_t segments = 53; // ceil(2 pi 25 / 3)
    REQUIRE(ring.vertices.size() == disc.vertices.size() + (segments * 4u));
    CHECK(ring.indices.size() == disc.indices.size() + (segments * 18u));
    CHECK(ring.indices.back() < ring.vertices.size());
    CHECK(*std::min_element(ring.indices.begin() + static_cast<std::ptrdiff_t>(disc.indices.size()),
                            ring.indices.end()) == disc.vertices.size());

    // Under a pixel wide, fainter rather than thinner.
    ArcMesh thin;
    KnobSweep::appendRing(thin, 0.0f, 0.0f, 10.0f, 9.5f);
    CHECK(thin.vertices[1].alpha == Catch::Approx(0.5f));

    // Nothing with no room.
    ArcMesh none;
    KnobSweep::appendRing(none, 0.0f, 0.0f, 0.2f, 0.0f);
    KnobSweep::appendRing(none, 0.0f, 0.0f, 5.0f, 5.0f);
    CHECK(none.vertices.empty());
    CHECK(none.indices.empty());
}

TEST_CASE("Effect view: every preset has a name the window can translate", "[app][effects]") {
    // The compressor's pedal reads as a name, never as its native key.
    CHECK(ghostnote::app::formatEffectPresetName(ghostnote::core::EffectKind::Compressor,
                                                 "pedal") == QStringLiteral("Compressor pedal"));
    for (const ghostnote::core::EffectKind kind :
         ghostnote::core::enumValues<ghostnote::core::EffectKind>()) {
        for (const auto& preset : ghostnote::core::effectPresets(kind)) {
            CHECK(
                ghostnote::app::formatEffectPresetName(kind, preset.name) !=
                QString::fromUtf8(preset.name.data(), static_cast<qsizetype>(preset.name.size())));
        }
    }
}

TEST_CASE("Effect view: the names in the rigs that come with the program can be translated",
          "[app][effects]") {
    for (const auto& each : ghostnote::core::builtinRigs()) {
        CAPTURE(each.name);
        CHECK(ghostnote::app::formatBuiltinRigText(each.rig.name).has_value());
        for (const auto& macro : each.rig.macros) {
            CHECK(ghostnote::app::formatBuiltinRigText(macro.name).has_value());
        }
        for (const auto& snapshot : each.rig.snapshots) {
            CHECK(ghostnote::app::formatBuiltinRigText(snapshot.name).has_value());
        }
    }
    CHECK_FALSE(ghostnote::app::formatBuiltinRigText("Banjo").has_value());
}

// SPDX-License-Identifier: AGPL-3.0-or-later
// What each kind of effect is, as the window shows it (ADR-0466): one test
// walks every kind and holds the window's own tables (names, views, the
// strip's sections, the Add menu) to core's row for the kind, so that a new
// kind fails here until the window has it.
#include <ghostnote/core/effect_kind_facts.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>

#include "effect_chain_editor.hpp"
#include "effect_view.hpp"
#include "mix_lane.hpp"
#include "rig_board_model.hpp"
#include "rig_editor.hpp"
#include "rig_strip.hpp"
#include "songs_to_edit.hpp"
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace core = ghostnote::core;
using core::EffectKind;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::RigEditor;
using ghostnote::app::StripSection;
using ghostnote::app::testing::SongToEdit;

namespace {

EffectKind kindAt(std::size_t k) {
    return static_cast<EffectKind>(k);
}

bool offeredIn(StripSection section, EffectKind kind) {
    const auto kinds = ghostnote::app::kindsOfSection(section);
    return std::ranges::find(kinds, kind) != kinds.end();
}

bool offeredAnywhere(EffectKind kind) {
    for (std::size_t s = 0; s < ghostnote::app::kStripSections; ++s) {
        if (offeredIn(static_cast<StripSection>(s), kind)) {
            return true;
        }
    }
    return false;
}

// The parameters the window writes in title case from their identifiers, as
// no entry of mix_lane.cpp names them (so no Spanish either): the debt this
// test holds to. A parameter new to a kind must be named; a name added there
// takes its row off this list (the test says so).
struct Unnamed {
    EffectKind kind;
    std::vector<std::string_view> parameters;
};
const std::vector<Unnamed>& unnamedParameters() {
    static const std::vector<Unnamed> gaps{
        {EffectKind::Utility, {"swap", "mono-below"}},
        {EffectKind::Equalizer, {"warmth"}},
        {EffectKind::Compressor,
         {"colour", "colour-drive", "colour-place", "colour-link", "listen"}},
        {EffectKind::Saturation, {"drive", "style", "clean", "tone", "match", "oversampling"}},
        {EffectKind::Reverb,
         {"type", "space", "decay", "pre-delay", "pre-delay-note", "brightness", "distance",
          "low-decay", "high-decay", "low-crossover", "high-crossover", "modulation"}},
        {EffectKind::Delay, {"time", "time-note", "drive", "wow", "glide", "duck"}},
        {EffectKind::TransientShaper, {"sustain", "clip", "lows"}},
        {EffectKind::Limiter, {"ceiling", "true-peak"}},
        {EffectKind::Multiband,
         {"low-crossover", "high-crossover", "low-threshold", "low-ratio", "low-gain",
          "mid-threshold", "mid-ratio", "mid-gain", "high-threshold", "high-ratio", "high-gain"}},
        {EffectKind::Overdrive, {"drive", "tone"}},
        {EffectKind::Distortion, {"drive", "tone"}},
        {EffectKind::Fuzz, {"drive", "tone", "starve"}},
        {EffectKind::Amp, {"bass", "middle", "treble", "presence", "master", "voicing"}},
        {EffectKind::Mix,
         {"level-1", "pan-1", "level-2", "pan-2", "level-3", "pan-3", "level-4", "pan-4"}},
        {EffectKind::Chorus, {"delay"}},
        {EffectKind::Flanger, {"delay"}},
        {EffectKind::Wah, {"low", "high"}},
    };
    return gaps;
}

bool knownUnnamed(EffectKind kind, std::string_view parameter) {
    for (const Unnamed& row : unnamedParameters()) {
        if (row.kind == kind) {
            return std::ranges::find(row.parameters, parameter) != row.parameters.end();
        }
    }
    return false;
}

} // namespace

TEST_CASE("app.effect kinds: every kind has a name, its parameters names and a view",
          "[app][effects]") {
    for (std::size_t k = 0; k < core::kEnumCount<EffectKind>; ++k) {
        const EffectKind kind = kindAt(k);
        INFO(core::nameOf(kind));
        CHECK(ghostnote::app::effectNamed(kind));
        CHECK_FALSE(ghostnote::app::formatEffectName(kind).isEmpty());
        const std::size_t count = core::effectParameters(kind).size();
        for (std::size_t p = 0; p < count; ++p) {
            const std::string_view name = core::effectParameters(kind)[p].name;
            INFO(std::string(name));
            // Named, or on the list of the parameters still written from their
            // identifiers (and then not named, or the list is out of date).
            CHECK(ghostnote::app::effectParamNamed(kind, p) != knownUnnamed(kind, name));
        }
        // The view shows every parameter once.
        std::vector<int> seen(count, 0);
        const auto sections = ghostnote::app::effectSections(kind);
        CHECK_FALSE(sections.empty());
        for (const auto& section : sections) {
            for (const std::size_t place : section.parameters) {
                REQUIRE(place < count);
                ++seen[place];
            }
        }
        for (std::size_t p = 0; p < count; ++p) {
            INFO(std::string(core::effectParameters(kind)[p].name));
            CHECK(seen[p] == 1);
        }
        // The board puts a card of the kind in a category.
        static_cast<void>(ghostnote::app::boardCategoryOf(kind));
    }
}

TEST_CASE("app.effect kinds: the Add menu of a chain offers the kinds a chain takes, once each",
          "[app][effects]") {
    const QVariantList offered = EffectChainEditor::kinds();
    CHECK(static_cast<std::size_t>(offered.size()) == core::chainKindCount());
    std::vector<QString> names;
    for (const QVariant& entry : offered) {
        names.push_back(entry.toMap().value(QStringLiteral("kind")).toString());
    }
    for (std::size_t k = 0; k < core::kEnumCount<EffectKind>; ++k) {
        const EffectKind kind = kindAt(k);
        INFO(core::nameOf(kind));
        const auto count = std::ranges::count(names, QString::fromUtf8(core::nameOf(kind)));
        CHECK(count == (core::onlyInRig(kind) ? 0 : 1));
    }
}

TEST_CASE("app.effect kinds: every kind but the routers is offered by a section of the rig strip",
          "[app][rig]") {
    for (std::size_t k = 0; k < core::kEnumCount<EffectKind>; ++k) {
        const EffectKind kind = kindAt(k);
        const core::EffectKindFacts& facts = core::effectKindFacts(kind);
        INFO(core::nameOf(kind));
        // A split and a mix come as a path round a block, not from a "+".
        CHECK(offeredAnywhere(kind) == !facts.routes);
        // The input offers what stands at the input, and only that.
        CHECK(offeredIn(StripSection::Input, kind) == facts.atRigInput);
        // A kind a chain takes is offered before or after the amp.
        if (facts.placement == core::Placement::ChainAndRig && !facts.routes) {
            CHECK((offeredIn(StripSection::Pedals, kind) ||
                   offeredIn(StripSection::AfterAmp, kind) || offeredIn(StripSection::Amp, kind)));
        }
        // A kind that plays files is offered in the strip's amp or cabinet.
        if (core::blockFiles(kind).most > 0) {
            CHECK((offeredIn(StripSection::Amp, kind) || offeredIn(StripSection::Cabinet, kind)));
        }
    }
}

TEST_CASE("app.rig editor: a cabinet or a capture with no file shows as changing nothing",
          "[app][rig]") {
    SongToEdit song("new");
    RigEditor editor;
    editor.setDocument(&song.score);
    REQUIRE(editor.ready());
    REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));

    for (const char* kind : {"cabinet", "capture", "delay"}) {
        INFO(kind);
        REQUIRE(editor.add(QString::fromUtf8(kind), static_cast<int>(StripSection::AfterAmp)));
        const int row = editor.current();
        REQUIRE(row >= 0);
        const bool needsFile = std::string(kind) != "delay";
        // The card says what the audio does: with no file, a cabinet or a
        // capture passes the sound through.
        CHECK(editor.data(editor.index(row), RigEditor::AudibleRole).toBool() == !needsFile);
    }
}

// SPDX-License-Identifier: AGPL-3.0-or-later
// Preset files (ADR-0457): written and read with the native format's own
// effects, what a newer Ghostnote may have written left out with a warning;
// Ghostnote's own carried in the program, each read whole; the player's folder
// listed, saved into and deleted from.
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/preset_library.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::PresetFile;

namespace {

void writeText(const fs::path& path, std::string_view text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
}

Effect eqWithBand() {
    Effect eq = Effect::of(EffectKind::Equalizer);
    ghostnote::core::setEqBand(eq.values, 4,
                               {.shape = ghostnote::core::EqShape::Bell,
                                .frequency = 2500.0,
                                .gain = 3.0,
                                .q = 1.2,
                                .slope = ghostnote::core::EqSlope::Twelve,
                                .bypassed = false});
    return eq;
}

} // namespace

TEST_CASE("Preset files: an effect's and a chain's are written and read back the same",
          "[io][presets]") {
    const PresetFile one = ghostnote::core::effectPresetOf(eqWithBand(), "Bite", {"guitar"});
    const std::string text = ghostnote::io::encodePresetFile(one);
    CHECK(text.find(R"("format":"ghostnote-preset")") != std::string::npos);
    CHECK(text.find(R"("band4-shape":"bell")") != std::string::npos);
    // Only what is away from its default is written.
    CHECK(text.find("band5") == std::string::npos);
    auto read = ghostnote::io::readPresetFile(text);
    REQUIRE(read.has_value());
    CHECK(read->preset == one);
    CHECK(read->warnings.empty());
    CHECK_FALSE(read->leftOut);

    Effect off = Effect::of(EffectKind::Compressor);
    off.bypassed = true;
    const PresetFile chain =
        ghostnote::core::chainPresetOf(std::vector<Effect>{eqWithBand(), off}, "Two");
    auto back = ghostnote::io::readPresetFile(ghostnote::io::encodePresetFile(chain));
    REQUIRE(back.has_value());
    CHECK(back->preset == chain);
    CHECK(back->preset.effects[1].bypassed);
}

TEST_CASE("Preset files: what this Ghostnote does not know is left out with a warning",
          "[io][presets]") {
    auto chain = ghostnote::io::readPresetFile(
        R"({"format":"ghostnote-preset","formatVersion":1,"name":"New","chain":[)"
        R"({"kind":"hologram"},{"kind":"utility","gain":-3,"sparkle":5}]})");
    REQUIRE(chain.has_value());
    CHECK(chain->leftOut);
    CHECK(chain->warnings.size() == 2);
    REQUIRE(chain->preset.effects.size() == 1);
    CHECK(chain->preset.effects[0].values[0] == -3.0);

    // A preset of one effect of an unknown kind opens nothing.
    CHECK_FALSE(ghostnote::io::readPresetFile(
                    R"({"format":"ghostnote-preset","formatVersion":1,"name":"X",)"
                    R"("effect":{"kind":"hologram"}})")
                    .has_value());
    // Not a preset, both an effect and a chain, a newer format, a value out of range.
    CHECK_FALSE(ghostnote::io::readPresetFile(R"({"format":"ghostnote-rig"})").has_value());
    CHECK_FALSE(ghostnote::io::readPresetFile(
                    R"({"format":"ghostnote-preset","formatVersion":1,"name":"X",)"
                    R"("effect":{"kind":"utility"},"chain":[]})")
                    .has_value());
    CHECK_FALSE(ghostnote::io::readPresetFile(
                    R"({"format":"ghostnote-preset","formatVersion":99,"name":"X",)"
                    R"("effect":{"kind":"utility"}})")
                    .has_value());
    CHECK_FALSE(ghostnote::io::readPresetFile(
                    R"({"format":"ghostnote-preset","formatVersion":1,"name":"X",)"
                    R"("effect":{"kind":"utility","gain":99}})")
                    .has_value());
    CHECK_FALSE(ghostnote::io::readPresetFile("not json").has_value());
    // Tags written by hand are kept as the program keeps them.
    auto tagged = ghostnote::io::readPresetFile(
        R"({"format":"ghostnote-preset","formatVersion":1,"name":"T","tags":["Warm"," warm","Bus"],)"
        R"("effect":{"kind":"utility"}})");
    REQUIRE(tagged.has_value());
    CHECK(tagged->preset.tags == std::vector<std::string>{"warm", "bus"});
}

TEST_CASE("Preset files: Ghostnote's own are each read whole, a few for every kind of the mix",
          "[io][presets][builtin]") {
    const auto builtins = ghostnote::io::builtinPresets();
    REQUIRE(builtins.size() >= 20);
    CHECK(builtins.size() == ghostnote::io::builtinPresetFileCount());
    std::set<std::string> chains;
    std::set<std::pair<EffectKind, std::string>> effects;
    std::set<std::string> names;
    for (const ghostnote::io::BuiltinPreset& builtin : builtins) {
        CAPTURE(builtin.id);
        CHECK_NOTHROW(ghostnote::core::checkPresetFile(builtin.preset));
        CHECK(names.insert(builtin.preset.name).second);
        if (builtin.preset.chain) {
            CHECK(chains.insert(builtin.id).second);
        } else {
            CHECK(effects.insert({*builtin.preset.kind(), builtin.id}).second);
        }
        // What the file says is what the program reads: no default written,
        // nothing a newer Ghostnote wrote.
        auto again = ghostnote::io::readPresetFile(ghostnote::io::encodePresetFile(builtin.preset));
        REQUIRE(again.has_value());
        CHECK(again->preset == builtin.preset);
    }
    CHECK(chains.size() >= 4);
    // Every kind of the mix has some, in the code's table (ADR-0430) or in files.
    using K = EffectKind;
    for (const K kind : {K::Utility, K::Equalizer, K::Compressor, K::Saturation, K::Reverb,
                         K::Delay, K::TransientShaper, K::Limiter, K::Multiband}) {
        CAPTURE(ghostnote::core::nameOf(kind));
        std::size_t count = 0;
        for (const auto& [presetKind, id] : effects) {
            count += presetKind == kind ? 1U : 0U;
        }
        count += ghostnote::core::effectPresets(kind).size();
        CHECK(count >= 3);
    }
    const ghostnote::io::BuiltinPreset* glue =
        ghostnote::io::findBuiltinPreset(EffectKind::Compressor, "gentle-glue");
    REQUIRE(glue != nullptr);
    CHECK(glue->preset.name == "Gentle glue");
    CHECK(ghostnote::io::findBuiltinPreset(EffectKind::Utility, "gentle-glue") == nullptr);
    CHECK(ghostnote::io::findBuiltinPreset(std::nullopt, "master-finish") != nullptr);
    CHECK(ghostnote::io::findBuiltinPreset(std::nullopt, "gentle-glue") == nullptr);
}

TEST_CASE("Preset files: a name differing in a non-ASCII case never writes over a preset",
          "[io][presets]") {
    const fs::path folder = ghostnote::testing::temporaryPath("ghostnote-preset-case");
    const ghostnote::testing::RemovedAfter removed(folder);
    // "épico" and "Épico": one file to Windows and macOS, two to Linux.
    for (const char* name : {"\xC3\xA9pico", "\xC3\x89pico"}) {
        const PresetFile preset = ghostnote::core::effectPresetOf(eqWithBand(), name);
        REQUIRE(ghostnote::io::savePresetInFolder(folder, preset).has_value());
    }
    CHECK(ghostnote::io::listPresetFolder(folder)->size() == 2);
}

TEST_CASE("Preset files: the player's folder listed, saved into and deleted from",
          "[io][presets]") {
    const fs::path folder = ghostnote::testing::temporaryPath("ghostnote-preset-folder");
    const ghostnote::testing::RemovedAfter removed(folder);
    // A folder not made yet is an empty list, and is not made.
    auto none = ghostnote::io::listPresetFolder(folder);
    REQUIRE(none.has_value());
    CHECK(none->empty());
    CHECK_FALSE(fs::exists(folder));

    const PresetFile glue = ghostnote::core::effectPresetOf(eqWithBand(), "Glue");
    auto first = ghostnote::io::savePresetInFolder(folder, glue);
    REQUIRE(first.has_value());
    CHECK(*first == "Glue.ghostpreset");
    auto second = ghostnote::io::savePresetInFolder(folder, glue);
    REQUIRE(second.has_value());
    CHECK(*second == "Glue 2.ghostpreset");
    // Over a file of the folder, keeping its name.
    PresetFile renamed = glue;
    renamed.name = "Glue again";
    auto over = ghostnote::io::savePresetInFolder(folder, renamed, &*first);
    REQUIRE(over.has_value());
    CHECK(*over == "Glue.ghostpreset");
    const std::string outside = "../Glue.ghostpreset";
    CHECK_FALSE(ghostnote::io::savePresetInFolder(folder, glue, &outside).has_value());

    writeText(folder / "broken.GHOSTPRESET", "{");
    writeText(folder / "notes.txt", "not a preset");
    auto listed = ghostnote::io::listPresetFolder(folder);
    REQUIRE(listed.has_value());
    REQUIRE(listed->size() == 3);
    CHECK((*listed)[0].file == "broken.GHOSTPRESET");
    CHECK((*listed)[0].unreadable);
    CHECK_FALSE((*listed)[0].problem.empty());
    CHECK((*listed)[1].file == "Glue 2.ghostpreset");
    CHECK((*listed)[2].preset.name == "Glue again");

    REQUIRE(ghostnote::io::removePresetFromFolder(folder, "Glue 2.ghostpreset").has_value());
    CHECK(ghostnote::io::removePresetFromFolder(folder, "Glue 2.ghostpreset").has_value());
    CHECK_FALSE(ghostnote::io::removePresetFromFolder(folder, "notes.txt").has_value());
    CHECK(ghostnote::io::listPresetFolder(folder)->size() == 2);
}

// SPDX-License-Identifier: AGPL-3.0-or-later
// Presets held in files (ADR-0457): what one holds, how it is checked, how it
// opens into an effect (every value, one undo step) or replaces a chain (one
// undo step, new identifiers), when a chain preset is heard before it is
// chosen, how presets are found by words and how their files are named.
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/rig_library.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::PresetFile;

namespace {

Effect compressorAt(double threshold) {
    Effect effect = Effect::of(EffectKind::Compressor);
    effect.values[ghostnote::core::CompressorParameter::kThreshold] = threshold;
    return effect;
}

} // namespace

TEST_CASE("Preset files: tags are kept lower case, each once, trimmed and few", "[core][presets]") {
    using ghostnote::core::presetTags;
    CHECK(presetTags("") == std::vector<std::string>{});
    CHECK(presetTags(" Warm , vocal,,warm, BUS ") ==
          std::vector<std::string>{"warm", "vocal", "bus"});
    CHECK(presetTags("a,b,c,d,e,f,g,h,i,j").size() == ghostnote::core::kMostPresetTags);
    const std::string longTag(50, 'x');
    CHECK(presetTags(longTag).front().size() == ghostnote::core::kMaxPresetTag);
    // A tag is cut at a character, never inside one.
    std::string accents;
    for (int i = 0; i < 20; ++i) {
        accents += "\xC3\xA9"; // é
    }
    const std::string cut = presetTags(accents).front();
    CHECK(cut.size() == 32);
    CHECK((static_cast<unsigned char>(cut.back()) & 0xC0U) == 0x80U);
}

TEST_CASE("Preset files: a preset of an effect keeps its values, not its switch, id or changes",
          "[core][presets]") {
    Effect effect = compressorAt(-30.0);
    effect.bypassed = true;
    effect.id = 7;
    effect.changes.push_back({.measure = 0,
                              .offset = {},
                              .parameter = ghostnote::core::CompressorParameter::kRatio,
                              .value = 2.0,
                              .gradual = false});
    const PresetFile preset = ghostnote::core::effectPresetOf(effect, "Low", {"bus"});
    CHECK(preset.kind() == EffectKind::Compressor);
    CHECK_FALSE(preset.chain);
    REQUIRE(preset.effects.size() == 1);
    CHECK_FALSE(preset.effects[0].bypassed);
    CHECK(preset.effects[0].id == 0);
    CHECK(preset.effects[0].changes.empty());
    CHECK(ghostnote::core::presetValues(preset)[ghostnote::core::CompressorParameter::kThreshold] ==
          -30.0);

    // A chain's keeps each effect's switch.
    const std::vector<Effect> chain{effect, Effect::of(EffectKind::Utility)};
    const PresetFile whole = ghostnote::core::chainPresetOf(chain, "Two");
    CHECK(whole.chain);
    CHECK_FALSE(whole.kind().has_value());
    CHECK(whole.effects[0].bypassed);
    CHECK(whole.effects[1].kind == EffectKind::Utility);
    CHECK(ghostnote::core::presetValues(whole).empty());
}

TEST_CASE("Preset files: what a file may not hold is refused", "[core][presets]") {
    using ghostnote::core::checkPresetFile;
    const Effect compressor = Effect::of(EffectKind::Compressor);
    CHECK_THROWS_AS(ghostnote::core::effectPresetOf(compressor, ""), std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::effectPresetOf(compressor, "   "), std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::effectPresetOf(compressor, std::string(81, 'n')),
                    std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::effectPresetOf(compressor, "Tags", {"Upper"}),
                    std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::effectPresetOf(compressor, "Tags", {"a", "a"}),
                    std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::chainPresetOf(std::vector<Effect>{}, "Empty"),
                    std::invalid_argument);
    // A kind only a rig holds is one effect's preset (a rig block's), not a chain's.
    CHECK_NOTHROW(ghostnote::core::effectPresetOf(Effect::of(EffectKind::Cabinet), "Cab"));
    CHECK_THROWS_AS(
        ghostnote::core::chainPresetOf(std::vector<Effect>{Effect::of(EffectKind::Cabinet)}, "Cab"),
        std::invalid_argument);
    PresetFile two{.name = "Two", .tags = {}, .effects = {compressor, compressor}, .chain = false};
    CHECK_THROWS_AS(checkPresetFile(two), std::invalid_argument);
    PresetFile numbered{.name = "Numbered", .tags = {}, .effects = {compressor}, .chain = true};
    numbered.effects[0].id = 3;
    CHECK_THROWS_AS(checkPresetFile(numbered), std::invalid_argument);
    PresetFile wrong{.name = "Wrong", .tags = {}, .effects = {compressor}, .chain = false};
    wrong.effects[0].values[0] = 1000.0;
    CHECK_THROWS_AS(checkPresetFile(wrong), std::invalid_argument);
}

TEST_CASE("Preset files: an effect's preset opens into every value as one undo step",
          "[core][presets]") {
    ghostnote::core::Song song;
    const ChainPlace master = ChainPlace::ofBus(Bus::Master);
    Effect now = compressorAt(-10.0);
    now.values[ghostnote::core::CompressorParameter::kRatio] = 8.0;
    now.bypassed = true;
    song.setEffects(master, {now});
    const std::vector<Effect> before = song.effects(master);

    // The preset sets the threshold; the ratio it leaves at its default goes
    // back to it: a file's preset is every setting.
    const PresetFile preset = ghostnote::core::effectPresetOf(compressorAt(-30.0), "Low");
    auto edit = ghostnote::core::applyEffectPreset(song, master, 0, preset);
    REQUIRE(edit != nullptr);
    CHECK(edit->name() == ghostnote::core::edit_names::kApplyPreset);
    edit->apply(song);
    const Effect& after = song.effects(master)[0];
    CHECK(after.values == preset.effects[0].values);
    CHECK(after.bypassed);           // its switch stays
    CHECK(after.id == before[0].id); // and its identifier
    CHECK(ghostnote::core::applyEffectPreset(song, master, 0, preset) == nullptr);
    edit->revert(song);
    CHECK(song.effects(master) == before);

    // Another kind, a chain's preset, a missing effect.
    const PresetFile utility =
        ghostnote::core::effectPresetOf(Effect::of(EffectKind::Utility), "Plain");
    CHECK_THROWS_AS(ghostnote::core::applyEffectPreset(song, master, 0, utility),
                    std::invalid_argument);
    const PresetFile chain = ghostnote::core::chainPresetOf(before, "Chain");
    CHECK_THROWS_AS(ghostnote::core::applyEffectPreset(song, master, 0, chain),
                    std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::applyEffectPreset(song, master, 1, preset), std::out_of_range);
}

TEST_CASE("Preset files: a chain preset replaces the chain as one step, with new identifiers",
          "[core][presets]") {
    ghostnote::core::Song song;
    song.appendMeasures(1);
    const ChainPlace master = ChainPlace::ofBus(Bus::Master);
    song.setEffects(master, {Effect::of(EffectKind::Equalizer), compressorAt(-12.0)});
    const std::vector<Effect> before = song.effects(master);
    REQUIRE(before[1].id == 2);

    Effect limiter = Effect::of(EffectKind::Limiter);
    limiter.bypassed = true;
    const PresetFile preset = ghostnote::core::chainPresetOf(
        std::vector<Effect>{compressorAt(-20.0), limiter}, "Finish", {"master"});
    auto edit = ghostnote::core::applyChainPreset(song, master, preset);
    REQUIRE(edit != nullptr);
    CHECK(edit->name() == ghostnote::core::edit_names::kApplyChainPreset);
    edit->apply(song);
    const std::vector<Effect>& after = song.effects(master);
    REQUIRE(after.size() == 2);
    CHECK(after[0].kind == EffectKind::Compressor);
    CHECK(after[0].values == preset.effects[0].values);
    CHECK(after[1].bypassed);
    // Above every identifier the chain held.
    CHECK(after[0].id == 3);
    CHECK(after[1].id == 4);
    // The same again: nothing to do.
    CHECK(ghostnote::core::applyChainPreset(song, master, preset) == nullptr);
    edit->revert(song);
    CHECK(song.effects(master) == before);

    // A chain whose effects change during the song is not the preset's, even
    // with its values.
    edit->apply(song);
    std::vector<Effect> moving = song.effects(master);
    moving[0].changes.push_back({.measure = 0,
                                 .offset = {},
                                 .parameter = ghostnote::core::CompressorParameter::kRatio,
                                 .value = 2.0,
                                 .gradual = false});
    song.setEffects(master, moving);
    CHECK(ghostnote::core::applyChainPreset(song, master, preset) != nullptr);

    const PresetFile one = ghostnote::core::effectPresetOf(limiter, "One");
    CHECK_THROWS_AS(ghostnote::core::applyChainPreset(song, master, one), std::invalid_argument);
}

TEST_CASE("Preset files: a return's fader stays out of a chain preset and through one",
          "[core][presets]") {
    ghostnote::core::Song song;
    song.appendMeasures(1);
    const ChainPlace reverb = ChainPlace::ofBus(Bus::Reverb);
    Effect fader = Effect::of(EffectKind::Utility);
    fader.id = ghostnote::core::kReturnFaderId;
    fader.values[ghostnote::core::UtilityParameter::kGain] = -18.5;
    // Moved ahead of the others: it is still no effect of the chain.
    Effect equalizer = Effect::of(EffectKind::Equalizer);
    equalizer.id = 1;
    song.setEffects(reverb, {equalizer, fader, compressorAt(-12.0)});
    const std::vector<Effect> before = song.effects(reverb);

    const PresetFile saved = ghostnote::core::chainPresetOf(before, "Return");
    REQUIRE(saved.effects.size() == 2);
    CHECK(saved.effects[0].kind == EffectKind::Equalizer);
    CHECK(saved.effects[1].kind == EffectKind::Compressor);
    CHECK(ghostnote::core::chainPresetFits(before, saved));
    // The chain holds the preset's effects already.
    CHECK(ghostnote::core::applyChainPreset(song, reverb, saved) == nullptr);

    const PresetFile space = ghostnote::core::chainPresetOf(
        std::vector<Effect>{Effect::of(EffectKind::Delay), Effect::of(EffectKind::Reverb)},
        "Space");
    CHECK_FALSE(ghostnote::core::chainPresetFits(before, space));
    auto edit = ghostnote::core::applyChainPreset(song, reverb, space);
    REQUIRE(edit != nullptr);
    edit->apply(song);
    const std::vector<Effect>& after = song.effects(reverb);
    REQUIRE(after.size() == 3);
    CHECK(after[0].kind == EffectKind::Delay);
    CHECK(after[1].kind == EffectKind::Reverb);
    CHECK(after[2] == before[1]);
    for (const Effect& effect : {after[0], after[1]}) {
        CHECK_FALSE(ghostnote::core::isReturnFader(effect));
        CHECK(ghostnote::core::effectIndexOf(before, effect.id) == std::nullopt);
    }
    edit->revert(song);
    CHECK(song.effects(reverb) == before);

    // A return with nothing but its fader has no chain to keep.
    CHECK_THROWS_AS(ghostnote::core::chainPresetOf(std::vector<Effect>{fader}, "Level"),
                    std::invalid_argument);
}

TEST_CASE("Preset files: a chain preset of the chain's kinds is heard before it is chosen",
          "[core][presets]") {
    using ghostnote::core::chainPresetFits;
    const std::vector<Effect> chain{Effect::of(EffectKind::Equalizer), compressorAt(-12.0)};
    CHECK(chainPresetFits(
        chain, ghostnote::core::chainPresetOf(
                   std::vector<Effect>{Effect::of(EffectKind::Equalizer), compressorAt(-30.0)},
                   "Same kinds")));
    CHECK_FALSE(chainPresetFits(
        chain, ghostnote::core::chainPresetOf(
                   std::vector<Effect>{compressorAt(-30.0), Effect::of(EffectKind::Equalizer)},
                   "Other order")));
    CHECK_FALSE(chainPresetFits(
        chain, ghostnote::core::chainPresetOf(
                   std::vector<Effect>{Effect::of(EffectKind::Equalizer)}, "Shorter")));
    CHECK_FALSE(chainPresetFits({chain.data(), 1},
                                ghostnote::core::effectPresetOf(chain[0], "Not a chain's")));
}

TEST_CASE("Preset files: found by words of the name or the tags", "[core][presets]") {
    using ghostnote::core::presetFound;
    const std::vector<std::string> tags{"bus", "gentle"};
    CHECK(presetFound("Gentle glue", tags, ""));
    CHECK(presetFound("Gentle glue", tags, "GLUE"));
    CHECK(presetFound("Gentle glue", tags, "glue bus"));
    CHECK(presetFound("Gentle glue", tags, "  gen  "));
    CHECK_FALSE(presetFound("Gentle glue", tags, "glue vocal"));
}

TEST_CASE("Preset files: a preset's name made a file's name", "[core][presets]") {
    using ghostnote::core::presetFileNameFor;
    CHECK(presetFileNameFor("Warm: bus/mix", {}) == "Warm_ bus_mix.ghostpreset");
    CHECK(presetFileNameFor("  ", {}) == "preset.ghostpreset");
    CHECK(presetFileNameFor("Glue", [](std::string_view file) {
              return file == "Glue.ghostpreset" || file == "Glue 2.ghostpreset";
          }) == "Glue 3.ghostpreset");
    // A rig's are named as before.
    CHECK(ghostnote::core::rigFileNameFor("  ", {}) == "rig.ghostrig");
}

// SPDX-License-Identifier: AGPL-3.0-or-later
// Presets and A/B in the effects' header (ADR-0413, sections 6 and 7;
// ADR-0457): Ghostnote's and the player's listed for the open effect's kind;
// moving through them heard without an undo step; choosing one a single
// "Apply preset"; the player's saved, written over and deleted; a whole chain
// heard before it is chosen when it fits and chosen as one step; A/B kept by
// the editor and forgotten with the song.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/preset_library.hpp>

#include "effect_chain_editor.hpp"
#include "effect_preset_store.hpp"
#include "effect_view.hpp"
#include "mix_lane.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QTranslator>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using ghostnote::app::EffectChainEditor;
using ghostnote::app::EffectPresetStore;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using Comp = ghostnote::core::CompressorParameter;

const std::vector<Effect>& trackChain(const ScoreDocument& score) {
    return score.song()->effects(ChainPlace::ofTrack(0));
}

// The row of the list whose title is `title`; -1 for none.
int rowTitled(const QVariantList& rows, const QString& title) {
    for (const QVariant& row : rows) {
        if (row.toMap().value(QStringLiteral("title")).toString() == title) {
            return row.toMap().value(QStringLiteral("row")).toInt();
        }
    }
    return -1;
}

// An editor of the first track's chain with a compressor open, its presets
// read from a folder of its own.
struct Fixture {
    QTemporaryDir folder;
    EffectPresetStore store{std::filesystem::path(folder.path().toStdString())};
    SongToEdit song{"new"};
    EffectChainEditor chain;

    Fixture() {
        chain.setPresetStore(&store);
        chain.setDocument(&song.score);
        REQUIRE(chain.add(QStringLiteral("compressor")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
    }
};

} // namespace

TEST_CASE("effect presets: every preset file of Ghostnote's has its name in the window",
          "[app][effects][presets]") {
    for (const ghostnote::io::BuiltinPreset& builtin : ghostnote::io::builtinPresets()) {
        CAPTURE(builtin.preset.name);
        CHECK(ghostnote::app::knownPresetFileName(builtin.preset.name));
    }
}

TEST_CASE("effect presets: a chain says what it does, or else what it is made of",
          "[app][effects][presets]") {
    for (const ghostnote::io::BuiltinPreset& builtin : ghostnote::io::builtinPresets()) {
        if (builtin.preset.kind()) {
            continue;
        }
        CAPTURE(builtin.preset.name);
        ghostnote::core::PresetFile mine = builtin.preset;
        mine.name = "Mine";
        const QString made = ghostnote::app::formatPresetChainWords(mine);
        CHECK(made.startsWith(ghostnote::app::formatEffectName(mine.effects.front().kind)));
        CHECK(ghostnote::app::formatPresetChainWords(builtin.preset) != made);
    }
}

TEST_CASE("effect presets: every tag of Ghostnote's has its word in the window",
          "[app][effects][presets]") {
    for (const ghostnote::io::BuiltinPreset& builtin : ghostnote::io::builtinPresets()) {
        for (const std::string& tag : builtin.preset.tags) {
            CAPTURE(builtin.preset.name, tag);
            CHECK(ghostnote::app::knownPresetTag(tag));
        }
    }
    CHECK(ghostnote::app::knownPresetTag(EffectPresetStore::kDefaultTag));
}

TEST_CASE("effect presets: a tag is shown in the window's language and found in both",
          "[app][effects][presets]") {
    // A window whose word for "drums" is "batería".
    class Spanish : public QTranslator {
        [[nodiscard]] QString translate(const char* context, const char* source,
                                        const char* /*disambiguation*/, int /*n*/) const override {
            return std::string_view(context) == "ghostnote::app::PresetTag" &&
                           std::string_view(source) == "drums"
                       ? QString::fromUtf8("batería")
                       : QString();
        }
        [[nodiscard]] bool isEmpty() const override { return false; }
    };
    Spanish spanish;
    REQUIRE(QCoreApplication::installTranslator(&spanish));

    const QTemporaryDir folder;
    EffectPresetStore store{std::filesystem::path(folder.path().toStdString())};
    for (const char* words : {"drums", "batería"}) {
        CAPTURE(words);
        const auto listed = store.effectPresets(EffectKind::Compressor, QString::fromUtf8(words));
        REQUIRE(listed.size() == 1);
        CHECK(listed.front().tags.contains(QString::fromUtf8("batería")));
    }
    QCoreApplication::removeTranslator(&spanish);
}

TEST_CASE("effect presets: the list of the open effect's kind, Ghostnote's then the player's",
          "[app][effects][presets]") {
    Fixture f;
    CHECK(f.chain.presetsOffered());
    const QVariantList rows = f.chain.presetList();
    // The table's pedal (ADR-0430), then the files of the program, by title.
    REQUIRE(rows.size() >= 5);
    CHECK(rows.first().toMap().value(QStringLiteral("title")).toString() ==
          QStringLiteral("Compressor pedal"));
    CHECK(rowTitled(rows, QStringLiteral("Gentle glue")) > 0);
    CHECK_FALSE(rows.first().toMap().value(QStringLiteral("mine")).toBool());
    // Found by a tag.
    const QVariantList bass = f.chain.presetList(QStringLiteral("bass"));
    REQUIRE(bass.size() == 1);
    CHECK(bass.first().toMap().value(QStringLiteral("title")).toString() ==
          QStringLiteral("Steady bass"));
    // None without an open effect.
    f.chain.setOpenId(0);
    CHECK(f.chain.presetList().isEmpty());
}

TEST_CASE("effect presets: moving through the list is heard, choosing is one step",
          "[app][effects][presets]") {
    Fixture f;
    ScoreDocument& score = f.song.score;
    const QString before = score.undoName();
    const QVariantList rows = f.chain.presetList();
    const int glue = rowTitled(rows, QStringLiteral("Gentle glue"));
    const int bass = rowTitled(rows, QStringLiteral("Steady bass"));
    REQUIRE(glue >= 0);
    REQUIRE(bass >= 0);
    std::vector<std::size_t> heard;
    QObject::connect(&score, &ScoreDocument::effectPreviewed,
                     [&] { heard.push_back(score.effectPreview().parameter); });

    // Heard: only what differs from the song, addressed by the effect; the
    // song and the history untouched.
    CHECK(f.chain.previewPreset(glue));
    CHECK_FALSE(heard.empty());
    CHECK(heard.size() < ghostnote::core::effectParameters(EffectKind::Compressor).size());
    CHECK(score.undoName() == before);
    CHECK(trackChain(score)[0].values == Effect::of(EffectKind::Compressor).values);
    // The next one hands over what it changes and what the one before had.
    heard.clear();
    CHECK(f.chain.previewPreset(bass));
    CHECK(std::ranges::find(heard, Comp::kCharacter) != heard.end()); // glue's, given back
    // Left without choosing: the song's values are heard again.
    heard.clear();
    f.chain.endPresetPreview();
    CHECK_FALSE(heard.empty());
    CHECK(score.effectPreview().value ==
          trackChain(score)[0].values[score.effectPreview().parameter]);
    CHECK(score.undoName() == before);

    // Chosen: one "Apply preset", every value as the file has it; the header
    // names it until a value moves.
    f.chain.previewPreset(glue);
    CHECK(f.chain.choosePreset(glue));
    CHECK(score.undoName() == ScoreDocument::tr("Apply preset"));
    const ghostnote::io::BuiltinPreset* file =
        ghostnote::io::findBuiltinPreset(EffectKind::Compressor, "gentle-glue");
    REQUIRE(file != nullptr);
    CHECK(trackChain(score)[0].values == file->preset.effects[0].values);
    CHECK(f.chain.openPreset() == QStringLiteral("Gentle glue"));
    CHECK_FALSE(f.chain.openPresetMine());
    CHECK_FALSE(f.chain.openPresetEdited());
    f.chain.commit(static_cast<int>(Comp::kRatio), 6.0);
    CHECK(f.chain.openPresetEdited());
    score.undo();
    score.undo();
    CHECK(trackChain(score)[0].values == Effect::of(EffectKind::Compressor).values);
    CHECK(score.undoName() == before);
}

TEST_CASE("effect presets: the player's saved, opened, written over and deleted",
          "[app][effects][presets]") {
    Fixture f;
    ScoreDocument& score = f.song.score;
    QString failure;
    QObject::connect(&f.chain, &EffectChainEditor::presetFailed,
                     [&failure](const QString& message) { failure = message; });
    f.chain.commit(static_cast<int>(Comp::kThreshold), -33.0);
    CHECK_FALSE(f.chain.savePreset()); // none of the player's chosen yet
    CHECK_FALSE(f.chain.savePresetAs(QStringLiteral("  "), {}));
    CHECK_FALSE(failure.isEmpty());
    REQUIRE(f.chain.savePresetAs(QStringLiteral("My squash"), QStringLiteral("Drums, loud")));
    CHECK(f.chain.openPreset() == QStringLiteral("My squash"));
    CHECK(f.chain.openPresetMine());
    CHECK(std::filesystem::exists(f.store.folder() / "My squash.ghostpreset"));

    // Listed among the player's, after Ghostnote's, with its tags.
    QVariantList rows = f.chain.presetList(QStringLiteral("squash"));
    REQUIRE(rows.size() == 1);
    const QVariantMap mine = rows.first().toMap();
    CHECK(mine.value(QStringLiteral("mine")).toBool());
    CHECK(mine.value(QStringLiteral("tags")).toString() == QStringLiteral("drums, loud"));

    // Saved over after a change: the file holds the new value.
    f.chain.commit(static_cast<int>(Comp::kThreshold), -40.0);
    CHECK(f.chain.openPresetEdited());
    REQUIRE(f.chain.savePreset());
    CHECK_FALSE(f.chain.openPresetEdited());
    EffectPresetStore fresh(f.store.folder());
    const auto listed = fresh.effectPresets(EffectKind::Compressor, QStringLiteral("squash"));
    REQUIRE(listed.size() == 1);
    REQUIRE(listed.front().preset);
    CHECK(listed.front().preset->effects[0].values[Comp::kThreshold] == -40.0);
    CHECK(listed.front().preset->tags == std::vector<std::string>{"drums", "loud"});

    // Opened into another compressor: every value.
    REQUIRE(f.chain.add(QStringLiteral("compressor")));
    f.chain.setOpenId(f.chain.currentId());
    rows = f.chain.presetList(QStringLiteral("squash"));
    REQUIRE(f.chain.choosePreset(0));
    CHECK(trackChain(score)[1].values == trackChain(score)[0].values);

    // Deleted: gone from the list and the folder; Save no longer writes over it.
    rows = f.chain.presetList(QStringLiteral("squash"));
    REQUIRE(f.chain.removePreset(0));
    CHECK(f.chain.presetList(QStringLiteral("squash")).isEmpty());
    CHECK_FALSE(std::filesystem::exists(f.store.folder() / "My squash.ghostpreset"));
    CHECK_FALSE(f.chain.openPresetMine());
}

TEST_CASE("effect presets: A/B swaps two settings as one step, kept until another song",
          "[app][effects][presets]") {
    Fixture f;
    ScoreDocument& score = f.song.score;
    const auto threshold = [&] {
        return trackChain(score)[0].values[Comp::kThreshold];
    };
    CHECK(f.chain.abSide() == QStringLiteral("A"));
    const QString before = score.undoName();

    // The first switch keeps the values as both settings: no step.
    f.chain.switchAB();
    CHECK(f.chain.abSide() == QStringLiteral("B"));
    CHECK(score.undoName() == before);
    f.chain.commit(static_cast<int>(Comp::kThreshold), -40.0); // B

    // Back to A: one "Change effect", A's values.
    f.chain.switchAB();
    CHECK(f.chain.abSide() == QStringLiteral("A"));
    CHECK(threshold() == -18.0);
    CHECK(score.undoName() == ScoreDocument::tr("Change effect"));
    f.chain.switchAB();
    CHECK(threshold() == -40.0);

    // Copy B to A: switching changes nothing then.
    f.chain.copyAB();
    f.chain.switchAB();
    CHECK(f.chain.abSide() == QStringLiteral("A"));
    CHECK(threshold() == -40.0);

    // Never in the song, and forgotten with it.
    CHECK(score.song()->effects(ChainPlace::ofTrack(0)).size() == 1);
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(f.song.laidOut());
    REQUIRE(f.chain.add(QStringLiteral("compressor")));
    f.chain.setOpenId(f.chain.currentId());
    CHECK(f.chain.abSide() == QStringLiteral("A"));
    CHECK(f.chain.openPreset().isEmpty());
}

TEST_CASE("effect presets: the side of A/B goes with the values through undo and redo",
          "[app][effects][presets]") {
    Fixture f;
    ScoreDocument& score = f.song.score;
    const auto threshold = [&] {
        return trackChain(score)[0].values[Comp::kThreshold];
    };
    f.chain.switchAB();
    f.chain.commit(static_cast<int>(Comp::kThreshold), -1.5); // B
    f.chain.switchAB();                                       // A
    f.chain.switchAB();                                       // B
    score.undo();                                             // past the last switch
    CHECK(f.chain.abSide() == QStringLiteral("A"));
    CHECK(threshold() == -18.0);
    score.redo();
    CHECK(f.chain.abSide() == QStringLiteral("B"));
    CHECK(threshold() == -1.5);
    score.undo();
    f.chain.switchAB();
    CHECK(f.chain.abSide() == QStringLiteral("B"));
    CHECK(threshold() == -1.5);
    f.chain.switchAB();
    CHECK(f.chain.abSide() == QStringLiteral("A"));
    CHECK(threshold() == -18.0);
}

TEST_CASE("effect presets: a new effect under a removed one's number keeps nothing of it",
          "[app][effects][presets]") {
    Fixture f;
    ScoreDocument& score = f.song.score;
    const auto openFirst = [&] {
        f.chain.setOpenId(static_cast<int>(trackChain(score)[0].id));
        REQUIRE(f.chain.open() == 0);
    };
    f.chain.switchAB();
    f.chain.commit(static_cast<int>(Comp::kThreshold), -40.0); // B
    const auto removed = trackChain(score)[0].id;
    f.chain.remove(0);
    REQUIRE(f.chain.add(QStringLiteral("compressor")));
    REQUIRE(trackChain(score)[0].id == removed);
    openFirst();
    CHECK(f.chain.abSide() == QStringLiteral("A"));
    f.chain.switchAB();
    f.chain.switchAB();
    CHECK(trackChain(score)[0].values[Comp::kThreshold] == -18.0);

    // Undone, the removed one comes back as it was left.
    score.undo(); // the add
    score.undo(); // the removal
    openFirst();
    CHECK(f.chain.abSide() == QStringLiteral("B"));
    // Done again, the new one has its own.
    score.redo();
    score.redo();
    openFirst();
    CHECK(f.chain.abSide() == QStringLiteral("A"));
}

TEST_CASE("effect presets: A and B stay with their song while another is shown",
          "[app][effects][presets]") {
    Fixture f;
    ScoreDocument& score = f.song.score;
    f.chain.switchAB();
    f.chain.commit(static_cast<int>(Comp::kThreshold), -40.0); // B
    f.chain.switchAB();                                        // A

    // Another song in the window, as its tabs change the editor's document.
    SongToEdit other{"new"};
    f.chain.setDocument(&other.score);
    f.chain.setDocument(&score);
    f.chain.setOpenId(static_cast<int>(trackChain(score)[0].id));
    CHECK(f.chain.abSide() == QStringLiteral("A"));
    f.chain.switchAB();
    CHECK(f.chain.abSide() == QStringLiteral("B"));
    CHECK(trackChain(score)[0].values[Comp::kThreshold] == -40.0);
}

TEST_CASE("effect presets: saving under a name the player has writes over it",
          "[app][effects][presets]") {
    Fixture f;
    CHECK_FALSE(f.chain.hasPreset(QStringLiteral("Mio")));
    REQUIRE(f.chain.savePresetAs(QStringLiteral("Mio"), {}));
    CHECK(f.chain.hasPreset(QStringLiteral(" mio ")));
    f.chain.commit(static_cast<int>(Comp::kThreshold), -33.0);
    REQUIRE(f.chain.savePresetAs(QStringLiteral("Mio"), {}));
    const auto listed = f.store.effectPresets(EffectKind::Compressor, QStringLiteral("Mio"));
    REQUIRE(listed.size() == 1);
    REQUIRE(listed.front().preset);
    CHECK(listed.front().preset->effects[0].values[Comp::kThreshold] == -33.0);

    CHECK_FALSE(f.chain.hasChainPreset(QStringLiteral("Mio")));
    REQUIRE(f.chain.saveChainPresetAs(QStringLiteral("Mio"), {}));
    REQUIRE(f.chain.saveChainPresetAs(QStringLiteral("Mio"), {}));
    CHECK(f.chain.hasChainPreset(QStringLiteral("Mio")));
    CHECK(f.store.chainPresets(QStringLiteral("Mio")).size() == 1);
}

TEST_CASE("effect presets: a chain preset heard when it fits, chosen as one step",
          "[app][effects][presets]") {
    Fixture f;
    ScoreDocument& score = f.song.score;
    QVariantList rows = f.chain.chainPresetList();
    const int finish = rowTitled(rows, QStringLiteral("Master finish"));
    REQUIRE(finish >= 0);
    // A compressor alone is not a multiband and a limiter: heard once chosen.
    CHECK_FALSE(rows[finish].toMap().value(QStringLiteral("fits")).toBool());
    int previewed = 0;
    QObject::connect(&score, &ScoreDocument::effectPreviewed, [&previewed] { ++previewed; });
    CHECK_FALSE(f.chain.previewChainPreset(finish));
    CHECK(previewed == 0);

    // Chosen: the chain replaced, one step.
    REQUIRE(f.chain.chooseChainPreset(finish));
    CHECK(score.undoName() == ScoreDocument::tr("Apply chain preset"));
    REQUIRE(trackChain(score).size() == 2);
    CHECK(trackChain(score)[0].kind == EffectKind::Multiband);
    CHECK(f.chain.count() == 2);

    // Saved as the player's, then a chain of those kinds is heard before chosen.
    REQUIRE(f.chain.saveChainPresetAs(QStringLiteral("My finish"), QStringLiteral("master")));
    f.chain.setOpenId(static_cast<int>(trackChain(score)[1].id));
    f.chain.commit(static_cast<int>(ghostnote::core::LimiterParameter::kGain), 9.0);
    rows = f.chain.chainPresetList();
    const int mine = rowTitled(rows, QStringLiteral("My finish"));
    REQUIRE(mine >= 0);
    CHECK(rows[mine].toMap().value(QStringLiteral("fits")).toBool());
    CHECK(rows[mine].toMap().value(QStringLiteral("mine")).toBool());
    const QString edited = score.undoName();
    CHECK(f.chain.previewChainPreset(mine));
    CHECK(previewed > 0);
    CHECK(score.undoName() == edited);
    f.chain.endChainPresetPreview();
    REQUIRE(f.chain.chooseChainPreset(mine));
    CHECK(trackChain(score)[1].values[ghostnote::core::LimiterParameter::kGain] == 3.0);
    score.undo();
    CHECK(trackChain(score)[1].values[ghostnote::core::LimiterParameter::kGain] == 9.0);

    // An empty chain makes no preset.
    QString failure;
    QObject::connect(&f.chain, &EffectChainEditor::presetFailed,
                     [&failure](const QString& message) { failure = message; });
    f.chain.remove(0);
    f.chain.remove(0);
    CHECK_FALSE(f.chain.saveChainPresetAs(QStringLiteral("Nothing"), {}));
    CHECK_FALSE(failure.isEmpty());
}

TEST_CASE("effect presets: an empty chain is offered what was made for its instrument",
          "[app][effects][presets]") {
    Fixture f;
    const auto offered = [&](const char* chain) {
        f.chain.setChain(QString::fromLatin1(chain));
        return f.chain.startingPoints();
    };
    const auto titles = [](const QVariantMap& start) {
        QStringList named;
        for (const QVariant& each : start.value(QStringLiteral("chains")).toList()) {
            named.push_back(each.toMap().value(QStringLiteral("title")).toString());
        }
        return named;
    };
    const auto first = [](const QVariantMap& start) {
        const QVariantList kinds = start.value(QStringLiteral("kinds")).toList();
        return kinds.isEmpty() ? QString()
                               : kinds.front().toMap().value(QStringLiteral("kind")).toString();
    };
    const QVariantMap guitar = offered("track");
    CHECK(guitar.value(QStringLiteral("family")) == QStringLiteral("guitar"));
    CHECK(titles(guitar).contains(QStringLiteral("Clean guitar polish")));
    CHECK_FALSE(titles(guitar).contains(QStringLiteral("Tight bass")));
    CHECK_FALSE(titles(guitar).contains(QStringLiteral("Master finish")));
    CHECK(guitar.value(QStringLiteral("kinds")).toList().size() == 6);
    CHECK(guitar.value(QStringLiteral("chains"))
              .toList()
              .front()
              .toMap()[QStringLiteral("effects")]
              .toList()
              .size() > 1);

    CHECK(titles(offered("master")) == QStringList{QStringLiteral("Master finish")});
    // Nothing is made for a return: the effects most used on one instead.
    const QVariantMap reverb = offered("reverb");
    CHECK(titles(reverb).isEmpty());
    CHECK(first(reverb) == QStringLiteral("reverb"));

    // The player's come first, but one made for a bass is not for a guitar.
    f.chain.setChain(QStringLiteral("track"));
    REQUIRE(f.chain.saveChainPresetAs(QStringLiteral("Mio"), {}));
    REQUIRE(f.chain.saveChainPresetAs(QStringLiteral("Bajo mio"), QStringLiteral("bass")));
    const QStringList mine = titles(f.chain.startingPoints());
    CHECK(mine.front() == QStringLiteral("Mio"));
    CHECK_FALSE(mine.contains(QStringLiteral("Bajo mio")));

    // The track's sound changed under it: what suits it now, told once.
    int told = 0;
    QObject::connect(&f.chain, &EffectChainEditor::familyChanged, [&told] { ++told; });
    f.song.score.setTrackProgram(0, 27);
    CHECK(told == 0);
    f.song.score.setTrackProgram(0, 38); // a synth bass
    CHECK(told == 1);
    CHECK(f.chain.family() == QStringLiteral("bass"));
    CHECK(titles(f.chain.startingPoints()).contains(QStringLiteral("Tight bass")));
    f.song.score.undo();
    CHECK(told == 2);
    CHECK(f.chain.family() == QStringLiteral("guitar"));
}

TEST_CASE("effect presets: a chain preset leaves a return's fader where it is",
          "[app][effects][presets]") {
    Fixture f;
    ScoreDocument& score = f.song.score;
    const ChainPlace reverb = ChainPlace::ofBus(ghostnote::core::Bus::Reverb);
    Effect fader = Effect::of(EffectKind::Utility);
    fader.id = ghostnote::core::kReturnFaderId;
    fader.values[ghostnote::core::UtilityParameter::kGain] = -18.5;
    f.chain.setChain(QStringLiteral("reverb"));
    REQUIRE(score.executeEdit(std::make_unique<ghostnote::core::SetEffects>(
        reverb, std::vector<Effect>{fader},
        std::string(ghostnote::core::edit_names::kChangeEffect))));
    // The level alone is no chain to keep.
    CHECK_FALSE(f.chain.saveChainPresetAs(QStringLiteral("Level"), {}));

    const int finish = rowTitled(f.chain.chainPresetList(), QStringLiteral("Master finish"));
    REQUIRE(finish >= 0);
    REQUIRE(f.chain.chooseChainPreset(finish));
    const std::vector<Effect>& chain = score.song()->effects(reverb);
    REQUIRE(chain.size() == 3);
    CHECK(chain.back() == fader);

    REQUIRE(f.chain.saveChainPresetAs(QStringLiteral("My return"), {}));
    const auto kept = f.store.chainPresets(QStringLiteral("My return"));
    REQUIRE(kept.size() == 1);
    REQUIRE(kept.front().preset);
    CHECK(kept.front().preset->effects.size() == 2);
}

TEST_CASE("effect presets: A/B stays with its track as tracks come and go",
          "[app][effects][presets]") {
    SongToEdit song{"band.gp"};
    ScoreDocument& score = song.score;
    REQUIRE(score.song()->trackCount() >= 2);
    EffectChainEditor chain;
    chain.setDocument(&score);
    chain.setPinnedTrack(0);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    const int first = chain.currentId();
    chain.setOpenId(first);
    chain.switchAB();
    REQUIRE(chain.abSide() == QStringLiteral("B"));
    chain.setPinnedTrack(1);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    const int second = chain.currentId();
    chain.setOpenId(second);
    REQUIRE(chain.abSide() == QStringLiteral("A"));

    score.removeTrack(0);
    CHECK(chain.pinnedTrack() == 0);
    chain.setOpenId(second);
    CHECK(chain.abSide() == QStringLiteral("A"));
    // The track back, its setting is there again; and gone once more, the
    // other's is still its own.
    score.undo();
    CHECK(chain.pinnedTrack() == 1);
    chain.setPinnedTrack(0);
    chain.setOpenId(first);
    CHECK(chain.abSide() == QStringLiteral("B"));
    score.redo();
    chain.setPinnedTrack(0);
    chain.setOpenId(second);
    CHECK(chain.abSide() == QStringLiteral("A"));
}

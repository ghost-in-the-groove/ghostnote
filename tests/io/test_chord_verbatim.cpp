// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/shared_value.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace core = ghostnote::core;

} // namespace

TEST_CASE("Chord symbols outside the vocabulary survive .ghost save and load verbatim",
          "[io][native][chord]") {
    const std::array<std::string, 3> customNames{"N.C.", "E(custom-shape)", "C#weird99"};
    for (const std::string& name : customNames) {
        CAPTURE(name);
        CHECK_FALSE(core::parseChordDescription(name).has_value());
    }

    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);

    const core::Duration quarter(core::NoteValue::Quarter);
    std::vector<core::Beat> beats;
    beats.reserve(customNames.size());
    for (std::size_t i = 0; i < customNames.size(); ++i) {
        core::ChordSymbol symbol{.name = customNames[i], .diagram = std::nullopt};
        if (i == 1) {
            symbol.diagram = core::ChordDiagram{.firstFret = 1, .frets = {0, 0, 1, 2, 2, 0}};
        }
        beats.push_back(core::Beat{.duration = quarter, .chord = core::SharedOptional(symbol)});
    }
    song.track(0).staff(0).measure(0).voices[0].beats = std::move(beats);

    const auto path = ghostnote::testing::temporaryPath("ghostnote-test-chord-verbatim.ghost");
    const ghostnote::testing::RemovedAfter removed(path);

    ghostnote::io::saveNative(song, path);
    const auto loaded = ghostnote::io::loadNative(path);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);

    const auto& loadedBeats = loaded->track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(loadedBeats.size() == customNames.size());
    for (std::size_t i = 0; i < customNames.size(); ++i) {
        REQUIRE(loadedBeats[i].chord);
        CHECK(loadedBeats[i].chord->name == customNames[i]);
    }
    REQUIRE(loadedBeats[1].chord->diagram.has_value());
    CHECK(*loadedBeats[1].chord->diagram ==
          core::ChordDiagram{.firstFret = 1, .frets = {0, 0, 1, 2, 2, 0}});
}

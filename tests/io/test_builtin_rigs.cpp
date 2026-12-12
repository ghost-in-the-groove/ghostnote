// SPDX-License-Identifier: AGPL-3.0-or-later
// A song that uses a rig that comes with Ghostnote (ADR-0437) saves the rig,
// its macros and snapshots, and names its cabinet without carrying it.
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace core = ghostnote::core;
namespace io = ghostnote::io;

TEST_CASE("native assets: every built-in rig there and back, its cabinet named not carried",
          "[io][native][builtin]") {
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        CAPTURE(each.name);
        core::Song song;
        song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
        song.appendMeasures(1);
        core::Rig rig = each.rig;
        rig.id = 1;
        song.setRigs(0, {rig});
        const std::vector<std::uint8_t> bytes = io::encodeNative(song);
        const std::string text(bytes.begin(), bytes.end());
        CHECK(text.find("\"builtin\":\"") != std::string::npos);
        CHECK(bytes.size() < 6000); // an 11 kB response is not in it
        const auto read = io::readNative(bytes);
        REQUIRE(read.has_value());
        CHECK(read->warnings.empty());
        CHECK(read->song.track(0).rigs() == song.track(0).rigs());
        CHECK(io::encodeNative(read->song) == bytes);
    }
}

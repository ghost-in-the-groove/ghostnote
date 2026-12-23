// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/gp_resolver.hpp>

#include <catch2/catch_test_macros.hpp>
namespace {
using namespace ghostnote;
TEST_CASE("GP resolver: prefer the installed patch, then a historical name, then MIDI") {
    audio::LibraryScan scan;
    for (const auto* name :
         {"Tele-Guitar", "Strat-Guitar", "Jazz-Bass", "Drumkit-Master", "D-Steel"}) {
        scan.entries.push_back({std::string(name) + ".gp7bank", "gp7bank"});
    }
    const audio::GpCatalog catalog(scan);
    core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
    const auto ref = [&](std::string patch, std::string name) {
        guitar.gpSounds = core::SharedOptional<core::GpSounds>(
            core::GpSounds{{27, std::move(patch), std::move(name)}});
        return catalog.choose(guitar);
    };
    CHECK(ref("Tele-Guitar", "Stratocaster").id == "Tele-Guitar");
    CHECK(ref("SoundbankSet=Tele-Guitar;Pickup=neck", "Clean").voice.pickup == "neck");
    CHECK(ref("missing", "Telecaster").id == "Tele-Guitar");
    CHECK(ref("GP5-25-2", "Legacy").id == "D-Steel");
    CHECK(ref("GP5-25-2", "Legacy").method == "legacy-midi");
    CHECK(ref("C:/untrusted/Tele-Guitar.gp7bank", "Unknown").id == "Strat-Guitar");
    CHECK(ref("missing", "Unknown").method == "midi");
    CHECK(catalog.choose({.midiProgram = 36}).id == "Jazz-Bass");
    CHECK(catalog.choose({.midiProgram = 115}).id.empty());
    CHECK(audio::GpCatalog({}).choose(guitar).id.empty());
}
} // namespace

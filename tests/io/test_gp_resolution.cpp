// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>
namespace {
TEST_CASE("GP reference: the initial sound automation overrides list order and survives save") {
    const auto result = ghostnote::io::importGpif(
        R"(<GPIF><Score/><MasterTrack><Tracks>0</Tracks></MasterTrack><Tracks>
<Track id="0"><Name>Lead</Name><Sounds>
<Sound><Name>Clean</Name><Path>Factory</Path><Role>Factory</Role><MIDI><Program>27</Program></MIDI><RSE><SoundbankPatch>Tele-Guitar</SoundbankPatch></RSE></Sound>
<Sound><Name>Rock</Name><Path>Factory</Path><Role>Factory</Role><MIDI><Program>29</Program></MIDI><RSE><SoundbankPatch>Strat-Guitar</SoundbankPatch></RSE></Sound>
</Sounds><Automations><Automation><Type>Sound</Type><Bar>0</Bar><Position>0</Position><Value>Factory;Rock;Factory</Value></Automation></Automations>
<Staves><Staff/></Staves></Track></Tracks><MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars>
<Bars><Bar id="0"><Voices>-1 -1 -1 -1</Voices></Bar></Bars></GPIF>)");
    REQUIRE(result);
    const auto& instrument = result->song.track(0).instrument();
    REQUIRE(instrument.gpSounds);
    CHECK(instrument.midiProgram == 29);
    CHECK(instrument.gpSounds->front().patch == "Strat-Guitar");
    auto saved = ghostnote::io::decodeNative(ghostnote::io::encodeNative(result->song));
    REQUIRE(saved);
    CHECK(saved->track(0).instrument().gpSounds == instrument.gpSounds);
}
TEST_CASE("GP reference: read an older track-level patch and chain") {
    const auto result = ghostnote::io::importGpif(
        R"(<GPIF><Score/><MasterTrack><Tracks>0</Tracks><RSE><Master>
<Effect id="M08_GraphicEQ10Band"><Parameters>0 0 0.5 0.5 0.5 0.5 0.5 0.5 0.5 0.5 0.5 0.5 0.75</Parameters></Effect>
<Effect id="M07_DynamicClassicDynamic"><ByPass/></Effect>
<Effect id="M04_StudioReverbRoomAmbience"/>
</Master></RSE></MasterTrack><Tracks>
<Track id="0"><Name>Lead</Name><GeneralMidi><Program>27</Program></GeneralMidi>
<RSE><SoundbankPatch>Vintage</SoundbankPatch><EffectChain><Effect id="Chorus"/></EffectChain></RSE>
<Staves><Staff/></Staves></Track></Tracks><MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars>
<Bars><Bar id="0"><Voices>-1 -1 -1 -1</Voices></Bar></Bars></GPIF>)");
    REQUIRE(result);
    const auto& track = result->song.track(0);
    REQUIRE(track.instrument().gpSounds);
    CHECK(track.instrument().gpSounds->front().patch == "Vintage");
    namespace core = ghostnote::core;
    const auto& master = result->song.effects(core::ChainPlace::ofBus(core::Bus::Master));
    REQUIRE(master.size() == 2);
    CHECK(master.front().kind == core::EffectKind::Equalizer);
    CHECK(master.front().values[core::EqParameter::kOutput] == 6.0);
    CHECK(master.back().kind == core::EffectKind::Reverb);
    REQUIRE(track.rigs().size() == 1);
    REQUIRE(track.rigs().front().blocks.size() == 1);
    CHECK(track.rigs().front().blocks.front().effect.kind == ghostnote::core::EffectKind::Chorus);
}
} // namespace

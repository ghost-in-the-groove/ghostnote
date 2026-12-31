// SPDX-License-Identifier: AGPL-3.0-or-later
// Mixing effects in song.json (ADR-0340): the tracks' chains and sends, the
// buses' and the master's chains, written only when a song has them, read
// back as they were, and what this Ghostnote does not know left out with a
// warning.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace core = ghostnote::core;
using core::Bus;
using core::ChainPlace;
using core::Effect;
using core::EffectKind;
using core::UtilityParameter;
using ghostnote::io::readSongJson;
using ghostnote::io::songFromJson;
using ghostnote::io::songToJson;

namespace {

core::Song oneTrack() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    return song;
}

Effect utility(double gain, double width = 100.0) {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.values[UtilityParameter::kGain] = gain;
    effect.values[UtilityParameter::kWidth] = width;
    return effect;
}

// A song.json of one guitar and one measure whose track holds `track` and
// whose song holds `song` besides, as written by hand.
std::string withEffects(std::string_view track, std::string_view song = "") {
    std::string json = songToJson(oneTrack());
    const std::string staves = R"("staves":)";
    json.insert(json.find(staves), std::string(track));
    if (!song.empty()) {
        json.insert(json.find(R"("tracks":)"), std::string(song));
    }
    return json;
}

} // namespace

TEST_CASE("native effects: a palm mute says its percent only when it is a part", "[io][native]") {
    core::Song song = oneTrack();
    core::Staff& staff = song.track(0).staff(0);
    for (const int percent : {100, 70}) {
        core::Note note = staff.frettedNote(6, 0);
        note.effects.palmMute = core::PalmMute::of(percent);
        staff.measure(0).voices[0].beats.push_back(
            {.duration = core::Duration(core::NoteValue::Half), .notes = {note}});
    }
    const std::string json = songToJson(song);
    CHECK(json.contains(R"("palmMutePercent":70)"));
    CHECK_FALSE(json.contains(R"("palmMutePercent":100)"));
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
}

TEST_CASE("native effects: chains, sends and buses survive a round trip", "[io][native][effects]") {
    core::Song song = oneTrack();
    Effect bypassed = utility(-6.0);
    bypassed.bypassed = true;
    Effect inverted = Effect::of(EffectKind::Utility);
    inverted.values[UtilityParameter::kPhase] = 1.0;
    inverted.values[UtilityParameter::kMono] = 1.0;
    song.setEffects(ChainPlace::ofTrack(0), {bypassed, inverted});
    song.track(0).setSends({.reverb = 0.5, .delay = 0.125});
    song.setEffects(ChainPlace::ofBus(Bus::Reverb), {utility(-3.5)});
    song.setEffects(ChainPlace::ofBus(Bus::Master), {utility(0.0, 150.0), utility(2.0)});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);

    // Only what is away from the defaults, by name.
    CHECK(
        json.find(
            R"("effects":[{"kind":"utility","bypassed":true,"gain":-6},{"kind":"utility","phase":1,"mono":1}])") !=
        std::string::npos);
    CHECK(json.find(R"("sends":{"reverb":0.5,"delay":0.125})") != std::string::npos);
    CHECK(
        json.find(
            R"("buses":{"reverb":[{"kind":"utility","gain":-3.5}],"master":[{"kind":"utility","width":150},{"kind":"utility","gain":2}]})") !=
        std::string::npos);
    CHECK(json.find(R"("delay":[)") == std::string::npos);
}

TEST_CASE("native effects: a song with none writes nothing of them", "[io][native][effects]") {
    core::Song song = oneTrack();
    // A send of nothing and an empty chain are none.
    song.track(0).setSends({});
    song.setEffects(ChainPlace::ofBus(Bus::Delay), {});
    const std::string json = songToJson(song);
    CHECK(json.find("effects") == std::string::npos);
    CHECK(json.find("sends") == std::string::npos);
    CHECK(json.find("buses") == std::string::npos);
    CHECK(json == songToJson(oneTrack()));
}

TEST_CASE("native effects: what this Ghostnote does not know is left out and said",
          "[io][native][effects]") {
    const auto read = readSongJson(withEffects(
        R"("effects":[{"kind":"reverberator","size":3},{"kind":"utility","gain":-2,"tilt":4}],)",
        R"("buses":{"master":[{"kind":"utility"}],"monitor":[{"kind":"utility"}]},)"));
    REQUIRE(read.has_value());
    const std::vector<Effect>& chain = read->song.track(0).effects();
    REQUIRE(chain.size() == 1);
    CHECK(chain[0].values[UtilityParameter::kGain] == -2.0);
    CHECK(read->song.effects(ChainPlace::ofBus(Bus::Master)).size() == 1);
    REQUIRE(read->warnings.size() == 2);
    CHECK(toString(read->warnings[0]) ==
          "an effect this Ghostnote does not know left out: reverberator");
    CHECK(toString(read->warnings[1]) ==
          "a utility parameter this Ghostnote does not know left out: tilt");
}

TEST_CASE("native effects: values out of range fail where they are", "[io][native][effects]") {
    const auto failure = [](std::string_view track, std::string_view song = "") {
        const auto read = songFromJson(withEffects(track, song));
        REQUIRE_FALSE(read.has_value());
        return read.error().message;
    };
    CHECK(failure(R"("effects":[{"kind":"utility","gain":40}],)") ==
          "tracks[0].effects[0].gain: 40 is outside -48..24");
    CHECK(failure(R"("effects":[{"kind":"utility","mono":0.5}],)") ==
          "tracks[0].effects[0].mono: 0.5 is not 0 or 1");
    CHECK(failure(R"("effects":[{"kind":"utility","width":"wide"}],)") ==
          "tracks[0].effects[0].width: expected a number");
    CHECK(failure(R"("effects":[{"gain":1}],)") == R"(tracks[0].effects[0]: missing "kind")");
    CHECK(failure(R"("effects":{"kind":"utility"},)") == "tracks[0].effects: expected an array");
    CHECK(failure(R"("sends":{"reverb":2},)") == "tracks[0].sends.reverb: 2 is outside 0..1");
    std::string many = R"("effects":[)";
    for (int i = 0; i < 17; ++i) {
        many += std::string(i == 0 ? "" : ",") + R"({"kind":"utility"})";
    }
    many += "],";
    CHECK(failure(many) == "tracks[0].effects: a chain holds at most 16 effects");
    CHECK(failure("", R"("buses":{"delay":[{"kind":"utility","gain":-60}]},)") ==
          "buses.delay[0].gain: -60 is outside -48..24");
}

TEST_CASE("native effects: an eq's bands survive a round trip, choices by name",
          "[io][native][effects][eq]") {
    using core::EqBand;
    using core::EqShape;
    using core::EqSlope;
    core::Song song = oneTrack();
    Effect eq = Effect::of(EffectKind::Equalizer);
    eq.values[core::EqParameter::kOutput] = -1.5;
    core::setEqBand(eq.values, 0,
                    {.shape = EqShape::Bell, .frequency = 250.0, .gain = -4.0, .q = 2.0});
    core::setEqBand(eq.values, 2,
                    {.shape = EqShape::LowCut, .frequency = 80.0, .slope = EqSlope::FortyEight});
    core::setEqBand(
        eq.values, 23,
        {.shape = EqShape::HighShelf, .frequency = 9000.0, .gain = 2.0, .bypassed = true});
    song.setEffects(ChainPlace::ofTrack(0), {eq});
    song.setEffects(ChainPlace::ofBus(Bus::Master), {Effect::of(EffectKind::Equalizer)});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(
        json.find(
            R"("effects":[{"kind":"eq","output":-1.5,"band0-shape":"bell","band0-frequency":250,"band0-gain":-4,"band0-q":2,"band2-shape":"low-cut","band2-frequency":80,"band2-slope":"48","band23-shape":"high-shelf","band23-frequency":9000,"band23-gain":2,"band23-bypass":1}])") !=
        std::string::npos);
    CHECK(json.find(R"("master":[{"kind":"eq"}])") != std::string::npos);
}

TEST_CASE("native effects: an eq's choice this Ghostnote does not know is left at its default",
          "[io][native][effects][eq]") {
    const auto read = readSongJson(withEffects(
        R"("effects":[{"kind":"eq","band0-shape":"tilt","band0-gain":3,"band1-shape":"notch"}],)"));
    REQUIRE(read.has_value());
    const std::vector<Effect>& chain = read->song.track(0).effects();
    REQUIRE(chain.size() == 1);
    CHECK(core::eqBand(chain[0].values, 0).shape == core::EqShape::None);
    CHECK(core::eqBand(chain[0].values, 0).gain == 3.0);
    CHECK(core::eqBand(chain[0].values, 1).shape == core::EqShape::Notch);
    REQUIRE(read->warnings.size() == 1);
    CHECK(toString(read->warnings[0]) ==
          "a choice this Ghostnote does not know left at its default: eq band0-shape tilt");

    const auto failure = songFromJson(withEffects(R"("effects":[{"kind":"eq","band0-shape":1}],)"));
    REQUIRE_FALSE(failure.has_value());
    CHECK(failure.error().message == "tracks[0].effects[0].band0-shape: expected a name");
    const auto high =
        songFromJson(withEffects(R"("effects":[{"kind":"eq","band3-frequency":5}],)"));
    REQUIRE_FALSE(high.has_value());
    CHECK(high.error().message == "tracks[0].effects[0].band3-frequency: 5 is outside 10..22000");
}

TEST_CASE("native effects: a compressor survives a round trip, a ratio of infinity as \"inf\"",
          "[io][native][effects][compressor]") {
    using CompP = core::CompressorParameter;
    core::Song song = oneTrack();
    Effect squeeze = Effect::of(EffectKind::Compressor);
    squeeze.values[CompP::kThreshold] = -24.0;
    squeeze.values[CompP::kRatio] = std::numeric_limits<double>::infinity();
    squeeze.values[CompP::kAttack] = 0.5;
    squeeze.values[CompP::kCharacter] = 3.0; // opto
    squeeze.values[CompP::kAutoMakeup] = 1.0;
    squeeze.values[CompP::kLookahead] = 2.0;
    Effect glue = Effect::of(EffectKind::Compressor);
    glue.values[CompP::kRatio] = 2.0;
    glue.values[CompP::kCharacter] = 1.0;
    glue.values[CompP::kSidechainHp] = 90.0;
    song.setEffects(ChainPlace::ofTrack(0), {squeeze});
    song.setEffects(ChainPlace::ofBus(Bus::Master), {glue});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(
        json.find(
            R"("effects":[{"kind":"compressor","threshold":-24,"ratio":"inf","attack":0.5,"auto-makeup":1,"character":"opto","lookahead":2}])") !=
        std::string::npos);
    CHECK(
        json.find(
            R"("master":[{"kind":"compressor","ratio":2,"sidechain-hp":90,"character":"glue"}])") !=
        std::string::npos);

    // Only a ratio, whose top is infinity, takes "inf"; any other word fails.
    const auto word =
        songFromJson(withEffects(R"("effects":[{"kind":"compressor","threshold":"inf"}],)"));
    REQUIRE_FALSE(word.has_value());
    CHECK(word.error().message == "tracks[0].effects[0].threshold: expected a number");
    const auto other =
        songFromJson(withEffects(R"("effects":[{"kind":"compressor","ratio":"max"}],)"));
    REQUIRE_FALSE(other.has_value());
    CHECK(other.error().message == R"(tracks[0].effects[0].ratio: expected a number or "inf")");
    const auto low = songFromJson(withEffects(R"("effects":[{"kind":"compressor","ratio":0.5}],)"));
    REQUIRE_FALSE(low.has_value());
    CHECK(low.error().message == "tracks[0].effects[0].ratio: 0.5 is outside 1..inf");
}

TEST_CASE("native effects: an effect's changes survive a round trip, choices by name",
          "[io][native][effects][changes]") {
    using core::EffectChange;
    using core::EqParameter;
    using core::Fraction;
    core::Song song = oneTrack();
    song.appendMeasures(2);
    Effect eq = Effect::of(EffectKind::Equalizer);
    core::setEqBand(eq.values, 0, {.shape = core::EqShape::Bell, .frequency = 400.0});
    const std::size_t shape = EqParameter::of(0, EqParameter::kShape);
    const std::size_t gain = EqParameter::of(0, EqParameter::kGain);
    eq.changes = {
        {.measure = 0, .parameter = gain, .value = -3.0},
        {.measure = 1, .offset = Fraction(3, 8), .parameter = gain, .value = 6.5, .gradual = true},
        {.measure = 2, .parameter = shape, .value = static_cast<double>(core::EqShape::Notch)},
    };
    Effect onMaster = utility(-2.0);
    onMaster.changes = {{.measure = 2, .parameter = UtilityParameter::kMono, .value = 1.0}};
    song.setEffects(ChainPlace::ofTrack(0), {eq});
    song.setEffects(ChainPlace::ofBus(Bus::Master), {onMaster});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    // A place as a mix change's, the parameter and a choice by name.
    CHECK(
        json.find(
            R"("changes":[{"measure":0,"parameter":"band0-gain","value":-3},{"measure":1,"offset":"3/8","parameter":"band0-gain","value":6.5,"gradual":true},{"measure":2,"parameter":"band0-shape","value":"notch"}])") !=
        std::string::npos);
    CHECK(json.find(R"("changes":[{"measure":2,"parameter":"mono","value":1}])") !=
          std::string::npos);
    // A song with no change writes none.
    song.setEffects(ChainPlace::ofTrack(0), {Effect::of(EffectKind::Equalizer)});
    song.setEffects(ChainPlace::ofBus(Bus::Master), {utility(-2.0)});
    CHECK(songToJson(song).find("changes") == std::string::npos);
}

TEST_CASE("native effects: a change this Ghostnote does not know is left out and said",
          "[io][native][effects][changes]") {
    const auto read = readSongJson(withEffects(
        R"("effects":[{"kind":"eq","changes":[{"measure":0,"parameter":"band0-gain","value":2},{"measure":0,"parameter":"band0-tilt","value":1},{"measure":0,"offset":"1/4","parameter":"band0-shape","value":"tilt"},{"measure":0,"offset":"1/2","parameter":"band0-shape","value":"low-shelf"}]}],)"));
    REQUIRE(read.has_value());
    const std::vector<Effect>& chain = read->song.track(0).effects();
    REQUIRE(chain.size() == 1);
    REQUIRE(chain[0].changes.size() == 2);
    CHECK(chain[0].changes[0].value == 2.0);
    CHECK(chain[0].changes[1].value == static_cast<double>(core::EqShape::LowShelf));
    REQUIRE(read->warnings.size() == 2);
    CHECK(toString(read->warnings[0]) ==
          "a change of a eq parameter this Ghostnote does not know left out: band0-tilt");
    CHECK(toString(read->warnings[1]) ==
          "a change to a choice this Ghostnote does not know left out: eq band0-shape tilt");
}

TEST_CASE("native effects: a change out of range fails where it is",
          "[io][native][effects][changes]") {
    const auto failure = [](std::string_view changes) {
        const auto read =
            songFromJson(withEffects(std::string(R"("effects":[{"kind":"utility","changes":)") +
                                     std::string(changes) + "}],"));
        REQUIRE_FALSE(read.has_value());
        return read.error().message;
    };
    CHECK(failure(R"([{"measure":0,"parameter":"gain","value":40}])") ==
          "tracks[0].effects[0].changes[0]: gain 40 is outside -48..24");
    CHECK(failure(R"([{"measure":1,"parameter":"gain","value":0}])") ==
          "tracks[0].effects[0].changes[0].measure: 1 is outside 0..0");
    CHECK(failure(R"([{"measure":0,"parameter":"gain","value":"loud"}])") ==
          R"(tracks[0].effects[0].changes[0]: expected a number as "value")");
    CHECK(failure(R"([{"measure":0,"parameter":"mono","value":1,"gradual":true}])")
              .ends_with("changes at once, not gradually"));
    CHECK(
        failure(
            R"([{"measure":0,"parameter":"gain","value":1},{"measure":0,"parameter":"gain","value":2}])")
            .find("two changes") != std::string::npos);
    CHECK(failure(R"({"measure":0})") == "tracks[0].effects[0].changes: expected an array");
}

TEST_CASE("native effects: a compressor's change to a ratio of infinity is written \"inf\"",
          "[io][native][effects][compressor][changes]") {
    using CompP = core::CompressorParameter;
    core::Song song = oneTrack();
    song.appendMeasures(1);
    Effect squeeze = Effect::of(EffectKind::Compressor);
    squeeze.changes = {{.measure = 1,
                        .parameter = CompP::kRatio,
                        .value = std::numeric_limits<double>::infinity()}};
    song.setEffects(ChainPlace::ofTrack(0), {squeeze});
    const std::string json = songToJson(song);
    CHECK(json.find(R"("changes":[{"measure":1,"parameter":"ratio","value":"inf"}])") !=
          std::string::npos);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    // Only a ratio's change takes "inf".
    const auto word = songFromJson(withEffects(
        R"("effects":[{"kind":"compressor","changes":[{"measure":0,"parameter":"threshold","value":"inf"}]}],)"));
    REQUIRE_FALSE(word.has_value());
    CHECK(word.error().message ==
          R"(tracks[0].effects[0].changes[0]: expected a number as "value")");
}

TEST_CASE("native effects: a saturation survives a round trip, choices by name",
          "[io][native][effects][saturation]") {
    using core::SaturationParameter;
    core::Song song = oneTrack();
    Effect saturation = Effect::of(EffectKind::Saturation);
    saturation.values[SaturationParameter::kDrive] = 24.0;
    saturation.values[SaturationParameter::kStyle] = 3.0; // clip
    saturation.values[SaturationParameter::kClean] = 1.0; // lows
    saturation.values[SaturationParameter::kMix] = 60.0;
    saturation.values[SaturationParameter::kMatch] = 0.0;
    saturation.values[SaturationParameter::kOversampling] = 1.0; // 4x
    song.setEffects(ChainPlace::ofTrack(0), {saturation});
    song.setEffects(ChainPlace::ofBus(Bus::Master), {Effect::of(EffectKind::Saturation)});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(
        json.find(
            R"("effects":[{"kind":"saturation","drive":24,"style":"clip","clean":"lows","mix":60,"match":0,"oversampling":"4x"}])") !=
        std::string::npos);
    CHECK(json.find(R"("master":[{"kind":"saturation"}])") != std::string::npos);

    // An oversampling this Ghostnote does not know is left at 2x, and said.
    const auto read = readSongJson(
        withEffects(R"("effects":[{"kind":"saturation","oversampling":"16x","drive":6}],)"));
    REQUIRE(read.has_value());
    const std::vector<Effect>& chain = read->song.track(0).effects();
    REQUIRE(chain.size() == 1);
    CHECK(chain[0].values[SaturationParameter::kOversampling] == 0.0);
    CHECK(chain[0].values[SaturationParameter::kDrive] == 6.0);
    REQUIRE(read->warnings.size() == 1);
    CHECK(toString(read->warnings[0]) ==
          "a choice this Ghostnote does not know left at its default: saturation oversampling 16x");
}

TEST_CASE("native effects: a reverb survives a round trip, choices and note values by name",
          "[io][native][effects][reverb]") {
    using core::ReverbParameter;
    core::Song song = oneTrack();
    Effect reverb = Effect::of(EffectKind::Reverb);
    reverb.values[ReverbParameter::kType] = 2.0; // plate
    reverb.values[ReverbParameter::kDecay] = 3.5;
    reverb.values[ReverbParameter::kPreDelayNote] =
        static_cast<double>(core::TempoSync::DottedEighth);
    reverb.values[ReverbParameter::kWidth] = 60.0;
    reverb.values[ReverbParameter::kLowDecay] = 150.0;
    reverb.changes = {{.measure = 0,
                       .parameter = ReverbParameter::kPreDelayNote,
                       .value = static_cast<double>(core::TempoSync::QuarterTriplet)},
                      {.measure = 0,
                       .offset = core::Fraction(1, 2),
                       .parameter = ReverbParameter::kDecay,
                       .value = 1.25,
                       .gradual = true}};
    song.setEffects(ChainPlace::ofBus(Bus::Reverb), {reverb});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(
        json.find(
            R"("reverb":[{"kind":"reverb","type":"plate","decay":3.5,"pre-delay-note":"1/8.","width":60,"low-decay":150,)") !=
        std::string::npos);
    CHECK(json.find(R"("parameter":"pre-delay-note","value":"1/4t")") != std::string::npos);

    // A note value this Ghostnote does not know is left off, and said.
    const auto read = readSongJson(withEffects(
        "", R"("buses":{"reverb":[{"kind":"reverb","pre-delay-note":"1/3","decay":2}]},)"));
    REQUIRE(read.has_value());
    const std::vector<Effect>& chain = read->song.effects(ChainPlace::ofBus(Bus::Reverb));
    REQUIRE(chain.size() == 1);
    CHECK(chain[0].values[ReverbParameter::kPreDelayNote] == 0.0);
    CHECK(chain[0].values[ReverbParameter::kDecay] == 2.0);
    REQUIRE(read->warnings.size() == 1);
    CHECK(toString(read->warnings[0]) ==
          "a choice this Ghostnote does not know left at its default: reverb pre-delay-note 1/3");
}

TEST_CASE("native effects: a delay survives a round trip, its mode and note by name",
          "[io][native][effects][delay]") {
    using core::DelayParameter;
    core::Song song = oneTrack();
    Effect delay = Effect::of(EffectKind::Delay);
    delay.values[DelayParameter::kTimeNote] = static_cast<double>(core::TempoSync::QuarterTriplet);
    delay.values[DelayParameter::kMode] = static_cast<double>(core::DelayMode::PingPong);
    delay.values[DelayParameter::kFeedback] = 62.5;
    delay.values[DelayParameter::kLowCut] = 0.0;
    delay.changes = {{.measure = 0,
                      .parameter = DelayParameter::kTimeNote,
                      .value = static_cast<double>(core::TempoSync::Off)},
                     {.measure = 0,
                      .offset = core::Fraction(1, 4),
                      .parameter = DelayParameter::kTime,
                      .value = 120.0,
                      .gradual = true}};
    song.setEffects(ChainPlace::ofBus(Bus::Delay), {delay});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(
        json.find(
            R"("delay":[{"kind":"delay","time-note":"1/4t","feedback":62.5,"mode":"ping-pong","low-cut":0,)") !=
        std::string::npos);
    CHECK(json.find(R"("parameter":"time-note","value":"off")") != std::string::npos);

    // A mode this Ghostnote does not know is left at its default, and said.
    const auto read = readSongJson(
        withEffects("", R"("buses":{"delay":[{"kind":"delay","mode":"tape","feedback":20}]},)"));
    REQUIRE(read.has_value());
    const std::vector<Effect>& chain = read->song.effects(ChainPlace::ofBus(Bus::Delay));
    REQUIRE(chain.size() == 1);
    CHECK(chain[0].values[DelayParameter::kMode] == 0.0);
    CHECK(chain[0].values[DelayParameter::kFeedback] == 20.0);
    REQUIRE(read->warnings.size() == 1);
    CHECK(toString(read->warnings[0]) ==
          "a choice this Ghostnote does not know left at its default: delay mode tape");
}

TEST_CASE("native effects: a transient shaper survives a round trip, its values by name",
          "[io][native][effects][transient-shaper]") {
    using core::TransientShaperParameter;
    core::Song song = oneTrack();
    Effect shaper = Effect::of(EffectKind::TransientShaper);
    shaper.values[TransientShaperParameter::kAttack] = 7.5;
    shaper.values[TransientShaperParameter::kSustain] = -10.0;
    shaper.values[TransientShaperParameter::kClip] = 1.0;
    shaper.changes = {{.measure = 0,
                       .offset = core::Fraction(1, 4),
                       .parameter = TransientShaperParameter::kSpeed,
                       .value = 200.0,
                       .gradual = true}};
    song.setEffects(ChainPlace::ofTrack(0), {shaper});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(json.find(R"({"kind":"transient-shaper","attack":7.5,"sustain":-10,)") !=
          std::string::npos);
    CHECK(json.find(R"("parameter":"speed","value":200,"gradual":true)") != std::string::npos);
}

TEST_CASE("native effects: multiband dynamics survive a round trip, their bands by name",
          "[io][native][effects][multiband]") {
    using core::MultibandParameter;
    core::Song song = oneTrack();
    Effect multiband = Effect::of(EffectKind::Multiband);
    multiband.values[MultibandParameter::kBands] = 0.0;
    multiband.values[MultibandParameter::kLowCrossover] = 120.0;
    multiband.values[MultibandParameter::kMidRatio] = std::numeric_limits<double>::infinity();
    multiband.values[MultibandParameter::kHighGain] = -3.5;
    multiband.changes = {{.measure = 0,
                          .offset = core::Fraction(1, 4),
                          .parameter = MultibandParameter::kHighCrossover,
                          .value = 5000.0,
                          .gradual = true}};
    song.setEffects(ChainPlace::ofTrack(0), {multiband});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(json.find(R"({"kind":"multiband","bands":"two","low-crossover":120,)") !=
          std::string::npos);
    CHECK(json.find(R"("high-gain":-3.5)") != std::string::npos);
    CHECK(json.find(R"("parameter":"high-crossover","value":5000,"gradual":true)") !=
          std::string::npos);
}

TEST_CASE("native effects: a limiter on the master survives a round trip",
          "[io][native][effects][limiter]") {
    using core::LimiterParameter;
    core::Song song = oneTrack();
    Effect limiter = Effect::of(EffectKind::Limiter);
    limiter.values[LimiterParameter::kGain] = 4.5;
    limiter.values[LimiterParameter::kCeiling] = -0.3;
    limiter.values[LimiterParameter::kTruePeak] = 0.0;
    limiter.changes = {
        {.measure = 0, .parameter = LimiterParameter::kCeiling, .value = -6.0, .gradual = true},
        {.measure = 0,
         .offset = core::Fraction(1, 2),
         .parameter = LimiterParameter::kAutoRelease,
         .value = 0.0}};
    song.setEffects(ChainPlace::ofBus(Bus::Master), {limiter});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(json.find(R"("master":[{"kind":"limiter","gain":4.5,"ceiling":-0.3,"true-peak":0,)") !=
          std::string::npos);

    // A ceiling over 0 dB is refused, and said where.
    const auto failed =
        songFromJson(withEffects("", R"("buses":{"master":[{"kind":"limiter","ceiling":1}]},)"));
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().message == "buses.master[0].ceiling: 1 is outside -24..0");
}

TEST_CASE(
    "native effects: an effect's identifier survives a round trip, written only off its place",
    "[io][native][effects]") {
    core::Song song = oneTrack();
    // Numbered 1, 2, 3 by the song; then the third moved first and the
    // second taken out, as the chain's edits leave them (ADR-0415).
    song.setEffects(ChainPlace::ofTrack(0),
                    {utility(-1.0), Effect::of(EffectKind::Compressor), utility(-3.0)});
    std::vector<Effect> chain = song.track(0).effects();
    chain = {chain[2], chain[0]};
    song.setEffects(ChainPlace::ofTrack(0), chain);
    song.setEffects(ChainPlace::ofBus(Bus::Master), {utility(2.0)});
    REQUIRE(song.track(0).effects()[0].id == 3);
    REQUIRE(song.track(0).effects()[1].id == 1);

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(loaded->track(0).effects()[0].id == 3);
    CHECK(loaded->track(0).effects()[1].id == 1);
    CHECK(
        json.find(R"("effects":[{"id":3,"kind":"utility","gain":-3},{"id":1,"kind":"utility",)") !=
        std::string::npos);
    // An effect at its own place (the master's only one) writes no id.
    CHECK(json.find(R"("master":[{"kind":"utility","gain":2}])") != std::string::npos);
}

TEST_CASE("native effects: a file without identifiers numbers its effects by place",
          "[io][native][effects]") {
    const auto read = songFromJson(withEffects(
        R"("effects":[{"kind":"utility"},{"id":5,"kind":"compressor"},{"kind":"eq"}],)"));
    REQUIRE(read.has_value());
    const std::vector<Effect>& chain = read->track(0).effects();
    REQUIRE(chain.size() == 3);
    CHECK(chain[0].id == 1);
    CHECK(chain[1].id == 5);
    CHECK(chain[2].id == 3);

    // One identifier twice in a chain, or one out of range, is refused.
    const auto twice =
        songFromJson(withEffects(R"("effects":[{"id":2,"kind":"utility"},{"kind":"utility"}],)"));
    REQUIRE_FALSE(twice.has_value());
    CHECK(twice.error().message.find("tracks[0].effects") != std::string::npos);
    const auto zero = songFromJson(withEffects(R"("effects":[{"id":0,"kind":"utility"}],)"));
    REQUIRE_FALSE(zero.has_value());
    CHECK(zero.error().message.starts_with("tracks[0].effects[0].id"));
}

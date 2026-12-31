// SPDX-License-Identifier: AGPL-3.0-or-later
// Sampled drum kits on the percussion tracks (ADR-0507): the key a stroke plays,
// what a choke stops, and the levels of the track's own kit.
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

constexpr double kRate = 48000.0;
const core::Instrument kDrums{.name = "Drums", .kind = core::InstrumentKind::Percussion};

std::shared_ptr<const audio::SfzBank> kitOf(std::string_view text) {
    auto program =
        audio::parseSfz(text, [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes here"));
        });
    REQUIRE(program);
    auto bank = audio::SfzBank::load(*std::move(program), {}, "kit");
    REQUIRE(bank);
    return *std::move(bank);
}

// A snare by two groups of microphones, the room off, and a kick with none.
constexpr std::string_view kMicrophones =
    "<control> label_cc23=Close microphones set_cc23=127 label_cc25=Room set_cc25=0\n"
    "<region> sample=*sine key=38 amplitude_oncc23=40 loop_mode=one_shot\n"
    "<region> sample=*sine key=38 amplitude_oncc25=80 loop_mode=one_shot\n"
    "<region> sample=*sine key=36 amplitude=50\n";

struct Sides {
    int left = 0;
    int right = 0;
    friend bool operator==(const Sides&, const Sides&) = default;
};

// The peak of each side over the next hundredth of a second, in percent of a
// full one: what sounds in the middle is half in each.
Sides heard(audio::TrackSound& sound) {
    std::vector<float> left(480, 0.0f);
    std::vector<float> right(480, 0.0f);
    sound.renderStereo(left, right);
    const auto peak = [](const std::vector<float>& side) {
        const float most = std::ranges::max(side, {}, [](float x) { return std::abs(x); });
        return static_cast<int>(std::lround(200.0f * std::abs(most)));
    };
    return {.left = peak(left), .right = peak(right)};
}

int struck(audio::TrackSound& sound, int stroke) {
    sound.reset();
    sound.noteOn({stroke, 127});
    return heard(sound).left;
}

// Each key sounds at a level of its own, so the level tells which played.
constexpr std::string_view kGeneralMidi = "<region> sample=*sine key=40 amplitude=10\n"
                                          "<region> sample=*sine key=46 amplitude=20\n"
                                          "<region> sample=*sine key=51 amplitude=40\n"
                                          "<region> sample=*sine key=91 amplitude=80\n";
} // namespace

TEST_CASE("SFZ kit: a stroke plays the key the kit names after it, or its General MIDI key",
          "[audio][sfz][percussion]") {
    const auto plain = kitOf(kGeneralMidi)->sound(kDrums, kRate);
    CHECK(struck(*plain, 40) == 10);
    CHECK(struck(*plain, 91) == 10); // a rimshot: key 91 is whatever the kit put there
    CHECK(struck(*plain, 92) == 20); // a half-open hi-hat, as an open one
    CHECK(struck(*plain, 93) == 40); // a ride's edge, as the ride
    CHECK(struck(*plain, 36) == 0);  // no kick
    // A low cowbell's drum is past General MIDI's keys: the kit's 99 is another thing.
    CHECK(struck(*kitOf("<region> sample=*sine key=99\n")->sound(kDrums, kRate), 99) == 0);
    // A kit with the snare alone plays its rimshot there.
    CHECK(struck(*kitOf("<region> sample=*sine key=38 amplitude=30\n")->sound(kDrums, kRate), 91) ==
          30);

    const auto named =
        kitOf("<control> label_key91=Rimshot\n" + std::string(kGeneralMidi))->sound(kDrums, kRate);
    CHECK(struck(*named, 91) == 80);
    CHECK(struck(*named, 40) == 10);

    // Another track plays its keys as they are.
    const core::Instrument piano{.kind = core::InstrumentKind::Keyboard};
    CHECK(struck(*kitOf(kGeneralMidi)->sound(piano, kRate), 91) == 80);
}

TEST_CASE("SFZ kit: a stroke rings past its note, but for one that loops",
          "[audio][sfz][percussion]") {
    audio::SfzProgram program;
    program.regions.resize(2);
    for (std::size_t r = 0; r < 2; ++r) {
        program.regions[r].sample = "hit";
        program.regions[r].loKey = program.regions[r].hiKey = r == 0 ? 38 : 36;
        program.regions[r].keyCenter = program.regions[r].loKey;
    }
    program.regions[1].loopMode = audio::SfzLoopMode::Continuous;
    const auto bank = audio::SfzBank::fromSamples(
        std::move(program), {{"hit", {.frames = std::vector<float>(48000, 0.5f), .rate = kRate}}},
        "kit");
    REQUIRE(bank);
    const auto sound = (*bank)->sound(kDrums, kRate);
    for (const int stroke : {38, 36}) {
        sound->reset();
        sound->noteOn({stroke, 127});
        sound->noteOff(stroke);
        heard(*sound);
        CHECK(heard(*sound).left == (stroke == 38 ? 50 : 0));
    }
}

TEST_CASE("SFZ kit: a choke stops its cymbal when the kit has no stroke for it",
          "[audio][sfz][percussion]") {
    constexpr std::string_view cymbals = "<region> sample=*sine key=49 amplitude=10\n"
                                         "<region> sample=*sine key=51 amplitude=40\n"
                                         "<region> sample=*sine key=53 amplitude=20\n";
    const auto sound = kitOf(cymbals)->sound(kDrums, kRate);
    for (const int cymbal : {49, 51, 53}) {
        sound->noteOn({cymbal, 127});
    }
    CHECK(sound->activeVoices() == 3);
    sound->noteOn({94, 127});          // the ride and its bell: one cymbal
    CHECK(sound->activeVoices() == 3); // it falls, it is not cut
    for (int i = 0; i < 10; ++i) {
        heard(*sound);
    }
    CHECK(sound->activeVoices() == 1);
    CHECK(heard(*sound).left == 10);

    // A kit that recorded the hand plays it, and says itself what it stops.
    const auto recorded = kitOf("<control> label_key94=Ride choke\n" + std::string(cymbals) +
                                "<region> sample=*sine key=94 amplitude=80\n")
                              ->sound(kDrums, kRate);
    CHECK(struck(*recorded, 94) == 80);
    recorded->reset();
    recorded->noteOn({51, 127});
    recorded->noteOn({94, 127});
    for (int i = 0; i < 10; ++i) {
        heard(*recorded);
    }
    CHECK(recorded->activeVoices() == 2);
}

TEST_CASE("SFZ kit: the track's levels and pans go by the stroke", "[audio][sfz][percussion]") {
    core::DrumKit kit;
    kit.levels[static_cast<std::size_t>(core::DrumGroup::Ride)].pan = 100;
    kit.levels[static_cast<std::size_t>(core::DrumGroup::Hats)].volume = 50;
    kit.levels[static_cast<std::size_t>(core::DrumGroup::Snare)].mute = true;
    const core::Instrument mixed{.kind = core::InstrumentKind::Percussion,
                                 .kit = core::SharedOptional<core::DrumKit>(kit)};
    const auto sound = kitOf(kGeneralMidi)->sound(mixed, kRate);
    sound->noteOn({93, 127});
    CHECK(heard(*sound) == Sides{.left = 0, .right = 80});
    CHECK(struck(*sound, 92) == 10);
    CHECK(struck(*sound, 91) == 0);
}

TEST_CASE("SFZ kit: the microphones are as loud as the track has them",
          "[audio][sfz][percussion]") {
    const auto kit = kitOf(kMicrophones);
    const auto presented = kit->choose(kDrums).microphones;
    CHECK(std::vector(presented.begin(), presented.end()) ==
          std::vector<audio::KitMicrophone>{
              {.controller = 23, .level = 127, .full = 0.4, .name = "Close microphones"},
              {.controller = 25, .level = 0, .full = 0.8, .name = "Room"}});
    CHECK(kit->choose({.kind = core::InstrumentKind::Fretted}).microphones.empty());

    // As the kit has them, the room off: it takes no voice.
    const auto sound = kit->sound(kDrums, kRate);
    sound->noteOn({38, 127});
    CHECK(sound->activeVoices() == 1);
    CHECK(heard(*sound).left == 40);

    // Turned up in the song, from the first stroke.
    core::DrumKit set;
    set.microphones = {{.controller = 25, .level = 127}};
    const core::Instrument roomy{.kind = core::InstrumentKind::Percussion,
                                 .kit = core::SharedOptional<core::DrumKit>(set)};
    const auto both = kit->sound(roomy, kRate);
    both->noteOn({38, 127});
    CHECK(both->activeVoices() == 2);
    CHECK(heard(*both).left == 120);

    // What rings follows a fader within a hundredth of a second, in no step
    // larger than the tone's own, and so does what is struck next.
    const std::vector<core::DrumMicrophone> off{{.controller = 23, .level = 0},
                                                {.controller = 25, .level = 127}};
    both->setMicrophones(off);
    std::vector<float> left(480, 0.0f);
    std::vector<float> right(480, 0.0f);
    both->renderStereo(left, right);
    float jump = 0.0f;
    for (std::size_t i = 1; i < left.size(); ++i) {
        jump = std::max(jump, std::abs(left[i] - left[i - 1]));
    }
    CHECK(jump < 0.01f);
    CHECK(heard(*both).left == 80);
    both->reset();
    CHECK(struck(*both, 38) == 80);

    // Without them the kit has its own again; the drum without microphones
    // never moved.
    both->reset();
    both->setMicrophones({});
    CHECK(struck(*both, 38) == 40);
    // One raised from nothing is in the very next stroke.
    both->setMicrophones(set.microphones);
    CHECK(struck(*both, 38) == 120);
    both->reset();
    CHECK(struck(*both, 36) == 50);
}

TEST_CASE("SFZ kit: a stroke with two volumes of the kit follows both",
          "[audio][sfz][percussion]") {
    const auto sound =
        kitOf("<control> label_cc20=Snare set_cc20=127 label_cc25=Room set_cc25=127\n"
              "<region> sample=*sine key=38 amplitude_oncc20=100 "
              "amplitude_oncc25=80 loop_mode=one_shot\n")
            ->sound(kDrums, kRate);
    CHECK(struck(*sound, 38) == 80);
    for (const auto& [snare, room, peak] : {std::array{64, 127, 40}, std::array{64, 64, 20},
                                            std::array{127, 0, 0}, std::array{127, 127, 80}}) {
        sound->setMicrophones(std::vector<core::DrumMicrophone>{{.controller = 20, .level = snare},
                                                                {.controller = 25, .level = room}});
        heard(*sound); // the glide
        CHECK(std::abs(heard(*sound).left - peak) <= 1);
    }
}

TEST_CASE("SFZ kit: a split of the render does not move a fader's glide",
          "[audio][sfz][percussion]") {
    const auto played = [](std::size_t block) {
        const auto sound = kitOf(kMicrophones)->sound(kDrums, kRate);
        sound->noteOn({38, 127});
        std::vector<float> left(960, 0.0f);
        std::vector<float> right(960, 0.0f);
        sound->setMicrophones(std::vector<core::DrumMicrophone>{{.controller = 23, .level = 30}});
        for (std::size_t at = 0; at < left.size(); at += block) {
            const std::size_t frames = std::min(block, left.size() - at);
            sound->renderStereo(std::span(left).subspan(at, frames),
                                std::span(right).subspan(at, frames));
        }
        return left;
    };
    CHECK(played(960) == played(7));
}

TEST_CASE("SFZ kit: a player moves the microphones and keeps what rings",
          "[audio][sfz][percussion]") {
    core::Song song;
    song.addTrack(core::Track("Drums", kDrums, {core::Staff(core::Clef::Percussion)}));
    song.appendMeasures(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {
        core::Beat{.duration = core::Duration(core::NoteValue::Whole),
                   .notes = {core::Note{.pitch = core::Pitch::fromMidi(38)}}}};
    audio::Player player(kRate);
    player.setSoundBank(kitOf(kMicrophones));
    player.load(song, audio::Sequence(song));
    player.play();
    const auto peak = [&player] {
        std::vector<float> left(960, 0.0f);
        std::vector<float> right(960, 0.0f);
        player.render(left, right);
        // The last hundredth of a second: past the glide.
        return std::ranges::max(std::span(left).last(480), {}, [](float x) { return std::abs(x); });
    };
    const float before = std::abs(peak());
    REQUIRE(before > 0.0f);
    const auto half = [&] {
        return std::abs(peak()) / before;
    };

    // A fader that moves, one let go as an edit, and the same song loaded again.
    player.updateMicrophones(0, std::vector<core::DrumMicrophone>{{.controller = 23, .level = 64}});
    CHECK(std::abs(half() - 64.0f / 127.0f) < 0.01f);
    core::Document doc(song);
    doc.execute(core::mixMicrophone(doc.song(), 0, 23, 32));
    player.updateMix(doc.song());
    CHECK(std::abs(half() - 32.0f / 127.0f) < 0.01f);
    player.load(doc.song(), audio::Sequence(doc.song()));
    player.seek(0.0);
    player.play();
    CHECK(std::abs(half() - 32.0f / 127.0f) < 0.01f);
}

TEST_CASE("SFZ kit: a drum's takes come shuffled, none twice running", "[audio][sfz][percussion]") {
    const auto kit = kitOf("<group> key=40 seq_length=4\n"
                           "<region> sample=*sine seq_position=1 amplitude=10\n"
                           "<region> sample=*sine seq_position=2 amplitude=20\n"
                           "<region> sample=*sine seq_position=3 amplitude=30\n"
                           "<region> sample=*sine seq_position=4 amplitude=40\n"
                           "<group> key=36 seq_length=2\n"
                           "<region> sample=*sine seq_position=1 amplitude=10\n"
                           "<region> sample=*sine seq_position=2 amplitude=20\n");
    const auto played = [&kit](const core::Instrument& instrument, int key, bool varied) {
        const auto sound = kit->sound(instrument, kRate);
        std::vector<int> takes;
        for (int i = 0; i < 64; ++i) {
            sound->reset();
            audio::NoteStrike note{key, 127};
            note.varied = varied;
            sound->noteOn(note);
            CHECK(sound->activeVoices() == 1);
            takes.push_back(heard(*sound).left / 10);
        }
        return takes;
    };
    const std::vector<int> takes = played(kDrums, 40, true);
    CHECK(std::ranges::adjacent_find(takes) == takes.end());
    std::vector<std::vector<int>> rounds;
    for (std::size_t i = 0; i < takes.size(); i += 4) {
        std::vector<int> round(takes.begin() + static_cast<std::ptrdiff_t>(i),
                               takes.begin() + static_cast<std::ptrdiff_t>(i + 4));
        rounds.push_back(round);
        std::ranges::sort(round);
        CHECK(round == std::vector<int>{1, 2, 3, 4});
    }
    std::ranges::sort(rounds);
    CHECK(std::ranges::distance(rounds.begin(), std::ranges::unique(rounds).begin()) >= 8);
    CHECK(played(kDrums, 40, true) == takes); // the same strokes, the same takes

    // Two takes can only go by turns, and a steady track keeps to the first.
    const std::vector<int> two = played(kDrums, 36, true);
    CHECK(std::ranges::adjacent_find(two) == two.end());
    CHECK(played(kDrums, 40, false) == std::vector<int>(64, 1));
}

TEST_CASE("SFZ kit: the percussion's place plays the percussion alone",
          "[audio][sfz][percussion]") {
    const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 25};
    CHECK(audio::sfzTracksFromName("percussion") == audio::SfzTracks::Percussion);
    CHECK(audio::sfzTracksName(audio::SfzTracks::Percussion) == "percussion");
    const audio::SfzLayer layers[] = {{kitOf(kGeneralMidi), audio::SfzTracks::Percussion}};
    const auto stacked = audio::stackSoundBanks(nullptr, layers);
    CHECK(stacked->choose(kDrums).name == "kit");
    CHECK(stacked->choose(guitar).origin == audio::SoundOrigin::Builtin);
}

TEST_CASE("SFZ kit: a note on a key of the kit's own plays that key", "[audio][sfz][percussion]") {
    constexpr std::string_view hats =
        "<control> label_key26=Closed hi-hat: edge label_key99=Half-open hi-hat: tip 2 "
        "label_key101=Half-open hi-hat: tip 4 label_key88=Bucket\n"
        "<region> sample=*sine key=26 amplitude=30\n"
        "<region> sample=*sine key=42 amplitude=10\n"
        "<region> sample=*sine key=46 amplitude=20\n"
        "<region> sample=*sine key=88 amplitude=50\n"
        "<region> sample=*sine key=99 amplitude=40\n"
        "<region> sample=*sine key=101 amplitude=80\n";
    const auto bank = kitOf(hats);
    const auto kit = bank->choose(kDrums).kit;
    CHECK(std::vector(kit.begin(), kit.end()) ==
          std::vector<audio::KitKey>{{.key = 26, .stroke = 42, .name = "edge"},
                                     {.key = 42, .stroke = 42, .name = ""},
                                     {.key = 46, .stroke = 46, .name = ""},
                                     {.key = 88, .stroke = 0, .name = "Bucket"},
                                     {.key = 99, .stroke = 92, .name = "tip 2"},
                                     {.key = 101, .stroke = 92, .name = "tip 4"}});
    CHECK(bank->choose({.kind = core::InstrumentKind::Keyboard}).kit.empty());

    // As the piano roll writes them, and as a MIDI file has them: the key alone.
    const auto played = [&bank](const core::Note& note) {
        core::Song song;
        song.addTrack(core::Track("Drums", kDrums, {core::Staff(core::Clef::Percussion)}));
        song.appendMeasures(1);
        song.track(0).staff(0).measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Whole), .notes = {note}}};
        const audio::Sequence sequence(song);
        const auto sound = bank->sound(kDrums, kRate);
        for (const audio::NoteEvent& event : sequence.events()) {
            if (event.kind == audio::EventKind::NoteOn) {
                audio::NoteStrike strike = event.note;
                strike.velocity = 127;
                sound->noteOn(strike);
            }
        }
        return heard(*sound).left;
    };
    const auto onKey = [](int key, int stroke) {
        return core::Note{.pitch = core::Pitch::fromMidi(key),
                          .drumArticulation = static_cast<std::uint8_t>(stroke)};
    };
    CHECK(played(onKey(99, 92)) == 40);
    CHECK(played(onKey(99, 0)) == 40);
    CHECK(played(onKey(101, 92)) == 80);
    CHECK(played(onKey(26, 42)) == 30);
    CHECK(played(onKey(88, 0)) == 50);
    CHECK(played(onKey(100, 42)) == 10); // the kit has not that key: what is written
    // A half-open hi-hat of the score plays the first take there is of one, and a
    // low cowbell, stroke 99, is not the kit's key 99.
    CHECK(played(core::drumNote(92)) == 40);
    CHECK(played(core::drumNote(99)) == 0);

    // Of several takes, the one on the stroke's own number.
    CHECK(struck(*kitOf("<control> label_key89=Half-open hi-hat: tip 1 "
                        "label_key92=Half-open hi-hat: edge 4\n"
                        "<region> sample=*sine key=89 amplitude=10\n"
                        "<region> sample=*sine key=92 amplitude=20\n")
                      ->sound(kDrums, kRate),
                 92) == 20);
}

TEST_CASE("SFZ kit: a hi-hat is played as far open as its pedal is", "[audio][sfz][percussion]") {
    const auto bank =
        kitOf("<control> label_cc4=HiHatPedal set_cc4=96 label_key18=Closed hi-hat: bell "
              "label_key42=Closed hi-hat: tip label_key46=Open hi-hat: edge\n"
              "<region> sample=*sine key=42 locc4=88 hicc4=127 amplitude=10\n"
              "<region> sample=*sine key=42 locc4=66 hicc4=87 amplitude=20\n"
              "<region> sample=*sine key=42 locc4=0 hicc4=65 amplitude=30\n"
              "<region> sample=*sine key=46 locc4=88 hicc4=127 amplitude=40\n"
              "<region> sample=*sine key=46 locc4=44 hicc4=87 amplitude=50\n"
              "<region> sample=*sine key=46 locc4=0 hicc4=43 amplitude=60\n"
              "<region> sample=*sine key=18 transpose=24 locc4=0 hicc4=127 amplitude=80\n");
    const auto kit = bank->choose(kDrums).kit;
    CHECK(std::vector(kit.begin(), kit.end()) ==
          std::vector<audio::KitKey>{{.key = 18, .stroke = 42, .name = "bell", .pedal = true},
                                     {.key = 42, .stroke = 42, .name = "tip", .pedal = true},
                                     {.key = 46, .stroke = 46, .name = "edge", .pedal = true}});
    const auto played = [](const audio::SfzBank& on, const core::Note& note) {
        core::Song song;
        song.addTrack(core::Track("Drums", kDrums, {core::Staff(core::Clef::Percussion)}));
        song.appendMeasures(1);
        song.track(0).staff(0).measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Whole), .notes = {note}}};
        const auto sound = on.sound(kDrums, kRate);
        const auto events = audio::Sequence(song).events();
        for (const audio::NoteEvent& event : events) {
            if (event.kind == audio::EventKind::NoteOn) {
                audio::NoteStrike strike = event.note;
                strike.velocity = 127;
                sound->noteOn(strike);
            }
        }
        return heard(*sound).left;
    };
    const auto hat = [](int key, int pedal) {
        core::Note note{.pitch = core::Pitch::fromMidi(key), .drumArticulation = 42};
        core::setHatPedal(note, {static_cast<std::int8_t>(pedal)});
        return note;
    };
    CHECK(played(*bank, hat(42, 127)) == 10);
    CHECK(played(*bank, hat(42, 80)) == 20);
    CHECK(played(*bank, hat(42, 0)) == 30);
    CHECK(played(*bank, hat(46, 110)) == 40);
    CHECK(played(*bank, hat(46, 43)) == 60);
    CHECK(played(*bank, hat(18, 47)) == 80);
    // The score's three signs, with no value: closed on the tip, the others on the edge.
    CHECK(played(*bank, core::drumNote(42)) == 10);
    CHECK(played(*bank, core::drumNote(92)) == 50);
    CHECK(played(*bank, core::drumNote(46)) == 60);
    // A kit without the pedal plays the sign.
    const auto plain = kitOf("<region> sample=*sine key=42 amplitude=10\n"
                             "<region> sample=*sine key=46 amplitude=20\n");
    CHECK(played(*plain, hat(42, 20)) == 20);
    CHECK(played(*plain, hat(46, 120)) == 10);
}

TEST_CASE("SFZ kit: a hi-hat that rings follows its pedal", "[audio][sfz][percussion]") {
    // Steady sounds, so that a level says which one rings and how it was let in.
    const auto bank = kitOf("<control> label_cc4=HiHatPedal set_cc4=96\n"
                            "<global> key=46 loop_mode=one_shot group=1 off_by=1\n"
                            "<region> sample=*sine locc4=0 hicc4=43 amplitude=80\n"
                            "<region> sample=*sine locc4=44 hicc4=87 amplitude=40\n"
                            "<region> sample=*sine locc4=88 hicc4=127 amplitude=20\n");
    const auto sound = bank->sound(kDrums, kRate);
    const auto after = [&](int hundredths) {
        Sides last;
        for (int i = 0; i < hundredths; ++i) {
            last = heard(*sound);
        }
        return last.left;
    };
    const auto strike = [&](int pedal) {
        audio::NoteStrike hat(46, 127);
        hat.id = 7;
        hat.setHatPedal(pedal);
        sound->reset();
        sound->noteOn(hat);
    };
    strike(10);
    CHECK(after(10) == 80);
    sound->pedal({46, 7}, 40); // still in the same opening
    CHECK(sound->activeVoices() == 1);
    CHECK(after(1) == 80);
    sound->pedal({46, 7}, 60);
    CHECK(sound->activeVoices() == 2); // one leaves as the other comes
    CHECK(after(5) == 40);
    CHECK(sound->activeVoices() == 1);
    sound->pedal({46, 7}, 127);
    CHECK(after(5) == 20);
    // Opened again it rings on, but nothing strikes it: no louder than it was.
    sound->pedal({46, 7}, 0);
    CHECK(after(5) == 20);
    // Another hat's pedal moves nothing, nor does that of one let go bring it back.
    strike(10);
    sound->pedal({46, 8}, 127);
    CHECK(after(5) == 80);
    sound->noteOff({46, 7}); // a steady sound ends with its note
    sound->pedal({46, 7}, 127);
    CHECK(after(5) == 0);
    // A kit without that opening rings on.
    const auto plain = kitOf("<control> label_cc4=HiHatPedal\n"
                             "<region> sample=*sine key=46 locc4=0 hicc4=43 amplitude=80\n");
    const auto open = plain->sound(kDrums, kRate);
    audio::NoteStrike hat(46, 127);
    hat.setHatPedal(0);
    open->noteOn(hat);
    open->pedal(hat, 127);
    CHECK(open->activeVoices() == 1);
    CHECK(heard(*open).left == 80);
}

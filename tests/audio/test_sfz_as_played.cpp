// SPDX-License-Identifier: AGPL-3.0-or-later
// A kit that reads its samples as a song plays them (ADR-0512): it sounds as one
// read whole, and the audio thread never waits for a file nor goes without one.
#include <ghostnote/audio/bank_loader.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_level.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/song.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {
namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

constexpr double kRate = 48000.0;
constexpr int kKick = 36;
constexpr int kHat = 42;
constexpr std::size_t kTakes = 3;
constexpr std::size_t kStrokes = 3; // the kick, and a hi-hat open and closed

// A kick and a hi-hat with two openings, of three forces with three takes each:
// 27 stereo samples, no two alike.
class KitFolder {
public:
    explicit KitFolder(const char* name) : path(ghostnote::testing::temporaryPath(name)) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
        std::ofstream sfz(path / "kit.sfz", std::ios::binary);
        sfz << "<control> label_cc4=HiHatPedal set_cc4=96\n<global> loop_mode=one_shot\n";
        const auto stroke = [&](const char* named, int key, const char* where) {
            const std::vector<std::pair<int, int>> forces{{1, 50}, {51, 100}, {101, 127}};
            for (std::size_t force = 0; force < forces.size(); ++force) {
                for (std::size_t take = 0; take < kTakes; ++take) {
                    const auto file = std::format("{}-{}-{}.wav", named, force, take);
                    sample(file);
                    sfz << std::format("<region> sample={} key={} lovel={} hivel={} seq_length={} "
                                       "seq_position={}{}\n",
                                       file, key, forces[force].first, forces[force].second, kTakes,
                                       take + 1, where);
                }
            }
        };
        stroke("kick", kKick, "");
        stroke("open", kHat, " locc4=0 hicc4=87 group=1 off_by=1");
        stroke("closed", kHat, " locc4=88 hicc4=127 group=1 off_by=1");
    }
    ~KitFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    KitFolder(const KitFolder&) = delete;
    KitFolder& operator=(const KitFolder&) = delete;

    [[nodiscard]] std::shared_ptr<const audio::SfzBank> open(bool asPlayed) const {
        audio::BankLoader loader;
        auto bank = loader.openSfz(path / "kit.sfz", {}, asPlayed);
        REQUIRE(bank.has_value());
        return *std::move(bank);
    }

    std::filesystem::path path;

private:
    void sample(const std::string& file) {
        std::vector<float> frames(2 * std::size_t{4800});
        const double hertz = 200.0 + (37.0 * ++made_);
        for (std::size_t i = 0; i < frames.size(); ++i) {
            const double at = static_cast<double>(i / 2) / kRate;
            frames[i] = static_cast<float>((i % 2 == 0 ? 0.4 : 0.2) * std::exp(-20.0 * at) *
                                           std::sin(6.283185307179586 * hertz * at));
        }
        REQUIRE(audio::writeWavPcm16(path / file, frames, {.sampleRate = 48000, .channels = 2})
                    .has_value());
    }

    int made_ = 0;
};

// Eighths of the kick and the hi-hat for a measure, at one dynamic.
core::Song drums(core::Dynamic dynamic, int pedal = 96) {
    core::Song song;
    song.addTrack(core::Track("Drums", {.kind = core::InstrumentKind::Percussion},
                              {core::Staff(core::Clef::Percussion)}));
    song.appendMeasures(1);
    core::Note kick{.pitch = core::Pitch::fromMidi(kKick)};
    core::Note hat{.pitch = core::Pitch::fromMidi(kHat)};
    core::setHatPedal(hat, {static_cast<std::int8_t>(pedal)});
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats.assign(
        8, core::Beat{.duration = core::Duration(core::NoteValue::Eighth), .notes = {kick, hat}});
    for (core::Beat& beat : beats) {
        for (core::Note& note : beat.notes) {
            note.effects.dynamic = dynamic;
        }
    }
    return song;
}

std::vector<float> rendered(const core::Song& song, std::shared_ptr<const audio::SoundBank> bank) {
    audio::OfflineRenderer renderer(song, audio::Sequence(song),
                                    {.sampleRate = kRate, .bank = std::move(bank)});
    return renderer.renderRest();
}

// The next `seconds` of a player, in the blocks of a callback, sides in turn.
std::vector<float> played(audio::Player& player, double seconds) {
    constexpr std::size_t kBlock = 480;
    std::vector<float> out;
    std::vector<float> left(kBlock);
    std::vector<float> right(kBlock);
    for (int block = 0; block < static_cast<int>(seconds * 100.0); ++block) {
        player.render(left, right);
        for (std::size_t i = 0; i < kBlock; ++i) {
            out.insert(out.end(), {left[i], right[i]});
        }
    }
    return out;
}

// A guitar's string picked with a rub, dragged, slid into, slid off, brushed and
// slurred, each recorded at two forces.
class GuitarFolder {
public:
    explicit GuitarFolder(const char* name) : path(ghostnote::testing::temporaryPath(name)) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
        std::ofstream sfz(path / "guitar.sfz", std::ios::binary);
        sfz << "<control> label_cc20=StringNumber\n"
               "<global> sw_lokey=17 sw_hikey=31 sw_default=24 locc20=1 hicc20=2\n";
        int hertz = 200;
        for (const char* const way :
             {"24 sw_label=Sustain offset=2400", "18 sw_label=DragUp",
              "19 sw_label=SlideInUp offset=2400", "21 sw_label=SlideOutDown",
              "22 sw_label=StrumDown key=60 locc20=0", "28 sw_label=HammerOn",
              "29 sw_label=PullOff"}) {
            for (const char* const force : {"lovel=1 hivel=90", "lovel=91 hivel=127"}) {
                std::vector<float> frames(96000);
                hertz += 37;
                for (std::size_t i = 0; i < frames.size(); ++i) {
                    const double at = static_cast<double>(i) / kRate;
                    frames[i] = static_cast<float>(0.4 * std::exp(-at) *
                                                   std::sin(6.283185307179586 * hertz * at));
                }
                const auto file = std::format("{}.wav", hertz);
                REQUIRE(
                    audio::writeWavPcm16(path / file, frames, {.sampleRate = 48000, .channels = 1})
                        .has_value());
                sfz << std::format("<region> sample={} {} sw_last={}\n", file, force, way);
            }
        }
    }
    ~GuitarFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    GuitarFolder(const GuitarFolder&) = delete;
    GuitarFolder& operator=(const GuitarFolder&) = delete;

    [[nodiscard]] std::shared_ptr<const audio::SfzBank> open(bool asPlayed) const {
        audio::BankLoader loader;
        auto bank = loader.openSfz(path / "guitar.sfz", {}, asPlayed);
        REQUIRE(bank.has_value());
        return *std::move(bank);
    }

    std::filesystem::path path;
};

} // namespace

TEST_CASE("Samples as played: a guitar has those of what its hands do between notes",
          "[audio][player][sfz]") {
    const GuitarFolder folder("ghostnote-as-played-guitar");
    constexpr std::size_t kWays = 7;
    core::Song song;
    song.addTrack(
        core::Track("Guitar", {.kind = core::InstrumentKind::Fretted, .midiProgram = 27},
                    {core::Staff(core::Clef::Treble8vb, core::Tuning::preset("guitar"))}));
    song.appendMeasures(2);
    core::Staff& staff = song.track(0).staff(0);
    const auto note = [&](int fret) {
        core::Note made = staff.frettedNote(1, fret);
        made.effects.dynamic = core::Dynamic::FF;
        return made;
    };
    auto& first = staff.measure(0).voices[0].beats;
    const auto add = [](std::vector<core::Beat>& beats, core::Note made) -> core::Beat& {
        beats.push_back(
            {.duration = core::Duration(core::NoteValue::Quarter), .notes = {std::move(made)}});
        return beats.back();
    };
    add(first, note(5)).notes[0].effects.slideOut = core::SlideOut::Shift;
    add(first, note(9));
    add(first, note(7)).notes[0].effects.slideIn = core::SlideIn::FromBelow;
    add(first, note(9)).notes[0].effects.slideOut = core::SlideOut::Downwards;
    auto& second = staff.measure(1).voices[0].beats;
    core::Beat& chord = add(second, note(3));
    chord.notes.push_back(staff.frettedNote(2, 3));
    chord.notes[1].effects.dynamic = core::Dynamic::FF;
    chord.effects.strum = core::Strum::Down;
    add(second, note(5)).notes[0].effects.trill = {.semitones = 2,
                                                   .speed = core::NoteValue::Sixteenth};

    const auto whole = folder.open(false);
    const auto bank = folder.open(true);
    CHECK(bank->sampleCount() == kWays); // the softer of each
    std::vector<std::vector<float>> heard;
    for (const auto& from : {whole, bank}) {
        audio::Player player(kRate);
        player.setSoundBank(from);
        player.load(song, audio::Sequence(song));
        player.play();
        heard.push_back(played(player, 4.0));
    }
    CHECK(bank->sampleCount() == 2 * kWays);
    CHECK(bank->missedStrokes() == 0);
    CHECK(heard[0] == heard[1]);
}

TEST_CASE("Samples as played: a render reads what its song strikes and sounds the same",
          "[audio][sfz][percussion]") {
    const KitFolder folder("ghostnote-as-played-render");
    const auto whole = folder.open(false);
    REQUIRE(whole->sampleCount() == kStrokes * 3 * kTakes);
    const auto bank = folder.open(true);
    CHECK(bank->sampleCount() == kStrokes); // one for each stroke

    const core::Song song = drums(core::Dynamic::PP);
    CHECK(rendered(song, bank) == rendered(song, whole));
    CHECK(bank->sampleCount() == kStrokes + (2 * kTakes)); // every take of a soft kick and hat
    CHECK(bank->sampleBytes() * whole->sampleCount() == whole->sampleBytes() * bank->sampleCount());
    // Measured by a phrase of its own, a kit is as loud as the one read whole.
    CHECK(rendered(song, audio::levelledBank(folder.open(true))) ==
          rendered(song, audio::levelledBank(whole)));
}

TEST_CASE("Samples as played: a player has those of each edit before it plays it",
          "[audio][player][sfz][percussion]") {
    const KitFolder folder("ghostnote-as-played-player");
    const auto whole = folder.open(false);
    const auto bank = folder.open(true);
    audio::Player eager(kRate);
    audio::Player player(kRate);
    eager.setSoundBank(whole);
    player.setSoundBank(bank);
    const auto publish = [](audio::Player& to, const core::Song& song) {
        const audio::Sequence sequence(song);
        const auto prepare = to.preparer();
        std::optional<audio::PreparedSong> prepared;
        std::thread worker([&] { prepared.emplace(prepare(song, sequence)); });
        worker.join();
        REQUIRE(to.publish(std::move(*prepared)));
    };
    const core::Song soft = drums(core::Dynamic::PP);
    publish(eager, soft);
    publish(player, soft);
    eager.play();
    player.play();
    CHECK(played(player, 0.8) == played(eager, 0.8));
    const std::size_t before = bank->sampleCount();

    // Louder and more open from here on, on the sound that is playing.
    const core::Song loud = drums(core::Dynamic::FFF, 10);
    publish(eager, loud);
    publish(player, loud);
    CHECK(bank->sampleCount() == before + (2 * kTakes));
    CHECK(played(player, 1.5) == played(eager, 1.5));
    CHECK(bank->missedStrokes() == 0);
}

TEST_CASE("Samples as played: microphones at nothing have theirs for a fader that raises them",
          "[audio][player][sfz][percussion]") {
    const KitFolder folder("ghostnote-as-played-microphones");
    std::ofstream(folder.path / "kit.sfz", std::ios::binary)
        << "<control> label_cc23=Close microphones set_cc23=127 label_cc25=Room set_cc25=0\n"
           "<global> loop_mode=one_shot key=36\n"
           "<region> sample=kick-0-0.wav hivel=100 amplitude_oncc23=100\n"
           "<region> sample=kick-0-1.wav hivel=100 amplitude_oncc25=100\n"
           "<region> sample=kick-2-0.wav lovel=101 amplitude_oncc23=100\n"
           "<region> sample=kick-2-1.wav lovel=101 amplitude_oncc25=100\n";
    const core::Song song = drums(core::Dynamic::FFF);
    const auto raised = [&song](const std::shared_ptr<const audio::SfzBank>& bank, int room) {
        audio::Player player(kRate);
        player.setSoundBank(bank);
        player.load(song, audio::Sequence(song));
        player.play();
        std::vector<float> out = played(player, 0.3);
        player.updateMicrophones(
            0, std::vector<core::DrumMicrophone>{{.controller = 25, .level = room}});
        const std::vector<float> after = played(player, 1.0);
        out.insert(out.end(), after.begin(), after.end());
        return out;
    };
    const auto bank = folder.open(true);
    const auto whole = folder.open(false);
    CHECK(raised(bank, 127) == raised(whole, 127));
    CHECK(raised(bank, 127) != raised(whole, 0));
    CHECK(bank->missedStrokes() == 0);
}

TEST_CASE("Samples as played: a live sound plays another force for want of its own",
          "[audio][sfz][percussion]") {
    const KitFolder folder("ghostnote-as-played-live");
    const auto bank = folder.open(true);
    const auto sound = bank->sound({.kind = core::InstrumentKind::Percussion}, kRate);
    sound->goLive();
    const auto peak = [&](int velocity) {
        sound->reset();
        sound->noteOn({kKick, velocity});
        std::vector<float> left(480, 0.0f);
        std::vector<float> right(480, 0.0f);
        sound->renderStereo(left, right);
        return std::ranges::max(left, {}, [](float x) { return std::abs(x); });
    };
    const float recorded = peak(80);
    CHECK(bank->missedStrokes() < 2); // its other takes were not read either
    const std::size_t before = bank->missedStrokes();
    const float loud = peak(127);
    const float soft = peak(20);
    CHECK(bank->missedStrokes() == before + 2);
    CHECK(loud > recorded);
    CHECK(soft < recorded);
    CHECK(soft > 0.0f);
    CHECK(bank->sampleCount() == kStrokes); // it read nothing
}

TEST_CASE("Samples as played: a sample that cannot be read is told", "[audio][sfz][percussion]") {
    const KitFolder folder("ghostnote-as-played-broken");
    std::ofstream(folder.path / "kick-0-1.wav", std::ios::binary) << "no sound";
    const auto bank = folder.open(true);
    CHECK(bank->missingSamples().empty());
    CHECK(bank->unreadSamples() == 0); // nobody looked at it yet
    const auto audible = rendered(drums(core::Dynamic::PP), bank);
    CHECK(std::ranges::any_of(audible, [](float x) { return x != 0.0f; }));
    CHECK(bank->unreadSamples() == 1);
    CHECK(bank->choose({.kind = core::InstrumentKind::Percussion}).missingSamples == 1);

    // One with nothing to play is no instrument, as one read whole.
    for (const auto& file : std::filesystem::directory_iterator(folder.path)) {
        if (file.path().extension() == ".wav") {
            std::ofstream(file.path(), std::ios::binary) << "no sound";
        }
    }
    audio::BankLoader loader;
    CHECK_FALSE(loader.openSfz(folder.path / "kit.sfz", {}, true).has_value());
}

TEST_CASE("Samples as played: a hi-hat that moves has every opening it goes through",
          "[audio][player][sfz][percussion]") {
    const KitFolder folder("ghostnote-as-played-hat");
    const auto bank = folder.open(true);
    core::Song song = drums(core::Dynamic::PP, 10);
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats = {core::Beat{.duration = core::Duration(core::NoteValue::Whole),
                        .notes = {beats[0].notes[1]}}};
    core::setHatPedal(beats[0].notes[0], {.value = 10, .to = 127});
    audio::Player player(kRate);
    player.setSoundBank(bank);
    player.load(song, audio::Sequence(song));
    CHECK(bank->sampleCount() == kStrokes + (2 * kTakes)); // open and closed
    player.play();
    static_cast<void>(played(player, 2.0));
    CHECK(bank->missedStrokes() == 0);
}

// SPDX-License-Identifier: AGPL-3.0-or-later
// Micro-benchmarks for ghostnote_audio: the sequencer, the built-in synthesizer and
// offline rendering, the player (also through a SoundFont and mixing effects), the
// tuner's pitch detector, the SFZ sampler and the FLAC decoder. Run optimised
// builds only:
//   python scripts/ghostnote.py bench -- "[audio]"
// The SoundFont rows play the tests' small SoundFont, or the file the
// environment variable GHOSTNOTE_BENCH_SOUNDFONT names.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/flac_reader.hpp>
#include <ghostnote/audio/loudness.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/pitch_detector.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_stretch.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/sound_font.hpp>
#include <ghostnote/audio/synth.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "../audio/test_soundfont.hpp"
#include "../temporary_path.hpp"
#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <sndfile.h>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// windows.h first
#include <psapi.h>
#endif

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <mutex>
#include <numbers>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {

struct ProcessMemorySnapshot {
    std::size_t workingSet = 0;
    std::size_t peakWorkingSet = 0;
    std::size_t privateCommit = 0;
    std::size_t peakCommit = 0;
};

ProcessMemorySnapshot memorySnapshot() {
    ProcessMemorySnapshot out;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters)) != 0) {
        out.workingSet = counters.WorkingSetSize;
        out.peakWorkingSet = counters.PeakWorkingSetSize;
        out.privateCommit = counters.PrivateUsage;
        out.peakCommit = counters.PeakPagefileUsage;
    }
#endif
    return out;
}

double mib(std::size_t bytes) {
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

ghostnote::core::Song withPlayedOverrides(ghostnote::core::Song song, bool withStartOffset) {
    using namespace ghostnote::core;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        auto& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            auto& staff = track.staff(s);
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                for (auto& voice : staff.measure(m).voices) {
                    for (std::size_t b = 0; b < voice.beats.size(); ++b) {
                        const std::int16_t shift =
                            withStartOffset ? static_cast<std::int16_t>((b % 2 == 0) ? 45 : -45)
                                            : static_cast<std::int16_t>(0);
                        for (std::size_t n = 0; n < voice.beats[b].notes.size(); ++n) {
                            Note& note = voice.beats[b].notes[n];
                            note.effects.timing =
                                NoteTiming{.startOffset = shift, .playedLength = 240};
                            note.effects.velocity = NoteVelocity{
                                .mode = (n % 2 == 0) ? VelocityMode::Offset : VelocityMode::Value,
                                .value = static_cast<std::int8_t>((n % 2 == 0) ? 10 : 92)};
                        }
                    }
                }
            }
        }
    }
    return song;
}

} // namespace

TEST_CASE("sequencer benchmarks", "[benchmark][audio]") {
    ghostnote::core::Song song = ghostnote::bench::largeSong();
    BENCHMARK("sounding notes of the large song (what the sequencer starts from)") {
        return ghostnote::core::soundingNotes(song).size();
    };
    BENCHMARK("sequence the large song (500 measures, 160k notes)") {
        return ghostnote::audio::Sequence(song).eventCount();
    };
    // Every four measures repeated: 1000 measures and 320k notes played.
    for (std::size_t m = 0; m < song.measureCount(); m += 4) {
        song.measureHeader(m).repeatStart = true;
        song.measureHeader(m + 3).repeatTimes = 2;
    }
    BENCHMARK("sequence the large song with every four measures repeated") {
        return ghostnote::audio::Sequence(song).eventCount();
    };
}

// The same song swung (ADR-0104): where each note is played is asked for its
// voice, first with no tuplet anywhere and then with a triplet in every voice.
TEST_CASE("sequencer benchmarks of a swung song", "[benchmark][audio][feel]") {
    using namespace ghostnote::core;
    Song song = ghostnote::bench::largeSong();
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.measureHeader(m).tripletFeel = TripletFeel::Eighth;
    }
    BENCHMARK("sequence the large song with a triplet feel") {
        return ghostnote::audio::Sequence(song).eventCount();
    };
    const Duration third(NoteValue::Eighth, 0, Tuplet(3, 2));
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            auto& beats = song.track(t).staff(0).measure(m).voices[0].beats;
            beats[2].duration = third;
            beats[3].duration = third;
            Beat last = beats[3];
            beats.insert(beats.begin() + 4, std::move(last));
        }
    }
    BENCHMARK("sequence the large song with a triplet feel and a triplet in every measure") {
        return ghostnote::audio::Sequence(song).eventCount();
    };
}

// Not a timing: what a sequence of the large song holds, so that a change to a
// played note's size shows up next to the model's (python scripts/ghostnote.py
// bench -- "[memory]"; ADR-0211).
TEST_CASE("sequence memory footprint", "[benchmark][audio][memory]") {
    using ghostnote::audio::NoteEvent;
    using ghostnote::audio::PlayedMeasure;
    using ghostnote::audio::PlayedNote;
    std::printf("sizeof: PlayedNote %zu, NoteEvent %zu, PlayedMeasure %zu\n", sizeof(PlayedNote),
                sizeof(NoteEvent), sizeof(PlayedMeasure));
    const auto print = [](const char* name, const ghostnote::audio::Sequence& sequence) {
        // Notes and measures by capacity, events by count.
        const double notes =
            static_cast<double>(sequence.notes().capacity() * sizeof(PlayedNote)) / 1e6;
        const double events = static_cast<double>(sequence.eventCount() * sizeof(NoteEvent)) / 1e6;
        const double measures =
            static_cast<double>(sequence.measures().capacity() * sizeof(PlayedMeasure)) / 1e6;
        std::printf("%s: %zu played notes %.1f MB, %zu events %.1f MB, %zu played measures "
                    "%.2f MB: %.1f MB\n",
                    name, sequence.notes().size(), notes, sequence.eventCount(), events,
                    sequence.measures().size(), measures, notes + events + measures);
    };
    ghostnote::core::Song song = ghostnote::bench::largeSong();
    print("large song", ghostnote::audio::Sequence(song));
    for (std::size_t m = 0; m < song.measureCount(); m += 4) {
        song.measureHeader(m).repeatStart = true;
        song.measureHeader(m + 3).repeatTimes = 2;
    }
    print("every four measures repeated", ghostnote::audio::Sequence(song));
    SUCCEED();
}

// Release measurement of ADR-0211 / ADR-0303 / ADR-0306 ("Paid by the songs
// that use it"): compares sequencing time and memory on the 20-track x
// 500-measure song with unused overrides vs playedLength/velocity overrides vs
// startOffset + playedLength/velocity overrides (which triggers reordering).
TEST_CASE("ADR-0211 sequence timing and memory delta", "[.][adr0211]") {
    using ghostnote::audio::NoteEvent;
    using ghostnote::audio::PlayedMeasure;
    using ghostnote::audio::PlayedNote;
    using ghostnote::audio::Sequence;
    using ghostnote::core::Beat;
    using ghostnote::core::Measure;
    using ghostnote::core::Note;
    using ghostnote::core::NoteEffects;
    using ghostnote::core::NoteTiming;
    using ghostnote::core::NoteVelocity;
    using ghostnote::core::Song;

    std::printf("sizeof: PlayedNote %zu, NoteEvent %zu, PlayedMeasure %zu, "
                "core::Note %zu, core::NoteEffects %zu, core::Beat %zu, core::Measure %zu, "
                "NoteTiming %zu, NoteVelocity %zu\n",
                sizeof(PlayedNote), sizeof(NoteEvent), sizeof(PlayedMeasure), sizeof(Note),
                sizeof(NoteEffects), sizeof(Beat), sizeof(Measure), sizeof(NoteTiming),
                sizeof(NoteVelocity));

    const Song plain = ghostnote::bench::largeSong();
    const Song lenAndVel = withPlayedOverrides(plain, /*withStartOffset=*/false);
    const Song startLenAndVel = withPlayedOverrides(plain, /*withStartOffset=*/true);

    Song repeatedPlain = plain;
    for (std::size_t m = 0; m < repeatedPlain.measureCount(); m += 4) {
        repeatedPlain.measureHeader(m).repeatStart = true;
        repeatedPlain.measureHeader(m + 3).repeatTimes = 2;
    }
    const Song repeatedOverridden = withPlayedOverrides(repeatedPlain, /*withStartOffset=*/true);

    const auto songTrackBytes = [](const Song& s) {
        std::size_t total = 0;
        for (std::size_t t = 0; t < s.trackCount(); ++t) {
            total += ghostnote::core::approximateBytes(s.track(t));
        }
        return total;
    };
    const std::size_t bytesPlain = songTrackBytes(plain);
    const std::size_t bytesLenVel = songTrackBytes(lenAndVel);
    const std::size_t bytesStart = songTrackBytes(startLenAndVel);
    std::printf("core track bytes: plain %zu (%.3f MB), len+vel %zu (delta %+lld B), "
                "start+len+vel %zu (delta %+lld B)\n",
                bytesPlain, static_cast<double>(bytesPlain) / 1e6, bytesLenVel,
                static_cast<long long>(bytesLenVel) - static_cast<long long>(bytesPlain),
                bytesStart,
                static_cast<long long>(bytesStart) - static_cast<long long>(bytesPlain));

    const auto measureMemory = [](const char* label, const Song& s) {
        const ProcessMemorySnapshot before = memorySnapshot();
        const Sequence seq(s);
        const ProcessMemorySnapshot during = memorySnapshot();
        const double notesMb =
            static_cast<double>(seq.notes().capacity() * sizeof(PlayedNote)) / 1e6;
        const double eventsMb = static_cast<double>(seq.eventCount() * sizeof(NoteEvent)) / 1e6;
        const double measuresMb =
            static_cast<double>(seq.measures().capacity() * sizeof(PlayedMeasure)) / 1e6;
        const double wsDeltaMib = during.workingSet >= before.workingSet
                                      ? mib(during.workingSet - before.workingSet)
                                      : -mib(before.workingSet - during.workingSet);
        const double commitDeltaMib = during.privateCommit >= before.privateCommit
                                          ? mib(during.privateCommit - before.privateCommit)
                                          : -mib(before.privateCommit - during.privateCommit);
        std::printf("mem %-28s: %zu notes (cap %zu, %.2f MB) + %zu events (%.2f MB) "
                    "+ %zu measures (%.2f MB) = %.2f MB | WS %+.2f MiB, commit %+.2f MiB\n",
                    label, seq.notes().size(), seq.notes().capacity(), notesMb, seq.eventCount(),
                    eventsMb, seq.measures().size(), measuresMb, notesMb + eventsMb + measuresMb,
                    wsDeltaMib, commitDeltaMib);
    };

    measureMemory("plain (500m, 160k notes)", plain);
    measureMemory("len+vel (500m, 160k notes)", lenAndVel);
    measureMemory("start+len+vel (500m, 160k)", startLenAndVel);
    measureMemory("repeated plain (320k notes)", repeatedPlain);
    measureMemory("repeated start+len+vel", repeatedOverridden);

    const auto measureTime = [](const char* label, int rounds, auto&& fn) {
        std::size_t sink = fn(); // warm-up
        std::vector<double> ms;
        ms.reserve(static_cast<std::size_t>(rounds));
        for (int r = 0; r < rounds; ++r) {
            const auto t0 = std::chrono::steady_clock::now();
            sink += fn();
            const auto t1 = std::chrono::steady_clock::now();
            ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
        }
        std::sort(ms.begin(), ms.end());
        double sum = 0.0;
        for (double v : ms) {
            sum += v;
        }
        const double mean = sum / static_cast<double>(ms.size());
        const double median = ms[ms.size() / 2];
        double sq = 0.0;
        for (double v : ms) {
            const double d = v - mean;
            sq += d * d;
        }
        const double sd = std::sqrt(sq / static_cast<double>(ms.size()));
        std::printf(
            "time %-30s: median %.2f ms, mean %.2f ms, min %.2f ms, sd %.2f ms (sink=%zu)\n", label,
            median, mean, ms.front(), sd, sink % 97);
        return median;
    };

    constexpr int kRounds = 15;
    measureTime("soundingNotes (plain)", kRounds,
                [&] { return ghostnote::core::soundingNotes(plain).size(); });
    const double medPlain =
        measureTime("Sequence plain (160k)", kRounds, [&] { return Sequence(plain).eventCount(); });
    const double medLenVel = measureTime("Sequence len+vel (160k)", kRounds,
                                         [&] { return Sequence(lenAndVel).eventCount(); });
    const double medStart = measureTime("Sequence start+len+vel (160k)", kRounds,
                                        [&] { return Sequence(startLenAndVel).eventCount(); });
    const double medRepPlain = measureTime("Sequence repeated plain (320k)", kRounds,
                                           [&] { return Sequence(repeatedPlain).eventCount(); });
    const double medRepStart = measureTime("Sequence repeated start+len+vel", kRounds, [&] {
        return Sequence(repeatedOverridden).eventCount();
    });

    std::printf("delta (median): len+vel %+.2f ms (%+.1f%%), start+len+vel %+.2f ms (%+.1f%%), "
                "repeated start+len+vel %+.2f ms (%+.1f%%)\n",
                medLenVel - medPlain, 100.0 * (medLenVel - medPlain) / medPlain,
                medStart - medPlain, 100.0 * (medStart - medPlain) / medPlain,
                medRepStart - medRepPlain, 100.0 * (medRepStart - medRepPlain) / medRepPlain);

    BENCHMARK("sequence plain (500 measures, 160k notes)") {
        return Sequence(plain).eventCount();
    };
    BENCHMARK("sequence len+vel overrides (no start offset)") {
        return Sequence(lenAndVel).eventCount();
    };
    BENCHMARK("sequence start+len+vel overrides (with reorder)") {
        return Sequence(startLenAndVel).eventCount();
    };
    BENCHMARK("sequence repeated plain (320k notes)") {
        return Sequence(repeatedPlain).eventCount();
    };
    BENCHMARK("sequence repeated start+len+vel overrides") {
        return Sequence(repeatedOverridden).eventCount();
    };
}

TEST_CASE("synthesizer benchmarks", "[benchmark][audio]") {
    using ghostnote::audio::Synth;
    using ghostnote::audio::Timbre;
    constexpr double kRate = 48000.0;
    // One second at 48 kHz in 512-frame buffers, all 32 voices sounding.
    const auto second = [&](Timbre timbre, int lowestKey) {
        Synth synth(timbre, kRate);
        for (int v = 0; v < 32; ++v) {
            synth.noteOn(lowestKey + v, 100);
        }
        std::vector<float> buffer(512);
        for (int block = 0; block < 94; ++block) {
            synth.render(buffer);
        }
        return buffer[0];
    };
    BENCHMARK("1 s of 32 plucked strings (guitar)") {
        return second(Timbre::Guitar, 40);
    };
    BENCHMARK("1 s of 32 struck partials (piano)") {
        return second(Timbre::Piano, 40);
    };
    BENCHMARK("1 s of 32 sawtooth voices (bowed)") {
        return second(Timbre::Bowed, 40);
    };
    BENCHMARK("1 s of 32 drum hits") {
        return second(Timbre::Drums, 35);
    };
}

TEST_CASE("offline rendering benchmarks", "[benchmark][audio]") {
    const ghostnote::core::Song song = ghostnote::bench::largeSong();
    const ghostnote::audio::Sequence sequence(song);
    // The first 10 s: 20 guitar tracks, each striking two-note chords.
    const auto tenSeconds = [&](unsigned threads) {
        ghostnote::audio::OfflineRenderer renderer(song, sequence,
                                                   {.sampleRate = 48000.0, .threads = threads});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
    BENCHMARK("render 10 s of the large song (20 tracks) on every core") {
        return tenSeconds(0);
    };
    BENCHMARK("render 10 s of the large song on one thread") {
        return tenSeconds(1);
    };
}

namespace {

// One second of `player` in 512-frame blocks, as an audio device asks for it.
float playSecond(ghostnote::audio::Player& player, std::vector<float>& left,
                 std::vector<float>& right) {
    for (int b = 0; b < 94; ++b) {
        player.render(left, right);
    }
    return left[0];
}

// A player of `song` through `bank`, playing its first minute again and
// again: every track heard, or only the first, the others muted.
std::unique_ptr<ghostnote::audio::Player>
playingPlayer(const ghostnote::core::Song& song, const ghostnote::audio::Sequence& sequence,
              std::shared_ptr<const ghostnote::audio::SoundBank> bank, bool onlyFirst) {
    auto player = std::make_unique<ghostnote::audio::Player>(48000.0);
    player->setSoundBank(std::move(bank));
    player->load(song, sequence);
    if (onlyFirst) {
        std::vector<ghostnote::core::TrackMix> mixes(song.trackCount(),
                                                     ghostnote::core::TrackMix{.mute = true});
        mixes.front().mute = false;
        player->updateMix(mixes);
    }
    player->setLoop(0.0, 60.0);
    player->play();
    return player;
}

// One second at 48 kHz in 512-frame buffers of a sound with no voice sounding.
float idleSecond(ghostnote::audio::TrackSound& sound) {
    sound.reset();
    std::vector<float> left(512);
    std::vector<float> right(512);
    for (int block = 0; block < 94; ++block) {
        sound.renderStereo(left, right);
    }
    return left[0];
}

} // namespace

TEST_CASE("player benchmarks", "[benchmark][audio][player]") {
    const ghostnote::core::Song song = ghostnote::bench::largeSong();
    const ghostnote::audio::Sequence sequence(song);
    ghostnote::audio::Player player(48000.0);
    player.load(song, sequence);
    std::vector<float> left(512);
    std::vector<float> right(512);
    // Played for a second, then paused for ten: the notes ring out first.
    player.play();
    for (int b = 0; b < 94; ++b) {
        player.render(left, right);
    }
    player.pause();
    for (int b = 0; b < 940; ++b) {
        player.render(left, right);
    }
    // What the audio device asks of a paused player once nothing rings.
    BENCHMARK("1 s of a paused player of the large song, nothing ringing (512-frame blocks)") {
        for (int b = 0; b < 94; ++b) {
            player.render(left, right);
        }
        return left[0];
    };

    // Playing, every track heard, then all but one muted: the sound of a
    // track that mute or solo keeps quiet does not run (ADR-0222).
    const auto allHeard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, all 20 tracks heard (512-frame blocks)") {
        return playSecond(*allHeard, left, right);
    };
    const auto oneHeard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), true);
    BENCHMARK("1 s of the large song playing, 19 of its 20 tracks muted") {
        return playSecond(*oneHeard, left, right);
    };

    // A track's sound while no voice of it sounds: what a track resting for
    // a while costs as the song plays.
    const auto idle = ghostnote::audio::builtinBank()->sound(song.track(0).instrument(), 48000.0);
    BENCHMARK("1 s of a built-in synthesizer with no voice sounding") {
        return idleSecond(*idle);
    };

    // What adopting a new sequence costs once the sounds are made: the
    // events put on each track, in frames.
    ghostnote::audio::Player loading(48000.0);
    loading.load(song, sequence);
    BENCHMARK("load the large song's sequence into a player, its sounds kept") {
        loading.load(song, sequence);
        return loading.isPlaying();
    };
}

namespace {

// A utility at `gain` dB and `width` %: at 0 and 100 it changes nothing and
// is skipped.
ghostnote::core::Effect benchUtility(double gain, double width) {
    using P = ghostnote::core::UtilityParameter;
    ghostnote::core::Effect effect =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::Utility);
    effect.values[P::kGain] = gain;
    effect.values[P::kWidth] = width;
    return effect;
}

// The large song with a utility on every track at `gain` and `width`, and,
// unless at unity, each track sent to both buses, and a utility on each bus
// and on the master (ADR-0340).
ghostnote::core::Song withEffects(ghostnote::core::Song song, double gain, double width) {
    using ghostnote::core::Bus;
    using ghostnote::core::ChainPlace;
    const bool unity = gain == 0.0 && width == 100.0;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.setEffects(ChainPlace::ofTrack(t), {benchUtility(gain, width)});
        if (!unity) {
            song.track(t).setSends({.reverb = 0.4, .delay = 0.2});
        }
    }
    if (!unity) {
        song.setEffects(ChainPlace::ofBus(Bus::Reverb), {benchUtility(-6.0, 0.0)});
        song.setEffects(ChainPlace::ofBus(Bus::Delay), {benchUtility(-9.0, 150.0)});
        song.setEffects(ChainPlace::ofBus(Bus::Master), {benchUtility(-1.0, 110.0)});
    }
    return song;
}

} // namespace

TEST_CASE("mixing effects benchmarks", "[benchmark][audio][player][effects]") {
    // What the chains add to playing the large song: against "1 s of the
    // large song playing, all 20 tracks heard" above.
    const ghostnote::core::Song plain = ghostnote::bench::largeSong();
    const ghostnote::core::Song song = withEffects(plain, -3.0, 120.0);
    const ghostnote::audio::Sequence sequence(song);
    std::vector<float> left(512);
    std::vector<float> right(512);
    const auto heard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, a utility on each of its 20 tracks, each sent to "
              "both buses, a utility on each bus and the master") {
        return playSecond(*heard, left, right);
    };
    const ghostnote::core::Song unity = withEffects(plain, 0.0, 100.0);
    const auto skipped = playingPlayer(unity, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, a utility at unity on each track (skipped)") {
        return playSecond(*skipped, left, right);
    };

    // A full chain over a block that sounds throughout: what one effect
    // costs at the least, before the kinds that compute more.
    const std::vector<ghostnote::core::Effect> sixteen(ghostnote::core::kMaxEffects,
                                                       benchUtility(-1.0, 120.0));
    ghostnote::audio::EffectChain chain(sixteen, 48000.0);
    std::vector<float> chainLeft(512);
    std::vector<float> chainRight(512);
    BENCHMARK("1 s of a chain of 16 utilities over sounding stereo frames (512-frame blocks)") {
        for (int b = 0; b < 94; ++b) {
            for (std::size_t i = 0; i < chainLeft.size(); ++i) {
                chainLeft[i] = 0.25f;
                chainRight[i] = -0.25f;
            }
            chain.process(chainLeft, chainRight);
        }
        return chainLeft[0];
    };
    // A knob dragged (ADR-0413): a value handed to the chain before every
    // block, which picks it up and glides to it there.
    double dragged = -1.0;
    BENCHMARK("1 s of the same chain, a knob dragged: a value previewed before every block") {
        for (int b = 0; b < 94; ++b) {
            dragged = dragged < -11.0 ? -1.0 : dragged - 0.1;
            chain.setValue(0, 0, dragged);
            for (std::size_t i = 0; i < chainLeft.size(); ++i) {
                chainLeft[i] = 0.25f;
                chainRight[i] = -0.25f;
            }
            chain.process(chainLeft, chainRight);
        }
        return chainLeft[0];
    };
    // What the control thread pays to hand one over: the effect found by its
    // identifier in the playing song's last chain.
    ghostnote::core::Song named = song;
    {
        using ghostnote::core::ChainPlace;
        std::vector<ghostnote::core::Effect> last = named.effects(ChainPlace::ofTrack(19));
        last.front().id = 1;
        named.setEffects(ChainPlace::ofTrack(19), std::move(last));
    }
    const auto previewing = playingPlayer(named, sequence, ghostnote::audio::builtinBank(), false);
    const auto lastTrack = ghostnote::core::ChainPlace::ofTrack(19);
    CHECK(previewing->previewEffect(lastTrack, 1, 0, -2.0));
    BENCHMARK("Player::previewEffect() on the large song playing, the last track's effect") {
        dragged = dragged < -11.0 ? -1.0 : dragged - 0.1;
        return previewing->previewEffect(lastTrack, 1, 0, dragged);
    };
    BENCHMARK("1 s of the same chain over silence (asleep)") {
        for (int b = 0; b < 94; ++b) {
            std::ranges::fill(chainLeft, 0.0f);
            std::ranges::fill(chainRight, 0.0f);
            chain.process(chainLeft, chainRight);
        }
        return chainLeft[0];
    };

    // What the offline render pays for them.
    const auto tenSeconds = [&](const ghostnote::core::Song& rendered) {
        ghostnote::audio::OfflineRenderer renderer(rendered, sequence, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
    BENCHMARK("render 10 s of the large song with its effects, sends and buses on every core") {
        return tenSeconds(song);
    };
}

namespace {

// An equaliser with `bands` (ADR-0341).
ghostnote::core::Effect benchEq(const std::vector<ghostnote::core::EqBand>& bands) {
    ghostnote::core::Effect effect =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::Equalizer);
    for (std::size_t b = 0; b < bands.size(); ++b) {
        ghostnote::core::setEqBand(effect.values, b, bands[b]);
    }
    return effect;
}

// A track's usual equaliser: a cut of 24 dB/oct, two shelves and three
// bells.
ghostnote::core::Effect typicalEq(double shift) {
    using ghostnote::core::EqShape;
    return benchEq({
        {.shape = EqShape::LowCut,
         .frequency = 70.0 + shift,
         .slope = ghostnote::core::EqSlope::TwentyFour},
        {.shape = EqShape::LowShelf, .frequency = 150.0 + shift, .gain = 2.0},
        {.shape = EqShape::Bell, .frequency = 400.0 + shift, .gain = -3.0, .q = 1.5},
        {.shape = EqShape::Bell, .frequency = 1800.0 + shift, .gain = 2.5, .q = 1.0},
        {.shape = EqShape::Bell, .frequency = 3500.0 + shift, .gain = -2.0, .q = 4.0},
        {.shape = EqShape::HighShelf, .frequency = 9000.0 + shift, .gain = 1.5},
    });
}

// Every band of an equaliser in use: 24 bells a third of an octave apart.
ghostnote::core::Effect fullEq() {
    std::vector<ghostnote::core::EqBand> bands;
    for (std::size_t b = 0; b < ghostnote::core::EqParameter::kBands; ++b) {
        bands.push_back({.shape = ghostnote::core::EqShape::Bell,
                         .frequency = 40.0 * std::pow(2.0, static_cast<double>(b) / 3.0),
                         .gain = b % 2 == 0 ? 3.0 : -3.0,
                         .q = 2.0});
    }
    return benchEq(bands);
}

// 1 s of `chain` over sounding stereo frames in 512-frame blocks.
float chainSecond(ghostnote::audio::EffectChain& chain, std::vector<float>& left,
                  std::vector<float>& right) {
    for (int b = 0; b < 94; ++b) {
        for (std::size_t i = 0; i < left.size(); ++i) {
            left[i] = 0.25f;
            right[i] = -0.25f;
        }
        chain.process(left, right);
    }
    return left[0];
}

} // namespace

TEST_CASE("equaliser benchmarks", "[benchmark][audio][player][effects][eq]") {
    std::vector<float> left(512);
    std::vector<float> right(512);
    const std::vector<ghostnote::core::Effect> full{fullEq()};
    ghostnote::audio::EffectChain fullChain(full, 48000.0);
    BENCHMARK("1 s of an eq of 24 bells over sounding stereo frames (512-frame blocks)") {
        return chainSecond(fullChain, left, right);
    };
    std::vector<ghostnote::core::EqBand> cuts;
    for (std::size_t b = 0; b < ghostnote::core::EqParameter::kBands; ++b) {
        cuts.push_back({.shape = b % 2 == 0 ? ghostnote::core::EqShape::LowCut
                                            : ghostnote::core::EqShape::HighCut,
                        .frequency = b % 2 == 0 ? 20.0 : 20000.0,
                        .slope = ghostnote::core::EqSlope::FortyEight});
    }
    const std::vector<ghostnote::core::Effect> steep{benchEq(cuts)};
    ghostnote::audio::EffectChain steepChain(steep, 48000.0);
    BENCHMARK("1 s of an eq of 24 cuts of 48 dB/oct (96 sections) over sounding stereo frames") {
        return chainSecond(steepChain, left, right);
    };
    const std::vector<ghostnote::core::Effect> typical{typicalEq(0.0)};
    ghostnote::audio::EffectChain typicalChain(typical, 48000.0);
    BENCHMARK("1 s of an eq of 6 bands over sounding stereo frames") {
        return chainSecond(typicalChain, left, right);
    };
    // The same warmed by the saturation's core at 2x (ADR-0412).
    std::vector<ghostnote::core::Effect> warm{typicalEq(0.0)};
    warm[0].values[ghostnote::core::EqParameter::kWarmth] = 40.0;
    ghostnote::audio::EffectChain warmChain(warm, 48000.0);
    BENCHMARK("1 s of an eq of 6 bands warmed at 40 % over sounding stereo frames") {
        return chainSecond(warmChain, left, right);
    };
    // Its 24 bands moving every block, as a hand on the curve moves them.
    std::vector<ghostnote::core::Effect> moving{fullEq()};
    ghostnote::audio::EffectChain movingChain(moving, 48000.0);
    double shift = 0.0;
    BENCHMARK("1 s of an eq of 24 bells, every band retuned each 512-frame block") {
        for (int b = 0; b < 94; ++b) {
            shift = shift > 10.0 ? 0.0 : shift + 1.0;
            for (std::size_t band = 0; band < ghostnote::core::EqParameter::kBands; ++band) {
                moving[0].values[ghostnote::core::EqParameter::of(
                    band, ghostnote::core::EqParameter::kFrequency)] =
                    40.0 * std::pow(2.0, static_cast<double>(band) / 3.0) + shift;
            }
            static_cast<void>(movingChain.update(moving));
            for (std::size_t i = 0; i < left.size(); ++i) {
                left[i] = 0.25f;
                right[i] = -0.25f;
            }
            movingChain.process(left, right);
        }
        return left[0];
    };

    // The large song with the usual eq on each of its 20 tracks: against "1 s
    // of the large song playing, all 20 tracks heard" above.
    const ghostnote::core::Song plain = ghostnote::bench::largeSong();
    ghostnote::core::Song song = plain;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.setEffects(ghostnote::core::ChainPlace::ofTrack(t),
                        {typicalEq(static_cast<double>(t))});
    }
    const ghostnote::audio::Sequence sequence(song);
    const auto heard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, an eq of 6 bands on each of its 20 tracks") {
        return playSecond(*heard, left, right);
    };
    const auto tenSeconds = [&](const ghostnote::core::Song& rendered) {
        ghostnote::audio::OfflineRenderer renderer(rendered, sequence, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
    BENCHMARK("render 10 s of the large song, an eq of 6 bands on each track, on every core") {
        return tenSeconds(song);
    };
}

namespace {

ghostnote::core::Effect benchSaturation(double style, double factor, double mix = 100.0) {
    using P = ghostnote::core::SaturationParameter;
    ghostnote::core::Effect effect =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::Saturation);
    effect.values[P::kStyle] = style;
    effect.values[P::kDrive] = 18.0;
    effect.values[P::kMix] = mix;
    effect.values[P::kOversampling] = factor;
    return effect;
}

// One second at 48 kHz of a 220 Hz sine at -6 dBFS, worked out once.
const std::vector<float>& benchSine() {
    static const std::vector<float> sine = [] {
        constexpr double kStep = 2.0 * std::numbers::pi * 220.0 / 48000.0;
        std::vector<float> frames(94 * 512);
        for (std::size_t i = 0; i < frames.size(); ++i) {
            frames[i] = static_cast<float>(0.5 * std::sin(kStep * static_cast<double>(i)));
        }
        return frames;
    }();
    return sine;
}

// That second through `chain`, in 512-frame blocks: a block that sounds
// throughout, as a played note does.
float saturatedSecond(ghostnote::audio::EffectChain& chain, std::vector<float>& left,
                      std::vector<float>& right) {
    const std::vector<float>& sine = benchSine();
    for (std::size_t at = 0; at < sine.size(); at += left.size()) {
        std::copy_n(sine.begin() + static_cast<std::ptrdiff_t>(at), left.size(), left.begin());
        if (!right.empty()) {
            std::ranges::copy(left, right.begin());
        }
        chain.process(left, right);
    }
    return left[0];
}

} // namespace

TEST_CASE("drive pedal benchmarks", "[benchmark][audio][player][effects][drive-pedals]") {
    std::vector<float> left(512);
    std::vector<float> right(512);
    const auto second = [&](const char* name, ghostnote::core::EffectKind kind, bool exporting) {
        const std::vector<ghostnote::core::Effect> one{ghostnote::core::Effect::of(kind)};
        ghostnote::audio::EffectChain chain(one, 48000.0);
        if (exporting) {
            chain.forExport();
        }
        BENCHMARK(name) {
            return saturatedSecond(chain, left, right);
        };
    };
    using K = ghostnote::core::EffectKind;
    second("1 s of an overdrive at 2x over a sounding stereo sine (512-frame blocks)", K::Overdrive,
           false);
    second("1 s of a distortion at 2x over a sounding stereo sine", K::Distortion, false);
    second("1 s of a fuzz at 2x over a sounding stereo sine", K::Fuzz, false);
    second("1 s of an overdrive at 4x (as an export runs it)", K::Overdrive, true);
    second("1 s of a fuzz at 4x (as an export runs it)", K::Fuzz, true);
}

TEST_CASE("amp benchmarks", "[benchmark][audio][player][effects][amp]") {
    std::vector<float> left(512);
    std::vector<float> right(512);
    using V = ghostnote::core::AmpVoicing;
    const auto second = [&](const char* name, V voicing, bool exporting, bool stereo) {
        ghostnote::core::Effect effect =
            ghostnote::core::Effect::of(ghostnote::core::EffectKind::Amp);
        effect.values[ghostnote::core::AmpParameter::kVoicing] = static_cast<double>(voicing);
        effect.values[ghostnote::core::AmpParameter::kGain] = 70.0;
        const std::vector<ghostnote::core::Effect> one{effect};
        ghostnote::audio::EffectChain chain(one, 48000.0);
        if (exporting) {
            chain.forExport();
        }
        std::vector<float> none;
        BENCHMARK(name) {
            return stereo ? saturatedSecond(chain, left, right)
                          : saturatedSecond(chain, left, none);
        };
    };
    second("1 s of a mono clean amp at 4x (512-frame blocks)", V::Clean, false, false);
    second("1 s of a mono crunch amp at 4x", V::Crunch, false, false);
    second("1 s of a mono lead amp at 4x (three stages)", V::Lead, false, false);
    second("1 s of a stereo crunch amp at 4x", V::Crunch, false, true);
    second("1 s of a mono lead amp at 8x (as an export runs it)", V::Lead, true, false);
}

TEST_CASE("modulation benchmarks", "[benchmark][audio][player][effects][modulation]") {
    std::vector<float> left(512);
    std::vector<float> right(512);
    const auto second = [&](const char* name, ghostnote::core::EffectKind kind, bool stereo,
                            bool feedback) {
        ghostnote::core::Effect effect = ghostnote::core::Effect::of(kind);
        if (kind == ghostnote::core::EffectKind::Volume) {
            effect.values[ghostnote::core::VolumeParameter::kPosition] = 50.0;
        }
        if (feedback && kind == ghostnote::core::EffectKind::Flanger) {
            effect.values[ghostnote::core::FlangerParameter::kFeedback] = 80.0;
        }
        const std::vector<ghostnote::core::Effect> one{effect};
        ghostnote::audio::EffectChain chain(one, 48000.0);
        std::vector<float> none;
        BENCHMARK(name) {
            return stereo ? saturatedSecond(chain, left, right)
                          : saturatedSecond(chain, left, none);
        };
    };
    using K = ghostnote::core::EffectKind;
    second("1 s of a stereo chorus (512-frame blocks)", K::Chorus, true, false);
    second("1 s of a mono chorus", K::Chorus, false, false);
    second("1 s of a stereo flanger, feedback 80 %", K::Flanger, true, true);
    second("1 s of a stereo phaser, four stages", K::Phaser, true, false);
    second("1 s of a mono phaser, four stages", K::Phaser, false, false);
    second("1 s of a stereo tremolo", K::Tremolo, true, false);
    second("1 s of a stereo rotary speaker", K::Rotary, true, false);
    second("1 s of a mono rotary speaker", K::Rotary, false, false);
    second("1 s of a stereo wah", K::Wah, true, false);
    second("1 s of a mono wah", K::Wah, false, false);
    second("1 s of a stereo volume pedal at 50 %", K::Volume, true, false);
}

TEST_CASE("saturation benchmarks", "[benchmark][audio][player][effects][saturation]") {
    std::vector<float> left(512);
    std::vector<float> right(512);
    // The style decides the filters around the shaper: tube has the fewest,
    // tape the most (emphasis, two high-loss poles, the head bump).
    const auto second = [&](const char* name, double style, double factor, double mix = 100.0) {
        const std::vector<ghostnote::core::Effect> one{benchSaturation(style, factor, mix)};
        ghostnote::audio::EffectChain chain(one, 48000.0);
        BENCHMARK(name) {
            return saturatedSecond(chain, left, right);
        };
    };
    second("1 s of a tube saturation at 2x over a sounding stereo sine (512-frame blocks)", 0.0,
           0.0);
    second("1 s of a tape saturation at 2x over a sounding stereo sine", 1.0, 0.0);
    second("1 s of a clip saturation at 2x over a sounding stereo sine", 3.0, 0.0);
    second("1 s of a fuzz saturation at 2x over a sounding stereo sine", 4.0, 0.0);
    second("1 s of a fold saturation at 2x over a sounding stereo sine", 5.0, 0.0);
    second("1 s of a crush saturation at 2x over a sounding stereo sine", 6.0, 0.0);
    second("1 s of a tube saturation at 4x over a sounding stereo sine", 0.0, 1.0);
    second("1 s of a tape saturation at 4x over a sounding stereo sine", 1.0, 1.0);
    second("1 s of a tube saturation at 2x, mixed at 50 %", 0.0, 0.0, 50.0);
    // The cuts and the dynamics (ADR-0425), on the tube at 2x.
    const auto extra = [&](const char* name, double lowCut, double highCut, double dynamics) {
        using P = ghostnote::core::SaturationParameter;
        std::vector<ghostnote::core::Effect> one{benchSaturation(0.0, 0.0)};
        one[0].values[P::kLowCut] = lowCut;
        one[0].values[P::kHighCut] = highCut;
        one[0].values[P::kDynamics] = dynamics;
        ghostnote::audio::EffectChain chain(one, 48000.0);
        BENCHMARK(name) {
            return saturatedSecond(chain, left, right);
        };
    };
    using P = ghostnote::core::SaturationParameter;
    extra("1 s of a tube saturation at 2x, its low and high cuts on", 150.0, 6000.0, 0.0);
    extra("1 s of a tube saturation at 2x, its drive following the level", 0.0, P::kNoHighCut,
          60.0);
    extra("1 s of a tube saturation at 2x, its cuts on and its drive following", 150.0, 6000.0,
          60.0);
    // The bands (ADR-0425): a core a band, and the crossovers before them.
    const auto banded = [&](const char* name, double bands) {
        std::vector<ghostnote::core::Effect> one{benchSaturation(0.0, 0.0)};
        one[0].values[P::kBands] = bands;
        ghostnote::audio::EffectChain chain(one, 48000.0);
        BENCHMARK(name) {
            return saturatedSecond(chain, left, right);
        };
    };
    banded("1 s of a tube saturation at 2x in two bands", 1.0);
    banded("1 s of a tube saturation at 2x in three bands", 2.0);
    second("1 s of a tube saturation mixed at 0 % (the direct path)", 0.0, 0.0, 0.0);
    const std::vector<ghostnote::core::Effect> one{benchSaturation(0.0, 0.0)};
    ghostnote::audio::EffectChain asleep(one, 48000.0);
    BENCHMARK("1 s of a tube saturation at 2x over silence (asleep)") {
        for (int b = 0; b < 94; ++b) {
            std::ranges::fill(left, 0.0f);
            std::ranges::fill(right, 0.0f);
            asleep.process(left, right);
        }
        return left[0];
    };

    // The large song with a saturation on each of its 20 tracks, its styles
    // in turn: against "1 s of the large song playing, all 20 tracks heard".
    const ghostnote::core::Song plain = ghostnote::bench::largeSong();
    ghostnote::core::Song song = plain;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.setEffects(ghostnote::core::ChainPlace::ofTrack(t),
                        {benchSaturation(static_cast<double>(t % 4), 0.0)});
    }
    const ghostnote::audio::Sequence sequence(song);
    const auto heard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, a saturation at 2x on each of its 20 tracks") {
        return playSecond(*heard, left, right);
    };
    BENCHMARK("render 10 s of the large song, a saturation at 2x on each track, on every core") {
        ghostnote::audio::OfflineRenderer renderer(song, sequence, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
}

namespace {

// A reverb of `type` (ADR-0345) with `decay` seconds.
ghostnote::core::Effect benchReverb(double type, double decay = 1.8) {
    using P = ghostnote::core::ReverbParameter;
    ghostnote::core::Effect effect =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::Reverb);
    effect.values[P::kType] = type;
    effect.values[P::kDecay] = decay;
    return effect;
}

} // namespace

TEST_CASE("reverb benchmarks", "[benchmark][audio][player][effects][reverb]") {
    std::vector<float> left(512);
    std::vector<float> right(512);
    // Its sixteen lines in SIMD lanes for a room and a hall, Dattorro's tank
    // for the plate; each over a block that sounds throughout.
    const auto second = [&](const char* name, double type) {
        const std::vector<ghostnote::core::Effect> one{benchReverb(type)};
        ghostnote::audio::EffectChain chain(one, 48000.0);
        BENCHMARK(name) {
            return saturatedSecond(chain, left, right);
        };
    };
    second("1 s of a room reverb over a sounding stereo sine (512-frame blocks)", 0.0);
    second("1 s of a hall reverb over a sounding stereo sine", 1.0);
    second("1 s of a plate reverb over a sounding stereo sine", 2.0);
    const std::vector<ghostnote::core::Effect> one{benchReverb(1.0)};
    ghostnote::audio::EffectChain asleep(one, 48000.0);
    BENCHMARK("1 s of a hall reverb over silence once its tail has run (asleep)") {
        for (int b = 0; b < 94; ++b) {
            std::ranges::fill(left, 0.0f);
            std::ranges::fill(right, 0.0f);
            asleep.process(left, right);
        }
        return left[0];
    };

    // The large song with every track sent to the reverb bus, a hall on it:
    // against "1 s of the large song playing, all 20 tracks heard".
    ghostnote::core::Song song = ghostnote::bench::largeSong();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.track(t).setSends({.reverb = 0.3});
    }
    song.setEffects(ghostnote::core::ChainPlace::ofBus(ghostnote::core::Bus::Reverb),
                    {benchReverb(1.0, 2.5)});
    const ghostnote::audio::Sequence sequence(song);
    const auto heard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK(
        "1 s of the large song playing, every track sent to a hall reverb on the reverb bus") {
        return playSecond(*heard, left, right);
    };
    BENCHMARK("render 10 s of the large song, a hall reverb on the reverb bus, on every core") {
        ghostnote::audio::OfflineRenderer renderer(song, sequence, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
    BENCHMARK("make a hall reverb at 48 kHz (its buffers allocated)") {
        return ghostnote::audio::EffectChain(one, 48000.0).awake();
    };
}

namespace {

// A delay (ADR-0346) at its defaults (a dotted eighth, 35 % feedback, cuts
// at 200 Hz and 6 kHz), in `mode`.
ghostnote::core::Effect benchDelay(ghostnote::core::DelayMode mode) {
    ghostnote::core::Effect effect =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::Delay);
    effect.values[ghostnote::core::DelayParameter::kMode] = static_cast<double>(mode);
    return effect;
}

} // namespace

TEST_CASE("delay benchmarks", "[benchmark][audio][player][effects][delay]") {
    using ghostnote::core::DelayMode;
    using P = ghostnote::core::DelayParameter;
    std::vector<float> left(512);
    std::vector<float> right(512);
    const auto second = [&](const char* name, DelayMode mode) {
        const std::vector<ghostnote::core::Effect> one{benchDelay(mode)};
        ghostnote::audio::EffectChain chain(one, 48000.0);
        BENCHMARK(name) {
            return saturatedSecond(chain, left, right);
        };
    };
    second("1 s of a stereo delay over a sounding stereo sine (512-frame blocks)",
           DelayMode::Stereo);
    second("1 s of a ping-pong delay over a sounding stereo sine", DelayMode::PingPong);
    // Its character, wow and glide (ADR-0412, section 7).
    const auto shaped = [&](const char* name,
                            std::initializer_list<std::pair<std::size_t, double>> values) {
        ghostnote::core::Effect effect = benchDelay(DelayMode::Stereo);
        for (const auto& [p, value] : values) {
            effect.values[p] = value;
        }
        const std::vector<ghostnote::core::Effect> one{effect};
        ghostnote::audio::EffectChain chain(one, 48000.0);
        BENCHMARK(name) {
            return saturatedSecond(chain, left, right);
        };
    };
    const auto tape = static_cast<double>(ghostnote::core::DelayCharacter::Tape);
    shaped("1 s of a stereo delay, its repeats through tape", {{P::kCharacter, tape}});
    shaped("1 s of a stereo delay, its repeats wobbling (wow 50 %)", {{P::kWow, 50.0}});
    shaped("1 s of a stereo delay, its repeats through tape and wobbling",
           {{P::kCharacter, tape}, {P::kWow, 50.0}});
    shaped("1 s of a stereo delay, its echoes ducked (duck 12 dB)", {{P::kDuck, 12.0}});
    // Its time in ms gliding for ten minutes: a new time every grid block,
    // so that it always crossfades between two taps.
    {
        ghostnote::core::Effect gliding = benchDelay(DelayMode::Stereo);
        gliding.values[P::kTimeNote] = 0.0;
        gliding.values[P::kTime] = 100.0;
        gliding.changes.push_back({.parameter = P::kTime, .value = 100.0});
        const std::vector<ghostnote::audio::EffectLane> lanes{
            {.effect = 0,
             .parameter = P::kTime,
             .points = {{.time = 0.0, .value = 100.0, .gradual = true},
                        {.time = 600.0, .value = 1900.0}}}};
        const std::vector<ghostnote::core::Effect> one{gliding};
        ghostnote::audio::EffectChain chain(one, 48000.0, lanes);
        std::int64_t frame = 0;
        BENCHMARK("1 s of a stereo delay whose time always glides (always crossfading)") {
            const std::vector<float>& sine = benchSine();
            for (std::size_t at = 0; at < sine.size(); at += left.size()) {
                std::copy_n(sine.begin() + static_cast<std::ptrdiff_t>(at), left.size(),
                            left.begin());
                std::ranges::copy(left, right.begin());
                chain.process(left, right, frame, false);
                frame += static_cast<std::int64_t>(left.size());
            }
            return left[0];
        };
    }
    // The same slid to: the read head always sliding between the samples.
    {
        ghostnote::core::Effect gliding = benchDelay(DelayMode::Stereo);
        gliding.values[P::kTimeNote] = 0.0;
        gliding.values[P::kTime] = 100.0;
        gliding.values[P::kGlide] = 200.0;
        gliding.changes.push_back({.parameter = P::kTime, .value = 100.0});
        const std::vector<ghostnote::audio::EffectLane> lanes{
            {.effect = 0,
             .parameter = P::kTime,
             .points = {{.time = 0.0, .value = 100.0, .gradual = true},
                        {.time = 600.0, .value = 1900.0}}}};
        const std::vector<ghostnote::core::Effect> one{gliding};
        ghostnote::audio::EffectChain chain(one, 48000.0, lanes);
        std::int64_t frame = 0;
        BENCHMARK("1 s of a stereo delay whose time always glides, slid to (glide 200 ms)") {
            const std::vector<float>& sine = benchSine();
            for (std::size_t at = 0; at < sine.size(); at += left.size()) {
                std::copy_n(sine.begin() + static_cast<std::ptrdiff_t>(at), left.size(),
                            left.begin());
                std::ranges::copy(left, right.begin());
                chain.process(left, right, frame, false);
                frame += static_cast<std::int64_t>(left.size());
            }
            return left[0];
        };
    }
    const std::vector<ghostnote::core::Effect> one{benchDelay(DelayMode::Stereo)};
    ghostnote::audio::EffectChain asleep(one, 48000.0);
    BENCHMARK("1 s of a stereo delay over silence once its tail has run (asleep)") {
        for (int b = 0; b < 94; ++b) {
            std::ranges::fill(left, 0.0f);
            std::ranges::fill(right, 0.0f);
            asleep.process(left, right);
        }
        return left[0];
    };

    // The large song with every track sent to the delay bus, a ping-pong
    // delay on it: against "1 s of the large song playing, all 20 tracks
    // heard".
    ghostnote::core::Song song = ghostnote::bench::largeSong();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.track(t).setSends({.delay = 0.3});
    }
    song.setEffects(ghostnote::core::ChainPlace::ofBus(ghostnote::core::Bus::Delay),
                    {benchDelay(DelayMode::PingPong)});
    const ghostnote::audio::Sequence sequence(song);
    const auto heard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, every track sent to a delay on the delay bus") {
        return playSecond(*heard, left, right);
    };
    BENCHMARK("render 10 s of the large song, a delay on the delay bus, on every core") {
        ghostnote::audio::OfflineRenderer renderer(song, sequence, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
    BENCHMARK("make a stereo delay at 48 kHz (its lines allocated)") {
        return ghostnote::audio::EffectChain(one, 48000.0, {}, sequence.tempi()).awake();
    };
}

namespace {

// A transient shaper (ADR-0349) raising the attack and the sustain, with
// `values` set by their places.
ghostnote::core::Effect
benchShaper(std::initializer_list<std::pair<std::size_t, double>> values = {}) {
    using P = ghostnote::core::TransientShaperParameter;
    ghostnote::core::Effect effect =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::TransientShaper);
    effect.values[P::kAttack] = 9.0;
    effect.values[P::kSustain] = 9.0;
    for (const auto& [place, value] : values) {
        effect.values[place] = value;
    }
    return effect;
}

// One second at 48 kHz of plucks every 125 ms, at -6 dBFS, each a 196 Hz sine
// falling 40 dB a second: a signal whose levels always move, so that the
// shaper's gain is worked out all the time.
const std::vector<float>& benchPlucks() {
    static const std::vector<float> plucks = [] {
        constexpr double kStep = 2.0 * std::numbers::pi * 196.0 / 48000.0;
        std::vector<float> frames(94 * 512);
        for (std::size_t i = 0; i < frames.size(); ++i) {
            const double t = static_cast<double>(i % 6000) / 48000.0;
            frames[i] =
                static_cast<float>(0.5 * std::sin(kStep * static_cast<double>(i)) *
                                   (1.0 - std::exp(-t / 0.0005)) * std::pow(10.0, -2.0 * t));
        }
        return frames;
    }();
    return plucks;
}

float pluckedSecond(ghostnote::audio::EffectChain& chain, std::vector<float>& left,
                    std::vector<float>& right) {
    const std::vector<float>& plucks = benchPlucks();
    for (std::size_t at = 0; at < plucks.size(); at += left.size()) {
        std::copy_n(plucks.begin() + static_cast<std::ptrdiff_t>(at), left.size(), left.begin());
        std::ranges::copy(left, right.begin());
        chain.process(left, right);
    }
    return left[0];
}

} // namespace

TEST_CASE("transient shaper benchmarks", "[benchmark][audio][player][effects][transient-shaper]") {
    using P = ghostnote::core::TransientShaperParameter;
    std::vector<float> left(512);
    std::vector<float> right(512);
    const auto chainOf = [](const ghostnote::core::Effect& effect) {
        return ghostnote::audio::EffectChain(std::vector{effect}, 48000.0);
    };
    ghostnote::audio::EffectChain plucked = chainOf(benchShaper());
    BENCHMARK(
        "1 s of a transient shaper over stereo plucks, shaping throughout (512-frame blocks)") {
        return pluckedSecond(plucked, left, right);
    };
    ghostnote::audio::EffectChain apart = chainOf(benchShaper({{P::kLink, 40.0}, {P::kClip, 1.0}}));
    BENCHMARK("1 s of a transient shaper, its sides 40 % linked and clipping, over stereo plucks") {
        return pluckedSecond(apart, left, right);
    };
    // Its lows left alone below 150 Hz (ADR-0412).
    ghostnote::audio::EffectChain lows = chainOf(benchShaper({{P::kLows, 150.0}}));
    BENCHMARK("1 s of a transient shaper, its lows left alone below 150 Hz, over stereo plucks") {
        return pluckedSecond(lows, left, right);
    };
    ghostnote::audio::EffectChain steady = chainOf(benchShaper());
    BENCHMARK("1 s of a transient shaper over a steady stereo sine (nothing to shape)") {
        return saturatedSecond(steady, left, right);
    };
    const std::vector<ghostnote::core::Effect> one{benchShaper()};
    ghostnote::audio::EffectChain asleep(one, 48000.0);
    BENCHMARK("1 s of a transient shaper over silence once its tail has run (asleep)") {
        for (int b = 0; b < 94; ++b) {
            std::ranges::fill(left, 0.0f);
            std::ranges::fill(right, 0.0f);
            asleep.process(left, right);
        }
        return left[0];
    };

    // The large song with a transient shaper on each of its 20 tracks:
    // against "1 s of the large song playing, all 20 tracks heard".
    ghostnote::core::Song song = ghostnote::bench::largeSong();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.setEffects(ghostnote::core::ChainPlace::ofTrack(t), {benchShaper()});
    }
    const ghostnote::audio::Sequence sequence(song);
    const auto heard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, a transient shaper on each of its 20 tracks") {
        return playSecond(*heard, left, right);
    };
    BENCHMARK("render 10 s of the large song, a transient shaper on each track, on every core") {
        ghostnote::audio::OfflineRenderer renderer(song, sequence, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
    BENCHMARK("make a transient shaper at 48 kHz") {
        return ghostnote::audio::EffectChain(one, 48000.0).awake();
    };
}

namespace {

// A limiter (ADR-0348) 12 dB into its ceiling of -1 dB, its release on its
// own, finding the true peak or only the samples'.
ghostnote::core::Effect benchLimiter(bool truePeak) {
    using P = ghostnote::core::LimiterParameter;
    ghostnote::core::Effect effect =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::Limiter);
    effect.values[P::kGain] = 12.0;
    effect.values[P::kTruePeak] = truePeak ? 1.0 : 0.0;
    return effect;
}

} // namespace

TEST_CASE("limiter benchmarks", "[benchmark][audio][player][effects][limiter]") {
    std::vector<float> left(512);
    std::vector<float> right(512);
    // A sine at -6 dBFS lifted 12 dB: limited by 7 dB throughout.
    const auto second = [&](const char* name, bool truePeak) {
        const std::vector<ghostnote::core::Effect> one{benchLimiter(truePeak)};
        ghostnote::audio::EffectChain chain(one, 48000.0);
        BENCHMARK(name) {
            return saturatedSecond(chain, left, right);
        };
    };
    second("1 s of a limiter on the true peak, limiting a stereo sine (512-frame blocks)", true);
    second("1 s of a limiter on the samples' peak, limiting a stereo sine", false);
    const std::vector<ghostnote::core::Effect> one{benchLimiter(true)};
    ghostnote::audio::EffectChain asleep(one, 48000.0);
    BENCHMARK("1 s of a limiter over silence once its lookahead has run (asleep)") {
        for (int b = 0; b < 94; ++b) {
            std::ranges::fill(left, 0.0f);
            std::ranges::fill(right, 0.0f);
            asleep.process(left, right);
        }
        return left[0];
    };
    BENCHMARK("make a limiter at 48 kHz (its line allocated)") {
        return ghostnote::audio::EffectChain(one, 48000.0).awake();
    };

    // What every export measures on its writer: a second of stereo frames
    // through the loudness meter and the true-peak meter.
    std::vector<float> interleaved(2 * 48000);
    const std::vector<float>& sine = benchSine();
    for (std::size_t i = 0; i < 48000; ++i) {
        interleaved[2 * i] = sine[i];
        interleaved[(2 * i) + 1] = -sine[i];
    }
    ghostnote::audio::LoudnessMeter loudness(48000.0);
    BENCHMARK("1 s of stereo frames through the loudness meter") {
        loudness.add(interleaved);
        return loudness.integrated();
    };
    // A fresh meter each time: over a steady sine it interpolates until it
    // has found the peak, then only looks; over a sine rising throughout,
    // every frame (its worst case).
    BENCHMARK("1 s of a steady stereo sine through a new true-peak meter") {
        ghostnote::audio::TruePeakMeter truePeak;
        truePeak.add(interleaved);
        return truePeak.peak();
    };
    std::vector<float> rising(interleaved.size());
    for (std::size_t i = 0; i < 48000; ++i) {
        const float level = static_cast<float>(i + 1) / 48000.0f;
        rising[2 * i] = level * interleaved[2 * i];
        rising[(2 * i) + 1] = level * interleaved[(2 * i) + 1];
    }
    BENCHMARK("1 s of a rising stereo sine through a new true-peak meter (its worst case)") {
        ghostnote::audio::TruePeakMeter truePeak;
        truePeak.add(rising);
        return truePeak.peak();
    };

    // The large song through a limiter at the end of the master: against
    // "1 s of the large song playing, all 20 tracks heard".
    ghostnote::core::Song song = ghostnote::bench::largeSong();
    song.setEffects(ghostnote::core::ChainPlace::ofBus(ghostnote::core::Bus::Master),
                    {benchLimiter(true)});
    const ghostnote::audio::Sequence sequence(song);
    const auto heard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing through a limiter on the master") {
        return playSecond(*heard, left, right);
    };
    BENCHMARK("render 10 s of the large song through a limiter on the master, on every core") {
        ghostnote::audio::OfflineRenderer renderer(song, sequence, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
}

TEST_CASE("effect changes benchmarks", "[benchmark][audio][player][effects][changes]") {
    using ghostnote::core::EqParameter;
    std::vector<float> left(512);
    std::vector<float> right(512);
    // The 24 bells' gains always gliding (ADR-0342): each changes gradually
    // every half second for ten minutes, so that every grid block of 256
    // frames designs the 24 bands again and glides to them. Against "1 s of an
    // eq of 24 bells over sounding stereo frames" and "every band retuned
    // each 512-frame block".
    std::vector<ghostnote::core::Effect> full{fullEq()};
    std::vector<ghostnote::audio::EffectLane> lanes;
    for (std::size_t b = 0; b < EqParameter::kBands; ++b) {
        const std::size_t gain = EqParameter::of(b, EqParameter::kGain);
        full[0].changes.push_back({.parameter = gain, .value = 0.0, .gradual = true});
        ghostnote::audio::EffectLane lane{.effect = 0, .parameter = gain};
        for (int point = 0; point < 1200; ++point) {
            lane.points.push_back({.time = 0.5 * point,
                                   .value = (point + static_cast<int>(b)) % 2 == 0 ? 6.0 : -6.0,
                                   .gradual = true});
        }
        lanes.push_back(std::move(lane));
    }
    ghostnote::audio::EffectChain gliding(full, 48000.0, lanes);
    std::int64_t frame = 0;
    BENCHMARK("1 s of an eq of 24 bells, every band's gain changing during the song") {
        for (int b = 0; b < 94; ++b) {
            for (std::size_t i = 0; i < left.size(); ++i) {
                left[i] = 0.25f;
                right[i] = -0.25f;
            }
            gliding.process(left, right, frame, false);
            frame = frame > 590 * 48000 ? 0 : frame + 512;
        }
        return left[0];
    };

    // The large song with the usual eq on each of its 20 tracks, two of its
    // bells' gains changing gradually twice a measure all through: against
    // "1 s of the large song playing, an eq of 6 bands on each of its 20
    // tracks" in the equaliser benchmarks.
    ghostnote::core::Song song = ghostnote::bench::largeSong();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        ghostnote::core::Effect eq = typicalEq(static_cast<double>(t));
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            for (const std::size_t band : {std::size_t{2}, std::size_t{3}}) {
                for (const std::int64_t half : {0, 1}) {
                    eq.changes.push_back({.measure = m,
                                          .offset = ghostnote::core::Fraction(half, 2),
                                          .parameter = EqParameter::of(band, EqParameter::kGain),
                                          .value = half == 0 ? -4.0 : 4.0,
                                          .gradual = true});
                }
            }
        }
        std::ranges::sort(eq.changes, ghostnote::core::effectChangeBefore);
        song.setEffects(ghostnote::core::ChainPlace::ofTrack(t), {eq});
    }
    BENCHMARK("sequence the large song, an eq on each track changing twice a measure") {
        return ghostnote::audio::Sequence(song).eventCount();
    };
    const ghostnote::audio::Sequence sequence(song);
    const auto heard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, an eq on each track changing twice a measure") {
        return playSecond(*heard, left, right);
    };
    BENCHMARK("render 10 s of the large song, an eq on each track changing, on every core") {
        ghostnote::audio::OfflineRenderer renderer(song, sequence, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
}

namespace {

// A compressor (ADR-0343) at its defaults but for `values`.
ghostnote::core::Effect
benchCompressor(std::initializer_list<std::pair<std::size_t, double>> values) {
    ghostnote::core::Effect effect =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::Compressor);
    for (const auto& [p, value] : values) {
        effect.values[p] = value;
    }
    return effect;
}

// One block of `chain` over noise at about -10 dBFS, stereo or mono.
float noisyBlock(ghostnote::audio::EffectChain& chain, std::vector<float>& left,
                 std::vector<float>& right, std::uint32_t& state, bool stereo = true) {
    for (std::size_t i = 0; i < left.size(); ++i) {
        state = (state * 1664525U) + 1013904223U;
        left[i] = static_cast<float>(static_cast<double>(state >> 8) / 8388608.0 - 1.0) * 0.5f;
        right[i] = left[i] * -0.8f;
    }
    chain.process(left, stereo ? std::span<float>(right) : std::span<float>());
    return left[0];
}

// 1 s of `chain` over that noise in 512-frame blocks, so that it compresses
// all the time.
float noisySecond(ghostnote::audio::EffectChain& chain, std::vector<float>& left,
                  std::vector<float>& right, std::uint32_t& state, bool stereo = true) {
    for (int b = 0; b < 94; ++b) {
        static_cast<void>(noisyBlock(chain, left, right, state, stereo));
    }
    return left[0];
}

} // namespace

TEST_CASE("compressor benchmarks", "[benchmark][audio][player][effects][compressor]") {
    using CompP = ghostnote::core::CompressorParameter;
    std::vector<float> left(512);
    std::vector<float> right(512);
    std::uint32_t state = 1;
    const auto oneSecond = [&](const ghostnote::core::Effect& effect) {
        const std::vector<ghostnote::core::Effect> effects{effect};
        return ghostnote::audio::EffectChain(effects, 48000.0);
    };
    ghostnote::audio::EffectChain clean = oneSecond(benchCompressor({}));
    BENCHMARK("1 s of a compressor over stereo noise, compressing throughout (512-frame blocks)") {
        return noisySecond(clean, left, right, state);
    };
    ghostnote::audio::EffectChain glue =
        oneSecond(benchCompressor({{CompP::kCharacter, 1.0}, {CompP::kSidechainHp, 90.0}}));
    BENCHMARK("1 s of a glue compressor, its side chain high-passed, over stereo noise") {
        return noisySecond(glue, left, right, state);
    };
    ghostnote::audio::EffectChain apart =
        oneSecond(benchCompressor({{CompP::kLink, 50.0}, {CompP::kAutoRelease, 100.0}}));
    BENCHMARK("1 s of a compressor, its sides half linked, its release following, over noise") {
        return noisySecond(apart, left, right, state);
    };
    ghostnote::audio::EffectChain ahead =
        oneSecond(benchCompressor({{CompP::kLookahead, 5.0}, {CompP::kOversample, 1.0}}));
    BENCHMARK("1 s of a compressor looking ahead 5 ms, oversampled 2x, over stereo noise") {
        return noisySecond(ahead, left, right, state);
    };
    // ADR-0412: coloured by the saturation's core, and its side chain heard.
    ghostnote::audio::EffectChain coloured =
        oneSecond(benchCompressor({{CompP::kColour, 1.0}, {CompP::kColourDrive, 12.0}}));
    BENCHMARK("1 s of a compressor coloured tube after it, over stereo noise") {
        return noisySecond(coloured, left, right, state);
    };
    ghostnote::audio::EffectChain colourAlone = oneSecond(benchCompressor(
        {{CompP::kRatio, 1.0}, {CompP::kColour, 2.0}, {CompP::kColourDrive, 12.0}}));
    BENCHMARK("1 s of a compressor taking nothing off, coloured tape, over stereo noise") {
        return noisySecond(colourAlone, left, right, state);
    };
    ghostnote::audio::EffectChain listening =
        oneSecond(benchCompressor({{CompP::kListen, 1.0}, {CompP::kSidechainHp, 150.0}}));
    BENCHMARK("1 s of a compressor's side chain heard through its high-pass, over stereo noise") {
        return noisySecond(listening, left, right, state);
    };
    ghostnote::audio::EffectChain quiet = oneSecond(benchCompressor({}));
    BENCHMARK("1 s of a compressor over stereo frames below its threshold") {
        for (int b = 0; b < 94; ++b) {
            for (std::size_t i = 0; i < left.size(); ++i) {
                left[i] = 0.01f;
                right[i] = -0.01f;
            }
            quiet.process(left, right);
        }
        return left[0];
    };

    // The large song with a compressor on each of its 20 tracks, each sent
    // to both buses, and a compressor on each bus and the master: against
    // "1 s of the large song playing, a utility on each of its 20 tracks..."
    // above.
    const ghostnote::core::Song plain = ghostnote::bench::largeSong();
    ghostnote::core::Song song = withEffects(plain, -3.0, 120.0);
    const auto addTo = [&](ghostnote::core::ChainPlace place, const ghostnote::core::Effect& e) {
        std::vector<ghostnote::core::Effect> chain = song.effects(place);
        chain.push_back(e);
        song.setEffects(place, std::move(chain));
    };
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        addTo(ghostnote::core::ChainPlace::ofTrack(t),
              benchCompressor(
                  {{CompP::kThreshold, -30.0}, {CompP::kCharacter, static_cast<double>(t % 4)}}));
    }
    using ghostnote::core::Bus;
    addTo(ghostnote::core::ChainPlace::ofBus(Bus::Reverb),
          benchCompressor({{CompP::kCharacter, 3.0}}));
    addTo(ghostnote::core::ChainPlace::ofBus(Bus::Delay),
          benchCompressor({{CompP::kCharacter, 2.0}}));
    addTo(ghostnote::core::ChainPlace::ofBus(Bus::Master),
          benchCompressor({{CompP::kCharacter, 1.0}}));
    const ghostnote::audio::Sequence sequence(song);
    const auto heard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, a compressor on each of its 20 tracks, its buses and "
              "its master") {
        return playSecond(*heard, left, right);
    };
    const auto tenSeconds = [&](const ghostnote::core::Song& rendered) {
        ghostnote::audio::OfflineRenderer renderer(rendered, sequence, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
    BENCHMARK("render 10 s of the large song, a compressor on each track, bus and the master, on "
              "every core") {
        return tenSeconds(song);
    };
}

namespace {

// Multiband dynamics (ADR-0389) whose every band compresses: three bands, or
// two, with any of `values` changed.
ghostnote::core::Effect
benchMultiband(std::initializer_list<std::pair<std::size_t, double>> values) {
    using P = ghostnote::core::MultibandParameter;
    ghostnote::core::Effect effect =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::Multiband);
    effect.values[P::kDepth] = 100.0;
    for (std::size_t band = 0; band < P::kMostBands; ++band) {
        effect.values[P::threshold(band)] = -36.0;
    }
    for (const auto& [index, value] : values) {
        effect.values[index] = value;
    }
    return effect;
}

} // namespace

TEST_CASE("multiband benchmarks", "[benchmark][audio][player][effects][multiband]") {
    using P = ghostnote::core::MultibandParameter;
    std::vector<float> left(512);
    std::vector<float> right(512);
    std::uint32_t state = 1;
    const auto chainOf = [](const ghostnote::core::Effect& effect) {
        return ghostnote::audio::EffectChain(std::vector{effect}, 48000.0);
    };
    ghostnote::audio::EffectChain three = chainOf(benchMultiband({}));
    BENCHMARK("1 s of three-band dynamics over stereo noise, every band compressing (512-frame "
              "blocks)") {
        return noisySecond(three, left, right, state);
    };
    ghostnote::audio::EffectChain two = chainOf(benchMultiband({{P::kBands, 0.0}}));
    BENCHMARK("1 s of two-band dynamics over stereo noise") {
        return noisySecond(two, left, right, state);
    };
    ghostnote::audio::EffectChain mono = chainOf(benchMultiband({}));
    BENCHMARK("1 s of three-band dynamics over mono noise") {
        return noisySecond(mono, left, right, state, false);
    };
    // The crossovers glide all the time: their coefficients worked out
    // every frame.
    ghostnote::core::Effect moving = benchMultiband({});
    ghostnote::audio::EffectChain gliding = chainOf(moving);
    double low = 100.0;
    BENCHMARK("1 s of three-band dynamics over stereo noise, both crossovers always gliding") {
        for (int b = 0; b < 94; ++b) {
            low = low > 900.0 ? 100.0 : low + 3.0;
            moving.values[P::kLowCrossover] = low;
            moving.values[P::kHighCrossover] = 10.0 * low;
            static_cast<void>(gliding.update(std::vector{moving}));
            static_cast<void>(noisyBlock(gliding, left, right, state));
        }
        return left[0];
    };
    const std::vector<ghostnote::core::Effect> one{benchMultiband({})};
    ghostnote::audio::EffectChain asleep(one, 48000.0);
    BENCHMARK("1 s of three-band dynamics over silence once its tail has run (asleep)") {
        for (int b = 0; b < 94; ++b) {
            std::ranges::fill(left, 0.0f);
            std::ranges::fill(right, 0.0f);
            asleep.process(left, right);
        }
        return left[0];
    };
    BENCHMARK("make three-band dynamics at 48 kHz") {
        return ghostnote::audio::EffectChain(one, 48000.0).awake();
    };

    // The large song with three-band dynamics on each of its 20 tracks and
    // the master: against "1 s of the large song playing, all 20 tracks
    // heard".
    ghostnote::core::Song song = ghostnote::bench::largeSong();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.setEffects(ghostnote::core::ChainPlace::ofTrack(t), {benchMultiband({})});
    }
    song.setEffects(ghostnote::core::ChainPlace::ofBus(ghostnote::core::Bus::Master),
                    {benchMultiband({})});
    const ghostnote::audio::Sequence sequence(song);
    const auto heard = playingPlayer(song, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, three-band dynamics on each of its 20 tracks and the "
              "master") {
        return playSecond(*heard, left, right);
    };
    BENCHMARK("render 10 s of the large song, three-band dynamics on each track and the master, on "
              "every core") {
        ghostnote::audio::OfflineRenderer renderer(song, sequence, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 10; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return block[0];
    };
}

namespace {

// The SoundFont the SoundFont benchmarks play: the file GHOSTNOTE_BENCH_SOUNDFONT
// names (MuseScore General, as the packages hold it), or else the tests' small
// one, a looped sine, written to the temporary folder for this process and
// removed after.
class BenchSoundFont {
public:
    BenchSoundFont() : path_(named()) {
        if (path_.empty()) {
            path_ = ghostnote::testing::temporaryPath("ghostnote-bench-soundfont.sf2");
            ghostnote::audio::test::writeTestSoundFont(
                path_, ghostnote::audio::test::defaultTestPresets());
            written_ = true;
        }
    }
    ~BenchSoundFont() {
        if (written_) {
            std::error_code ignored;
            std::filesystem::remove(path_, ignored);
        }
    }
    BenchSoundFont(const BenchSoundFont&) = delete;
    BenchSoundFont& operator=(const BenchSoundFont&) = delete;
    BenchSoundFont(BenchSoundFont&&) = delete;
    BenchSoundFont& operator=(BenchSoundFont&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const { return path_; }

private:
    static std::filesystem::path named();

    std::filesystem::path path_;
    bool written_ = false;
};

std::filesystem::path BenchSoundFont::named() {
    std::string path;
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "GHOSTNOTE_BENCH_SOUNDFONT") == 0 && value != nullptr) {
        path = value;
        std::free(value);
    }
#else
    if (const char* value = std::getenv("GHOSTNOTE_BENCH_SOUNDFONT")) {
        path = value;
    }
#endif
    return path;
}

} // namespace

// The player through a SoundFont, one FluidSynth for each track (ADR-0146).
TEST_CASE("SoundFont player benchmarks", "[benchmark][audio][player][soundfont]") {
    const BenchSoundFont soundFont;
    const std::filesystem::path& path = soundFont.path();
    const auto font = ghostnote::audio::SoundFont::open(path);
    REQUIRE(font.has_value());
    WARN("SoundFont: " << path.string());
    const ghostnote::core::Song song = ghostnote::bench::largeSong();
    const ghostnote::audio::Sequence sequence(song);
    std::vector<float> left(512);
    std::vector<float> right(512);
    {
        const auto allHeard = playingPlayer(song, sequence, *font, false);
        BENCHMARK("1 s of the large song through a SoundFont, all 20 tracks heard") {
            return playSecond(*allHeard, left, right);
        };
    }
    const auto oneHeard = playingPlayer(song, sequence, *font, true);
    BENCHMARK("1 s of the large song through a SoundFont, 19 of its 20 tracks muted") {
        return playSecond(*oneHeard, left, right);
    };
    const auto idle = (*font)->sound(song.track(0).instrument(), 48000.0);
    BENCHMARK("1 s of a SoundFont synthesizer with no voice sounding") {
        return idleSecond(*idle);
    };
}

namespace {

// What a track's sound held as a song rendered: the voices sounding, released
// ones included, and the notes held, read every 64 frames and after every
// note struck.
struct VoiceCount {
    std::size_t peakVoices = 0;
    std::size_t peakHeld = 0;
    double voiceFrames = 0.0;
    double heldFrames = 0.0;
    double frames = 0.0;
};

// A track's sound that counts what the sound it plays through holds. It
// renders in pieces of 64 frames, as FluidSynth does, whose output does not
// depend on the calls.
class CountingSound final : public ghostnote::audio::WrappedSound {
public:
    CountingSound(std::unique_ptr<ghostnote::audio::TrackSound> sound, VoiceCount& count)
        : WrappedSound(std::move(sound)), count_(count) {}

    void noteOn(ghostnote::audio::NoteStrike note) noexcept override {
        WrappedSound::noteOn(note);
        held_.set(static_cast<std::size_t>(std::clamp<int>(note.key, 0, 127)));
        count_.peakVoices = std::max(count_.peakVoices, activeVoices());
        count_.peakHeld = std::max(count_.peakHeld, held_.count());
    }
    void noteOff(ghostnote::audio::NoteRef note) noexcept override {
        WrappedSound::noteOff(note);
        held_.reset(static_cast<std::size_t>(std::clamp(note.key, 0, 127)));
    }
    void releaseAll() noexcept override {
        WrappedSound::releaseAll();
        held_.reset();
    }
    void reset() noexcept override {
        WrappedSound::reset();
        held_.reset();
    }
    void render(std::span<float> out) noexcept override {
        counted(out.size(), [this, out](std::size_t at, std::size_t frames) {
            inner().render(out.subspan(at, frames));
        });
    }
    [[nodiscard]] bool stereo() const noexcept override { return inner().stereo(); }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        counted(left.size(), [this, left, right](std::size_t at, std::size_t frames) {
            inner().renderStereo(left.subspan(at, frames), right.subspan(at, frames));
        });
    }

private:
    template <typename Piece>
    void counted(std::size_t size, const Piece& piece) noexcept {
        constexpr std::size_t kPiece = 64;
        for (std::size_t done = 0; done < size; done += kPiece) {
            const std::size_t frames = std::min(kPiece, size - done);
            piece(done, frames);
            const std::size_t voices = activeVoices();
            count_.peakVoices = std::max(count_.peakVoices, voices);
            const auto weight = static_cast<double>(frames);
            count_.voiceFrames += static_cast<double>(voices) * weight;
            count_.heldFrames += static_cast<double>(held_.count()) * weight;
            count_.frames += weight;
        }
    }

    VoiceCount& count_;
    std::bitset<128> held_;
};

// A bank that hands out its bank's sounds counted, a count for each sound in
// the order they are made: a renderer makes them in track order.
class CountingBank final : public ghostnote::audio::SoundBank {
public:
    explicit CountingBank(std::shared_ptr<const ghostnote::audio::SoundBank> bank)
        : bank_(std::move(bank)) {}

    [[nodiscard]] std::unique_ptr<ghostnote::audio::TrackSound>
    make(const ghostnote::core::Instrument& instrument, double sampleRate,
         bool driven) const override {
        const std::scoped_lock hold(mutex_);
        counts_.push_back(std::make_unique<VoiceCount>());
        return std::make_unique<CountingSound>(bank_->make(instrument, sampleRate, driven),
                                               *counts_.back());
    }
    [[nodiscard]] ghostnote::audio::SoundChoice
    choose(const ghostnote::core::Instrument& instrument) const override {
        return {.name = bank_->choose(instrument).name, .sources = {this}};
    }
    [[nodiscard]] const std::vector<std::unique_ptr<VoiceCount>>& counts() const noexcept {
        return counts_;
    }

private:
    std::shared_ptr<const ghostnote::audio::SoundBank> bank_;
    mutable std::mutex mutex_;
    mutable std::vector<std::unique_ptr<VoiceCount>> counts_;
};

} // namespace

// Not a timing: the voices each track's sound holds as the large song renders
// through the SoundFont, against the notes it holds (AUDIO-4), its tracks
// played as electric guitars and as the grand piano that the large song of
// `scripts/usage.py` gets, its MusicXML naming no instrument. FluidSynth
// sounds a voice for each sample a preset layers on a note, and a note let go
// keeps its voices until their release ends. The first 30 s, since every
// measure of the song plays the same.
TEST_CASE("SoundFont voices held", "[benchmark][audio][soundfont][voices]") {
    const BenchSoundFont soundFont;
    const std::filesystem::path& path = soundFont.path();
    const auto font = ghostnote::audio::SoundFont::open(path);
    REQUIRE(font.has_value());
    WARN("SoundFont: " << path.string());
    ghostnote::core::Song song = ghostnote::bench::largeSong();
    const ghostnote::audio::Sequence sequence(song);
    for (const int program : {song.track(0).instrument().midiProgram, 0}) {
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            song.track(t).setMidiProgram(program);
        }
        const auto bank = std::make_shared<CountingBank>(*font);
        ghostnote::audio::OfflineRenderer renderer(
            song, sequence, {.sampleRate = 48000.0, .bank = bank, .range = std::pair{0.0, 30.0}});
        std::vector<float> block(2 * 4800);
        while (renderer.render(block) > 0) {
        }
        const auto& counts = bank->counts();
        REQUIRE(counts.size() == song.trackCount());
        double voices = 0.0;
        double held = 0.0;
        std::size_t peak = 0;
        std::size_t peakHeld = 0;
        for (const auto& count : counts) {
            voices += count->voiceFrames / count->frames;
            held += count->heldFrames / count->frames;
            peak = std::max(peak, count->peakVoices);
            peakHeld = std::max(peakHeld, count->peakHeld);
        }
        const auto tracks = static_cast<double>(counts.size());
        std::printf("%s, %zu tracks: voices on a track %.2f on average, %zu at most; notes held "
                    "%.2f on average, %zu at most; %.2f voices for each note held\n",
                    (*font)->choose(song.track(0).instrument()).name.c_str(), counts.size(),
                    voices / tracks, peak, held / tracks, peakHeld, voices / held);
    }
    SUCCEED();
}

TEST_CASE("pitch detector benchmarks", "[benchmark][audio][tuner]") {
    // A tuner listening at 48 kHz looks at one window every half window (33 ms).
    ghostnote::audio::PitchDetector detector(48000.0);
    const auto sine = [&](double frequency) {
        std::vector<float> window(detector.frameSize());
        for (std::size_t i = 0; i < window.size(); ++i) {
            window[i] = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * frequency *
                                                          static_cast<double>(i) / 48000.0));
        }
        return window;
    };
    const std::vector<float> lowE = sine(82.41);
    const std::vector<float> highE = sine(329.63);
    std::vector<float> noise(detector.frameSize());
    std::uint32_t state = 12345;
    for (float& sample : noise) {
        state = (state * 1664525U) + 1013904223U;
        sample = (static_cast<float>(state >> 8U) / 8388608.0f) - 1.0f;
    }
    BENCHMARK("detect a guitar's low E in one window (48 kHz, 3201 samples)") {
        return detector.detect(lowE)->frequency;
    };
    BENCHMARK("detect a guitar's high E in one window") {
        return detector.detect(highE)->frequency;
    };
    BENCHMARK("find no pitch in one window of noise (every lag computed)") {
        return detector.detect(noise).has_value();
    };
}

namespace {

// A plucked string, as make_test_sfz writes it: eight harmonics dying away.
std::vector<float> benchPluck(double frequency, double seconds, std::uint32_t rate) {
    std::vector<float> out(static_cast<std::size_t>(seconds * rate));
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double t = static_cast<double>(i) / rate;
        double value = 0.0;
        for (int h = 1; h <= 8; ++h) {
            value +=
                std::sin(2.0 * std::numbers::pi * h * frequency * t) * std::exp(-t * (1.0 + h)) / h;
        }
        out[i] = static_cast<float>(0.4 * value);
    }
    return out;
}

std::vector<std::byte> fileBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::vector<char> chars((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::byte> bytes(chars.size());
    std::ranges::transform(chars, bytes.begin(), [](char c) { return static_cast<std::byte>(c); });
    return bytes;
}

// `samples` in each of `channels`, each channel 37 frames later than the one
// before (alike but not equal, as a stereo recording), through libsndfile.
bool writeSndFile(const std::filesystem::path& path, int format, const std::vector<float>& samples,
                  int channels, int rate) {
    SF_INFO info{};
    info.samplerate = rate;
    info.channels = channels;
    info.format = format;
    SNDFILE* file = sf_open(path.string().c_str(), SFM_WRITE, &info);
    if (file == nullptr) {
        return false;
    }
    std::vector<float> frames(samples.size() * static_cast<std::size_t>(channels));
    const auto width = static_cast<std::size_t>(channels);
    for (std::size_t i = 0; i < frames.size(); ++i) {
        frames[i] = samples[(i / width + 37 * (i % width)) % samples.size()];
    }
    const auto count = static_cast<sf_count_t>(samples.size());
    const bool written = sf_writef_float(file, frames.data(), count) == count;
    return sf_close(file) == 0 && written;
}

} // namespace

TEST_CASE("sampler benchmarks", "[benchmark][audio][sfz]") {
    constexpr double kRate = 48000.0;
    const auto folder = ghostnote::testing::temporaryPath("ghostnote-bench-sfz");
    const ghostnote::testing::RemovedAfter removed(folder);
    std::filesystem::create_directories(folder);
    // 64 samples of 2 s at 48 kHz, 16-bit mono: one region per key from 30 on,
    // as a library with a sample for every fret.
    std::string text;
    for (int key = 30; key < 94; ++key) {
        const auto name = std::format("key{}.wav", key);
        REQUIRE(writeSndFile(folder / name, SF_FORMAT_WAV | SF_FORMAT_PCM_16,
                             benchPluck(440.0 * std::exp2((key - 69) / 12.0), 2.0, 48000), 1,
                             48000));
        text += std::format("<region> sample={} key={}\n", name, key);
    }
    std::filesystem::path sfzPath = folder / "bench.sfz";
    {
        std::ofstream out(sfzPath, std::ios::binary);
        out << text;
    }
    BENCHMARK("read an SFZ of 64 samples (12 MB of WAV) on every core") {
        return ghostnote::audio::SfzBank::open(sfzPath).has_value();
    };

    const auto bank = ghostnote::audio::SfzBank::open(sfzPath);
    REQUIRE(bank.has_value());
    const ghostnote::core::Instrument guitar{
        .name = "Guitar", .kind = ghostnote::core::InstrumentKind::Fretted, .midiProgram = 25};
    const auto clean = (*bank)->sound(guitar, kRate);
    // One second at 48 kHz in 512-frame buffers, `voices` voices sounding.
    const auto second = [&](ghostnote::audio::TrackSound& sound, int voices, bool bent) {
        sound.reset();
        for (int v = 0; v < voices; ++v) {
            sound.noteOn({40 + v, 100});
            if (bent) {
                sound.glide(40 + v, 200.0, 0.5);
            }
        }
        std::vector<float> buffer(512);
        for (int block = 0; block < 94; ++block) {
            std::ranges::fill(buffer, 0.0f);
            sound.render(buffer);
        }
        return buffer[0];
    };
    BENCHMARK("1 s of 32 sampled voices (SFZ)") {
        return second(*clean, 32, false);
    };
    // The same with two sides that differ, each voice reading both (ADR-0507).
    REQUIRE(writeSndFile(folder / "wide.wav", SF_FORMAT_WAV | SF_FORMAT_PCM_16,
                         benchPluck(440.0, 2.0, 48000), 2, 48000));
    {
        std::ofstream out(folder / "wide.sfz", std::ios::binary);
        out << "<region> sample=wide.wav pitch_keycenter=69\n";
    }
    const auto wideBank = ghostnote::audio::SfzBank::open(folder / "wide.sfz");
    REQUIRE(wideBank.has_value());
    const auto wide = (*wideBank)->sound(guitar, kRate);
    REQUIRE(wide->stereo());
    BENCHMARK("1 s of 32 sampled voices in stereo") {
        wide->reset();
        for (int v = 0; v < 32; ++v) {
            wide->noteOn({40 + v, 100});
        }
        std::vector<float> left(512);
        std::vector<float> right(512);
        for (int block = 0; block < 94; ++block) {
            std::ranges::fill(left, 0.0f);
            std::ranges::fill(right, 0.0f);
            wide->renderStereo(left, right);
        }
        return left[0] + right[0];
    };
    BENCHMARK("1 s of 32 sampled voices, each bending a whole step") {
        return second(*clean, 32, true);
    };
    // A strummed chord, clean and through the distortion a distortion
    // guitar's track plays through (ADR-0203).
    const ghostnote::core::Instrument distortion{
        .name = "Distortion", .kind = ghostnote::core::InstrumentKind::Fretted, .midiProgram = 30};
    const auto driven = (*bank)->sound(distortion, kRate);
    BENCHMARK("1 s of 6 sampled voices (a chord)") {
        return second(*clean, 6, false);
    };
    BENCHMARK("1 s of 6 sampled voices through a distortion") {
        return second(*driven, 6, false);
    };
    // No voice sounding: a track resting for a while.
    BENCHMARK("1 s of a sampler with no voice sounding") {
        return second(*clean, 0, false);
    };
    BENCHMARK("1 s of a sampler with no voice sounding, through a distortion") {
        return second(*driven, 0, false);
    };
    std::filesystem::remove_all(folder);
}

namespace {

std::filesystem::path writeMixedSfzLibrary(const std::filesystem::path& folder, double pitchScale,
                                           std::uintmax_t& totalFileBytes, bool includeMissing) {
    std::filesystem::create_directories(folder);
    totalFileBytes = 0;
    std::string text;
    constexpr int kRate = 44100;
    constexpr double kSeconds = 10.0;
    for (int idx = 0; idx < 64; ++idx) {
        const int key = 30 + idx;
        const bool isFlac = (idx % 2) == 1;
        const int channels = ((idx / 2) % 2) == 1 ? 2 : 1;
        const char* ext = isFlac ? "flac" : "wav";
        const int format = (isFlac ? SF_FORMAT_FLAC : SF_FORMAT_WAV) | SF_FORMAT_PCM_16;
        const auto name = std::format("key{}_{}_{}ch.{}", key, ext, channels, ext);
        const auto path = folder / name;
        const double hz = pitchScale * 440.0 * std::exp2((key - 69) / 12.0);
        REQUIRE(writeSndFile(path, format, benchPluck(hz, kSeconds, kRate), channels, kRate));
        totalFileBytes += std::filesystem::file_size(path);
        text += std::format("<region> sample={} key={}\n", name, key);
    }
    if (includeMissing) {
        text += "<region> sample=missing_sample.flac key=95\n";
    }
    const auto sfzPath = folder / "library.sfz";
    std::ofstream out(sfzPath, std::ios::binary);
    out << text;
    REQUIRE(out.good());
    return sfzPath;
}

ghostnote::core::Song makeMultiTrackSfzSong(std::size_t tracks) {
    ghostnote::core::Song song;
    for (std::size_t t = 0; t < tracks; ++t) {
        song.addTrack(ghostnote::core::Track(
            std::format("Guitar {}", t + 1),
            ghostnote::core::Instrument{.name = "Guitar",
                                        .kind = ghostnote::core::InstrumentKind::Fretted,
                                        .midiProgram = 24 + static_cast<int>(t % 4)},
            {ghostnote::core::Staff{}}));
    }
    song.appendMeasures(2);
    for (std::size_t t = 0; t < tracks; ++t) {
        for (std::size_t m = 0; m < 2; ++m) {
            auto& beats = song.track(t).staff(0).measure(m).voices.at(0).beats;
            for (std::size_t b = 0; b < 4; ++b) {
                ghostnote::core::Beat beat{
                    .duration = ghostnote::core::Duration(ghostnote::core::NoteValue::Quarter)};
                const int key = 40 + static_cast<int>(((t * 4) + (m * 4) + b) % 40);
                beat.notes.push_back({.pitch = ghostnote::core::Pitch::fromMidi(key)});
                beats.push_back(std::move(beat));
            }
        }
    }
    return song;
}

} // namespace

TEST_CASE("realistic SFZ library footprint and switching", "[benchmark][audio][sfz][memory]") {
    const auto root = ghostnote::testing::temporaryPath("ghostnote-bench-sfz-realistic");
    const ghostnote::testing::RemovedAfter removed(root);
    std::uintmax_t filesBytesA = 0;
    std::uintmax_t filesBytesB = 0;
    const auto sfzA = writeMixedSfzLibrary(root / "lib_a", 1.0, filesBytesA, false);
    const auto sfzB = writeMixedSfzLibrary(root / "lib_b", 1.25, filesBytesB, false);
    const auto sfzMissing = root / "lib_a" / "library_missing.sfz";
    {
        std::ifstream in(sfzA, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        text += "<region> sample=missing_sample.flac key=95\n";
        std::ofstream out(sfzMissing, std::ios::binary);
        out << text;
    }

    const ProcessMemorySnapshot base = memorySnapshot();
    const auto t0 = std::chrono::steady_clock::now();
    auto openedA = ghostnote::audio::SfzBank::open(sfzA);
    const double loadMsA =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    REQUIRE(openedA.has_value());
    std::shared_ptr<const ghostnote::audio::SfzBank> bankA = *std::move(openedA);
    const ProcessMemorySnapshot afterA = memorySnapshot();

    const ghostnote::core::Song song1 = makeMultiTrackSfzSong(1);
    const ghostnote::core::Song song4 = makeMultiTrackSfzSong(4);
    const ghostnote::audio::Sequence seq1(song1);
    const ghostnote::audio::Sequence seq4(song4);

    ghostnote::audio::Player player(48000.0);
    player.setSoundBank(bankA);
    player.load(song1, seq1);
    const ProcessMemorySnapshot after1Track = memorySnapshot();

    player.load(song4, seq4);
    const ProcessMemorySnapshot after4Tracks = memorySnapshot();

    auto renderWith = [&](const std::shared_ptr<const ghostnote::audio::SoundBank>& bank) {
        ghostnote::audio::OfflineRenderer renderer(
            song4, seq4, {.sampleRate = 48000.0, .tail = 0.2, .bank = bank});
        return renderer.renderRest();
    };
    const std::vector<float> renderBefore = renderWith(bankA);

    const auto t1 = std::chrono::steady_clock::now();
    auto openedB = ghostnote::audio::SfzBank::open(sfzB);
    const double loadMsB =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    REQUIRE(openedB.has_value());
    std::shared_ptr<const ghostnote::audio::SfzBank> bankB = *std::move(openedB);
    std::weak_ptr<const ghostnote::audio::SfzBank> weakA = bankA;
    player.setSoundBank(bankB);
    player.load(song4, seq4);
    std::vector<float> left(512);
    std::vector<float> right(512);
    player.play();
    player.render(left, right);
    player.tidy();
    bankA.reset();
    REQUIRE(weakA.expired());
    const ProcessMemorySnapshot afterSwitchB = memorySnapshot();
    const std::vector<float> renderB = renderWith(bankB);
    REQUIRE(renderB != renderBefore);

    const auto t2 = std::chrono::steady_clock::now();
    auto bankAReloaded = ghostnote::audio::SfzBank::open(sfzA);
    const double loadMsA2 =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t2).count();
    REQUIRE(bankAReloaded.has_value());
    player.setSoundBank(*bankAReloaded);
    player.load(song4, seq4);
    player.render(left, right);
    player.tidy();
    bankB.reset();
    const ProcessMemorySnapshot afterSwitchBackA = memorySnapshot();
    const std::vector<float> renderAfter = renderWith(*bankAReloaded);
    REQUIRE(renderAfter == renderBefore);

    const auto t3 = std::chrono::steady_clock::now();
    const auto bankMissing = ghostnote::audio::SfzBank::open(sfzMissing);
    const double loadMsMissing =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t3).count();
    REQUIRE(bankMissing.has_value());
    REQUIRE((*bankMissing)->missingSamples() == std::vector<std::string>{"missing_sample.flac"});

    std::printf(
        "SFZ realistic (64 samples: 16 mono WAV, 16 stereo WAV, 16 mono FLAC, 16 stereo FLAC; "
        "%.1f MiB files, %.1f MiB of samples as held):\n"
        "  base: ws %.1f MiB, commit %.1f MiB\n"
        "  open A: %.1f ms | ws %.1f MiB (peak %.1f MiB), commit %.1f MiB (peak %.1f MiB)\n"
        "  1 track: ws %.1f MiB, commit %.1f MiB | 4 tracks: ws %.1f MiB, commit %.1f MiB\n"
        "  switch B (A released): %.1f ms | ws %.1f MiB, commit %.1f MiB\n"
        "  switch back A (B released): %.1f ms | ws %.1f MiB (peak %.1f MiB), commit %.1f MiB "
        "(peak %.1f MiB)\n"
        "  open with 1 missing sample: %.1f ms (%zu samples, %zu missing)\n",
        mib(static_cast<std::size_t>(filesBytesA)), mib((*bankAReloaded)->sampleBytes()),
        mib(base.workingSet), mib(base.privateCommit), loadMsA, mib(afterA.workingSet),
        mib(afterA.peakWorkingSet), mib(afterA.privateCommit), mib(afterA.peakCommit),
        mib(after1Track.workingSet), mib(after1Track.privateCommit), mib(after4Tracks.workingSet),
        mib(after4Tracks.privateCommit), loadMsB, mib(afterSwitchB.workingSet),
        mib(afterSwitchB.privateCommit), loadMsA2, mib(afterSwitchBackA.workingSet),
        mib(afterSwitchBackA.peakWorkingSet), mib(afterSwitchBackA.privateCommit),
        mib(afterSwitchBackA.peakCommit), loadMsMissing, (*bankMissing)->sampleCount(),
        (*bankMissing)->missingSamples().size());
    SUCCEED();
}

TEST_CASE("FLAC benchmarks", "[benchmark][audio][flac]") {
    const auto folder = ghostnote::testing::temporaryPath("ghostnote-bench-flac");
    const ghostnote::testing::RemovedAfter removed(folder);
    std::filesystem::create_directories(folder);
    // A minute of a plucked chord, stereo at 44.1 kHz in 16 bits, as libFLAC
    // encodes it at its default level, and the same as WAV.
    std::vector<float> minute;
    for (int i = 0; i < 30; ++i) {
        const auto pluck = benchPluck(110.0 * (1 + i % 4), 2.0, 44100);
        minute.insert(minute.end(), pluck.begin(), pluck.end());
    }
    REQUIRE(
        writeSndFile(folder / "minute.flac", SF_FORMAT_FLAC | SF_FORMAT_PCM_16, minute, 2, 44100));
    REQUIRE(
        writeSndFile(folder / "minute.wav", SF_FORMAT_WAV | SF_FORMAT_PCM_16, minute, 2, 44100));
    const auto flac = fileBytes(folder / "minute.flac");
    const auto wav = fileBytes(folder / "minute.wav");
    std::filesystem::remove_all(folder);
    REQUIRE(ghostnote::audio::decodeFlac(flac).has_value());
    BENCHMARK("decode 1 min of 16-bit stereo FLAC") {
        return ghostnote::audio::decodeFlac(flac)->samples.size();
    };
    BENCHMARK("decode the same minute as WAV") {
        return ghostnote::audio::decodeWav(wav)->samples.size();
    };
}

TEST_CASE("recording stretcher benchmarks", "[benchmark][audio][stretch]") {
    using ghostnote::audio::RecordingStretchDriver;
    using ghostnote::audio::RecordingStretcher;
    constexpr double kRate = 48000.0;
    constexpr std::size_t kBlockFrames = 512;
    constexpr std::size_t kLoopFrames = 48000;
    constexpr std::size_t kMaxIn = ghostnote::audio::kDefaultMaxStretchInputFrames;

    // 240 Hz sine over 1 s (exact 240 cycles at 48 kHz) plus tail padding so
    // any block subspan [inPos, inPos + inN) is contiguous and phase-continuous.
    std::vector<float> sineLeft(kLoopFrames + kMaxIn);
    std::vector<float> sineRight(kLoopFrames + kMaxIn);
    const double step = 2.0 * std::numbers::pi * 240.0 / kRate;
    for (std::size_t i = 0; i < sineLeft.size(); ++i) {
        const double phase = step * static_cast<double>(i);
        sineLeft[i] = static_cast<float>(0.5 * std::sin(phase));
        sineRight[i] = static_cast<float>(0.5 * std::cos(phase));
    }

    RecordingStretcher stretcher({.sampleRate = kRate, .channels = 2});
    RecordingStretchDriver driver;
    std::vector<float> outLeft(kBlockFrames);
    std::vector<float> outRight(kBlockFrames);

    const auto runSecond = [&](double ratio, double semitones) {
        stretcher.setSemitones(semitones);
        std::size_t inPos = 0;
        for (int b = 0; b < 94; ++b) {
            const std::size_t inN = driver.nextInputFrames(kBlockFrames, ratio, kMaxIn);
            if (inPos >= kLoopFrames) {
                inPos -= kLoopFrames;
            }
            stretcher.process(std::span<const float>(sineLeft).subspan(inPos, inN),
                              std::span<const float>(sineRight).subspan(inPos, inN), inN, outLeft,
                              outRight, kBlockFrames);
            inPos += inN;
        }
        return outLeft[0];
    };

    // Warm up past initial STFT history.
    static_cast<void>(runSecond(1.0, 0.0));

    BENCHMARK("1 s of stereo recording stretcher at 0.75x (48 kHz, 512-frame blocks)") {
        return runSecond(0.75, 0.0);
    };
    BENCHMARK("1 s of stereo recording stretcher at 1.0x (48 kHz, 512-frame blocks)") {
        return runSecond(1.0, 0.0);
    };
    BENCHMARK("1 s of stereo recording stretcher at 1.5x (48 kHz, 512-frame blocks)") {
        return runSecond(1.5, 0.0);
    };
    BENCHMARK("1 s of stereo recording stretcher at 1.0x, +2 semitones") {
        return runSecond(1.0, 2.0);
    };
    BENCHMARK("make a stereo recording stretcher at 48 kHz (buffers allocated)") {
        return RecordingStretcher({.sampleRate = kRate, .channels = 2}).outputLatencyFrames();
    };
}

TEST_CASE("recording stretcher memory footprint", "[benchmark][audio][stretch][memory]") {
    using ghostnote::audio::RecordingStretcher;
    const RecordingStretcher s48({.sampleRate = 48000.0, .channels = 2});
    const RecordingStretcher s441({.sampleRate = 44100.0, .channels = 2});
    std::printf("RecordingStretcher stereo 48 kHz: %zu B (%.1f KiB), input latency %zu, output "
                "latency %zu\n",
                s48.memoryBytes(), static_cast<double>(s48.memoryBytes()) / 1024.0,
                s48.inputLatencyFrames(), s48.outputLatencyFrames());
    std::printf("RecordingStretcher stereo 44.1 kHz: %zu B (%.1f KiB), input latency %zu, output "
                "latency %zu\n",
                s441.memoryBytes(), static_cast<double>(s441.memoryBytes()) / 1024.0,
                s441.inputLatencyFrames(), s441.outputLatencyFrames());
    SUCCEED();
}

namespace {

// Synthetic in-memory stereo RecordingReader looping a fixed plucked buffer to
// measure RecordingStream ring reads without disk I/O jitter.
class LoopingRecordingReader final : public ghostnote::audio::RecordingReader {
public:
    LoopingRecordingReader(ghostnote::audio::RecordingInfo info, std::vector<float> loopStereo)
        : info_(info), loopStereo_(std::move(loopStereo)),
          loopFrames_(info.channels == 0 ? 0 : loopStereo_.size() / info.channels) {}

    [[nodiscard]] ghostnote::audio::RecordingInfo info() const noexcept override { return info_; }

    [[nodiscard]] std::expected<void, std::string> seek(std::uint64_t frame) override {
        if (frame > info_.frames) {
            return std::unexpected(std::string("seek past end of recording"));
        }
        pos_ = frame;
        return {};
    }

    [[nodiscard]] std::expected<std::size_t, std::string>
    readFrames(std::span<float> dstInterleaved, std::size_t maxFrames) override {
        if (pos_ >= info_.frames || loopFrames_ == 0) {
            return std::size_t{0};
        }
        const std::uint64_t remaining = info_.frames - pos_;
        const std::size_t available =
            static_cast<std::size_t>(std::min<std::uint64_t>(maxFrames, remaining));
        const std::size_t channels = info_.channels;
        const std::size_t maxDst = dstInterleaved.size() / channels;
        const std::size_t count = std::min(available, maxDst);

        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t srcFrame =
                static_cast<std::size_t>((pos_ + static_cast<std::uint64_t>(i)) % loopFrames_);
            for (std::size_t c = 0; c < channels; ++c) {
                dstInterleaved[(i * channels) + c] = loopStereo_[(srcFrame * channels) + c];
            }
        }
        pos_ += static_cast<std::uint64_t>(count);
        return count;
    }

private:
    ghostnote::audio::RecordingInfo info_{};
    std::vector<float> loopStereo_;
    std::size_t loopFrames_ = 0;
    std::uint64_t pos_ = 0;
};

// libsndfile-backed RecordingReader for measuring peak computation and attack
// detection over a real WAV file on disk.
class SndFileRecordingReader final : public ghostnote::audio::RecordingReader {
public:
    explicit SndFileRecordingReader(const std::filesystem::path& path) {
        SF_INFO sfInfo{};
        file_ = sf_open(path.string().c_str(), SFM_READ, &sfInfo);
        if (file_ != nullptr) {
            info_.sampleRate = static_cast<std::uint32_t>(sfInfo.samplerate);
            info_.channels = static_cast<std::uint16_t>(sfInfo.channels);
            info_.frames = static_cast<std::uint64_t>(sfInfo.frames);
        }
    }

    ~SndFileRecordingReader() override {
        if (file_ != nullptr) {
            sf_close(file_);
        }
    }

    SndFileRecordingReader(const SndFileRecordingReader&) = delete;
    SndFileRecordingReader& operator=(const SndFileRecordingReader&) = delete;

    [[nodiscard]] bool isOpen() const noexcept { return file_ != nullptr; }

    [[nodiscard]] ghostnote::audio::RecordingInfo info() const noexcept override { return info_; }

    [[nodiscard]] std::expected<void, std::string> seek(std::uint64_t frame) override {
        if (file_ == nullptr) {
            return std::unexpected(std::string("libsndfile handle is closed"));
        }
        if (frame > info_.frames) {
            return std::unexpected(std::string("seek past end of file"));
        }
        if (sf_seek(file_, static_cast<sf_count_t>(frame), SEEK_SET) < 0) {
            return std::unexpected(std::string("sf_seek failed"));
        }
        return {};
    }

    [[nodiscard]] std::expected<std::size_t, std::string>
    readFrames(std::span<float> dstInterleaved, std::size_t maxFrames) override {
        if (file_ == nullptr) {
            return std::unexpected(std::string("libsndfile handle is closed"));
        }
        const std::size_t channels = info_.channels;
        if (channels == 0) {
            return std::size_t{0};
        }
        const std::size_t clamped = std::min(maxFrames, dstInterleaved.size() / channels);
        const sf_count_t got =
            sf_readf_float(file_, dstInterleaved.data(), static_cast<sf_count_t>(clamped));
        if (got < 0) {
            return std::unexpected(std::string("sf_readf_float failed"));
        }
        return static_cast<std::size_t>(got);
    }

private:
    SNDFILE* file_ = nullptr;
    ghostnote::audio::RecordingInfo info_{};
};

std::vector<float> makeInterleavedStereoPluckLoop(std::uint32_t rate, double loopSeconds) {
    const std::vector<float> mono = benchPluck(220.0, loopSeconds, rate);
    std::vector<float> stereo(mono.size() * 2U);
    for (std::size_t i = 0; i < mono.size(); ++i) {
        stereo[i * 2U] = mono[i];
        stereo[(i * 2U) + 1U] = mono[(i + 37U) % mono.size()];
    }
    return stereo;
}

} // namespace

TEST_CASE("recording stream and analysis benchmarks", "[benchmark][audio][recording]") {
    using ghostnote::audio::computeRecordingPeaks;
    using ghostnote::audio::detectRecordingAttacks;
    using ghostnote::audio::RecordingInfo;
    using ghostnote::audio::RecordingStream;
    using ghostnote::audio::RecordingSyncMap;
    using ghostnote::audio::RecordingSyncPoint;
    using ghostnote::audio::Sequence;
    using ghostnote::audio::writeRecordingPeaks;

    constexpr std::uint32_t kRate = 48000;
    constexpr std::size_t kBlockFrames = 512;
    constexpr int kBlocksPerSecond = 94;
    constexpr std::size_t kReadFramesPerSecond =
        kBlockFrames * static_cast<std::size_t>(kBlocksPerSecond);

    const std::vector<float> loopStereo = makeInterleavedStereoPluckLoop(kRate, 1.0);
    const RecordingInfo streamInfo{
        .sampleRate = kRate,
        .channels = 2,
        .frames = static_cast<std::uint64_t>(kRate) * 180U,
    };

    std::vector<float> outLeft(kBlockFrames);
    std::vector<float> outRight(kBlockFrames);

    // Measure lock-free audio-thread readStereo() over 1 s (94 x 512 frames =
    // 48,128 frames) from a prefilled ring. Size the ring so Catch2 multi-run
    // batches never drain the ring and trigger worker refills inside measure().
    {
        auto reader = std::make_unique<LoopingRecordingReader>(streamInfo, loopStereo);
        RecordingStream stream(std::move(reader), RecordingStream::kMaxRingFrames);
        const auto waitPrefill = [&](std::size_t minFrames) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while ((!stream.ready() || stream.available() < minFrames) &&
                   std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            REQUIRE(stream.ready());
            REQUIRE(stream.available() >= minFrames);
        };
        waitPrefill(kReadFramesPerSecond * 2U);

        std::uint64_t sampleUnderruns = 0;
        std::size_t measuredCalls = 0;
        BENCHMARK_ADVANCED("read 1 s of stereo RecordingStream ring (48 kHz, 512-frame blocks)")
        (Catch::Benchmark::Chronometer meter) {
            const std::size_t needed =
                static_cast<std::size_t>(meter.runs()) * kReadFramesPerSecond;
            const std::size_t maxPrefill = stream.capacityFrames() - 4096U;
            if (stream.available() < std::min(needed, maxPrefill)) {
                stream.seek(0);
                waitPrefill(std::min(needed, maxPrefill));
            }
            const std::uint64_t underrunsBefore = stream.underruns();
            meter.measure([&] {
                std::size_t total = 0;
                for (int b = 0; b < kBlocksPerSecond; ++b) {
                    total += stream.readStereo(outLeft, outRight);
                }
                return total;
            });
            if (needed <= maxPrefill) {
                sampleUnderruns += stream.underruns() - underrunsBefore;
                ++measuredCalls;
            }
        };
        REQUIRE(measuredCalls > 0);
        REQUIRE(sampleUnderruns == 0);
    }

    // Real 30 s stereo WAV file on disk via libsndfile for peak computation,
    // sidecar cache write, and onset/attack detection.
    const auto folder = ghostnote::testing::temporaryPath("ghostnote-bench-rec");
    const ghostnote::testing::RemovedAfter removed(folder);
    std::filesystem::create_directories(folder);
    const auto wavPath = folder / "recording30s.wav";
    const auto gnpkPath = folder / "recording30s.gnpk";

    {
        std::vector<float> thirtySeconds;
        thirtySeconds.reserve(static_cast<std::size_t>(kRate) * 30U);
        const std::vector<float> oneSec = benchPluck(220.0, 1.0, kRate);
        for (int s = 0; s < 30; ++s) {
            thirtySeconds.insert(thirtySeconds.end(), oneSec.begin(), oneSec.end());
        }
        REQUIRE(writeSndFile(wavPath, SF_FORMAT_WAV | SF_FORMAT_PCM_16, thirtySeconds, 2,
                             static_cast<int>(kRate)));
    }

    {
        SndFileRecordingReader wavReader(wavPath);
        REQUIRE(wavReader.isOpen());
        const auto sha = ghostnote::audio::recordingFileSha256(wavPath);
        REQUIRE(sha.has_value());

        const auto samplePeaks = computeRecordingPeaks(wavReader, *sha);
        REQUIRE(samplePeaks.has_value());

        BENCHMARK("computeRecordingPeaks (30 s stereo at 48 kHz, 256 frames/bucket)") {
            const auto peaks = computeRecordingPeaks(wavReader, *sha);
            return peaks ? peaks->buckets.size() : std::size_t{0};
        };

        BENCHMARK("writeRecordingPeaks (30 s stereo .gnpk sidecar)") {
            const auto wrote = writeRecordingPeaks(gnpkPath, *samplePeaks);
            return wrote.has_value();
        };

        BENCHMARK("detectRecordingAttacks (30 s stereo at 48 kHz)") {
            const auto attacks = detectRecordingAttacks(wavReader);
            return attacks ? attacks->size() : std::size_t{0};
        };
    }

    std::filesystem::remove_all(folder);

    // RecordingSyncMap::at() for 10k sequential queries over 12 anchors.
    ghostnote::core::Song song;
    song.setStartTempo(ghostnote::core::Tempo(120.0));
    song.addTrack(ghostnote::core::Track(
        "Guitar",
        ghostnote::core::Instrument{.name = "Guitar",
                                    .kind = ghostnote::core::InstrumentKind::Fretted},
        {ghostnote::core::Staff{}}));
    song.appendMeasures(48);
    std::vector<RecordingSyncPoint> anchors;
    anchors.reserve(12);
    for (std::size_t i = 0; i < 12; ++i) {
        const std::size_t measure = i * 4U;
        anchors.push_back(RecordingSyncPoint{
            .measure = measure,
            .recordingSeconds = static_cast<double>(measure) * 2.01,
        });
    }
    const RecordingSyncMap syncMap(song, anchors, 440.0);

    BENCHMARK("RecordingSyncMap::at() for 10k sequential queries (12 anchors)") {
        double sum = 0.0;
        for (int i = 0; i < 10000; ++i) {
            const double seqSec = static_cast<double>(i) * (90.0 / 10000.0);
            const auto pos = syncMap.at(seqSec, 1.0, 120.0);
            sum += pos.recordingSeconds;
        }
        return sum;
    };
}

TEST_CASE("recording stream memory footprint", "[benchmark][audio][recording][memory]") {
    using ghostnote::audio::computeRecordingPeaks;
    using ghostnote::audio::PeakPair;
    using ghostnote::audio::RecordingInfo;
    using ghostnote::audio::RecordingStream;
    using ghostnote::audio::writeRecordingPeaks;

    constexpr std::uint32_t kRate = 48000;
    constexpr std::uint64_t kFourMinFrames = static_cast<std::uint64_t>(kRate) * 240U;
    const RecordingInfo fourMinInfo{
        .sampleRate = kRate,
        .channels = 2,
        .frames = kFourMinFrames,
    };

    const std::vector<float> loopStereo = makeInterleavedStereoPluckLoop(kRate, 1.0);
    auto streamReader = std::make_unique<LoopingRecordingReader>(fourMinInfo, loopStereo);
    RecordingStream stream(std::move(streamReader), RecordingStream::kDefaultRingFrames);
    const std::size_t capacity = stream.capacityFrames();
    const std::size_t chunkFrames = std::min<std::size_t>(4096, capacity / 2U);
    const std::size_t slotsBytes = 3U * 2U * capacity * sizeof(float);
    const std::size_t scratchBytes = chunkFrames * fourMinInfo.channels * sizeof(float);
    const std::size_t totalStreamBytes = sizeof(RecordingStream) + slotsBytes + scratchBytes;

    const std::size_t fullDecodeBytes =
        static_cast<std::size_t>(kFourMinFrames) * fourMinInfo.channels * sizeof(float);

    LoopingRecordingReader peakReader(fourMinInfo, loopStereo);
    const auto peaks = computeRecordingPeaks(peakReader, std::array<std::uint8_t, 32>{});
    REQUIRE(peaks.has_value());

    const auto folder = ghostnote::testing::temporaryPath("ghostnote-bench-rec-mem");
    const ghostnote::testing::RemovedAfter removed(folder);
    std::filesystem::create_directories(folder);
    const auto gnpkPath = folder / "four_minutes.gnpk";
    REQUIRE(writeRecordingPeaks(gnpkPath, *peaks).has_value());
    const std::uintmax_t gnpkFileBytes = std::filesystem::file_size(gnpkPath);
    const std::size_t peakBucketsBytes = peaks->buckets.size() * sizeof(PeakPair);

    std::printf(
        "RecordingStream default ring: capacity %zu frames (%.2f s at 48 kHz), "
        "3-slot stereo buffers %zu B (%.1f KiB), scratch %zu B, sizeof(RecordingStream) %zu B, "
        "total %zu B (%.2f MiB) vs full 4-min stereo float decode %zu B (%.2f MiB)\n",
        capacity, static_cast<double>(capacity) / static_cast<double>(kRate), slotsBytes,
        static_cast<double>(slotsBytes) / 1024.0, scratchBytes, sizeof(RecordingStream),
        totalStreamBytes, static_cast<double>(totalStreamBytes) / (1024.0 * 1024.0),
        fullDecodeBytes, static_cast<double>(fullDecodeBytes) / (1024.0 * 1024.0));
    std::printf(
        "RecordingPeaks 4-min 48 kHz (256 frames/bucket): %zu buckets, memory %zu B (%.2f KiB), "
        ".gnpk file %llu B (%.2f KiB)\n",
        peaks->buckets.size(), peakBucketsBytes, static_cast<double>(peakBucketsBytes) / 1024.0,
        static_cast<unsigned long long>(gnpkFileBytes),
        static_cast<double>(gnpkFileBytes) / 1024.0);
    std::filesystem::remove_all(folder);
    SUCCEED();
}

namespace {

// Three effects that each change the sound: a compressor working, an eq's
// output lowered and a utility's gain (ADR-0410, task 2's measure).
std::vector<ghostnote::core::Effect> rigEffects() {
    using ghostnote::core::Effect;
    using ghostnote::core::EffectKind;
    Effect compressor = Effect::of(EffectKind::Compressor);
    compressor.values[ghostnote::core::CompressorParameter::kThreshold] = -24.0;
    compressor.values[ghostnote::core::CompressorParameter::kRatio] = 4.0;
    Effect eq = Effect::of(EffectKind::Equalizer);
    eq.values[ghostnote::core::EqParameter::kOutput] = -1.0;
    return {compressor, eq, benchUtility(-2.0, 100.0)};
}

// A rig in a row of `effects`.
ghostnote::core::Rig rigOf(const std::vector<ghostnote::core::Effect>& effects) {
    ghostnote::core::Rig rig{.id = 1, .name = "Rig"};
    for (const ghostnote::core::Effect& effect : effects) {
        rig.blocks.push_back({.id = rig.nextBlock++, .effect = effect});
    }
    return rig;
}

} // namespace

TEST_CASE("rig benchmarks", "[benchmark][audio][player][effects][rig]") {
    // A rig of three blocks on every track of the large song, against the
    // same effects in every track's chain: a rig in a row costs what its
    // blocks do, run in place. Against "1 s of the large song playing, all
    // 20 tracks heard" for the song without rigs.
    const ghostnote::core::Song plain = ghostnote::bench::largeSong();
    const std::vector<ghostnote::core::Effect> effects = rigEffects();
    ghostnote::core::Song rigged = plain;
    ghostnote::core::Song chained = plain;
    for (std::size_t t = 0; t < plain.trackCount(); ++t) {
        rigged.setRigs(t, {rigOf(effects)});
        chained.setEffects(ghostnote::core::ChainPlace::ofTrack(t), effects);
    }
    const ghostnote::audio::Sequence sequence(plain);
    std::vector<float> left(512);
    std::vector<float> right(512);
    const auto withRigs = playingPlayer(rigged, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, a rig of 3 blocks on each of its 20 tracks") {
        return playSecond(*withRigs, left, right);
    };
    const auto withChains =
        playingPlayer(chained, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("1 s of the large song playing, the same 3 effects in each track's chain") {
        return playSecond(*withChains, left, right);
    };

    // A value's change taken live (Player::updateEffects()), which checks
    // that no track's latency moved (ADR-0410, section 8): what a knob's
    // step costs the control thread, with a rig of 3 blocks on every track
    // and with no effect anywhere.
    // Steps of a knob: one track's compressor threshold, back and forth.
    std::array<ghostnote::core::Song, 2> steps{rigged, rigged};
    {
        std::vector<ghostnote::core::Rig> rigs = steps[1].track(0).rigs();
        rigs.front()
            .blocks.front()
            .effect.values[ghostnote::core::CompressorParameter::kThreshold] = -20.0;
        steps[1].setRigs(0, std::move(rigs));
    }
    std::size_t step = 0;
    BENCHMARK("take one value's change, a rig of 3 blocks on each of the 20 tracks") {
        return withRigs->updateEffects(steps[++step % 2]);
    };
    const auto bare = playingPlayer(plain, sequence, ghostnote::audio::builtinBank(), false);
    BENCHMARK("take one value's change, no effect on any track") {
        return bare->updateEffects(plain);
    };

    // One rig over a block that sounds throughout, against the same chain.
    ghostnote::audio::Rig rig(rigOf(effects), 48000.0, false);
    ghostnote::audio::EffectChain chain(effects, 48000.0);
    std::vector<float> mono(512);
    const auto sounding = [&](auto& run) {
        for (int b = 0; b < 94; ++b) {
            for (std::size_t i = 0; i < mono.size(); ++i) {
                mono[i] = 0.25f * std::sin(static_cast<float>(i) * 0.05f);
            }
            run.process(mono, {});
        }
        return mono[0];
    };
    BENCHMARK("1 s of a rig of 3 blocks over sounding mono frames (512-frame blocks)") {
        return sounding(rig);
    };
    BENCHMARK("1 s of the same 3 effects as a chain over the same frames") {
        return sounding(chain);
    };
    // A reverb makes the rig stereo: what widening the frames adds.
    std::vector<ghostnote::core::Effect> wide = effects;
    wide.push_back(ghostnote::core::Effect::of(ghostnote::core::EffectKind::Reverb));
    ghostnote::audio::Rig stereo(rigOf(wide), 48000.0, false);
    std::vector<float> wideLeft(512);
    std::vector<float> wideRight(512);
    BENCHMARK("1 s of a rig of 3 blocks and a reverb, mono widened before the reverb") {
        for (int b = 0; b < 94; ++b) {
            for (std::size_t i = 0; i < wideLeft.size(); ++i) {
                wideLeft[i] = 0.25f * std::sin(static_cast<float>(i) * 0.05f);
            }
            stereo.process(wideLeft, wideRight);
        }
        return wideLeft[0];
    };
    // The same 3 blocks on two paths side by side (ADR-0410, task 4): a split
    // giving both outputs the whole frames, the compressor and eq on one, the
    // utility on the other, mixed onto two sides: one buffer, the frames in
    // pieces of 256, no delay line (neither path is late).
    ghostnote::core::Rig twoPaths{.id = 1, .name = "Paths"};
    const auto add = [&twoPaths](ghostnote::core::Effect effect,
                                 std::vector<ghostnote::core::RigCable> from) {
        twoPaths.blocks.push_back(
            {.id = twoPaths.nextBlock++, .effect = std::move(effect), .from = std::move(from)});
    };
    ghostnote::core::RigCable second = ghostnote::core::RigCable::ofBlock(1);
    second.fromPort = 1;
    ghostnote::core::RigCable intoSecond = ghostnote::core::RigCable::ofBlock(4);
    intoSecond.toPort = 1;
    add(ghostnote::core::Effect::of(ghostnote::core::EffectKind::Split), {});
    add(effects[0], {});
    add(effects[1], {});
    add(effects[2], {second});
    add(ghostnote::core::Effect::of(ghostnote::core::EffectKind::Mix),
        {ghostnote::core::RigCable::ofBlock(3), intoSecond});
    ghostnote::core::checkRig(twoPaths);
    ghostnote::audio::Rig paths(twoPaths, 48000.0, false);
    std::printf("A rig of two paths: %zu buffer(s) of 2 x 256 frames, %zu delay line(s)\n",
                paths.buffers(), paths.delayLines());
    BENCHMARK("1 s of the same 3 blocks on two paths, split and mixed onto two sides") {
        for (int b = 0; b < 94; ++b) {
            for (std::size_t i = 0; i < wideLeft.size(); ++i) {
                wideLeft[i] = 0.25f * std::sin(static_cast<float>(i) * 0.05f);
            }
            paths.process(wideLeft, wideRight);
        }
        return wideLeft[0];
    };
}

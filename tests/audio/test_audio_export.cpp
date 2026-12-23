// SPDX-License-Identifier: AGPL-3.0-or-later
// Export as audio (ADR-0210): a render written to a file as it is made, a
// range of the song, one track's stem, and the WAV encodings.
#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/tone_generator.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/song.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <vector>

using ghostnote::audio::Dither;
using ghostnote::audio::EventKind;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::readWav;
using ghostnote::audio::renderInto;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::audio::WavEncoding;
using ghostnote::audio::WavFileWriter;
using ghostnote::audio::WavFormat;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;

namespace {

constexpr double kRate = 48000.0;

Track track(const char* name, InstrumentKind kind, int program) {
    return Track(name, Instrument{.name = name, .kind = kind, .midiProgram = program}, {Staff{}});
}

Beat beat(NoteValue value, std::vector<int> keys = {}, Dynamic dynamic = Dynamic::P) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        Note note{.pitch = Pitch::fromMidi(key)};
        note.effects.dynamic = dynamic;
        result.notes.push_back(note);
    }
    return result;
}

std::vector<Beat>& beats(Song& s, std::size_t t, std::size_t measure) {
    return s.track(t).staff(0).measure(measure).voices.at(0).beats;
}

// Guitar, bass and drums, softly, over `measures` measures of 4/4 at
// quarter = 120 (two seconds each): the mix stays below the limiter's knee,
// where it is the sum of its tracks.
Song band(std::size_t measures = 3) {
    Song s;
    s.addTrack(track("Guitar", InstrumentKind::Fretted, 25));
    s.addTrack(track("Bass", InstrumentKind::Fretted, 33));
    s.addTrack(track("Drums", InstrumentKind::Percussion, 0));
    s.appendMeasures(measures);
    for (std::size_t m = 0; m < measures; ++m) {
        beats(s, 0, m) = {beat(NoteValue::Quarter, {52, 59, 64}), beat(NoteValue::Quarter, {57}),
                          beat(NoteValue::Half, {55, 59, 62})};
        beats(s, 1, m) = {beat(NoteValue::Half, {28}), beat(NoteValue::Half, {33})};
        beats(s, 2, m) = {beat(NoteValue::Quarter, {36, 42}), beat(NoteValue::Quarter, {42}),
                          beat(NoteValue::Quarter, {38, 42}), beat(NoteValue::Quarter, {42})};
    }
    return s;
}

std::filesystem::path temporary(const char* name) {
    return ghostnote::testing::temporaryPath(name);
}

// Renders through renderInto() into a file of `format`, read back.
std::vector<float> renderedThroughFile(const Song& s, const RenderOptions& options,
                                       WavEncoding encoding, std::size_t blockFrames) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, options);
    const auto path = temporary("ghostnote-export-test.wav");
    const ghostnote::testing::RemovedAfter removed(path);
    {
        auto writer =
            WavFileWriter::create(path, {.sampleRate = 48000, .channels = 2, .encoding = encoding},
                                  static_cast<std::uint64_t>(renderer.length()));
        REQUIRE(writer.has_value());
        const auto rendered = renderInto(renderer, &*writer, blockFrames);
        REQUIRE(rendered.has_value());
        CHECK(rendered->frames == renderer.length());
        REQUIRE(writer->finish().has_value());
    }
    auto audio = readWav(path);
    std::filesystem::remove(path);
    REQUIRE(audio.has_value());
    CHECK(audio->format.channels == 2);
    return std::move(audio->samples);
}

std::vector<float> renderedInMemory(const Song& s, const RenderOptions& options) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, options);
    return renderer.renderRest();
}

} // namespace

TEST_CASE("renderInto: a render streamed to a float file is the render held in memory",
          "[audio][export]") {
    const Song s = band();
    const RenderOptions options{.sampleRate = kRate, .tail = 0.5};
    const std::vector<float> held = renderedInMemory(s, options);
    REQUIRE(ghostnote::audio::peakLevel(held) > 0.01f);
    // In blocks that split neither seconds nor the mix's 256-frame steps.
    CHECK(renderedThroughFile(s, options, WavEncoding::Float32, 1000) == held);
    CHECK(renderedThroughFile(s, options, WavEncoding::Float32, 48000) == held);
}

TEST_CASE("renderInto: reports the level and stops when asked", "[audio][export]") {
    const Song s = band();
    const Sequence sequence(s);
    const RenderOptions options{.sampleRate = kRate, .tail = 0.5};
    const std::vector<float> held = renderedInMemory(s, options);
    OfflineRenderer renderer(s, sequence, options);
    const auto rendered = renderInto(renderer, nullptr, 4800);
    REQUIRE(rendered.has_value());
    CHECK(rendered->frames == static_cast<std::int64_t>(held.size() / 2));
    CHECK(rendered->peak == ghostnote::audio::peakLevel(held));
    CHECK(rendered->rms > 0.0);

    OfflineRenderer stopped(s, sequence, options);
    std::vector<std::int64_t> positions;
    const auto part = renderInto(stopped, nullptr, 4800, [&](std::int64_t position) {
        positions.push_back(position);
        return positions.size() < 3;
    });
    REQUIRE(part.has_value());
    CHECK(part->frames == 3 * 4800);
    CHECK(positions == std::vector<std::int64_t>{4800, 9600, 14400});
}

// Memory: the writer holds the bytes of one block, however many blocks, read
// once renderInto() returns, since it writes on a thread of its own while the
// next block renders (ADR-0251); the renderer logs nothing unless asked
// (ADR-0210).
TEST_CASE("renderInto: memory does not grow with the length of the song", "[audio][export]") {
    // The bytes the writer holds once `s` is written, 4800 frames at a time,
    // and the blocks written.
    const auto written = [](const Song& s, const std::filesystem::path& path) {
        const Sequence sequence(s);
        OfflineRenderer renderer(s, sequence, {.sampleRate = kRate, .tail = 0.0});
        auto writer = WavFileWriter::create(
            path, {.sampleRate = 48000, .channels = 2, .encoding = WavEncoding::Pcm24},
            static_cast<std::uint64_t>(renderer.length()), Dither::Triangular);
        REQUIRE(writer.has_value());
        std::size_t blocks = 0;
        const auto rendered = renderInto(renderer, &*writer, 4800, [&blocks](std::int64_t) {
            ++blocks;
            return true;
        });
        REQUIRE(rendered.has_value());
        REQUIRE(writer->finish().has_value());
        CHECK(renderer.log().empty());
        CHECK(renderer.eventCount() > 0);
        return std::pair{writer->heldBytes(), blocks};
    };
    const auto path = temporary("ghostnote-export-long.wav");
    const ghostnote::testing::RemovedAfter removed(path);
    const auto [heldShort, blocksShort] = written(band(1), path); // 2 s
    const auto [heldLong, blocksLong] = written(band(40), path);  // 80 s
    CHECK(std::filesystem::file_size(path) == 44 + (80 * 48000 * 2 * 3));
    CHECK(blocksShort == 20);
    CHECK(blocksLong == 800);
    CHECK(heldLong == heldShort);
    CHECK(heldLong >= 4800 * 2 * 3);
    CHECK(heldLong < 2 * 4800 * 2 * 3);
    std::filesystem::remove(path);
}

TEST_CASE("OfflineRenderer: a stem is its track alone, and the stems sum to the mix",
          "[audio][export][stems]") {
    Song s = band();
    s.track(0).setMix(TrackMix{.pan = -0.5});
    s.track(1).setMix(TrackMix{.volume = 0.6, .pan = 0.3});
    const RenderOptions options{.sampleRate = kRate, .tail = 0.5};
    const std::vector<float> mix = renderedInMemory(s, options);
    REQUIRE(ghostnote::audio::peakLevel(mix) < 0.75f); // the limiter leaves it as it is
    std::vector<float> sum(mix.size(), 0.0f);
    for (std::size_t t = 0; t < 3; ++t) {
        RenderOptions stem = options;
        stem.track = t;
        const std::vector<float> alone = renderedInMemory(s, stem);
        REQUIRE(alone.size() == mix.size());
        CHECK(ghostnote::audio::peakLevel(alone) > 0.0f);
        for (std::size_t i = 0; i < sum.size(); ++i) {
            sum[i] += alone[i];
        }
    }
    float worst = 0.0f;
    for (std::size_t i = 0; i < sum.size(); ++i) {
        worst = std::max(worst, std::abs(sum[i] - mix[i]));
    }
    CHECK(worst < 1e-6f);

    // A track's stem is the mix with the other tracks muted.
    Song othersMuted = s;
    othersMuted.track(0).setMix(TrackMix{.mute = true});
    othersMuted.track(2).setMix(TrackMix{.mute = true});
    RenderOptions bass = options;
    bass.track = 1;
    CHECK(renderedInMemory(s, bass) == renderedInMemory(othersMuted, options));
}

TEST_CASE("OfflineRenderer: a range plays as playback does from its start to its end",
          "[audio][export][range]") {
    // A rest, then a held chord over two measures, then a last note.
    Song s;
    s.addTrack(track("Piano", InstrumentKind::Keyboard, 0));
    s.appendMeasures(4);
    beats(s, 0, 0) = {beat(NoteValue::Whole)};
    beats(s, 0, 1) = {beat(NoteValue::Half, {60}), beat(NoteValue::Half, {64})};
    beats(s, 0, 2) = {beat(NoteValue::Whole, {67})};
    beats(s, 0, 3) = {beat(NoteValue::Whole, {72})};
    const Sequence sequence(s);
    const auto passage = sequence.passage(1, 2); // measures 2 and 3: 2 s to 6 s
    REQUIRE(passage.has_value());
    CHECK(passage->first == 2.0);
    CHECK(passage->second == 6.0);

    const RenderOptions whole{.sampleRate = kRate, .tail = 1.0, .logEvents = true};
    RenderOptions ranged = whole;
    ranged.range = *passage;
    OfflineRenderer renderer(s, sequence, ranged);
    CHECK(renderer.start() == 96000);
    CHECK(renderer.position() == 96000);
    CHECK(renderer.frames() == 7 * 48000); // to 6 s, then the tail
    CHECK(renderer.length() == 5 * 48000);
    const std::vector<float> part = renderer.renderRest();
    REQUIRE(part.size() == 2 * 5 * 48000);
    // Only the events from the start to before the end: the last note is
    // never struck, and the one held at the end is let go there.
    const auto& log = renderer.log();
    REQUIRE_FALSE(log.empty());
    CHECK(std::ranges::all_of(log, [](const ghostnote::audio::LoggedEvent& event) {
        return event.frame >= 96000 && event.frame < 6 * 48000;
    }));
    CHECK(std::ranges::none_of(log, [](const auto& event) { return event.note.key == 72; }));
    CHECK(std::ranges::count(log, EventKind::NoteOn, &ghostnote::audio::LoggedEvent::kind) == 3);

    // Nothing rang before the start, so up to the end it is what the whole
    // song renders there.
    OfflineRenderer full(s, sequence, whole);
    const std::vector<float> all = full.renderRest();
    const auto there = std::span(all).subspan(2 * 96000, 2 * 4 * 48000);
    CHECK(std::ranges::equal(std::span(part).first(2 * 4 * 48000), there));
    // After it the chord rings out and fades, where the song goes on.
    const auto tail = std::span(part).subspan(2 * 4 * 48000);
    CHECK(ghostnote::audio::peakLevel(tail.subspan(tail.size() - 2000)) <
          ghostnote::audio::peakLevel(tail.first(2000)));
    CHECK_FALSE(std::ranges::equal(tail, std::span(all).subspan(2 * 6 * 48000, tail.size())));
}

TEST_CASE("OfflineRenderer: a range starting in a note leaves it unheard",
          "[audio][export][range]") {
    Song s;
    s.addTrack(track("Organ", InstrumentKind::Keyboard, 16));
    s.appendMeasures(2);
    beats(s, 0, 0) = {beat(NoteValue::Whole, {60})};
    beats(s, 0, 1) = {beat(NoteValue::Whole)};
    const Sequence sequence(s);
    RenderOptions options{.sampleRate = kRate, .tail = 0.0};
    options.range = std::pair{1.0, 4.0};
    OfflineRenderer renderer(s, sequence, options);
    CHECK(ghostnote::audio::peakLevel(renderer.renderRest()) == 0.0f);
}

TEST_CASE("WavFileWriter: 24-bit and float files", "[audio][wav][export]") {
    const std::vector<float> samples{0.0f, 0.5f, -1.0f, 1.0f, 0.25f, -0.125f};
    const auto pcm24 = ghostnote::audio::encodeWav(
        samples, {.sampleRate = 44100, .channels = 2, .encoding = WavEncoding::Pcm24});
    REQUIRE(pcm24.size() == 44 + samples.size() * 3);
    const auto u16At = [](const std::vector<std::byte>& bytes, std::size_t at) {
        return static_cast<unsigned>(bytes[at]) | (static_cast<unsigned>(bytes[at + 1]) << 8u);
    };
    const auto u32At = [&](const std::vector<std::byte>& bytes, std::size_t at) {
        return u16At(bytes, at) | (u16At(bytes, at + 2) << 16u);
    };
    CHECK(u32At(pcm24, 4) == pcm24.size() - 8);
    CHECK(u16At(pcm24, 20) == 1);              // PCM
    CHECK(u32At(pcm24, 28) == 44100u * 2 * 3); // byte rate
    CHECK(u16At(pcm24, 32) == 6);              // block align
    CHECK(u16At(pcm24, 34) == 24);
    CHECK(u32At(pcm24, 40) == samples.size() * 3);
    const auto sample24 = [&](std::size_t index) {
        const std::size_t at = 44 + (3 * index);
        const auto raw = static_cast<std::uint32_t>(u16At(pcm24, at)) |
                         (static_cast<std::uint32_t>(pcm24[at + 2]) << 16u);
        return static_cast<std::int32_t>(raw << 8u) >> 8; // sign-extended
    };
    CHECK(sample24(0) == 0);
    CHECK(sample24(1) == 4194304);
    CHECK(sample24(2) == -8388607);
    CHECK(sample24(3) == 8388607);
    CHECK(sample24(5) == -1048576);

    const auto floats = ghostnote::audio::encodeWav(
        samples, {.sampleRate = 48000, .channels = 1, .encoding = WavEncoding::Float32});
    REQUIRE(floats.size() == 44 + samples.size() * 4);
    CHECK(u16At(floats, 20) == 3); // IEEE float
    CHECK(u16At(floats, 32) == 4);
    CHECK(u16At(floats, 34) == 32);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        CHECK(std::bit_cast<float>(static_cast<std::uint32_t>(u32At(floats, 44 + (4 * i)))) ==
              samples[i]);
    }

    // Read back as written.
    for (const WavEncoding encoding : {WavEncoding::Pcm24, WavEncoding::Float32}) {
        const auto path = temporary("ghostnote-export-encoding.wav");
        const ghostnote::testing::RemovedAfter removed(path);
        {
            auto writer = WavFileWriter::create(
                path, {.sampleRate = 48000, .channels = 2, .encoding = encoding}, 3);
            REQUIRE(writer.has_value());
            REQUIRE(writer->write(samples).has_value());
            REQUIRE(writer->finish().has_value());
        }
        const auto audio = readWav(path);
        std::filesystem::remove(path);
        REQUIRE(audio.has_value());
        REQUIRE(audio->samples.size() == samples.size());
        for (std::size_t i = 0; i < samples.size(); ++i) {
            CHECK(std::abs(audio->samples[i] - samples[i]) < 1e-6f);
        }
    }
}

// TPDF dither: at most one step from the sample rounded without it, centred
// on it, and the same file each time.
TEST_CASE("WavFileWriter: dither adds up to one step of triangular noise", "[audio][wav][export]") {
    std::vector<float> samples(20000);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = 0.3f * std::sin(static_cast<float>(i) * 0.01f);
    }
    const auto written = [&](WavEncoding encoding, Dither dither) {
        const auto path = temporary("ghostnote-export-dither.wav");
        const ghostnote::testing::RemovedAfter removed(path);
        {
            auto writer = WavFileWriter::create(
                path, {.sampleRate = 48000, .channels = 1, .encoding = encoding}, samples.size(),
                dither);
            REQUIRE(writer.has_value());
            REQUIRE(writer->write(samples).has_value());
            REQUIRE(writer->finish().has_value());
        }
        auto audio = readWav(path);
        std::filesystem::remove(path);
        REQUIRE(audio.has_value());
        return std::move(audio->samples);
    };
    for (const auto& [encoding, step] : {std::pair{WavEncoding::Pcm16, 1.0 / 32768.0},
                                         std::pair{WavEncoding::Pcm24, 1.0 / 8388608.0}}) {
        const std::vector<float> plain = written(encoding, Dither::Off);
        const std::vector<float> dithered = written(encoding, Dither::Triangular);
        CHECK(dithered == written(encoding, Dither::Triangular));
        REQUIRE(plain.size() == dithered.size());
        std::size_t changed = 0;
        double sum = 0.0;
        double worst = 0.0;
        for (std::size_t i = 0; i < plain.size(); ++i) {
            const double difference =
                (static_cast<double>(dithered[i]) - static_cast<double>(plain[i])) / step;
            worst = std::max(worst, std::abs(difference));
            sum += difference;
            changed += difference != 0.0 ? 1 : 0;
        }
        CHECK(worst <= 1.0001);
        CHECK(changed > plain.size() / 4);
        CHECK(std::abs(sum / static_cast<double>(plain.size())) < 0.05);
    }
    // Floats are written as they are.
    CHECK(written(WavEncoding::Float32, Dither::Triangular) == samples);
}

TEST_CASE("stemPath: beside the mix, after the track's number and name", "[audio][export]") {
    using ghostnote::audio::stemPath;
    const std::filesystem::path mix = std::filesystem::path("out") / "song.wav";
    CHECK(stemPath(mix, 2, "Lead: left") == std::filesystem::path("out") / "song-2-Lead_ left.wav");
    CHECK(stemPath(mix, 1, "a/b\\c") == std::filesystem::path("out") / "song-1-a_b_c.wav");
    CHECK(stemPath(mix, 3, "") == std::filesystem::path("out") / "song-3.wav");
    CHECK(stemPath("mix.wav", 1, "Bass") == std::filesystem::path("mix-1-Bass.wav"));
}

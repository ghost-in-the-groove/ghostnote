// SPDX-License-Identifier: AGPL-3.0-or-later
// The export as it sounds, a channel a string (ADR-0443): each string's pitch
// bend is the pitch playback gives its voice, and a hammer-on, a pull-off or a
// legato slide has no attack of its own.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>

#include "smf.hpp"
#include "warnings.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace core = ghostnote::core;
namespace detail = ghostnote::io::detail;
using core::Beat;
using core::BendCurve;
using core::Duration;
using core::Note;
using core::NoteValue;
using core::Song;
using core::Staff;
using ghostnote::audio::EventKind;
using ghostnote::audio::Sequence;

// How far the file's pitch may be from playback's at any time. The file moves a
// bend in steps of at most 10 cents or, for a fast move, one every 5 ms, and
// its ticks are rounded (0.5 ms here): so the pitch it holds differs from the
// straight line by up to 10 cents, or by what the line travels in 6 ms.
constexpr double kStepCents = 10.0;
constexpr double kWindow = 0.003; // seconds either side of a sample
constexpr double kStrikeTolerance = 0.003;

detail::MidiFile parse(const std::string& data) {
    detail::Warnings warnings;
    const std::vector<std::uint8_t> bytes(data.begin(), data.end());
    auto parsed = detail::readSmf(bytes, warnings);
    REQUIRE(parsed.has_value());
    return *std::move(parsed);
}

// The seconds of a tick, by the tempo events of the file's first track.
class FileClock {
public:
    explicit FileClock(const detail::MidiFile& file) : division_(file.division) {
        std::vector<std::pair<std::int64_t, long long>> tempos;
        for (const detail::MidiEvent& event : file.tracks.at(0).events) {
            if (event.status == detail::kMetaEvent && event.type == detail::kMetaTempo &&
                event.payload.size() >= 3) {
                const auto byte = [&](std::size_t i) {
                    return static_cast<long long>(static_cast<std::uint8_t>(event.payload[i]));
                };
                tempos.emplace_back(event.tick, (byte(0) << 16) | (byte(1) << 8) | byte(2));
            }
        }
        std::ranges::stable_sort(tempos, {}, &std::pair<std::int64_t, long long>::first);
        double seconds = 0.0;
        std::int64_t at = 0;
        long long micros = 500000;
        for (const auto& [tick, value] : tempos) {
            seconds +=
                static_cast<double>(tick - at) * static_cast<double>(micros) / 1e6 / division_;
            marks_.push_back({tick, seconds, value});
            at = tick;
            micros = value;
        }
    }

    [[nodiscard]] double seconds(std::int64_t tick) const {
        std::int64_t at = 0;
        double seconds = 0.0;
        long long micros = 500000;
        for (const Mark& mark : marks_) {
            if (mark.tick > tick) {
                break;
            }
            at = mark.tick;
            seconds = mark.seconds;
            micros = mark.micros;
        }
        return seconds +
               static_cast<double>(tick - at) * static_cast<double>(micros) / 1e6 / division_;
    }

private:
    struct Mark {
        std::int64_t tick;
        double seconds;
        long long micros;
    };
    int division_;
    std::vector<Mark> marks_;
};

// What one channel of the file does, in order.
struct ChannelEvent {
    enum class Kind { On, Off, Bend } kind = Kind::On;
    double seconds = 0.0;
    int key = 0;
    int velocity = 0;
    double cents = 0.0; // a bend, as its channel's range turns it
};

struct Channel {
    int range = 2; // semitones; 2 until RPN 0 sets it
    bool setRange = false;
    std::vector<ChannelEvent> events;
};

// The channels of one track of the file.
std::map<int, Channel> channelsOf(const detail::MidiFile& file, const FileClock& clock,
                                  std::size_t track) {
    std::map<int, Channel> channels;
    std::map<int, std::pair<int, int>> rpn; // the parameter selected on each channel
    for (const detail::MidiEvent& event : file.tracks.at(track).events) {
        if (!event.isChannelMessage()) {
            continue;
        }
        Channel& channel = channels[event.channel()];
        const double seconds = clock.seconds(event.tick);
        switch (event.kind()) {
        case detail::kNoteOn:
            channel.events.push_back(
                {event.data[1] > 0 ? ChannelEvent::Kind::On : ChannelEvent::Kind::Off, seconds,
                 event.data[0], event.data[1], 0.0});
            break;
        case detail::kNoteOff:
            channel.events.push_back({ChannelEvent::Kind::Off, seconds, event.data[0], 0, 0.0});
            break;
        case detail::kController: {
            auto& [msb, lsb] = rpn[event.channel()];
            if (event.data[0] == 101) {
                msb = event.data[1];
            } else if (event.data[0] == 100) {
                lsb = event.data[1];
            } else if (event.data[0] == 6 && msb == 0 && lsb == 0) {
                channel.range = event.data[1];
                channel.setRange = true;
            }
            break;
        }
        case detail::kPitchBend: {
            const int raw = (event.data[1] << 7) | event.data[0];
            channel.events.push_back({ChannelEvent::Kind::Bend, seconds, 0, 0,
                                      (raw - 8192) * channel.range * 100.0 / 8192.0});
            break;
        }
        default:
            break;
        }
    }
    return channels;
}

// A voice as playback sounds it: a key struck at `on`, released at `off`, and
// what moves its pitch.
struct Move {
    double time;
    double glide;
    double cents;
};

struct Voice {
    int key = 0;
    double on = 0.0;
    double off = 0.0;
    std::vector<Move> moves;

    // Cents above the key at `time`: a move starts from where the voice is when
    // it begins, and reaches its target `glide` seconds later (Synth::glide()).
    [[nodiscard]] double centsAt(double time) const {
        double start = on;
        double from = 0.0;
        double end = on;
        double to = 0.0;
        const auto at = [&](double t) {
            if (t >= end) {
                return to;
            }
            if (t <= start) {
                return from;
            }
            return from + ((to - from) * (t - start) / (end - start));
        };
        for (const Move& move : moves) {
            if (move.time > time) {
                break;
            }
            from = at(move.time);
            start = move.time;
            end = move.time + move.glide;
            to = move.cents;
            if (move.glide <= 0.0) {
                from = to;
            }
        }
        return at(time);
    }
};

// The voices of a track in playback's own events.
std::vector<Voice> voicesOf(const Sequence& sequence, std::size_t track) {
    std::vector<Voice> voices;
    std::map<int, std::size_t> open;
    for (const ghostnote::audio::NoteEvent& event : sequence.trackEvents(track)) {
        switch (event.kind) {
        case EventKind::NoteOn:
            if (const auto found = open.find(event.note.key); found != open.end()) {
                voices[found->second].off = event.time;
            }
            open[event.note.key] = voices.size();
            voices.push_back(
                {.key = event.note.key, .on = event.time, .off = event.time, .moves = {}});
            break;
        case EventKind::NoteOff:
            if (const auto found = open.find(event.note.key); found != open.end()) {
                voices[found->second].off = event.time;
                open.erase(found);
            }
            break;
        case EventKind::Pitch:
        case EventKind::Legato:
            if (const auto found = open.find(event.note.key); found != open.end()) {
                voices[found->second].moves.push_back(
                    {event.time,
                     event.kind == EventKind::Pitch ? static_cast<double>(event.glide) : 0.0,
                     static_cast<double>(event.cents)});
            }
            break;
        case EventKind::Program:
            break;
        }
    }
    return voices;
}

// What the comparison of a song looked at.
struct Stats {
    std::size_t voices = 0;
    std::size_t samples = 0;
    std::size_t bent = 0;   // samples where playback was more than 5 cents off its key
    std::size_t ranges = 0; // channels whose range the file set
};

// The pitch of every string over time, in the file and in playback.
Stats compareStrings(const Song& song, const char* what) {
    INFO(what);
    const Sequence sequence(song, {.keepPitch = true});
    const std::vector<core::PerformedNote> performance = sequence.performance();
    const std::vector<core::PerformedPitch> pitch = sequence.performedPitch();
    const auto result = ghostnote::io::exportMidiAsPlayed(song, performance, pitch,
                                                          {.threads = 1, .stringChannels = true});
    const detail::MidiFile file = parse(result.data);
    REQUIRE(file.tracks.size() == song.trackCount() + 1);
    const FileClock clock(file);
    Stats stats;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        INFO("track " << t);
        const std::vector<Voice> voices = voicesOf(sequence, t);
        const std::map<int, Channel> channels = channelsOf(file, clock, t + 1);
        // A track on one channel (drums, keys, a guitar whose strings did not
        // fit) has no strings to compare: its notes are the as-it-sounds ones.
        if (channels.size() <= 1) {
            continue;
        }
        // Which file voice is each playback voice: the one of its key struck at
        // its time, on any channel of the track.
        struct Strike {
            int channel;
            std::size_t index; // of the note-on in the channel's events
            double seconds;
        };
        std::map<int, std::vector<Strike>> strikes; // by key
        std::size_t strikeCount = 0;
        for (const auto& [number, channel] : channels) {
            for (std::size_t i = 0; i < channel.events.size(); ++i) {
                if (channel.events[i].kind == ChannelEvent::Kind::On) {
                    strikes[channel.events[i].key].push_back(
                        {number, i, channel.events[i].seconds});
                    ++strikeCount;
                }
            }
        }
        CHECK(strikeCount == voices.size()); // no hammer-on or pull-off is struck again
        std::map<int, double> reach;         // the most cents each channel is bent by
        for (const Voice& voice : voices) {
            ++stats.voices;
            // A file note on the voice's key, struck at its time.
            auto& candidates = strikes[voice.key];
            const auto found = std::ranges::min_element(
                candidates, {}, [&](const Strike& s) { return std::abs(s.seconds - voice.on); });
            REQUIRE(found != candidates.end());
            REQUIRE(std::abs(found->seconds - voice.on) <= kStrikeTolerance);
            const Channel& channel = channels.at(found->channel);
            // The bend in force at `time`: the last bend by then.
            const auto bendAt = [&](double time, std::size_t before) {
                double cents = 0.0;
                for (std::size_t i = 0; i < before; ++i) {
                    if (channel.events[i].kind == ChannelEvent::Kind::Bend &&
                        channel.events[i].seconds <= time + 1e-9) {
                        cents = channel.events[i].cents;
                    }
                }
                return cents;
            };
            // At rest, or where playback starts, when the note strikes.
            CHECK(std::abs(bendAt(voice.on + 1e-6, found->index) - voice.centsAt(voice.on)) <= 1.0);
            // The file's own voice ends where this one does.
            const ChannelEvent* release = nullptr;
            for (std::size_t i = found->index + 1; i < channel.events.size(); ++i) {
                if (channel.events[i].kind == ChannelEvent::Kind::Off &&
                    channel.events[i].key == voice.key) {
                    release = &channel.events[i];
                    break;
                }
            }
            REQUIRE(release != nullptr);
            CHECK(std::abs(release->seconds - voice.off) <= kStrikeTolerance);
            // Samples through the voice, away from its jumps.
            std::vector<double> jumps{voice.on, voice.off};
            for (const Move& move : voice.moves) {
                if (move.glide <= 0.0) {
                    jumps.push_back(move.time);
                }
            }
            const double length = voice.off - voice.on;
            const auto samples = static_cast<std::size_t>(std::max(2.0, length / 0.0071));
            for (std::size_t k = 0; k < samples; ++k) {
                const double x =
                    voice.on + (length * static_cast<double>(k) / static_cast<double>(samples));
                if (std::ranges::any_of(jumps,
                                        [&](double j) { return std::abs(j - x) <= 2 * kWindow; })) {
                    continue;
                }
                const double want = voice.centsAt(x);
                const double travelled =
                    std::abs(voice.centsAt(x + kWindow) - voice.centsAt(x - kWindow));
                const double got = bendAt(x, channel.events.size());
                INFO("channel " << found->channel << " key " << voice.key << " voice " << voice.on
                                << ".." << voice.off << " at " << x << ": file " << got
                                << " playback " << want);
                CHECK(std::abs(got - want) <= kStepCents + travelled + 0.5);
                ++stats.samples;
                if (std::abs(want) > 5.0) {
                    ++stats.bent;
                }
                reach[found->channel] = std::max(reach[found->channel], std::abs(want));
            }
        }
        // The range each bent string asks for is what its bends need, no more:
        // whole semitones, from 2 to 24.
        for (const auto& [number, channel] : channels) {
            const auto needed = reach.find(number);
            if (needed == reach.end() || needed->second <= 1.0) {
                continue;
            }
            CHECK(channel.setRange);
            ++stats.ranges;
            const int least =
                std::clamp(static_cast<int>(std::ceil(needed->second / 100.0)), 2, 24);
            CHECK(channel.range >= std::min(least, 24));
            CHECK(channel.range <= least + 2); // the samples may miss the very top
        }
    }
    return stats;
}

Song loadGuitarPro(const char* name) {
    auto result = ghostnote::io::importGuitarProFile(std::filesystem::path(GHOSTNOTE_CORPUS_DIR) /
                                                     "gp" / name);
    if (!result) {
        FAIL(result.error().message);
    }
    return std::move(result->song);
}

// One measure of a guitar in 4/4 at the song's tempo (quarter = 120: half a
// second a quarter note).
struct Guitar {
    Song song;
    Staff* staff = nullptr;

    explicit Guitar(std::size_t measures = 1) {
        song.appendMeasures(measures);
        const std::size_t g =
            song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
        staff = &song.track(g).staff(0);
    }

    Note note(int string, int fret) const { return staff->frettedNote(string, fret); }

    void beats(std::size_t measure, std::vector<Beat> list) {
        staff->measure(measure).voices[0].beats = std::move(list);
    }
};

Beat beatOf(NoteValue value, std::vector<Note> notes) {
    return Beat{.duration = Duration(value), .notes = std::move(notes)};
}

// The one bend of the first channel that bends, in cents, over time.
struct Bends {
    std::vector<double> cents;
    int range = 0;
    int channels = 0;  // channels that carry a bend
    int setRanges = 0; // channels that set a range
    int strikes = 0;
};

Bends bendsOf(const Song& song) {
    const Sequence sequence(song, {.keepPitch = true});
    const auto result =
        ghostnote::io::exportMidiAsPlayed(song, sequence.performance(), sequence.performedPitch(),
                                          {.threads = 1, .stringChannels = true});
    const detail::MidiFile file = parse(result.data);
    const FileClock clock(file);
    Bends bends;
    for (const auto& [number, channel] : channelsOf(file, clock, 1)) {
        bool carries = false;
        for (const ChannelEvent& event : channel.events) {
            bends.strikes += event.kind == ChannelEvent::Kind::On ? 1 : 0;
            if (event.kind == ChannelEvent::Kind::Bend) {
                if (!carries) {
                    bends.range = channel.range;
                }
                carries = true;
                bends.cents.push_back(event.cents);
            }
        }
        bends.channels += carries ? 1 : 0;
        bends.setRanges += channel.setRange ? 1 : 0;
    }
    return bends;
}

} // namespace

TEST_CASE("Export as it sounds, a channel a string: each string's pitch is the pitch playback "
          "gives it, on songs that bend, slide, vibrate and dive",
          "[io][midi][played]") {
    Stats total;
    std::size_t files = 0;
    for (const char* name : {"band.gp", "guitar-techniques.gp", "techniques.gp5", "rasgueado.gp",
                             "slurs.gp", "whammy-bar.gp", "quartet.gp4", "simile.gp"}) {
        const Stats stats = compareStrings(loadGuitarPro(name), name);
        total.voices += stats.voices;
        total.samples += stats.samples;
        total.bent += stats.bent;
        total.ranges += stats.ranges;
        ++files;
    }
    CHECK(files == 8);
    // Not vacuous: voices, samples of their pitch, many of them away from the
    // key, and strings that asked for a range.
    CHECK(total.voices > 60);
    CHECK(total.samples > 1000);
    CHECK(total.bent > 100);
    CHECK(total.ranges > 5);
}

TEST_CASE("Export as it sounds, a channel a string: a bend that goes over a tie",
          "[io][midi][played]") {
    Guitar guitar(2);
    Note bent = guitar.note(2, 5);
    bent.effects.bend = BendCurve::bendRelease(200);
    Note tied = guitar.note(2, 5);
    tied.effects.tiedFromPrevious = true;
    guitar.beats(0, {beatOf(NoteValue::Whole, {bent})});
    guitar.beats(1, {beatOf(NoteValue::Whole, {tied})});
    const Stats stats = compareStrings(guitar.song, "tie");
    CHECK(stats.voices == 1);
    CHECK(stats.bent > 50);
    const Bends bends = bendsOf(guitar.song);
    CHECK(bends.strikes == 1);
    CHECK(bends.channels == 1);
    CHECK(bends.range == 2);
    // The bend went up the whole tone, and came down.
    CHECK(*std::ranges::max_element(bends.cents) > 195.0);
}

TEST_CASE("Export as it sounds, a channel a string: a slide into a bend, and vibrato on a bent "
          "note",
          "[io][midi][played]") {
    Guitar guitar;
    Note slid = guitar.note(3, 7);
    slid.effects.slideIn = core::SlideIn::FromBelow;
    slid.effects.bend = BendCurve::bend(100);
    Note vibrating = guitar.note(3, 7);
    vibrating.effects.vibrato = core::Vibrato::Wide;
    vibrating.effects.bend = BendCurve::bend(200);
    guitar.beats(0, {beatOf(NoteValue::Half, {slid}), beatOf(NoteValue::Half, {vibrating})});
    const Stats stats = compareStrings(guitar.song, "slide and vibrato");
    CHECK(stats.voices == 2);
    CHECK(stats.samples > 100);
    CHECK(stats.bent > 50);
    const Bends bends = bendsOf(guitar.song);
    // A slide in from 500 cents below and vibrato 50 cents either side of a
    // whole tone: the range is as wide as the largest of them.
    CHECK(bends.range == 5);
    // Back at rest before the second attack, which then bends again.
    CHECK(bends.strikes == 2);
}

TEST_CASE("Export as it sounds, a channel a string: the whammy bar moves every string of a "
          "chord; a bend moves only its own",
          "[io][midi][played]") {
    Guitar guitar;
    Beat dive = beatOf(NoteValue::Half, {guitar.note(1, 0), guitar.note(2, 1), guitar.note(3, 2)});
    dive.effects.whammyBar = BendCurve({{0, 0}, {50, -300}, {100, 0}});
    Note bent = guitar.note(2, 3);
    bent.effects.bend = BendCurve::bend(200);
    Beat one = beatOf(NoteValue::Half, {guitar.note(1, 0), bent, guitar.note(3, 2)});
    guitar.beats(0, {dive, one});
    const Stats stats = compareStrings(guitar.song, "bar and one string");
    CHECK(stats.voices == 6);
    CHECK(stats.bent > 50);
    // The bend belongs to one string: of the six voices, four bend by the bar
    // (3 strings) and one bends by itself... only strings 1 to 3 carry any.
    const Bends bends = bendsOf(guitar.song);
    CHECK(bends.channels == 3);
    CHECK(bends.setRanges == 3);
}

TEST_CASE("Export as it sounds, a channel a string: a hammer-on after a bend is no attack, and "
          "the string stays bent as far as the notes are apart",
          "[io][midi][played]") {
    Guitar guitar;
    Note bent = guitar.note(2, 7);
    bent.effects.bend = BendCurve::bend(100);
    Note hammered = guitar.note(2, 9);
    hammered.effects.legatoFromPrevious = true;
    Note pulled = guitar.note(2, 7);
    pulled.effects.legatoFromPrevious = true;
    guitar.beats(0, {beatOf(NoteValue::Quarter, {bent}), beatOf(NoteValue::Quarter, {hammered}),
                     beatOf(NoteValue::Quarter, {pulled})});
    const Stats stats = compareStrings(guitar.song, "hammer-on after a bend");
    CHECK(stats.voices == 1); // one attack for the three notes
    const Bends bends = bendsOf(guitar.song);
    CHECK(bends.strikes == 1);
    // The bend reached 100 cents; the hammer-on is 200 cents over the bent
    // note's key plus nothing: the string is at 200 until the pull-off, which
    // goes back to the key.
    CHECK(*std::ranges::max_element(bends.cents) > 195.0);
}

TEST_CASE("Export as it sounds, a channel a string: a legato slide and a shift slide",
          "[io][midi][played]") {
    Guitar guitar;
    Note legato = guitar.note(4, 5);
    legato.effects.slideOut = core::SlideOut::Legato;
    Note arrived = guitar.note(4, 9);
    Note shifted = guitar.note(4, 9);
    shifted.effects.slideOut = core::SlideOut::Shift;
    Note next = guitar.note(4, 12);
    guitar.beats(0, {beatOf(NoteValue::Quarter, {legato}), beatOf(NoteValue::Quarter, {arrived}),
                     beatOf(NoteValue::Quarter, {shifted}), beatOf(NoteValue::Quarter, {next})});
    const Stats stats = compareStrings(guitar.song, "slides");
    // The legato slide joins its two notes (one attack); the shift slide's note
    // and its target are struck.
    CHECK(stats.voices == 3);
    CHECK(stats.bent > 20);
}

TEST_CASE("Export as it sounds, a channel a string: a bend past the widest range is cut, "
          "and said",
          "[io][midi][played]") {
    Guitar guitar;
    Note dive = guitar.note(1, 12);
    dive.effects.bend = BendCurve::bend(2400);
    dive.effects.vibrato = core::Vibrato::Wide;
    guitar.beats(0, {beatOf(NoteValue::Whole, {dive})});
    const Sequence sequence(guitar.song, {.keepPitch = true});
    const auto result = ghostnote::io::exportMidiAsPlayed(guitar.song, sequence.performance(),
                                                          sequence.performedPitch(),
                                                          {.threads = 1, .stringChannels = true});
    CHECK(std::ranges::contains(ghostnote::core::toStrings(result.warnings),
                                "Electric Guitar: pitch bends beyond 24 semitones cut there"));
    CHECK(bendsOf(guitar.song).range == 24);
}

TEST_CASE("Export as it sounds, a channel a string: a track whose strings do not fit keeps one "
          "channel and says so",
          "[io][midi][played]") {
    Song song;
    song.appendMeasures(1);
    for (int g = 0; g < 3; ++g) {
        const std::size_t t =
            song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
        Staff& staff = song.track(t).staff(0);
        Note bent = staff.frettedNote(2, 7);
        bent.effects.bend = BendCurve::bend(200);
        staff.measure(0).voices[0].beats = {beatOf(NoteValue::Whole, {bent})};
    }
    const Sequence sequence(song, {.keepPitch = true});
    const auto result =
        ghostnote::io::exportMidiAsPlayed(song, sequence.performance(), sequence.performedPitch(),
                                          {.threads = 1, .stringChannels = true});
    const std::string crowded = "strings share one channel: MIDI's channels are all taken";
    CHECK(std::ranges::any_of(
        ghostnote::core::toStrings(result.warnings),
        [&](const std::string& line) { return line.find(crowded) != std::string::npos; }));
    // The one that did not fit plays as it sounds on one channel: the notes
    // are there, its bends are not.
    const detail::MidiFile file = parse(result.data);
    const FileClock clock(file);
    const auto crowdedChannels = channelsOf(file, clock, 3);
    CHECK(crowdedChannels.size() == 1);
    CHECK(std::ranges::none_of(crowdedChannels.begin()->second.events, [](const ChannelEvent& e) {
        return e.kind == ChannelEvent::Kind::Bend;
    }));
    CHECK(channelsOf(file, clock, 1).size() == 6);
}

TEST_CASE("Export as it sounds, a channel a string: the events are as few as the ear needs",
          "[io][midi][played]") {
    // Two seconds of wide vibrato on a held note, and a whole-tone bend: the
    // pitch bends of the file number the steps that cannot be heard as steps.
    Guitar guitar;
    Note vibrating = guitar.note(1, 5);
    vibrating.effects.vibrato = core::Vibrato::Wide;
    guitar.beats(0, {beatOf(NoteValue::Whole, {vibrating})});
    const Bends bends = bendsOf(guitar.song);
    // 11 cycles in 2 s: no more than a bend every 5 ms (400), and far fewer.
    CHECK(bends.cents.size() > 100);
    CHECK(bends.cents.size() < 400);
}

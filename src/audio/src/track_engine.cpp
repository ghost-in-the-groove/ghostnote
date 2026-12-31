// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_engine.hpp"

#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/performer.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_processor.hpp"
#include "program_set.hpp"
#include "string_gestures.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

namespace ghostnote::audio::detail {

ProgramChanges::ProgramChanges(int first, std::span<const MixPoint> points, double rate)
    : first_(first) {
    frames_.reserve(points.size());
    programs_.reserve(points.size());
    for (const MixPoint& point : points) {
        frames_.push_back(std::llround(point.time * rate));
        programs_.push_back(static_cast<int>(point.value));
    }
}

int ProgramChanges::before(std::int64_t frame) const noexcept {
    const auto after = std::ranges::lower_bound(frames_, frame) - frames_.begin();
    return after == 0 ? first_ : programs_[static_cast<std::size_t>(after - 1)];
}

std::optional<int> EngineTrack::seat(std::int64_t frame) noexcept {
    next = firstAt(events, frame);
    aheadEnd = static_cast<std::size_t>(
        std::ranges::lower_bound(ahead, next, {}, &AheadStrike::event) - ahead.begin());
    aheadNext = aheadEnd;
    while (aheadNext > 0 && ahead[aheadNext - 1].latest >= frame) {
        --aheadNext;
    }
    seated = frame;
    if (programs.empty()) {
        return std::nullopt;
    }
    const int program = programs.before(frame);
    sound->changeProgram(program);
    return program;
}

TrackLevel EngineTrack::levelAt(std::int64_t frame, double rate, const core::TrackMix& mix,
                                bool audible, float headroom) const noexcept {
    if (metronome) {
        return kMetronomeLevel;
    }
    return curve.levelAt(static_cast<double>(frame) / rate, mix, audible, headroom);
}

void EngineTrack::fit(std::size_t frames) {
    if (rigs) {
        rigs->fit(frames);
    }
    if (buffer.size() < frames) {
        buffer.resize(frames);
    }
    if (stereo() && right.size() < frames) {
        right.resize(frames);
    }
}

void EngineTrack::clear(std::size_t frames) noexcept {
    std::fill_n(buffer.begin(), std::min(frames, buffer.size()), 0.0f);
    std::fill_n(right.begin(), std::min(frames, right.size()), 0.0f);
}

void EngineTrack::run(std::size_t at, std::size_t count) noexcept {
    if (!sound->stereo()) {
        sound->render(slice(buffer, at, count));
    } else {
        sound->renderStereo(slice(buffer, at, count), slice(right, at, count));
    }
}

const core::Rig* playedRig(const core::Track& track) noexcept {
    return track.rigs().empty() ? nullptr : &track.rigs().front();
}

std::int64_t latencyOf(const core::Track& track, double sampleRate, bool exporting,
                       const CaptureSource* captures) {
    // The latest of the rigs it plays: the others are put in step with it
    // (ADR-0432), so that a change of rig does not move in time.
    std::int64_t rigs = 0;
    const std::vector<core::Rig>& held = track.rigs();
    for (std::size_t r = 0; r < held.size(); ++r) {
        const bool used =
            r == 0 || std::ranges::any_of(track.rigChanges(), [&](const core::RigChange& change) {
                return change.rig == held[r].id;
            });
        if (used) {
            rigs = std::max(rigs, Rig::latencyOf(held[r], sampleRate, exporting, captures));
        }
    }
    return rigs + EffectChain::latencyOf(track.effects(), sampleRate, exporting);
}

namespace {

// The strikes of each track before they are due, by the place of their event in
// `events`. A note over by then is not one: a start there has nothing of it to
// play.
std::vector<std::vector<AheadStrike>>
strikesAhead(const core::Song& song, const Sequence& sequence,
             const std::vector<std::vector<FrameEvent>>& events, double rate) {
    std::vector<std::vector<AheadStrike>> ahead(events.size());
    for (std::size_t i = 0; i < sequence.notes().size(); ++i) {
        const PlayedNote& note = sequence.notes()[i];
        const double due = sequence.dueAt(i);
        if (note.start >= due || note.end <= due) {
            continue;
        }
        const core::Track& track = song.track(note.track);
        const bool grace =
            note.grace != 0 && track.humanTouch() &&
            track.instrument().kind == core::InstrumentKind::Percussion &&
            core::isFlam(
                track.staff(note.staff).measure(note.measure).voices[note.voice].beats[note.beat]);
        const std::vector<FrameEvent>& of = events[note.track];
        const std::int64_t frame = std::llround(note.start * rate);
        for (std::size_t at = firstAt(of, frame); at < of.size() && of[at].frame == frame; ++at) {
            // A joined note goes on with the voice, and so the key, of the one it joins.
            const bool own = note.struck ? of[at].kind == EventKind::NoteOn &&
                                               of[at].note.key == note.strikeKey()
                                         : of[at].kind == EventKind::Legato;
            if (own &&
                of[at].note.string == (note.drumArticulation != 0 ? note.kitKey() : note.string) &&
                (note.hatPedal >= 0 ||
                 of[at].note.staff == static_cast<std::uint8_t>(note.staff & 127U))) {
                ahead[note.track].push_back(
                    {.due = std::llround(due * rate), .event = at, .grace = grace});
                break;
            }
        }
    }
    for (std::vector<AheadStrike>& track : ahead) {
        std::ranges::sort(track, {}, &AheadStrike::event);
        // Two notes on no string share a key, and its strike.
        const auto same = std::ranges::unique(track, {}, &AheadStrike::event);
        track.erase(same.begin(), same.end());
        std::int64_t latest = 0;
        for (AheadStrike& strike : track) {
            strike.latest = latest = std::max(latest, strike.due);
        }
    }
    return ahead;
}

// Moves the strikes `sound` starts before their time to where they start, each
// of them then an AheadStrike, and with them the ends of the notes that end
// where they are written. A strike keeps clear of the last note its string
// starts: it begins that much later, never after its time.
void startEarly(std::vector<FrameEvent>& events, std::vector<AheadStrike>& ahead,
                const TrackSound& sound) {
    std::vector<std::int64_t> leads(events.size(), 0);
    std::map<std::pair<int, int>, std::int64_t> struck; // the last start on each staff's string
    std::map<std::int64_t, std::int64_t> early;         // the longest lead at each time
    for (std::size_t i = 0; i < events.size(); ++i) {
        const FrameEvent& event = events[i];
        if (event.kind != EventKind::NoteOn && event.kind != EventKind::Legato) {
            continue;
        }
        const auto [last, first] = struck.try_emplace({event.note.staff, event.note.string},
                                                      std::numeric_limits<std::int64_t>::min() / 2);
        const std::int64_t room = event.frame - last->second;
        last->second = event.frame;
        if (event.kind != EventKind::NoteOn || room <= 0) {
            continue;
        }
        leads[i] = std::min({sound.leadOf(event.note), room,
                             std::int64_t{std::numeric_limits<std::int16_t>::max()}});
        if (leads[i] > 0) {
            std::int64_t& longest = early[event.frame];
            longest = std::max(longest, leads[i]);
        }
    }
    if (early.empty()) {
        return;
    }
    std::map<std::pair<int, int>, std::int64_t> began; // when each note was struck
    for (std::size_t i = 0; i < events.size(); ++i) {
        const FrameEvent& event = events[i];
        const std::pair<int, int> note{event.note.key, event.note.id};
        if (event.kind == EventKind::NoteOn) {
            began[note] = event.frame;
        } else if (const auto next = early.find(event.frame);
                   event.kind == EventKind::NoteOff && next != early.end()) {
            const auto start = began.find(note);
            leads[i] =
                start == began.end() ? 0 : std::min(next->second, event.frame - start->second);
        }
    }
    struct Placed {
        FrameEvent event;
        std::int64_t due = -1; // of an AheadStrike...
        bool grace = false;    // ...and whether it is of a flam
    };
    std::vector<Placed> placed;
    placed.reserve(events.size());
    for (std::size_t i = 0; i < events.size(); ++i) {
        placed.push_back({.event = events[i]});
        if (leads[i] > 0) {
            placed[i].event.frame -= leads[i];
            placed[i].event.cents = static_cast<std::int16_t>(leads[i]);
            placed[i].due = events[i].kind == EventKind::NoteOn ? events[i].frame : -1;
        }
    }
    for (const AheadStrike& strike : ahead) {
        placed[strike.event].due = std::max(placed[strike.event].due, strike.due);
        placed[strike.event].grace = strike.grace;
    }
    std::ranges::stable_sort(placed, {}, [](const Placed& p) { return p.event.frame; });
    ahead.clear();
    std::int64_t latest = 0;
    for (std::size_t i = 0; i < placed.size(); ++i) {
        events[i] = placed[i].event;
        if (placed[i].due >= 0) {
            latest = std::max(latest, placed[i].due);
            ahead.push_back(
                {.due = placed[i].due, .latest = latest, .event = i, .grace = placed[i].grace});
        }
    }
}

// Whether two instruments play the samples of one library: guitars, basses and kits
// are given one each, whatever their programs.
bool shareLibrary(const core::Instrument& one, const core::Instrument& other) noexcept {
    for (const SfzTracks tracks : {SfzTracks::Percussion, SfzTracks::Guitars, SfzTracks::Basses}) {
        if (sfzPlays(tracks, one) || sfzPlays(tracks, other)) {
            return sfzPlays(tracks, one) && sfzPlays(tracks, other);
        }
    }
    return one.midiProgram == other.midiProgram;
}

// NoteStrike::player of track `t`: 0 unless it is a doubled one. By the song and not
// by what sounds, so that a stem and a solo play the takes of the mix.
std::uint8_t playerOf(const core::Song& song, std::size_t t) noexcept {
    const core::Track& track = song.track(t);
    if (!track.doubled()) {
        return 0;
    }
    unsigned before = 0;
    for (std::size_t other = 0; other < t; ++other) {
        const core::Track& earlier = song.track(other);
        before +=
            earlier.doubled() && shareLibrary(earlier.instrument(), track.instrument()) ? 1U : 0U;
    }
    return static_cast<std::uint8_t>(1U + (before % 3U));
}

} // namespace

EngineTracks makeTracks(const core::Song& song, const Sequence& sequence,
                        const EngineOptions& options, const SoundOf& soundOf,
                        const KeepEffects& keep) {
    const double rate = options.sampleRate;
    const std::size_t tracks = song.trackCount();
    // The metronome's events are the last list (Sequence::metronomeTrack()).
    auto events = eventsByTrack(sequence, tracks + 1, rate, options.only);
    std::vector<std::shared_ptr<TrackSound>> sounds(tracks);
    for (std::size_t t = 0; t < tracks; ++t) {
        if (events[t].empty()) {
            // Nothing to play: no sound is made for it (a SoundFont preset or
            // an SFZ instrument nothing plays is not loaded), and it is
            // silent in the mix.
            continue;
        }
        const core::Instrument& instrument = song.track(t).instrument();
        sounds[t] =
            soundOf(t, instrument,
                    programsOf(instrument, sequence.mixPoints(t, core::MixParameter::Program)));
        dragSlides(song, sequence, t, events[t], *sounds[t], rate);
    }
    prepareStringGestures(song, sequence, events, rate);
    joinStrokes(song, sequence, events, sounds, rate);
    for (std::size_t t = 0; t < tracks; ++t) {
        const std::uint8_t player = playerOf(song, t);
        for (FrameEvent& event : events[t]) {
            event.note.player = player & 3U;
        }
    }
    auto ahead = strikesAhead(song, sequence, events, rate);
    EngineTracks made{.headroom = headroom(sequence, tracks),
                      .endFrame = std::llround(sequence.duration() * rate)};
    made.tracks.reserve(tracks + 1);
    const auto add = [&](EngineTrack track) {
        // A stereo sound renders its right channel apart (ADR-0207), and a
        // rig that makes two sides writes one (ADR-0410).
        track.buffer.assign(options.blockFrames, 0.0f);
        track.right.assign(track.stereo() ? options.blockFrames : 0, 0.0f);
        made.tracks.push_back(std::move(track));
    };
    for (std::size_t t = 0; t < tracks; ++t) {
        if (sounds[t] == nullptr) {
            continue;
        }
        const core::Track& track = song.track(t);
        const core::Instrument& instrument = track.instrument();
        const std::span<const MixPoint> changes =
            sequence.mixPoints(t, core::MixParameter::Program);
        std::shared_ptr<TrackSound> sound = std::move(sounds[t]);
        startEarly(events[t], ahead[t], *sound);
        KeptEffects effects = keep ? keep(t, *sound) : KeptEffects{};
        const std::int64_t early = latencyOf(track, rate, options.exporting, options.captures);
        // Each rig it plays (ADR-0432), kept or made anew, its level from the
        // probe of the track's instrument, asked once, and its own trim.
        std::shared_ptr<TrackRigs> rigs;
        if (!track.rigs().empty()) {
            const double probe =
                options.inputGain
                    ? options.inputGain(t, instrument, programsOf(instrument, changes))
                    : 1.0;
            std::vector<PlayedRig> played;
            for (const std::size_t r : core::usedRigs(track.rigs(), track.rigChanges())) {
                const core::Rig& rig = track.rigs()[r];
                const auto kept = std::ranges::find(effects.rigs, rig.id, &PlayedRig::id);
                const bool fresh = kept == effects.rigs.end();
                std::shared_ptr<Rig> engine =
                    !fresh ? kept->rig
                           : std::make_shared<Rig>(
                                 rig, rate, sound->stereo(), sequence.tempi(), kindWidth,
                                 options.exporting, options.captures,
                                 RigLanes{.notes = sequence.scoreLane(t, core::LaneSource::Notes),
                                          .wah = sequence.scoreLane(t, core::LaneSource::Wah),
                                          .whammyBar =
                                              sequence.scoreLane(t, core::LaneSource::WhammyBar),
                                          .motion = sequence.rigMotion(t, rig.id),
                                          .early = early,
                                          .sizes = options.captureChoices != nullptr
                                                       ? options.captureChoices->of(t, r)
                                                       : std::span<const CaptureSize>()});
                if (fresh) {
                    // Made anew for a change of its structure: the blocks
                    // left in place ring on (ADR-0410, section 4).
                    const auto donor = std::ranges::find(effects.donors, rig.id, &PlayedRig::id);
                    if (donor != effects.donors.end()) {
                        engine->keep(*donor->rig, rig);
                    }
                }
                engine->setInputLevel(probe, rig.trim, fresh);
                played.push_back(
                    {.id = rig.id,
                     .rig = std::move(engine),
                     .latency = Rig::latencyOf(rig, rate, options.exporting, options.captures)});
            }
            rigs = std::make_shared<TrackRigs>(std::move(played), sequence.rigLanes(t), early, rate,
                                               sound->stereo(), options.blockFrames);
        }
        if (!effects.chain) {
            effects.chain = std::make_shared<EffectChain>(
                track.effects(), rate, sequence.effectLanes(core::ChainPlace::ofTrack(t)),
                sequence.tempi());
            // Made anew for a change of its structure: the effects left in
            // place ring on (ADR-0410, section 4).
            if (effects.chainDonor) {
                effects.chain->keep(*effects.chainDonor, track.effects());
            }
        }
        add({.index = t,
             .sound = std::move(sound),
             .events = std::move(events[t]),
             .ahead = std::move(ahead[t]),
             .early = early,
             .programs = ProgramChanges(instrument.midiProgram, changes, rate),
             .curve = MixCurve::of(sequence, t),
             .rigs = std::move(rigs),
             .chain = std::move(effects.chain),
             .width = track.mix().mono ? 0.0f : 1.0f});
    }
    if (!events[tracks].empty()) {
        add({.index = tracks,
             .metronome = true,
             .sound = builtinBank()->sound({.kind = core::InstrumentKind::Percussion}, rate),
             .events = std::move(events[tracks]),
             .chain = std::make_shared<EffectChain>()});
    }
    return made;
}

std::size_t piecesOf(std::int64_t frame, std::size_t count, std::int64_t holdAt,
                     std::span<SongPiece, 2> pieces) noexcept {
    if (frame >= holdAt) {
        pieces[0] = {.at = 0, .count = count, .frame = holdAt, .held = true};
        return 1;
    }
    const auto before = static_cast<std::size_t>(
        std::min<std::int64_t>(static_cast<std::int64_t>(count), holdAt - frame));
    pieces[0] = {.at = 0, .count = before, .frame = frame, .held = false};
    if (before == count) {
        return 1;
    }
    pieces[1] = {.at = before, .count = count - before, .frame = holdAt, .held = true};
    return 2;
}

void runChain(EffectChain& chain, std::span<float> left, std::span<float> right,
              std::span<const SongPiece> pieces) noexcept {
    if (!chain.moves()) {
        chain.process(left, right);
        return;
    }
    for (const SongPiece& piece : pieces) {
        chain.process(left.subspan(piece.at, piece.count),
                      right.empty() ? right : right.subspan(piece.at, piece.count), piece.frame,
                      piece.held);
    }
}

// An effect's changes take their values on the grid mix changes move on
// (ADR-0342), so that both move together.
static_assert(kGlideFrames == kMixFrames);

void master(std::span<float> left, std::span<float> right) noexcept {
    for (float& sample : left) {
        sample = limit(sample);
    }
    for (float& sample : right) {
        sample = limit(sample);
    }
}

void clip(std::span<float> left, std::span<float> right) noexcept {
    for (float& sample : left) {
        sample = std::clamp(sample, -1.0f, 1.0f);
    }
    for (float& sample : right) {
        sample = std::clamp(sample, -1.0f, 1.0f);
    }
}

namespace {

constexpr std::array kSendBuses{core::Bus::Reverb, core::Bus::Delay};

// The longest the master's chain may delay the clicks by: room for a
// limiter's lookahead and a compressor's (ADR-0343, ADR-0348) many times
// over.
constexpr double kMostClickDelay = 0.1;

// Whether a track of `song` sends to `bus`, at the start or in a change
// (ADR-0456).
[[nodiscard]] bool sentTo(const core::Song& song, core::Bus bus) noexcept {
    const core::MixParameter parameter =
        bus == core::Bus::Reverb ? core::MixParameter::ReverbSend : core::MixParameter::DelaySend;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& track = song.track(t);
        if (core::startValue(track, parameter) > 0.0 ||
            std::ranges::any_of(core::changesOf(track, parameter),
                                [](const core::MixChange& change) { return change.value > 0.0; })) {
            return true;
        }
    }
    return false;
}

} // namespace

Buses::Buses(const core::Song& song, const Sequence& sequence, double rate, std::size_t frames,
             const Buses* donor)
    : master_(song.effects(core::ChainPlace::ofBus(core::Bus::Master)), rate,
              sequence.effectLanes(core::ChainPlace::ofBus(core::Bus::Master)), sequence.tempi()) {
    for (const core::Bus bus : kSendBuses) {
        Bus& made = buses_[static_cast<std::size_t>(bus)];
        const std::vector<core::Effect>& effects = song.effects(core::ChainPlace::ofBus(bus));
        made.used = !effects.empty() || sentTo(song, bus);
        if (made.used) {
            made.chain =
                EffectChain(effects, rate, sequence.effectLanes(core::ChainPlace::ofBus(bus)),
                            sequence.tempi());
            made.left.assign(frames, 0.0f);
            made.right.assign(frames, 0.0f);
            // A bus the donor did not use holds no effect to keep.
            if (donor != nullptr) {
                made.chain.keep(donor->buses_[static_cast<std::size_t>(bus)].chain, effects);
            }
        }
    }
    if (master_.empty()) {
        return;
    }
    master_.followLatency();
    if (donor != nullptr) {
        master_.keep(donor->master_, song.effects(core::ChainPlace::ofBus(core::Bus::Master)));
    }
    const std::size_t line =
        std::bit_ceil(static_cast<std::size_t>(std::ceil(kMostClickDelay * rate)));
    for (std::vector<float>& side : clicks_) {
        side.assign(frames, 0.0f);
    }
    if (donor != nullptr && donor->clickLine_ != nullptr &&
        donor->clickLine_->sides[0].size() == line) {
        clickLine_ = donor->clickLine_;
        return;
    }
    clickLine_ = std::make_shared<ClickLine>();
    for (std::vector<float>& side : clickLine_->sides) {
        side.assign(line, 0.0f);
    }
}

void Buses::fit(std::size_t frames) {
    for (Bus& bus : buses_) {
        if (bus.used && bus.left.size() < frames) {
            bus.left.resize(frames);
            bus.right.resize(frames);
        }
    }
    if (delaysClicks() && clicks_[0].size() < frames) {
        clicks_[0].resize(frames);
        clicks_[1].resize(frames);
    }
}

Buses::Frames Buses::clickFrames(std::size_t n) noexcept {
    const std::span<float> left = std::span(clicks_[0]).first(n);
    const std::span<float> right = std::span(clicks_[1]).first(n);
    std::ranges::fill(left, 0.0f);
    std::ranges::fill(right, 0.0f);
    return {.left = left, .right = right};
}

void Buses::addDelayedClicks(std::span<float> left, std::span<float> right) noexcept {
    ClickLine& line = *clickLine_;
    const std::size_t mask = line.sides[0].size() - 1;
    const auto delayOf = [mask](std::int64_t frames) {
        return static_cast<std::size_t>(
            std::clamp<std::int64_t>(frames, 0, static_cast<std::int64_t>(mask)));
    };
    // The master's latency where each of its pieces took its values, so that
    // the clicks move with it on the same frame in playback and the render
    // (ADR-0412).
    const std::span<const LatencyStep> steps = master_.latencySteps();
    std::size_t step = 0;
    std::size_t delay = delayOf(steps.empty() ? master_.latency() : steps[0].frames);
    float* const lineLeft = line.sides[0].data();
    float* const lineRight = line.sides[1].data();
    std::size_t at = line.at;
    for (std::size_t i = 0; i < left.size(); ++i) {
        while (step + 1 < steps.size() && steps[step + 1].from <= i) {
            ++step;
            delay = delayOf(steps[step].frames);
        }
        lineLeft[at] = clicks_[0][i];
        lineRight[at] = clicks_[1][i];
        const std::size_t out = (at - delay) & mask;
        left[i] += lineLeft[out];
        right[i] += lineRight[out];
        at = (at + 1) & mask;
    }
    line.at = at;
}

Buses::Sends Buses::open(std::size_t n, std::array<bool, 2> sending) noexcept {
    Sends sends{};
    for (std::size_t b = 0; b < buses_.size(); ++b) {
        Bus& bus = buses_[b];
        bus.fed = bus.used && sending[b];
        if (bus.fed) {
            sends[b] = {.left = std::span(bus.left).first(n),
                        .right = std::span(bus.right).first(n)};
            std::ranges::fill(sends[b].left, 0.0f);
            std::ranges::fill(sends[b].right, 0.0f);
        }
    }
    return sends;
}

void Buses::finish(std::span<float> left, std::span<float> right, std::span<const SongPiece> pieces,
                   bool masterChain, MeterTaps::Block* meters, float masterGainFrom,
                   float masterGainTo) noexcept {
    const std::size_t n = left.size();
    for (const core::Bus place : kSendBuses) {
        Bus& bus = buses_[static_cast<std::size_t>(place)];
        // Sent nothing and asleep, a bus gives silence: it is skipped.
        if (!bus.used) {
            continue;
        }
        if (!bus.fed && !bus.chain.awake()) {
            bus.chain.sleep(); // told so: what went through it has ended
            continue;
        }
        const std::span<float> busLeft = std::span(bus.left).first(n);
        const std::span<float> busRight = std::span(bus.right).first(n);
        if (!bus.fed) {
            // Its tail alone: nothing was sent to it in this block.
            std::ranges::fill(busLeft, 0.0f);
            std::ranges::fill(busRight, 0.0f);
        }
        runChain(bus.chain, busLeft, busRight, pieces);
        if (meters != nullptr) {
            meters->bus(place, busLeft, busRight, bus.chain);
        }
        for (std::size_t i = 0; i < n; ++i) {
            left[i] += busLeft[i];
            right[i] += busRight[i];
        }
        bus.fed = false;
    }
    if (masterChain) {
        master_.startBlock(left.data());
        runChain(master_, left, right, pieces);
    }
    if (masterGainFrom != 1.0f || masterGainTo != 1.0f) {
        if (masterGainFrom == masterGainTo) {
            for (std::size_t i = 0; i < n; ++i) {
                left[i] *= masterGainTo;
                right[i] *= masterGainTo;
            }
        } else {
            const float step = (masterGainTo - masterGainFrom) / static_cast<float>(n);
            for (std::size_t i = 0; i < n; ++i) {
                const float gain = masterGainFrom + step * static_cast<float>(i);
                left[i] *= gain;
                right[i] *= gain;
            }
        }
    }
    if (meters != nullptr) {
        meters->master(left, right, master_);
    }
}

bool Buses::ringing() const noexcept {
    return master_.awake() ||
           std::ranges::any_of(buses_, [](const Bus& bus) { return bus.chain.awake(); });
}

void Buses::sleep() noexcept {
    master_.sleep();
    for (Bus& bus : buses_) {
        bus.chain.sleep();
    }
}

void Buses::sleepClicks() noexcept {
    if (clickLine_ != nullptr) {
        for (std::vector<float>& side : clickLine_->sides) {
            std::ranges::fill(side, 0.0f);
        }
        clickLine_->at = 0;
    }
}

void Buses::forExport() noexcept {
    master_.forExport();
    for (Bus& bus : buses_) {
        bus.chain.forExport();
    }
}

bool Buses::fits(const core::Song& song) const noexcept {
    if (!master_.fits(song.effects(core::ChainPlace::ofBus(core::Bus::Master)))) {
        return false;
    }
    return std::ranges::all_of(kSendBuses, [&](core::Bus bus) {
        const Bus& held = buses_[static_cast<std::size_t>(bus)];
        return held.chain.fits(song.effects(core::ChainPlace::ofBus(bus))) &&
               (held.used || !sentTo(song, bus));
    });
}

void Buses::update(const core::Song& song) noexcept {
    static_cast<void>(master_.update(song.effects(core::ChainPlace::ofBus(core::Bus::Master))));
    for (const core::Bus bus : kSendBuses) {
        static_cast<void>(buses_[static_cast<std::size_t>(bus)].chain.update(
            song.effects(core::ChainPlace::ofBus(bus))));
    }
}

} // namespace ghostnote::audio::detail

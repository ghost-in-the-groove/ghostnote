// SPDX-License-Identifier: AGPL-3.0-or-later
// Real-time playback (ADR-0019), through a sound bank (ADR-0043).
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/recording_playback.hpp>
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_stretch.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/synth.hpp>
#include <ghostnote/core/fader_law.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include "playback.hpp"
#include "program_set.hpp"
#include "source_layers.hpp"
#include "track_engine.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::audio {

/// A track's sound, the instrument it was made for and where it came from,
/// kept across loads and across banks that make it the same; with it, its
/// rig and its chain, kept while they stay the same (ADR-0410).
struct Player::KeptSound {
    core::Instrument instrument;
    std::shared_ptr<TrackSound> sound;
    /// The bank last asked for this track's sound. Holding it keeps `source`
    /// alive, so that no other bank's source can take its address.
    std::shared_ptr<const SoundBank> bank;
    /// The programs it plays, the instrument's first (ADR-0208), and what
    /// makes the sound of each (SoundChoice::sources).
    std::vector<int> programs;
    std::vector<const void*> sources;
    /// Whether it plays through the bank's drive: not through a rig (ADR-0410).
    bool driven = true;
    /// The layers its rigs make at their source (ADR-0410, section 7), and
    /// the sound that plays them, if they are not plain.
    detail::TrackLayers layers{};
    detail::LayeredSound* layered = nullptr;
    std::vector<detail::PlayedRig> rigs{};
    std::shared_ptr<EffectChain> chain{};
    /// What probing its instrument found, when it plays a rig.
    InputLevel level{};

    /// Whether a track of `other` that plays `played`, whose sounds come from
    /// `from`, `driven` or not, sounds as this one: the same kind and
    /// programs, whatever its name, from the same sources. A track with
    /// nothing to play keeps no sound, which fits none.
    [[nodiscard]] bool fits(const core::Instrument& other, const std::vector<int>& played,
                            const std::vector<const void*>& from, bool drivenToo,
                            const detail::TrackLayers& made) const noexcept {
        return sameSound(other, played, from, drivenToo) && made.sameShape(layers);
    }
    /// Whether it is that sound but for its layers.
    [[nodiscard]] bool sameSound(const core::Instrument& other, const std::vector<int>& played,
                                 const std::vector<const void*>& from,
                                 bool drivenToo) const noexcept {
        return sound && other.kind == instrument.kind && other.kit == instrument.kit &&
               played == programs && from == sources && drivenToo == driven;
    }
};

/// A song ready for the audio thread: everything render() needs, allocated on
/// the control thread.
struct Player::Loaded {
    // A song track's fader and sends as the audio thread read them for a
    // block.
    struct Heard {
        double volume = core::TrackMix::kDefaultVolume;
        double pan = 0.0;
        bool audible = true;
        std::array<float, 2> sends{}; // the reverb's and the delay's gains

        friend bool operator==(const Heard&, const Heard&) = default;
    };

    struct Track {
        // Its events, its sound (shared with the next load when kept), its
        // program in force and its mix changes, as the offline render has
        // them (ADR-0287); its index is its fader's.
        detail::EngineTrack engine;
        detail::TrackLevel applied{};  // audio thread: the level last mixed at
        std::array<float, 2> sentAt{}; // audio thread: the sends' gains last mixed at
        Heard heard{};                 // audio thread: its fader in the block before
        Heard now{};                   // audio thread: its fader in the block under way
        // Audio thread (ADR-0222): the notes it holds, whether its fader lets
        // it be heard in this block, whether mute or solo keeps it quiet and
        // it was mixed at silence (its events followed, not played), and
        // whether its sound still runs: while heard, and once quiet only
        // until it has ended what silencing it began. A drum kit's hits are
        // not struck again when it is heard again.
        detail::HeldNotes held{};
        bool audible = true;
        bool silent = false;
        bool runs = true;
        bool chases = true;
        // Its rig's blocks then its chain's effects as madeUpFor() last
        // found them, and the frames each is late by: a value's change
        // works out only the latency of the effect it changed. The control
        // thread's alone.
        mutable std::vector<core::Effect> lateFor{};
        mutable std::vector<std::int64_t> lateBy{};

        // Points it at its first event at or after `frame`, on the program in
        // force there.
        void seat(std::int64_t frame) noexcept {
            if (const std::optional<int> program = engine.seat(frame)) {
                held.setProgram(*program);
            }
        }

        // Goes past its events before `end` while its sound does not run:
        // followed, not played.
        void skip(std::int64_t end) noexcept {
            engine.skip(end,
                        [this](const detail::FrameEvent& event) noexcept { held.follow(event); });
        }
    };

    Loaded(std::size_t trackCount, double rate, std::size_t maxFrames)
        : songTracks(trackCount), sampleRate(rate), countIn(Timbre::Drums, rate),
          countInBuffer(maxFrames, 0.0f), faders(trackCount) {}

    std::size_t songTracks = 0;
    double sampleRate = kDefaultSampleRate;
    double sequenceSpeed = 1.0;
    // The song's tracks with something to play, then the metronome's if any.
    std::vector<Track> tracks{};
    Synth countIn; // the clicks before playback starts
    std::vector<float> countInBuffer{};
    std::vector<float> left{};
    std::vector<float> right{};
    std::int64_t endFrame = 0;
    float headroom = 1.0f;
    // The loop it plays when handed over with publishAtLoop(), as loop_.
    std::uint64_t loop = 0;
    // The buses the tracks send to and the master's chain (ADR-0340), shared
    // with the worker that makes those of the next song from them (only the
    // control thread and the workers copy or drop the pointer).
    std::shared_ptr<detail::Buses> buses{};
    // A song track's fader, whether it sounds and its sends: written by the
    // control thread (updateMix, updateEffects), read by the audio thread at
    // the start of each block.
    struct Fader {
        std::atomic<double> volume{core::TrackMix::kDefaultVolume};
        std::atomic<double> pan{0.0};
        std::atomic<bool> audible{true};
        std::array<std::atomic<float>, 2> sends{}; // gains: the reverb's, the delay's
    };
    static_assert(std::atomic<double>::is_always_lock_free);
    static_assert(std::atomic<float>::is_always_lock_free);
    std::vector<Fader> faders;

    // A chain the song holds and its effects' identifiers in order, as the
    // song held them when this was made (ADR-0415), so that previewEffect()
    // finds an effect by its identifier without the song. Made with the
    // song, then only read, on the control thread.
    struct NamedChain {
        EffectChain* chain = nullptr; // none for a track with nothing to play
        std::array<core::EffectId, core::kMaxEffects> ids{};
        std::size_t count = 0;

        void name(std::span<const core::Effect> effects) noexcept {
            count = std::min(effects.size(), ids.size());
            for (std::size_t e = 0; e < count; ++e) {
                ids[e] = effects[e].id;
            }
        }
    };
    // The song's tracks' chains in track order, then the reverb bus's, the
    // delay bus's and the master's.
    std::vector<NamedChain> chains;

    // The chain at `place`, none for a place the song did not have.
    [[nodiscard]] const NamedChain* chainAt(const core::ChainPlace& place) const noexcept {
        const std::size_t slot =
            place.track ? *place.track : songTracks + static_cast<std::size_t>(place.bus);
        if (place.track && *place.track >= songTracks) {
            return nullptr;
        }
        return slot < chains.size() ? &chains[slot] : nullptr;
    }

    void setFader(std::size_t t, const core::TrackMix& mix, bool audible) noexcept {
        faders[t].volume.store(mix.volume, std::memory_order_relaxed);
        faders[t].pan.store(mix.pan, std::memory_order_relaxed);
        faders[t].audible.store(audible, std::memory_order_relaxed);
    }

    void setSends(std::size_t t, const core::TrackSends& sends) noexcept {
        faders[t].sends[0].store(detail::sendGain(sends.reverb), std::memory_order_relaxed);
        faders[t].sends[1].store(detail::sendGain(sends.delay), std::memory_order_relaxed);
    }

    // A track's fader and sends as they stand; the metronome has none.
    [[nodiscard]] Heard heard(const Track& track) const noexcept {
        if (track.engine.metronome) {
            return {};
        }
        const Fader& fader = faders[track.engine.index];
        return {.volume = fader.volume.load(std::memory_order_relaxed),
                .pan = fader.pan.load(std::memory_order_relaxed),
                .audible = track.audible,
                .sends = {fader.sends[0].load(std::memory_order_relaxed),
                          fader.sends[1].load(std::memory_order_relaxed)}};
    }

    // Whether update() takes the effects and sends of `song`, of as many
    // tracks: each chain holds the same kinds in the same order.
    [[nodiscard]] bool effectsFit(const core::Song& song) const noexcept {
        return song.trackCount() == songTracks && buses->fits(song) &&
               std::ranges::all_of(tracks, [&](const Track& track) {
                   if (track.engine.metronome) {
                       return true;
                   }
                   const core::Track& now = song.track(track.engine.index);
                   const bool rigFits =
                       track.engine.rigs ? track.engine.rigs->fits(now) : now.rigs().empty();
                   return rigFits && track.engine.chain->fits(now.effects()) &&
                          madeUpFor(track, now) && layersFit(track, now);
               });
    }

    // Whether `track`'s sound plays the layers `now`'s rigs make at their
    // source (ADR-0410, section 7) but for their levels and the pedals'
    // positions, which updateEffects() hands over. Allocates, on the control
    // thread.
    [[nodiscard]] static bool layersFit(const Track& track, const core::Track& now) noexcept {
        try {
            const detail::TrackLayers layers = detail::trackLayersOf(now, nullptr, 0);
            const auto* layered =
                dynamic_cast<const detail::LayeredSound*>(track.engine.sound.get());
            return layered != nullptr ? layered->fits(layers) : layers.plain();
        } catch (...) {
            return false;
        }
    }

    // Whether `track` still plays as early as `now`'s rig and chain are late
    // (ADR-0410, section 8): a value that changes it (a lookahead, an
    // oversampling factor, an effect turned on or off) is a change of
    // structure. Its rig and chain fit `now`'s. Allocates, on the control
    // thread: none it cannot make counts as a change.
    [[nodiscard]] bool madeUpFor(const Track& track, const core::Track& now) const noexcept {
        try {
            // The blocks of each rig it plays, in order, then its chain's
            // effects. Its rigs are those it plays now (effectsFit()).
            const std::span<const detail::PlayedRig> played =
                track.engine.rigs ? track.engine.rigs->rigs()
                                  : std::span<const detail::PlayedRig>();
            std::size_t blocks = 0;
            for (const detail::PlayedRig& rig : played) {
                blocks += core::findRig(now.rigs(), rig.id)->blocks.size();
            }
            const auto& chain = now.effects();
            const std::size_t count = blocks + chain.size();
            track.lateFor.resize(count);
            track.lateBy.resize(count, -1);
            std::size_t e = 0;
            const auto note = [&](const core::Effect& effect) {
                if (track.lateBy[e] < 0 || track.lateFor[e] != effect) {
                    track.lateBy[e] = EffectChain::latencyOf(
                        std::span<const core::Effect>(&effect, 1), sampleRate);
                    track.lateFor[e] = effect;
                }
                ++e;
            };
            for (const detail::PlayedRig& rig : played) {
                for (const core::RigBlock& block : core::findRig(now.rigs(), rig.id)->blocks) {
                    note(block.effect);
                }
            }
            for (const core::Effect& effect : chain) {
                note(effect);
            }
            const std::span<const std::int64_t> late(track.lateBy);
            // A rig's paths are put in step by what each block was late by
            // when it was made, and the rigs with the latest of them (ADR-0432):
            // any of them late by other frames reloads.
            std::int64_t frames = 0;
            std::size_t at = 0;
            for (const detail::PlayedRig& rig : played) {
                const core::Rig& held = *core::findRig(now.rigs(), rig.id);
                const std::span<const std::int64_t> lates = late.subspan(at, held.blocks.size());
                at += held.blocks.size();
                const std::span<const std::int64_t> made = rig.rig->blockLatencies();
                if (!made.empty() && !std::ranges::equal(made, lates)) {
                    return false;
                }
                const std::int64_t path = Rig::pathLatency(held, lates);
                if (played.size() > 1 && path != rig.latency) {
                    return false;
                }
                frames = std::max(frames, path);
            }
            for (const std::int64_t chainLate : late.subspan(blocks)) {
                frames += chainLate;
            }
            return frames == track.engine.early;
        } catch (...) {
            return false;
        }
    }

    // Hands the values of `song`'s effects and its sends to the audio
    // thread, when effectsFit().
    void updateEffects(const core::Song& song) noexcept {
        for (Track& track : tracks) {
            if (track.engine.metronome) {
                continue;
            }
            const core::Track& now = song.track(track.engine.index);
            if (track.engine.rigs) {
                track.engine.rigs->update(now);
            }
            if (auto* layered = dynamic_cast<detail::LayeredSound*>(track.engine.sound.get())) {
                try {
                    layered->take(detail::trackLayersOf(now, nullptr, 0));
                } catch (...) { // NOLINT(bugprone-empty-catch): the levels stay as they were
                }
            }
            static_cast<void>(track.engine.chain->update(now.effects()));
        }
        for (std::size_t t = 0; t < songTracks; ++t) {
            setSends(t, song.track(t).sends());
        }
        buses->update(song);
    }

    // A track's level at the song's `frame` with its fader at `fader`, moved
    // by its mix changes (ADR-0191), as the offline render computes it; the
    // metronome's is fixed.
    [[nodiscard]] detail::TrackLevel level(const Track& track, const Heard& fader,
                                           std::int64_t frame) const noexcept {
        return track.engine.levelAt(frame, sampleRate, {.volume = fader.volume, .pan = fader.pan},
                                    fader.audible, headroom);
    }

    // Reads whether each song track is heard in the block about to play
    // (ADR-0222). A track that mute or solo keeps quiet, and that was mixed at
    // silence, stops running its sound, silenced once; one heard again
    // strikes the notes it holds and plays on from there.
    void settleSilence() noexcept {
        constexpr detail::TrackLevel kSilence{.left = 0.0f, .right = 0.0f};
        for (Track& track : tracks) {
            if (track.engine.metronome) {
                continue; // never kept quiet
            }
            track.audible = faders[track.engine.index].audible.load(std::memory_order_relaxed);
            const bool silent = !track.audible && track.applied == kSilence;
            if (silent != track.silent) {
                track.silent = silent;
                if (silent) {
                    track.engine.sound->reset();
                } else if (track.chases) {
                    track.held.strike(*track.engine.sound, !track.engine.programs.empty());
                }
            }
            // A sound may end the voices reset() silenced only as it renders
            // (FluidSynth does it in its next block), so a quiet track's sound
            // runs, unmixed and fed no events, until it has none left.
            track.runs = !track.silent || (track.runs && track.engine.sound->activeVoices() > 0);
        }
    }

    // Silences every sound at once, letting their notes go, and every
    // effect's tail.
    void reset() noexcept {
        silenceSounds();
        for (Track& track : tracks) {
            track.engine.sleepEffects();
        }
        buses->sleep();
    }

    // Silences every sound at once, letting their notes go: a song taken in
    // place of another, whose rigs and chains ring on where it kept them
    // (ADR-0410) and are asleep where they are new.
    void silenceSounds() noexcept {
        for (Track& track : tracks) {
            track.engine.sound->reset();
            track.held.clear();
        }
    }

    // Releases every note, to ring out.
    void release() noexcept {
        for (Track& track : tracks) {
            track.engine.sound->releaseAll();
            track.held.clear();
        }
    }

    // Points every track at the first event at or after `frame`, on the
    // program in force there.
    void seat(std::int64_t frame) noexcept {
        for (Track& track : tracks) {
            track.seat(frame);
        }
    }
};

struct Player::RecordingSlot {
    std::shared_ptr<RecordingStream> stream;
    std::unique_ptr<RecordingPlayback> playback;
    std::vector<float> left;
    std::vector<float> right;
};

struct Player::InstrumentPreview {
    struct Event {
        std::int64_t frame = 0;
        int key = 60;
        int velocity = 90;
        std::int64_t offFrame = 0;
    };

    std::unique_ptr<TrackSound> sound;
    std::vector<Event> events;
    std::size_t nextEvent = 0;
    std::array<std::int64_t, 128> noteOffFrame{};
    std::int64_t frame = 0;
    std::int64_t endFrame = 0;
    std::vector<float> left;
    std::vector<float> right;
};

namespace {

inline Player::RecordingSlot* clearRecordingSentinel() noexcept {
    return reinterpret_cast<Player::RecordingSlot*>(std::uintptr_t{1});
}

inline Player::InstrumentPreview* clearInstrumentPreviewSentinel() noexcept {
    return reinterpret_cast<Player::InstrumentPreview*>(std::uintptr_t{1});
}

} // namespace

Player::Player(double sampleRate, std::size_t maxBlockFrames)
    : sampleRate_(sampleRate), maxBlockFrames_(std::max<std::size_t>(maxBlockFrames, 1)),
      bank_(builtinBank()),
      meters_(std::make_shared<detail::MeterTaps>(sampleRate_, maxBlockFrames_)) {}

std::optional<Meter> Player::meter(MeterPoint point) {
    return detail::MeterTaps::meter(meters_, point);
}

void Player::setSoundBank(std::shared_ptr<const SoundBank> bank) {
    // The sounds kept stay: the next load keeps those the new bank makes
    // the same (SoundBank::source()).
    bank_ = bank ? std::move(bank) : builtinBank();
    // A probe is of the bank it asked.
    levels_->forget();
}

std::vector<RigClips> Player::rigClips() const {
    std::vector<RigClips> out;
    for (std::size_t t = 0; t < kept_.size(); ++t) {
        detail::TrackRigs::clips(kept_[t].rigs, t, out);
    }
    return out;
}

void Player::resetRigClips(std::size_t track, core::RigId rig,
                           std::optional<core::RigBlockId> only) noexcept {
    if (track >= kept_.size()) {
        return;
    }
    for (const detail::PlayedRig& played : kept_[track].rigs) {
        if (played.id == rig) {
            played.rig->resetClips(only);
        }
    }
}

std::vector<RigLevel> Player::rigLevels() const {
    std::vector<RigLevel> out;
    for (std::size_t t = 0; t < kept_.size(); ++t) {
        for (const detail::PlayedRig& played : kept_[t].rigs) {
            out.push_back({.track = t,
                           .rig = played.id,
                           .probe = kept_[t].level,
                           .trimDb = played.rig->trim()});
        }
    }
    return out;
}

void Player::setCostStore(std::shared_ptr<const CostStore> costs, double budget) {
    costs_ = std::move(costs);
    rigBudget_ = budget;
}

void Player::setCaptureSource(std::shared_ptr<const CaptureSource> captures) {
    captures_ = std::move(captures);
}

Player::~Player() {
    delete current_;
    delete pending_.load();
    delete retired_.load();
    delete atLoop_.load();
    delete currentRecording_;
    if (RecordingSlot* pendingRec = pendingRecording_.load();
        pendingRec != nullptr && pendingRec != clearRecordingSentinel()) {
        delete pendingRec;
    }
    if (RecordingSlot* retiredRec = retiredRecording_.load();
        retiredRec != nullptr && retiredRec != clearRecordingSentinel()) {
        delete retiredRec;
    }
    delete currentInstrumentPreview_;
    if (InstrumentPreview* pendingPreview = pendingInstrumentPreview_.load();
        pendingPreview != nullptr && pendingPreview != clearInstrumentPreviewSentinel()) {
        delete pendingPreview;
    }
    if (InstrumentPreview* retiredPreview = retiredInstrumentPreview_.load();
        retiredPreview != nullptr && retiredPreview != clearInstrumentPreviewSentinel()) {
        delete retiredPreview;
    }
}

namespace {

constexpr std::uint64_t kPlaying = 1;
constexpr std::uint64_t kCountingIn = 2;
constexpr std::uint64_t kTransportFlags = kPlaying | kCountingIn;
constexpr std::uint64_t kGenerationStep = 4;
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);

// A loop from `from` to `to` seconds of a song of `duration`, as two 32-bit
// frames at `rate`, from in the high half; 0 for none.
std::uint64_t loopFrames(double from, double to, double duration, double rate) noexcept {
    const auto frame = [&](double seconds) {
        constexpr auto kMax = static_cast<double>(std::numeric_limits<std::uint32_t>::max());
        return static_cast<std::uint64_t>(std::min(
            std::llround(std::clamp(seconds, 0.0, duration) * rate), static_cast<long long>(kMax)));
    };
    const std::uint64_t a = frame(from);
    const std::uint64_t b = frame(to);
    return b > a ? (a << 32U) | b : 0;
}

} // namespace

struct PreparedSong::Parts {
    std::unique_ptr<Player::Loaded> loaded;
    std::vector<Player::KeptSound> kept;
    std::shared_ptr<const detail::Buses> buses; // the loaded song's
    double duration = 0.0;
    double sampleRate = 0.0;
};

PreparedSong::PreparedSong(std::unique_ptr<Parts> parts) : parts_(std::move(parts)) {}
PreparedSong::PreparedSong(PreparedSong&&) noexcept = default;
PreparedSong& PreparedSong::operator=(PreparedSong&&) noexcept = default;
PreparedSong::~PreparedSong() = default;

namespace {

// Prepares `song` as load() does for a player at `sampleRate` that keeps the
// sounds `keptBefore` and the effects of the buses `busesBefore` (null for
// none), getting new sounds from `bank`. Runs on any thread.
PreparedSong::Parts prepareSong(const std::vector<Player::KeptSound>& keptBefore,
                                const std::shared_ptr<const detail::Buses>& busesBefore,
                                const std::shared_ptr<const SoundBank>& bank,
                                const std::shared_ptr<const CaptureSource>& captures,
                                const std::shared_ptr<const CostStore>& costs, double rigBudget,
                                const std::shared_ptr<InputLevels>& levels, double sampleRate,
                                std::size_t maxBlockFrames, const core::Song& song,
                                const Sequence& sequence) {
    const std::size_t tracks = song.trackCount();
    auto loaded = std::make_unique<Player::Loaded>(tracks, sampleRate, maxBlockFrames);
    // Each song track's, empty for one with nothing to play: its sound is
    // made once it has something to play.
    std::vector<Player::KeptSound> kept(tracks);
    // Whether each song track kept its sound, and with it may keep its rig
    // and chain (ADR-0410).
    std::vector<bool> keptSound(tracks, false);
    // Whether each song track plays the same sound but for its layers, so
    // that its rigs lend the blocks a change leaves in place (Rig::keep()).
    std::vector<bool> lends(tracks, false);
    // The size each automatic capture plays, decided here, with the song,
    // never on the audio thread (ADR-0410, section 12).
    const CaptureChoices choices =
        chooseCaptureSizes(song, sampleRate, costs.get(), rigBudget, false);
    detail::EngineTracks made = detail::makeTracks(
        song, sequence,
        {.sampleRate = sampleRate,
         .blockFrames = maxBlockFrames,
         .captures = captures.get(),
         .captureChoices = &choices,
         .inputGain =
             [&](std::size_t t, const core::Instrument& instrument,
                 const std::vector<int>& programs) {
                 kept[t].level = levels->of(*bank, instrument, programs);
                 return kept[t].level.gain;
             }},
        [&](std::size_t t, const core::Instrument& instrument, const std::vector<int>& programs) {
            std::vector<const void*> sources = detail::sourcesOf(*bank, instrument, programs);
            const core::Rig* rig = detail::playedRig(song.track(t));
            const bool driven = rig == nullptr;
            detail::TrackLayers layers = detail::trackLayersOf(song.track(t), &sequence, t);
            lends[t] = t < keptBefore.size() &&
                       keptBefore[t].sameSound(instrument, programs, sources, driven);
            if (t < keptBefore.size() &&
                keptBefore[t].fits(instrument, programs, sources, driven, layers)) {
                kept[t] = keptBefore[t];
                kept[t].bank = bank; // lets the bank before go
                if (kept[t].layered != nullptr) {
                    // Its levels and the pedal's position by hand, as atomics.
                    kept[t].layered->take(layers);
                }
                kept[t].layers = std::move(layers);
                keptSound[t] = true;
            } else {
                std::unique_ptr<TrackSound> sound = detail::layeredSoundFor(
                    *bank, instrument, programs, sampleRate, driven, layers);
                auto* layered = dynamic_cast<detail::LayeredSound*>(sound.get());
                kept[t] = {.instrument = instrument,
                           .sound = std::move(sound),
                           .bank = bank,
                           .programs = programs,
                           .sources = std::move(sources),
                           .driven = driven,
                           .layers = std::move(layers),
                           .layered = layered};
            }
            return kept[t].sound;
        },
        [&](std::size_t t, const TrackSound& sound) {
            // Kept as they are where the edit left them alone: the audio
            // thread may be running them, and only atomics change here.
            detail::KeptEffects effects;
            if (!keptSound[t]) {
                // Its sound made anew for other layers, its rigs and chain
                // lend the effects a change of their structure leaves in place.
                if (lends[t]) {
                    effects.donors = keptBefore[t].rigs;
                    effects.chainDonor = keptBefore[t].chain;
                }
                return effects;
            }
            const core::Track& track = song.track(t);
            const Player::KeptSound& before = keptBefore[t];
            if (before.chain &&
                before.chain->carries(track.effects(),
                                      sequence.effectLanes(core::ChainPlace::ofTrack(t)),
                                      sequence.tempi())) {
                before.chain->update(track.effects());
                effects.chain = before.chain;
            } else {
                // Made anew, it keeps the effects the change left in place.
                effects.chainDonor = before.chain;
            }
            // Each rig it played and plays still, by identifier (ADR-0432).
            const std::int64_t early = detail::latencyOf(track, sampleRate, false, captures.get());
            for (const detail::PlayedRig& was : before.rigs) {
                const auto r = static_cast<std::size_t>(
                    std::ranges::find(track.rigs(), was.id, &core::Rig::id) - track.rigs().begin());
                if (r == track.rigs().size()) {
                    continue;
                }
                const core::Rig& rig = track.rigs()[r];
                if (was.rig->carries(
                        rig, sound.stereo(), sequence.tempi(),
                        {.notes = sequence.scoreLane(t, core::LaneSource::Notes),
                         .wah = sequence.scoreLane(t, core::LaneSource::Wah),
                         .whammyBar = sequence.scoreLane(t, core::LaneSource::WhammyBar),
                         .motion = sequence.rigMotion(t, rig.id),
                         .early = early,
                         .sizes = choices.of(t, r)})) {
                    // Its cabinets take the responses their files now make,
                    // crossfaded in (ADR-0410, section 10).
                    was.rig->offerResponses(rig);
                    was.rig->update(rig);
                    effects.rigs.push_back(was);
                } else {
                    effects.donors.push_back(was);
                }
            }
            return effects;
        });
    for (const detail::EngineTrack& engine : made.tracks) {
        if (!engine.metronome) {
            kept[engine.index].rigs.clear();
            if (engine.rigs) {
                const std::span<const detail::PlayedRig> rigs = engine.rigs->rigs();
                kept[engine.index].rigs.assign(rigs.begin(), rigs.end());
            }
            kept[engine.index].chain = engine.chain;
        }
    }
    loaded->headroom = made.headroom;
    loaded->endFrame = made.endFrame;
    loaded->sequenceSpeed = sequence.speed();
    loaded->left.assign(maxBlockFrames, 0.0f);
    loaded->right.assign(maxBlockFrames, 0.0f);
    // Made from those played before: the effects an edit left in place ring
    // on, and the clicks on their way past the master go on (ADR-0340).
    loaded->buses = std::make_shared<detail::Buses>(song, sequence, sampleRate, maxBlockFrames,
                                                    busesBefore.get());
    for (std::size_t t = 0; t < tracks; ++t) {
        loaded->setFader(t, song.track(t).mix(), song.audible(t));
        loaded->setSends(t, song.track(t).sends());
    }
    // Each chain by where it is, with its effects' identifiers.
    loaded->chains.resize(tracks + core::kEnumCount<core::Bus>);
    for (std::size_t t = 0; t < tracks; ++t) {
        loaded->chains[t].name(song.track(t).effects());
    }
    for (const detail::EngineTrack& engine : made.tracks) {
        if (!engine.metronome) {
            loaded->chains[engine.index].chain = engine.chain.get();
        }
    }
    for (std::size_t b = 0; b < core::kEnumCount<core::Bus>; ++b) {
        const auto bus = static_cast<core::Bus>(b);
        Player::Loaded::NamedChain& named = loaded->chains[tracks + b];
        named.chain = &loaded->buses->chain(bus);
        named.name(song.effects(core::ChainPlace::ofBus(bus)));
        if (named.chain->size() != named.count) {
            named.count = 0; // a bus not used holds no effect to hear
        }
    }
    loaded->tracks.reserve(made.tracks.size());
    for (detail::EngineTrack& engine : made.tracks) {
        Player::Loaded::Track& added = loaded->tracks.emplace_back();
        if (engine.metronome) {
            added.applied = detail::kMetronomeLevel;
        } else {
            const std::size_t t = engine.index;
            const core::TrackMix& mix = song.track(t).mix();
            const core::Instrument& instrument = song.track(t).instrument();
            added.applied = engine.levelAt(0, sampleRate, mix, song.audible(t), made.headroom);
            const core::TrackSends& sends = song.track(t).sends();
            added.heard = {
                .volume = mix.volume,
                .pan = mix.pan,
                .audible = song.audible(t),
                .sends = {detail::sendGain(sends.reverb), detail::sendGain(sends.delay)}};
            for (std::size_t b = 0; b < added.sentAt.size(); ++b) {
                added.sentAt[b] = engine.sendGainAt(b, 0, sampleRate, added.heard.sends[b]);
            }
            added.held.setProgram(instrument.midiProgram);
            // A drum hit struck late would sound off the beat (ADR-0222).
            added.chases = instrument.kind != core::InstrumentKind::Percussion;
        }
        added.engine = std::move(engine);
    }
    std::shared_ptr<const detail::Buses> buses = loaded->buses;
    return {.loaded = std::move(loaded),
            .kept = std::move(kept),
            .buses = std::move(buses),
            .duration = sequence.duration(),
            .sampleRate = sampleRate};
}

} // namespace

void Player::load(const core::Song& song, const Sequence& sequence) {
    publish(PreparedSong(std::make_unique<PreparedSong::Parts>(
        prepareSong(kept_, keptBuses_, bank_, captures_, costs_, rigBudget_, levels_, sampleRate_,
                    maxBlockFrames_, song, sequence))));
}

std::function<PreparedSong(const core::Song&, const Sequence&)> Player::preparer() const {
    // Copies of what the player holds now: the sounds and the buses are
    // shared, never changed by the worker but through atomics.
    return [kept = kept_, buses = keptBuses_, bank = bank_, captures = captures_, costs = costs_,
            budget = rigBudget_, levels = levels_, sampleRate = sampleRate_,
            maxBlockFrames = maxBlockFrames_](const core::Song& song, const Sequence& sequence) {
        return PreparedSong(std::make_unique<PreparedSong::Parts>(
            prepareSong(kept, buses, bank, captures, costs, budget, levels, sampleRate,
                        maxBlockFrames, song, sequence)));
    };
}

bool Player::publish(PreparedSong song) {
    if (!song.parts_ || song.parts_->sampleRate != sampleRate_) {
        return false;
    }
    PreparedSong::Parts& parts = *song.parts_;
    settleAtLoop(true); // this song replaces it too
    kept_ = std::move(parts.kept);
    keptBuses_ = std::move(parts.buses);
    duration_ = parts.duration;
    tidy();
    latest_ = parts.loaded.get();
    measureIn(*latest_);
    holdAllIn(*latest_);
    // A song the audio thread has not taken yet is replaced. The release
    // publishes the levels stored in the song with it.
    delete pending_.exchange(parts.loaded.release(), std::memory_order_acq_rel);
    return true;
}

bool Player::publishAtLoop(PreparedSong song, double from, double to) {
    if (!song.parts_ || song.parts_->sampleRate != sampleRate_) {
        return false;
    }
    PreparedSong::Parts& parts = *song.parts_;
    const std::uint64_t loop = loopFrames(from, to, parts.duration, sampleRate_);
    if (loop == 0) {
        return false;
    }
    parts.loaded->loop = loop;
    measureIn(*parts.loaded);
    holdAllIn(*parts.loaded);
    kept_ = std::move(parts.kept);
    keptBuses_ = std::move(parts.buses);
    tidy();
    Loaded* handed = parts.loaded.release();
    // The loop's frames are published with the song. One handed over before
    // and not taken is replaced; one taken plays now.
    if (Loaded* before = atLoop_.exchange(handed, std::memory_order_acq_rel)) {
        delete before;
    } else if (atLoopLatest_ != nullptr) {
        latest_ = atLoopLatest_;
        duration_ = atLoopDuration_;
        tookAtLoop_ = true;
    }
    atLoopLatest_ = handed;
    atLoopDuration_ = parts.duration;
    return true;
}

void Player::settleAtLoop(bool drop) noexcept {
    if (atLoopLatest_ == nullptr) {
        return;
    }
    if (drop) {
        if (Loaded* back = atLoop_.exchange(nullptr, std::memory_order_acq_rel)) {
            delete back;
            atLoopLatest_ = nullptr;
            return;
        }
    } else if (atLoop_.load(std::memory_order_acquire) != nullptr) {
        return; // still waiting
    }
    latest_ = atLoopLatest_;
    duration_ = atLoopDuration_;
    atLoopLatest_ = nullptr;
    tookAtLoop_ = true;
}

Player::AtLoop Player::atLoop() noexcept {
    settleAtLoop(false);
    if (tookAtLoop_) {
        tookAtLoop_ = false;
        return AtLoop::Taken;
    }
    return atLoopLatest_ != nullptr ? AtLoop::Waiting : AtLoop::None;
}

Player::AtLoop Player::dropAtLoop() noexcept {
    settleAtLoop(true);
    return atLoop();
}

std::uint64_t Player::loopPasses() const noexcept {
    return loopPasses_.load(std::memory_order_acquire);
}

void Player::updateMix(const core::Song& song) noexcept {
    // The song handed over for the loop's next pass hears it too.
    for (Loaded* loaded : {latest_, atLoopLatest_}) {
        if (loaded == nullptr || song.trackCount() != loaded->songTracks) {
            continue;
        }
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            loaded->setFader(t, song.track(t).mix(), song.audible(t));
        }
    }
}

void Player::updateMix(std::span<const core::TrackMix> mixes) noexcept {
    const bool anySolo =
        std::ranges::any_of(mixes, [](const core::TrackMix& mix) { return mix.solo; });
    for (Loaded* loaded : {latest_, atLoopLatest_}) {
        if (loaded == nullptr || mixes.size() != loaded->songTracks) {
            continue;
        }
        for (std::size_t t = 0; t < mixes.size(); ++t) {
            loaded->setFader(t, mixes[t], mixes[t].audible(anySolo));
        }
    }
}

namespace {

// The rig of identifier `rig` that song track `track` plays in `loaded`.
template <typename Loaded>
Rig* playedRigIn(Loaded* loaded, std::size_t track, core::RigId rig) noexcept {
    if (loaded == nullptr) {
        return nullptr;
    }
    for (auto& played : loaded->tracks) {
        if (played.engine.index != track || !played.engine.rigs || played.engine.metronome) {
            continue;
        }
        for (const detail::PlayedRig& one : played.engine.rigs->rigs()) {
            if (one.id == rig) {
                return one.rig.get();
            }
        }
    }
    return nullptr;
}

} // namespace

void Player::measureRig(std::size_t track, core::RigId rig, bool on) {
    const std::pair<std::size_t, core::RigId> key{track, rig};
    std::erase(measured_, key);
    if (on) {
        measured_.push_back(key);
    }
    for (Loaded* loaded : {latest_, atLoopLatest_}) {
        if (Rig* played = playedRigIn(loaded, track, rig)) {
            played->measure(on);
        }
    }
}

void Player::measureIn(Loaded& loaded) const {
    for (const auto& [track, rig] : measured_) {
        if (Rig* played = playedRigIn(&loaded, track, rig)) {
            played->measure(true);
        }
    }
}

MeasuredRig Player::rigCosts(std::size_t track, core::RigId rig) {
    Rig* played = playedRigIn(latest_, track, rig);
    return played != nullptr ? played->takeCosts() : MeasuredRig{};
}

bool Player::holdIn(Loaded& loaded, const HeldKnob& held, bool on) noexcept {
    const RigKnob& knob = held.knob;
    const auto found = std::ranges::find_if(loaded.tracks, [&](const Loaded::Track& track) {
        return !track.engine.metronome && track.engine.index == knob.track;
    });
    Rig* rig = playedRigIn(&loaded, knob.track, knob.rig);
    if (rig == nullptr || found == loaded.tracks.end()) {
        return false;
    }
    if (knob.of == RigKnob::Of::Trim) {
        rig->holdTrim(on ? std::optional(held.trim) : std::nullopt);
        return true;
    }
    auto* layered = dynamic_cast<detail::LayeredSound*>(found->engine.sound.get());
    bool heard = false;
    for (const HeldKnob::Value& one : held.values) {
        switch (one.where) {
        case HeldKnob::Where::Rig:
            heard =
                rig->hold(one.block, one.parameter, on ? std::optional(one.value) : std::nullopt) ||
                heard;
            break;
        case HeldKnob::Where::Pedal:
            // In percent, as the parameter; the sound's pedal goes from 0 to 1.
            heard = (layered != nullptr &&
                     layered->holdPosition(knob.rig,
                                           on ? std::optional(one.value / 100.0) : std::nullopt)) ||
                    heard;
            break;
        case HeldKnob::Where::Level:
            if (!on && layered != nullptr) {
                layered->letGoLevels(knob.rig);
            }
            break;
        }
    }
    return heard;
}

bool Player::holdLevelIn(Loaded& loaded, const RigKnob& knob,
                         const detail::TrackLayers& layers) noexcept {
    return std::ranges::any_of(loaded.tracks, [&](const Loaded::Track& track) {
        if (track.engine.metronome || track.engine.index != knob.track) {
            return false;
        }
        auto* layered = dynamic_cast<detail::LayeredSound*>(track.engine.sound.get());
        return layered != nullptr && layered->holdLevels(knob.rig, layers);
    });
}

void Player::holdAllIn(Loaded& loaded) const noexcept {
    for (const HeldKnob& held : heldKnobs_) {
        if (!held.ending) {
            static_cast<void>(holdIn(loaded, held, true));
        }
    }
}

bool Player::previewRig(const core::Song& song, const RigKnob& knob, double value) {
    if (knob.track >= song.trackCount()) {
        return false;
    }
    const core::Track& track = song.track(knob.track);
    const core::Rig* rig = core::findRig(track.rigs(), knob.rig);
    if (rig == nullptr) {
        return false;
    }
    HeldKnob made{.knob = knob};
    const auto whereOf = [](core::EffectKind kind, std::size_t parameter) {
        if (!core::madeAtSource(kind)) {
            return HeldKnob::Where::Rig;
        }
        return kind == core::EffectKind::Whammy && parameter == core::WhammyParameter::kPosition
                   ? HeldKnob::Where::Pedal
                   : HeldKnob::Where::Level;
    };
    std::optional<detail::TrackLayers> layers; // what a level of them makes
    switch (knob.of) {
    case RigKnob::Of::Trim:
        // Written so that NaN fails too.
        if (!(std::abs(value) <= core::kMaxRigTrim)) {
            return false;
        }
        made.trim = value;
        break;
    case RigKnob::Of::Macro: {
        const auto macro = std::ranges::find_if(rig->macros, [&](const core::RigMacro& one) {
            return std::size_t{one.slot} == knob.place;
        });
        if (macro == rig->macros.end() || !(value >= 0.0 && value <= 1.0)) {
            return false;
        }
        // What core answers for a macro there, as its lane would say it.
        const std::array<core::RigMacroLaneValue, 1> there{
            {{.macro = macro->slot, .value = value}}};
        for (const core::MacroTarget& target : macro->targets) {
            if (const std::optional<std::size_t> b = rig->indexOf(target.block)) {
                made.values.push_back(
                    {.where = whereOf(rig->blocks[*b].effect.kind, target.parameter),
                     .block = target.block,
                     .parameter = target.parameter,
                     .value = core::rigValue(*rig, *b, target.parameter, {.macroLanes = there})});
            }
        }
        break;
    }
    case RigKnob::Of::Block: {
        const std::optional<std::size_t> b = rig->indexOf(knob.block);
        if (!b) {
            return false;
        }
        const core::EffectKind kind = rig->blocks[*b].effect.kind;
        const std::span<const core::EffectParameter> parameters = core::effectParameters(kind);
        if (knob.place >= parameters.size() || !parameters[knob.place].allows(value)) {
            return false;
        }
        const HeldKnob::Where where = whereOf(kind, knob.place);
        if (where == HeldKnob::Where::Rig && !Rig::holdable(kind, knob.place)) {
            return false;
        }
        if (where == HeldKnob::Where::Level) {
            std::vector<core::Rig> rigs = track.rigs();
            core::Rig& edited = *std::ranges::find(rigs, knob.rig, &core::Rig::id);
            edited.blocks[*b].effect.values[knob.place] = value;
            layers = detail::trackLayersOf(rigs, track.rigChanges());
        }
        made.values.push_back(
            {.where = where, .block = knob.block, .parameter = knob.place, .value = value});
        break;
    }
    }
    bool heard = false;
    // The song handed over for the loop's next pass hears it too.
    for (Loaded* loaded : {latest_, atLoopLatest_}) {
        if (loaded == nullptr) {
            continue;
        }
        const bool here =
            layers ? holdLevelIn(*loaded, knob, *layers) : holdIn(*loaded, made, true);
        heard = heard || here;
    }
    if (layers && !heard) {
        return false; // another shape of layers: a load's
    }
    const auto before = std::ranges::find(heldKnobs_, knob, &HeldKnob::knob);
    if (before == heldKnobs_.end()) {
        heldKnobs_.push_back(std::move(made));
        return heard;
    }
    // What a macro edited while it is held no longer drives is let go.
    std::erase_if(before->values, [&](const HeldKnob::Value& was) {
        return std::ranges::any_of(made.values, [&](const HeldKnob::Value& now) {
            return now.block == was.block && now.parameter == was.parameter;
        });
    });
    letGo(*before);
    *before = std::move(made);
    return heard;
}

void Player::letGo(const HeldKnob& held) noexcept {
    if (held.knob.of != RigKnob::Of::Trim && held.values.empty()) {
        return;
    }
    for (Loaded* loaded : {latest_, atLoopLatest_}) {
        if (loaded != nullptr) {
            static_cast<void>(holdIn(*loaded, held, false));
        }
    }
}

void Player::endRigPreview(const RigKnob& knob) {
    const auto held = std::ranges::find(heldKnobs_, knob, &HeldKnob::knob);
    if (held != heldKnobs_.end()) {
        held->ending = true;
        settleHeld();
    }
}

void Player::endRigPreviews() {
    for (HeldKnob& held : heldKnobs_) {
        held.ending = true;
    }
    settleHeld();
}

void Player::settleHeld() noexcept {
    // The song playing still has the values from before the edit: what is
    // held falls back once the audio thread runs the song with them.
    if (heldKnobs_.empty() || pending_.load(std::memory_order_acquire) != nullptr) {
        return;
    }
    std::erase_if(heldKnobs_, [this](const HeldKnob& held) {
        if (held.ending) {
            letGo(held);
        }
        return held.ending;
    });
}

bool Player::updateEffects(const core::Song& song) noexcept {
    settleHeld(); // a paused transport may not tidy()
    // The song handed over for the loop's next pass hears them too; neither
    // takes them unless both do.
    for (const Loaded* loaded : {latest_, atLoopLatest_}) {
        if (loaded != nullptr && !loaded->effectsFit(song)) {
            return false;
        }
    }
    for (Loaded* loaded : {latest_, atLoopLatest_}) {
        if (loaded != nullptr) {
            loaded->updateEffects(song);
        }
    }
    return true;
}

bool Player::previewEffect(const core::ChainPlace& place, core::EffectId id, std::size_t parameter,
                           double value) noexcept {
    bool heard = false;
    // The song handed over for the loop's next pass hears it too.
    for (Loaded* loaded : {latest_, atLoopLatest_}) {
        const Loaded::NamedChain* named = loaded != nullptr ? loaded->chainAt(place) : nullptr;
        if (named == nullptr || named->chain == nullptr || id == 0) {
            continue;
        }
        const auto ids = std::span(named->ids).first(named->count);
        const auto found = std::ranges::find(ids, id);
        if (found == ids.end() ||
            static_cast<std::size_t>(found - ids.begin()) >= named->chain->size()) {
            continue;
        }
        const auto effect = static_cast<std::size_t>(found - ids.begin());
        const std::span<const core::EffectParameter> parameters =
            core::effectParameters(named->chain->kind(effect));
        if (parameter >= parameters.size() || !parameters[parameter].allows(value)) {
            return false;
        }
        named->chain->setValue(effect, parameter, value);
        heard = true;
    }
    return heard;
}

bool Player::soloEffect(const core::ChainPlace& place, core::EffectId id,
                        std::optional<std::size_t> part) noexcept {
    bool heard = false;
    for (Loaded* loaded : {latest_, atLoopLatest_}) {
        const Loaded::NamedChain* named = loaded != nullptr ? loaded->chainAt(place) : nullptr;
        if (named == nullptr || named->chain == nullptr || id == 0) {
            continue;
        }
        const auto ids = std::span(named->ids).first(named->count);
        const auto found = std::ranges::find(ids, id);
        const auto effect = static_cast<std::size_t>(found - ids.begin());
        if (found == ids.end() || effect >= named->chain->size()) {
            continue;
        }
        named->chain->solo(effect, part.value_or(EffectChain::kNoSolo));
        heard = true;
    }
    return heard;
}

std::size_t Player::effectIds(const core::ChainPlace& place,
                              std::span<core::EffectId> ids) const noexcept {
    const Loaded::NamedChain* named = latest_ != nullptr ? latest_->chainAt(place) : nullptr;
    if (named == nullptr) {
        return 0;
    }
    const std::size_t given = std::min(named->count, ids.size());
    std::copy_n(named->ids.begin(), given, ids.begin());
    return named->count;
}

void Player::play() noexcept {
    start(0, 0);
}

void Player::play(const CountIn& countIn) noexcept {
    start(countIn.clicks, std::llround(std::max(countIn.interval, 0.0) * sampleRate_));
}

void Player::start(int clicks, std::int64_t interval) noexcept {
    const std::uint64_t before = transport_.load(std::memory_order_acquire);
    if ((before & kPlaying) != 0) {
        return;
    }
    if (position() >= duration_) {
        seek(0.0);
    }
    const bool counting = clicks > 0 && interval > 0;
    if (counting) {
        countInClicks_.store(clicks, std::memory_order_release);
        countInInterval_.store(interval, std::memory_order_release);
    }
    const std::uint64_t generation = (before & ~kTransportFlags) + kGenerationStep;
    transport_.store(generation | kPlaying | (counting ? kCountingIn : 0),
                     std::memory_order_release);
}

void Player::pause() noexcept {
    transport_.fetch_and(~kTransportFlags, std::memory_order_release);
}

void Player::setRecording(std::shared_ptr<RecordingStream> stream, RecordingSyncMap syncMap,
                          double volume, bool muted, double referenceA4Hz) {
    if (!stream) {
        clearRecording();
        return;
    }
    tidy();
    const RecordingInfo info = stream->info();
    const double sourceRate =
        (info.sampleRate >= kMinRecordingSampleRate && info.sampleRate <= kMaxRecordingSampleRate)
            ? static_cast<double>(info.sampleRate)
            : sampleRate_;
    const std::uint16_t sourceChannels =
        (info.channels >= 1 && info.channels <= kMaxRecordingChannels) ? info.channels : 2;
    const std::size_t stretchOut = std::max(maxBlockFrames_, kDefaultMaxStretchOutputFrames);
    const std::size_t stretchIn = std::max(kDefaultMaxStretchInputFrames, stretchOut * 4U);
    RecordingPlaybackConfig config{
        .outputSampleRate = sampleRate_,
        .sourceSampleRate = sourceRate,
        .sourceChannels = sourceChannels,
        .sourceFrames = info.frames,
        .maxOutputFrames = stretchOut,
        .maxInputFrames = stretchIn,
        .volume = volume,
        .muted = muted,
        .referenceA4Hz = referenceA4Hz,
    };
    auto slot = std::make_unique<RecordingSlot>();
    slot->stream = std::move(stream);
    slot->playback = std::make_unique<RecordingPlayback>(config);
    slot->playback->setSyncMap(std::move(syncMap));
    slot->left.assign(maxBlockFrames_, 0.0f);
    slot->right.assign(maxBlockFrames_, 0.0f);

    latestRecording_ = slot.get();
    hasRecording_.store(true, std::memory_order_release);

    RecordingSlot* replaced = pendingRecording_.exchange(slot.release(), std::memory_order_acq_rel);
    if (replaced != nullptr && replaced != clearRecordingSentinel()) {
        delete replaced;
    }
}

void Player::clearRecording() noexcept {
    tidy();
    latestRecording_ = nullptr;
    hasRecording_.store(false, std::memory_order_release);
    RecordingSlot* replaced =
        pendingRecording_.exchange(clearRecordingSentinel(), std::memory_order_acq_rel);
    if (replaced != nullptr && replaced != clearRecordingSentinel()) {
        delete replaced;
    }
}

void Player::setRecordingSyncMap(RecordingSyncMap syncMap) {
    if (latestRecording_ != nullptr && latestRecording_->playback) {
        latestRecording_->playback->setSyncMap(std::move(syncMap));
    }
}

// The playback's setters are lock-free from any thread, and the slot attached
// last stays alive while the control thread points at it: they are reached
// directly, at once, whether or not the audio thread has taken the slot yet
// (ADR-0409).
void Player::setRecordingVolume(double volume) noexcept {
    if (latestRecording_ != nullptr) {
        latestRecording_->playback->setVolume(volume);
    }
}

void Player::setRecordingMuted(bool muted) noexcept {
    if (latestRecording_ != nullptr) {
        latestRecording_->playback->setMuted(muted);
    }
}

void Player::setRecordingReferenceA4Hz(double hz) noexcept {
    if (latestRecording_ != nullptr) {
        latestRecording_->playback->setReferenceA4Hz(hz);
    }
}

bool Player::hasRecording() const noexcept {
    return hasRecording_.load(std::memory_order_acquire);
}

bool Player::isCountingIn() const noexcept {
    return (transport_.load(std::memory_order_acquire) & kCountingIn) != 0;
}

void Player::setMasterVolume(double volume) noexcept {
    masterVolume_.store(std::clamp(volume, 0.0, 1.0), std::memory_order_relaxed);
}

double Player::masterVolume() const noexcept {
    return masterVolume_.load(std::memory_order_relaxed);
}

void Player::setLoop(double from, double to) noexcept {
    loop_.store(loopFrames(from, to, duration_, sampleRate_), std::memory_order_release);
}

void Player::seek(double seconds) noexcept {
    askedFor_ = std::clamp(seconds, 0.0, duration_);
    seekTo_.store(frameAt(askedFor_), std::memory_order_release);
}

std::int64_t Player::frameAt(double seconds) const noexcept {
    return std::llround(seconds * sampleRate_);
}

void Player::takeOver(const Player& other) noexcept {
    const double volume = other.masterVolume();
    masterVolume_.store(volume, std::memory_order_relaxed);
    masterGainNow_ = static_cast<float>(core::faderGain(volume, core::kMasterUnity));
    seek(other.position());
    // The loop in seconds, from the frames at the other player's rate.
    const std::uint64_t loop = other.loop_.load(std::memory_order_acquire);
    const auto seconds = [&](std::uint64_t frame) {
        return static_cast<double>(frame) / other.sampleRate_;
    };
    setLoop(seconds(loop >> 32U), seconds(loop & 0xFFFF'FFFFU));
    if (other.isPlaying()) {
        play();
    } else {
        pause();
    }
    // The knobs a hand holds stay held.
    try {
        heldKnobs_ = other.heldKnobs_;
    } catch (...) { // NOLINT(bugprone-empty-catch): held again at their next preview
    }
    if (latest_ != nullptr) {
        holdAllIn(*latest_);
    }
}

bool Player::isPlaying() const noexcept {
    return (transport_.load(std::memory_order_acquire) & kPlaying) != 0;
}

double Player::position() const noexcept {
    const std::int64_t asked = seekTo_.load(std::memory_order_acquire);
    const std::int64_t frame = asked >= 0 ? asked : position_.load(std::memory_order_acquire);
    // A moment is up to half a frame away from the frame it rounds to.
    for (const double moment : {duration_, askedFor_}) {
        if (frame == frameAt(moment)) {
            return moment;
        }
    }
    return static_cast<double>(frame) / sampleRate_;
}

void Player::tidy() noexcept {
    if (Loaded* retired = retired_.exchange(nullptr, std::memory_order_acq_rel)) {
        // A loop handover can retire latest_. Take the slot first so that
        // the handover that retired it is visible before updating the alias.
        settleAtLoop(false);
        delete retired;
    }
    settleHeld();
    if (RecordingSlot* retiredRec = retiredRecording_.exchange(nullptr, std::memory_order_acq_rel);
        retiredRec != nullptr && retiredRec != clearRecordingSentinel()) {
        delete retiredRec;
    }
    if (InstrumentPreview* retiredPreview =
            retiredInstrumentPreview_.exchange(nullptr, std::memory_order_acq_rel);
        retiredPreview != nullptr && retiredPreview != clearInstrumentPreviewSentinel()) {
        delete retiredPreview;
    }
}

void Player::previewDrum(int id, bool brushes) noexcept {
    if (id >= 0 && id < 128) {
        previewRequest_.store(id + (brushes ? 128 : 0), std::memory_order_relaxed);
    }
}

void Player::previewInstrument(const core::Instrument& instrument, std::span<const int> midiKeys) {
    tidy();
    const auto activeBank = bank_ ? bank_ : builtinBank();
    std::unique_ptr<TrackSound> sound = activeBank->sound(instrument, sampleRate_);
    if (!sound) {
        return;
    }
    auto slot = std::make_unique<InstrumentPreview>();
    slot->sound = std::move(sound);
    slot->noteOffFrame.fill(-1);
    slot->left.assign(maxBlockFrames_, 0.0f);
    slot->right.assign(maxBlockFrames_, 0.0f);

    const std::int64_t stepFrames =
        std::max<std::int64_t>(1, std::llround(sampleRate_ * (midiKeys.size() > 1 ? 0.11 : 0.0)));
    const std::int64_t noteDuration = std::max<std::int64_t>(1, std::llround(sampleRate_ * 0.75));
    const std::int64_t tailFrames = std::max<std::int64_t>(1, std::llround(sampleRate_ * 0.45));

    std::int64_t at = 0;
    for (const int rawKey : midiKeys) {
        if (rawKey < 0 || rawKey > 127) {
            continue;
        }
        slot->events.push_back(InstrumentPreview::Event{
            .frame = at,
            .key = rawKey,
            .velocity = 92,
            .offFrame = at + noteDuration,
        });
        slot->endFrame = std::max(slot->endFrame, at + noteDuration + tailFrames);
        at += stepFrames;
    }
    if (slot->events.empty()) {
        return;
    }
    instrumentPreviewActive_.store(true, std::memory_order_release);
    if (InstrumentPreview* replaced =
            pendingInstrumentPreview_.exchange(slot.release(), std::memory_order_acq_rel);
        replaced != nullptr && replaced != clearInstrumentPreviewSentinel()) {
        delete replaced;
    }
}

void Player::stopInstrumentPreview() noexcept {
    tidy();
    instrumentPreviewActive_.store(false, std::memory_order_release);
    if (InstrumentPreview* replaced = pendingInstrumentPreview_.exchange(
            clearInstrumentPreviewSentinel(), std::memory_order_acq_rel);
        replaced != nullptr && replaced != clearInstrumentPreviewSentinel()) {
        delete replaced;
    }
}

bool Player::isInstrumentPreviewActive() const noexcept {
    return instrumentPreviewActive_.load(std::memory_order_acquire);
}

void Player::playPhrase(std::vector<float> phrase) {
    const std::size_t index = phrases_.freeSlot();
    phrases_.slot(index) = std::move(phrase);
    phrases_.publish(index, ++phrasesAsked_);
    // What an earlier one held is let go, unless the audio thread still reads it.
    if (const std::size_t old = phrases_.freeSlot(); old != index) {
        phrases_.slot(old) = std::vector<float>();
    }
}

bool Player::isPhrasePlaying() const noexcept {
    return phraseEnded_.load(std::memory_order_acquire) < phrasesAsked_;
}

bool Player::renderPhrase(std::span<float> left, std::span<float> right, bool playing) noexcept {
    // A phrase cut short falls to nothing instead of stopping with a click.
    constexpr float kFade = 0.97F;
    constexpr float kSilence = 1e-4F;
    const auto phrase = phrases_.pin();
    if (phrase && phrase.generation() != phraseNow_) {
        phraseNow_ = phrase.generation();
        phraseFrame_ = 0;
    }
    const std::size_t length = phrase ? phrase->size() / 2 : 0;
    if (playing) {
        phraseFrame_ = length;
    }
    if (phraseFrame_ >= length && phraseLast_ == std::array<float, 2>{}) {
        phraseEnded_.store(phraseNow_, std::memory_order_release);
        return false;
    }
    const float gain = static_cast<float>(core::faderGain(masterVolume(), core::kMasterUnity));
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (phraseFrame_ < length) {
            phraseLast_ = {(*phrase)[2 * phraseFrame_] * gain,
                           (*phrase)[2 * phraseFrame_ + 1] * gain};
            ++phraseFrame_;
        } else {
            for (float& last : phraseLast_) {
                last = std::abs(last) < kSilence ? 0.0F : last * kFade;
            }
        }
        left[i] += phraseLast_[0];
        right[i] += phraseLast_[1];
    }
    return true;
}

void Player::render(std::span<float> left, std::span<float> right) noexcept {
    // Take a newly loaded song, once the control thread has freed the last
    // one let go of.
    if (retired_.load(std::memory_order_acquire) == nullptr) {
        if (Loaded* next = pending_.exchange(nullptr, std::memory_order_acq_rel)) {
            retired_.store(current_, std::memory_order_release);
            current_ = next;
            // Kept sounds still hold the notes of the song let go of; kept
            // rigs and chains ring on.
            current_->silenceSounds();
            current_->seat(frame_);
        }
    }
    if (retiredRecording_.load(std::memory_order_acquire) == nullptr) {
        if (RecordingSlot* nextRec =
                pendingRecording_.exchange(nullptr, std::memory_order_acq_rel)) {
            retiredRecording_.store(currentRecording_, std::memory_order_release);
            currentRecording_ = nextRec == clearRecordingSentinel() ? nullptr : nextRec;
            if (currentRecording_ != nullptr) {
                currentRecording_->playback->reset();
            }
        }
    }
    if (retiredInstrumentPreview_.load(std::memory_order_acquire) == nullptr) {
        if (InstrumentPreview* nextPreview =
                pendingInstrumentPreview_.exchange(nullptr, std::memory_order_acq_rel)) {
            if (currentInstrumentPreview_ != nullptr && currentInstrumentPreview_->sound) {
                currentInstrumentPreview_->sound->reset();
            }
            retiredInstrumentPreview_.store(currentInstrumentPreview_, std::memory_order_release);
            currentInstrumentPreview_ =
                nextPreview == clearInstrumentPreviewSentinel() ? nullptr : nextPreview;
        }
    }
    if (const std::int64_t asked = seekTo_.load(std::memory_order_acquire); asked >= 0) {
        frame_ = asked;
        // The new position is published before the seek counts as taken, so
        // that position() never reads the one from before it. A seek asked
        // for meanwhile stays for the next callback.
        position_.store(asked, std::memory_order_release);
        std::int64_t taken = asked;
        seekTo_.compare_exchange_strong(taken, -1, std::memory_order_acq_rel);
        if (current_ != nullptr) {
            current_->reset();
            current_->seat(frame_);
        }
    }
    std::uint64_t transport = transport_.load(std::memory_order_acquire);
    bool playing = (transport & kPlaying) != 0;
    const std::uint64_t generation = transport & ~kTransportFlags;
    const bool starting = playing && generation != startGeneration_;
    if (starting) {
        const bool counting = (transport & kCountingIn) != 0;
        const int clicks = counting ? countInClicks_.load(std::memory_order_acquire) : 0;
        const std::int64_t interval =
            counting ? countInInterval_.load(std::memory_order_acquire) : 0;
        // Reading either parameter of a newer start observes the pause
        // before it. In that case this callback defers the start.
        if (counting && transport_.load(std::memory_order_relaxed) != transport) {
            playing = false;
        } else {
            startGeneration_ = generation;
            clicks_ = clicks;
            interval_ = interval;
            countedIn_ = 0;
            countInEnd_ = current_ != nullptr ? static_cast<std::int64_t>(clicks_) * interval_ : 0;
        }
    }
    if (current_ != nullptr && wasPlaying_ && (!playing || starting)) {
        current_->release(); // includes a pause consumed together with a new start
    }
    if (!playing) {
        countInEnd_ = countedIn_; // a pause ends it
    }
    wasPlaying_ = playing;

    const std::size_t frames = std::min(left.size(), right.size());
    bool active = false;
    for (std::size_t done = 0; done < frames;) {
        const std::size_t n = std::min(frames - done, maxBlockFrames_);
        bool blockActive = false;
        done += renderBlock(left.subspan(done, n), right.subspan(done, n), transport, blockActive);
        active = active || blockActive;
    }
    if (previewRequest_.load(std::memory_order_relaxed) >= 0) {
        const auto request = previewRequest_.exchange(-1, std::memory_order_relaxed);
        if (!playing && request >= 0) {
            drumPreview_.strikeDrum(request % 128, 90,
                                    static_cast<float>(std::clamp(masterVolume(), 0.0, 1.0)), 0.0f,
                                    request >= 128);
            ringingPreview_ = true;
        }
    }
    if (ringingPreview_) {
        if (playing) {
            drumPreview_.reset();
        } else {
            drumPreview_.renderDrums(left.first(frames), right.first(frames));
            active = true;
        }
        ringingPreview_ = drumPreview_.activeVoices() != 0;
    }
    if (currentInstrumentPreview_ != nullptr) {
        if (playing) {
            if (currentInstrumentPreview_->sound) {
                currentInstrumentPreview_->sound->reset();
            }
            if (retiredInstrumentPreview_.load(std::memory_order_acquire) == nullptr) {
                retiredInstrumentPreview_.store(currentInstrumentPreview_,
                                                std::memory_order_release);
                currentInstrumentPreview_ = nullptr;
            }
            instrumentPreviewActive_.store(false, std::memory_order_release);
        } else if (currentInstrumentPreview_->sound) {
            const float gain =
                static_cast<float>(core::faderGain(masterVolume(), core::kMasterUnity));
            for (std::size_t done = 0; done < frames;) {
                const std::size_t n = std::min(frames - done, maxBlockFrames_);
                const std::int64_t blockEnd =
                    currentInstrumentPreview_->frame + static_cast<std::int64_t>(n);
                while (currentInstrumentPreview_->nextEvent <
                       currentInstrumentPreview_->events.size()) {
                    const auto& ev =
                        currentInstrumentPreview_->events[currentInstrumentPreview_->nextEvent];
                    if (ev.frame >= blockEnd) {
                        break;
                    }
                    currentInstrumentPreview_->sound->noteOn({ev.key, ev.velocity});
                    currentInstrumentPreview_->noteOffFrame[static_cast<std::size_t>(ev.key)] =
                        ev.offFrame;
                    ++currentInstrumentPreview_->nextEvent;
                }
                for (std::size_t key = 0; key < currentInstrumentPreview_->noteOffFrame.size();
                     ++key) {
                    const std::int64_t offAt = currentInstrumentPreview_->noteOffFrame[key];
                    if (offAt >= 0 && offAt <= blockEnd) {
                        currentInstrumentPreview_->sound->noteOff(static_cast<int>(key));
                        currentInstrumentPreview_->noteOffFrame[key] = -1;
                    }
                }
                const std::span<float> pLeft =
                    std::span<float>(currentInstrumentPreview_->left).first(n);
                const std::span<float> pRight =
                    std::span<float>(currentInstrumentPreview_->right).first(n);
                std::ranges::fill(pLeft, 0.0f);
                if (currentInstrumentPreview_->sound->stereo()) {
                    std::ranges::fill(pRight, 0.0f);
                    currentInstrumentPreview_->sound->renderStereo(pLeft, pRight);
                    for (std::size_t i = 0; i < n; ++i) {
                        left[done + i] += pLeft[i] * gain;
                        right[done + i] += pRight[i] * gain;
                    }
                } else {
                    currentInstrumentPreview_->sound->render(pLeft);
                    for (std::size_t i = 0; i < n; ++i) {
                        const float sample = pLeft[i] * gain;
                        left[done + i] += sample;
                        right[done + i] += sample;
                    }
                }
                currentInstrumentPreview_->frame = blockEnd;
                done += n;
            }
            active = true;
            const bool finished =
                currentInstrumentPreview_->nextEvent >= currentInstrumentPreview_->events.size() &&
                currentInstrumentPreview_->frame >= currentInstrumentPreview_->endFrame &&
                currentInstrumentPreview_->sound->activeVoices() == 0;
            if (finished) {
                if (retiredInstrumentPreview_.load(std::memory_order_acquire) == nullptr) {
                    retiredInstrumentPreview_.store(currentInstrumentPreview_,
                                                    std::memory_order_release);
                    currentInstrumentPreview_ = nullptr;
                }
                if (pendingInstrumentPreview_.load(std::memory_order_acquire) == nullptr) {
                    instrumentPreviewActive_.store(false, std::memory_order_release);
                }
            }
        }
    }
    active = renderPhrase(left.first(frames), right.first(frames), playing) || active;
    active_.store(active, std::memory_order_relaxed);
    if (playing && (transport & kCountingIn) != 0 && countedIn_ >= countInEnd_) {
        const std::uint64_t counted = transport & ~kCountingIn;
        transport_.compare_exchange_strong(transport, counted, std::memory_order_release,
                                           std::memory_order_relaxed);
    }
    position_.store(frame_, std::memory_order_release);
}

namespace {

// Renders `out` of the count-in synth, `from` frames into the count-in,
// striking click k at frame k x `interval`, the first one higher.
void renderClicks(Synth& synth, std::int64_t from, std::span<float> out, std::int64_t interval,
                  int clicks) noexcept {
    const std::int64_t end = from + static_cast<std::int64_t>(out.size());
    std::size_t done = 0;
    for (std::int64_t k = (from + interval - 1) / interval; k < clicks && k * interval < end; ++k) {
        const auto at = static_cast<std::size_t>((k * interval) - from);
        synth.render(out.subspan(done, at - done));
        done = at;
        synth.noteOn(k == 0 ? kMetronomeAccentKey : kMetronomeKey, k == 0 ? 100 : 80);
    }
    synth.render(out.subspan(done));
}

} // namespace

std::size_t Player::renderBlock(std::span<float> left, std::span<float> right,
                                std::uint64_t transport, bool& active) noexcept {
    // Paused with nothing ringing, the block is silent and no sound needs to
    // run for it: an idle player costs next to nothing. The sounds' own
    // clocks stand still meanwhile; no voice of theirs is there to follow them.
    const auto ringing = [](const Loaded& loaded) {
        return loaded.countIn.activeVoices() > 0 || loaded.buses->ringing() ||
               std::ranges::any_of(loaded.tracks, [](const Loaded::Track& track) {
                   return track.engine.ringing();
               });
    };
    // What meters read (ADR-0386): nothing more than one load when none do.
    detail::MeterTaps::Block meters = meters_->begin();
    if (current_ == nullptr || (!wasPlaying_ && !ringing(*current_))) {
        if (currentRecording_ != nullptr) {
            currentRecording_->playback->reset();
        }
        std::ranges::fill(left, 0.0f);
        std::ranges::fill(right, 0.0f);
        meters.end(left.size());
        active = false;
        return left.size();
    }
    active = true;
    std::size_t n = left.size();
    const std::uint64_t loop = loop_.load(std::memory_order_acquire);
    const auto loopFrom = static_cast<std::int64_t>(loop >> 32U);
    const auto loopTo = static_cast<std::int64_t>(loop & 0xFFFF'FFFFU);
    // A track that mute or solo keeps quiet runs no sound and adds nothing
    // to the mix while it stays so (ADR-0222).
    current_->settleSilence();
    for (Loaded::Track& track : current_->tracks) {
        if (track.runs) {
            track.engine.clear(n);
        }
    }
    std::fill_n(current_->countInBuffer.begin(), n, 0.0f);
    // A slice of the count-in's buffer.
    const auto slice = [](std::vector<float>& buffer, std::size_t at, std::size_t count) {
        return std::span<float>(buffer).subspan(at, count);
    };
    // Released notes ringing out.
    const auto ring = [&](std::size_t at, std::size_t count) {
        for (Loaded::Track& track : current_->tracks) {
            if (track.runs) {
                track.engine.run(at, count);
            }
        }
    };

    // Where each piece of the block is in the song, for the mix and the
    // effects' changes (ADR-0342): the song's frames from `frame` on, or
    // frames held at `frame` (counting in, paused, past the end). A block of
    // more pieces than kept mixes as a fader's move, its effects held where
    // it ends.
    using Piece = detail::SongPiece;
    std::array<Piece, 8> pieces{};
    std::size_t pieceCount = 0;
    bool pieced = true;
    const auto mark = [&](std::size_t at, std::size_t count, bool held) {
        if (pieceCount == pieces.size()) {
            pieced = false;
            return;
        }
        pieces[pieceCount++] = {.at = at, .count = count, .frame = frame_, .held = held};
    };

    // The recording holds still and silent while the song does not play
    // (stopped, counting in): it starts afresh where the song starts.
    const auto holdRecording = [&](std::size_t at, std::size_t count) {
        if (currentRecording_ != nullptr) {
            currentRecording_->playback->reset();
            std::fill_n(currentRecording_->left.begin() + static_cast<std::ptrdiff_t>(at), count,
                        0.0f);
            std::fill_n(currentRecording_->right.begin() + static_cast<std::ptrdiff_t>(at), count,
                        0.0f);
        }
    };

    // The block in pieces: the count-in, the song up to the end of the loop,
    // the song again from its start... A song handed over for the loop's next
    // pass ends the block where that pass starts.
    Loaded* nextPass = nullptr;
    for (std::size_t done = 0; done < n;) {
        const std::size_t rest = n - done;
        if (!wasPlaying_) {
            mark(done, rest, true);
            ring(done, rest);
            current_->countIn.render(slice(current_->countInBuffer, done, rest));
            holdRecording(done, rest);
            break;
        }
        if (countedIn_ < countInEnd_) {
            const auto count = static_cast<std::size_t>(
                std::min<std::int64_t>(static_cast<std::int64_t>(rest), countInEnd_ - countedIn_));
            mark(done, count, true);
            ring(done, count);
            renderClicks(current_->countIn, countedIn_, slice(current_->countInBuffer, done, count),
                         interval_, clicks_);
            holdRecording(done, count);
            countedIn_ += static_cast<std::int64_t>(count);
            done += count;
            continue;
        }
        const bool looping = loopTo > loopFrom && frame_ < loopTo;
        // A block that crosses the song's end is cut there, the rest of it
        // played held at the end, as the render plays it (what is keyed by
        // the score, a gate, is then at the same frame in both).
        const bool ending = !looping && frame_ < current_->endFrame;
        const auto count = static_cast<std::size_t>(
            looping  ? std::min<std::int64_t>(static_cast<std::int64_t>(rest), loopTo - frame_)
            : ending ? std::min<std::int64_t>(static_cast<std::int64_t>(rest),
                                              current_->endFrame - frame_)
                     : static_cast<std::int64_t>(rest));
        mark(done, count, false);
        if (currentRecording_ != nullptr) {
            const double pieceSpeed = current_->sequenceSpeed;
            const double seqSec1x = (static_cast<double>(frame_) / sampleRate_) * pieceSpeed;
            currentRecording_->playback->renderLiveBlock(
                *currentRecording_->stream, seqSec1x, pieceSpeed,
                std::span<float>(currentRecording_->left).subspan(done, count),
                std::span<float>(currentRecording_->right).subspan(done, count));
        }
        for (Loaded::Track& track : current_->tracks) {
            if (track.silent) {
                track.skip(frame_ + static_cast<std::int64_t>(count));
                if (track.runs) {
                    track.engine.run(done, count); // ending what silencing it began, unmixed
                }
                continue;
            }
            detail::HeldNotes& held = track.held;
            track.engine.play(
                frame_, done, count,
                [&held](const detail::FrameEvent& event) noexcept { held.follow(event); });
        }
        current_->countIn.render(slice(current_->countInBuffer, done, count));
        frame_ += static_cast<std::int64_t>(count);
        done += count;
        if (looping && frame_ >= loopTo) {
            loopPasses_.fetch_add(1, std::memory_order_acq_rel);
            // Taken once the control thread has freed the last song let go of.
            if (retired_.load(std::memory_order_acquire) == nullptr) {
                nextPass = atLoop_.exchange(nullptr, std::memory_order_acq_rel);
            }
            if (nextPass != nullptr) {
                n = done;
                break;
            }
            frame_ = loopFrom;
            current_->reset();
            current_->seat(frame_);
        } else if (frame_ >= current_->endFrame) {
            // The end: stop and let the last notes ring out.
            frame_ = current_->endFrame;
            // A restart after the end must see the final position, and an
            // older block must not stop a start already published.
            position_.store(frame_, std::memory_order_release);
            const std::uint64_t stopped = transport & ~kTransportFlags;
            transport_.compare_exchange_strong(transport, stopped, std::memory_order_release,
                                               std::memory_order_relaxed);
            wasPlaying_ = false;
            current_->release();
        }
    }

    // The points inside a chain (ADR-0424) or a rig (ADR-0448), on those of the
    // song playing.
    meters.hook(
        [this](const core::ChainPlace& place) {
            const Loaded::NamedChain* named = current_->chainAt(place);
            if (named == nullptr || named->chain == nullptr) {
                return detail::MeterTaps::ChainFound{};
            }
            return detail::MeterTaps::ChainFound{.chain = named->chain,
                                                 .ids = std::span(named->ids).first(named->count)};
        },
        [this](std::size_t track, core::RigId rig) { return playedRigIn(current_, track, rig); });
    const Piece whole{.at = 0, .count = n, .frame = frame_, .held = true};
    const std::span<const Piece> songPieces = pieced
                                                  ? std::span<const Piece>(pieces).first(pieceCount)
                                                  : std::span<const Piece>(&whole, 1);
    const std::span<float> mixLeft(current_->left.data(), n);
    const std::span<float> mixRight(current_->right.data(), n);
    std::ranges::fill(mixLeft, 0.0f);
    std::ranges::fill(mixRight, 0.0f);
    // Each track's fader and sends for the block, and the buses they send to
    // (ADR-0340), opened for it.
    std::array<bool, 2> sending{};
    for (Loaded::Track& track : current_->tracks) {
        track.now = current_->heard(track);
        if (!track.silent) {
            for (std::size_t b = 0; b < sending.size(); ++b) {
                sending[b] = sending[b] || track.now.sends[b] > 0.0f ||
                             track.heard.sends[b] > 0.0f || track.engine.curve.movesSend(b);
            }
        }
    }
    detail::Buses& buses = *current_->buses;
    const detail::Buses::Sends sent = buses.open(n, sending);
    // A track into the mix (or, for the metronome, the clicks' frames), its
    // sends into the buses.
    const auto mixTrack = [&](Loaded::Track& track, std::span<float> toMixLeft,
                              std::span<float> toMixRight) {
        if (track.silent) {
            track.engine.sleepEffects(); // what they held was mixed at silence
            return;                      // mixed at silence, and staying there
        }
        track.engine.runEffects(n, songPieces);
        if (!track.engine.metronome) {
            meters.track(track.engine.index, track.engine.frames(0, n),
                         track.engine.rightFrames(0, n), *track.engine.chain);
        }
        const Loaded::Heard heard = track.now;
        const detail::TrackLevel target = current_->level(track, heard, frame_);
        // Each send's gain at the block's start, moved by its changes
        // (ADR-0456).
        std::array<float, 2> targetSends{};
        for (std::size_t b = 0; b < targetSends.size(); ++b) {
            targetSends[b] =
                track.engine.sendGainAt(b, frame_, current_->sampleRate, heard.sends[b]);
        }
        const bool moved = heard != track.heard || !pieced || track.engine.curve.empty();
        // Into the mix (no bus) or a bus, at the track's level times its
        // send's gain before the block and now.
        const auto into = [&](std::optional<std::size_t> bus, std::span<float> toLeft,
                              std::span<float> toRight) {
            const float from = bus ? track.sentAt[*bus] : 1.0f;
            const float to = bus ? targetSends[*bus] : 1.0f;
            if (moved) {
                // A fader or a send moved: over the block, so that nothing
                // clicks. A level that holds still mixes the same either way.
                detail::mixInto(track.engine.frames(0, n), track.engine.rightFrames(0, n),
                                detail::scaled(track.applied, from), detail::scaled(target, to),
                                toLeft, toRight);
                return;
            }
            // Along its mix changes as the offline render mixes them.
            detail::mixTrackAlong(
                [&](std::int64_t frame) {
                    const float gain =
                        bus ? track.engine.sendGainAt(*bus, frame, current_->sampleRate,
                                                      heard.sends[*bus])
                            : 1.0f;
                    return detail::scaled(current_->level(track, heard, frame), gain);
                },
                track.engine, std::span<const Piece>(pieces).first(pieceCount), {toLeft, toRight});
        };
        into(std::nullopt, toMixLeft, toMixRight);
        for (std::size_t b = 0; b < sent.size(); ++b) {
            if ((heard.sends[b] > 0.0f || track.heard.sends[b] > 0.0f ||
                 track.engine.curve.movesSend(b)) &&
                !sent[b].left.empty()) {
                into(b, sent[b].left, sent[b].right);
            }
        }
        track.heard = heard;
        track.applied = target;
        track.sentAt = targetSends;
    };
    // The song's tracks; then the end of the mix: what comes back from the
    // buses, the master's chain, the clicks, which no effect changes
    // (ADR-0340), delayed as that chain delays the mix (ADR-0348), and the
    // guard.
    for (Loaded::Track& track : current_->tracks) {
        if (!track.engine.metronome) {
            mixTrack(track, mixLeft, mixRight);
        }
    }
    const double masterVol = std::clamp(masterVolume_.load(std::memory_order_relaxed), 0.0, 1.0);
    const float masterGainTarget =
        static_cast<float>(core::faderGain(masterVol, core::kMasterUnity));
    buses.end(
        mixLeft, mixRight, songPieces, true,
        [&](detail::Buses::Frames past) {
            if (!current_->tracks.empty() && current_->tracks.back().engine.metronome) {
                mixTrack(current_->tracks.back(), past.left, past.right);
            }
            detail::mixInto(slice(current_->countInBuffer, 0, n), detail::kMetronomeLevel,
                            detail::kMetronomeLevel, past.left, past.right);
            // External recording goes past the master's chain beside clicks so score
            // effects do not color or pump it, while the output guard still bounds
            // the combined mix (ADR-0387).
            if (currentRecording_ != nullptr) {
                for (std::size_t i = 0; i < n; ++i) {
                    past.left[i] += currentRecording_->left[i];
                    past.right[i] += currentRecording_->right[i];
                }
            }
        },
        meters.active() ? &meters : nullptr, masterGainNow_, masterGainTarget);
    masterGainNow_ = masterGainTarget;
    meters.end(n);
    std::ranges::copy(mixLeft, left.begin());
    std::ranges::copy(mixRight, right.begin());

    if (nextPass != nullptr) {
        // The next pass plays the song handed over, from its loop's start.
        current_->reset();
        retired_.store(current_, std::memory_order_release);
        current_ = nextPass;
        // The pass brings a loop only if the boundary's loop still applies.
        std::uint64_t expectedLoop = loop;
        loop_.compare_exchange_strong(expectedLoop, current_->loop, std::memory_order_release,
                                      std::memory_order_relaxed);
        frame_ = static_cast<std::int64_t>(current_->loop >> 32U);
        current_->reset();
        current_->seat(frame_);
    }
    return n;
}

} // namespace ghostnote::audio

// SPDX-License-Identifier: AGPL-3.0-or-later
// Real-time playback (ADR-0019), through a sound bank (ADR-0043).
#pragma once

#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/audio/slot_handover.hpp>
#include <ghostnote/audio/synth.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::core {
class Song;
struct TrackMix;
} // namespace ghostnote::core

namespace ghostnote::audio {

namespace detail {
struct TrackLayers;
class Buses;
} // namespace detail

class Player;
class RecordingStream;
class Sequence;
class CaptureSource;
class SoundBank;
struct CountIn;

/// A song made ready for one player on any thread (Player::preparer(),
/// ADR-0112): its events in frames and the sounds of its tracks. Player::publish()
/// hands it to the audio thread.
class PreparedSong {
public:
    PreparedSong(PreparedSong&&) noexcept;
    PreparedSong& operator=(PreparedSong&&) noexcept;
    PreparedSong(const PreparedSong&) = delete;
    PreparedSong& operator=(const PreparedSong&) = delete;
    ~PreparedSong();

    struct Parts;

private:
    friend class Player;
    explicit PreparedSong(std::unique_ptr<Parts> parts);

    std::unique_ptr<Parts> parts_;
};

/// Plays a sequence in real time through one sound per track, from the
/// built-in synthesizer or another sound bank (setSoundBank()).
///
/// Two threads use a player. The control thread (the main thread) constructs
/// it and calls load(), play(), pause(), seek() and tidy(); the audio thread
/// calls render(). render() never allocates, locks or waits, and the control
/// calls never wait for the audio thread: a loaded song is built on the control
/// thread and handed over through an atomic pointer, and the transport is a set
/// of atomics the audio thread reads at the start of each render().
///
/// For practice (ADR-0024) it counts in before playback starts and loops a
/// passage.
class Player final : public AudioSource {
public:
    /// `maxBlockFrames` sizes the mixing buffers; render() splits longer blocks.
    explicit Player(double sampleRate, std::size_t maxBlockFrames = 4096);
    /// The audio thread must no longer call render().
    ~Player() override;

    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }

    /// Prepares a song for playback (sounds, events in frames) and hands it to
    /// the audio thread, which takes it at its next render() and goes on from
    /// the same position. Notes of the previous song stop at once. A track
    /// with nothing to play gets no sound until it has something. A track
    /// whose instrument (kind and program) has not changed since the last
    /// load keeps its sound, so reloading after an edit reads no samples.
    void load(const core::Song& song, const Sequence& sequence);

    /// load() in two halves, so that the slow one runs off the control thread
    /// (ADR-0112). preparer(), on the control thread, takes the sounds the
    /// player keeps and its bank as they are; the function it returns prepares
    /// a song on any thread, as load() would, reading no more of the player.
    /// publish(), on the control thread, hands the result to the audio thread
    /// as load() does. A song prepared for a player at another sample rate is
    /// not published: publish() returns false. `at` is where in it playback is
    /// from then on, in seconds, as after a seek(); without it, where it was. It
    /// goes with the song: one shorter than where the last one was would end
    /// before a seek() came.
    [[nodiscard]] std::function<PreparedSong(const core::Song&, const Sequence&)> preparer() const;
    bool publish(PreparedSong song, std::optional<double> at = std::nullopt);

    /// Where the tracks of the next load() get their sound; the built-in
    /// synthesizer when null, as at first. A track keeps the sound it has
    /// when the new bank makes it the same (SoundBank::source()), so that a
    /// bank changed for the guitars makes no other track's sound again. The
    /// metronome and the count-in always click on the built-in drums.
    void setSoundBank(std::shared_ptr<const SoundBank> bank);

    /// Where the rigs' capture blocks of the next load() get their captures
    /// (ADR-0410, section 9), prepared with the song; none, as at first, and
    /// they pass the sound through. A rig kept from the song before keeps the
    /// captures it holds.
    void setCaptureSource(std::shared_ptr<const CaptureSource> captures);

    /// The timings the next load() chooses the size of its automatic captures
    /// by (chooseCaptureSizes(), ADR-0410, section 12), within `budget`, a
    /// share of one core; none, as at first, and they play Light. A rig kept
    /// from the song before keeps the sizes it plays unless an edit changes
    /// its captures.
    void setCostStore(std::shared_ptr<const CostStore> costs, double budget = kRigBudget);

    /// Control thread: what each rig the song loaded last plays has clipped,
    /// at its input and block by block (ADR-0448), by track then in the order
    /// of its rigs, read from atomics the audio thread adds to all along. It
    /// stands until resetRigClips(), whatever is edited meanwhile: a rig made
    /// anew for a change of its blocks goes on from the counts of those it
    /// keeps. Allocates.
    [[nodiscard]] std::vector<RigClips> rigClips() const;

    /// Control thread (lock-free, never waits): rig `rig` of track `track`
    /// counts its clips from 0 again: those of the block whose identifier is
    /// `only`, those at its input for 0, or with none all of them. What clips
    /// meanwhile is counted before or after, never lost.
    void resetRigClips(std::size_t track, core::RigId rig,
                       std::optional<core::RigBlockId> only = std::nullopt) noexcept;

    /// Control thread: the level into each rig the song loaded last plays:
    /// what the probe of its track's instrument measured, the gain it set and
    /// whether that reached its limit or found a silent sound (InputLevel),
    /// and the player's trim, as last loaded or handed over by
    /// updateEffects(). In the order of rigClips(). Allocates.
    [[nodiscard]] std::vector<RigLevel> rigLevels() const;

    /// Starts or resumes playback; from the start when it stopped at the end.
    void play() noexcept;

    /// The same, after the clicks of `countIn` (Sequence::countInAt()), on
    /// wood blocks like the metronome. The position holds still while they
    /// click. Ignored while playing; a pause ends the count-in.
    void play(const CountIn& countIn) noexcept;

    /// True from a play() with a count-in until its clicks are over.
    [[nodiscard]] bool isCountingIn() const noexcept;

    /// Loops from `from` to `to` seconds (clamped to the song): playback that
    /// reaches `to` goes on from `from`, silencing what sounds as a seek does.
    /// Playback that starts after `to` runs on to the end. `to <= from` ends
    /// the loop. A song handed over with publishAtLoop() brings a loop of its
    /// own: settle it first (atLoop(), dropAtLoop()).
    void setLoop(double from, double to) noexcept;

    /// What became of a song handed over with publishAtLoop().
    enum class AtLoop : std::uint8_t {
        None,    ///< none was handed over, or it was dropped
        Waiting, ///< playback has not gone back to the loop's start since
        Taken,   ///< it plays now, from its loop's start; duration() is its
    };

    /// Another speed for the next pass of the loop (ADR-0195): hands `song` to
    /// the audio thread to take when playback next goes back to the start of
    /// the loop, which then loops from `from` to `to` seconds of it (clamped
    /// to it). The pass under way plays to its end; the new one starts in the
    /// new song with no break but the one going back always makes. Replaces a
    /// song handed over so and not taken yet; publish() and load() drop one.
    /// Returns false, handing nothing over, for a song prepared for a player
    /// at another sample rate or an empty loop.
    bool publishAtLoop(PreparedSong song, double from, double to);

    /// Control thread: what became of the song handed over with
    /// publishAtLoop(). Taken once, at the first call after the audio thread
    /// took it; None after that.
    [[nodiscard]] AtLoop atLoop() noexcept;

    /// Drops a song handed over with publishAtLoop() that the audio thread has
    /// not taken. Returns Taken when it had taken it first, else None: after
    /// it, the song playing is the one the caller knows of.
    AtLoop dropAtLoop() noexcept;

    /// How many times playback has gone back to the start of a loop since the
    /// player was made: the passes of loops played.
    [[nodiscard]] std::uint64_t loopPasses() const noexcept;

    /// Holds the position; sounding notes are released and ring out.
    void pause() noexcept;

    /// Attaches an external recording stream synchronized by `syncMap`
    /// (built against the 1.0x score sequence). Takes effect on the audio
    /// thread at its next render(), replacing any prior recording.
    void setRecording(std::shared_ptr<RecordingStream> stream, RecordingSyncMap syncMap,
                      double volume = 0.8, bool muted = false, double referenceA4Hz = 440.0);

    /// Detaches any active recording on the audio thread's next render().
    void clearRecording() noexcept;

    /// Replaces the active recording's synchronization map without rebuilding
    /// its stream or stretcher.
    void setRecordingSyncMap(RecordingSyncMap syncMap);

    /// Control thread (lock-free, never waits): sets the attached recording's
    /// mix level, clamped to [0.0, 2.0], on its playback (ADR-0409).
    void setRecordingVolume(double volume) noexcept;

    /// Control thread (lock-free, never waits): mutes or unmutes the attached
    /// recording smoothly.
    void setRecordingMuted(bool muted) noexcept;

    /// Control thread (lock-free, never waits): sets the attached recording's
    /// A4 tuning reference (Hz).
    void setRecordingReferenceA4Hz(double hz) noexcept;

    /// True while a recording is attached on the control thread.
    [[nodiscard]] bool hasRecording() const noexcept;

    /// Control thread (lock-free, never waits): sets the master playback volume
    /// clamped to [0.0, 1.0] (squared fader taper, 1.0 at unity).
    void setMasterVolume(double volume) noexcept;
    [[nodiscard]] double masterVolume() const noexcept;

    /// How loud the metronome and the count-in click, as a gain on their level
    /// (ADR-0024): 1 as at first, 0 silent. Safe from any thread, heard at once.
    void setClickGain(double gain) noexcept;

    /// Takes every track's mix (ADR-0020), and the levels it gives the
    /// microphones of its kit (ADR-0515), from `song`, the song last loaded with
    /// them since changed, without loading it again: the audio thread moves to
    /// the new levels over its next block. Does nothing when `song` does not
    /// have the loaded song's number of tracks.
    void updateMix(const core::Song& song) noexcept;
    /// The same from the tracks' mixes alone, in track order: what a mixer
    /// passes while a fader moves, without copying the song for every step.
    void updateMix(std::span<const core::TrackMix> mixes) noexcept;

    /// Control thread: the sampled kit of track `track` of the song last loaded
    /// plays its microphones at `levels` from its next block on (ADR-0515): what a
    /// mixer passes while a fader moves.
    void updateMicrophones(std::size_t track,
                           std::span<const core::DrumMicrophone> levels) noexcept;

    /// Takes the values and bypass flags of every effect of `song`, the song
    /// last loaded with its effects or sends since changed, and its tracks'
    /// sends, without loading it again (ADR-0340): the audio thread takes them
    /// at its next block, a value gliding there and a bypass crossfading.
    /// Returns false, taking nothing, when a chain or rig of `song` no longer
    /// holds the same kinds in the same order, a track's rig and chain would
    /// be late by other frames than it makes up for (ADR-0410, section 8: a
    /// lookahead, an oversampling factor, an effect that delays turned on or
    /// off), a track sends to a bus the loaded song does not use, or the
    /// track count differs: load the song again then. True when nothing is
    /// loaded.
    bool updateEffects(const core::Song& song) noexcept;

    /// Control thread: each block of rig `rig` of song track `track` is timed
    /// on the audio thread while it plays, or no longer (ADR-0410, section
    /// 12): the app turns it on while the rig is on screen. Kept for the
    /// songs loaded later, whose rig of that identifier is timed too.
    void measureRig(std::size_t track, core::RigId rig, bool on);

    /// Control thread: what each block of rig `rig` of track `track` took
    /// since the last call (Rig::takeCosts()), in the song last loaded; no
    /// frames when it is not timed or not played. Allocates.
    [[nodiscard]] MeasuredRig rigCosts(std::size_t track, core::RigId rig);

    /// Control thread (lock-free, never waits): parameter `parameter` (its
    /// place in core::effectParameters()) of the effect whose identifier is
    /// `id` (ADR-0415) in the chain at `place` is heard at `value` from the
    /// audio thread's next block on, gliding there as updateEffects()'s
    /// values do, without a song: what a knob being dragged hands it, as a
    /// fader being dragged hands updateMix() its mixes (ADR-0413). The
    /// effect is found by its identifier among the ones its chain held when
    /// the song was loaded, at most core::kMaxEffects of them, with no song
    /// read; a song handed over for the loop's next pass hears it too. The
    /// value holds until updateEffects() hands the song's own. Returns
    /// false, handing nothing over, when the loaded song's chain at `place`
    /// holds no effect `id` (or nothing is loaded), the effect's kind has no
    /// such parameter or `value` is not one it allows.
    bool previewEffect(const core::ChainPlace& place, core::EffectId id, std::size_t parameter,
                       double value) noexcept;

    /// Control thread: `knob` of a track's rig is heard at `value` (a
    /// parameter's own units, a macro's 0 to 1, a trim's dB) from the audio
    /// thread's next block on, gliding there, and held by the hand until
    /// endRigPreview(): over the rig's value, and over the lane a snapshot, a
    /// macro, a change of its own or the score moves it along (ADR-0441,
    /// section 10), unlike previewEffect(), which a lane wins over. A macro
    /// holds every parameter it drives, through its ranges in `song`, the
    /// song as edited, which is only read and never changed. The audio
    /// thread takes the hold through atomics, waiting for nothing.
    ///
    /// The hold outlives what happens meanwhile: updateEffects() changes
    /// what is under it; a song loaded (load(), publish(), publishAtLoop(),
    /// takeOver()) is held in the same place from its first frame, found by
    /// the rig's and the block's identifiers; a block taken out takes the
    /// hold off the sound with it, back if the block comes back; paused or
    /// stopped, a tail that rings is heard through it and the next play()
    /// starts with it.
    ///
    /// Returns whether the song last loaded hears it: false when it does not
    /// hold that knob (yet), and false, holding nothing, when `song` does
    /// not, the value is not one it allows or the value is part of how the
    /// rig is made and needs a load (Rig::holdable(); an octaver's
    /// intervals, a whammy's two ends, a level of theirs to or from 0). A
    /// level of an octaver or a whammy held while their layers are made anew
    /// is heard again at its next preview. May allocate.
    bool previewRig(const core::Song& song, const RigKnob& knob, double value);

    /// Control thread: lets `knob` go: what the song has for it, its value
    /// or its lane's there, takes over again, gliding. Once the edit a drag
    /// ends in was handed over (updateEffects(), publish()), so that the value
    /// never falls back in between: a song published and not yet taken by the
    /// audio thread is waited for, the knob let go by the next tidy() after
    /// it. Nothing for a knob that is not held.
    void endRigPreview(const RigKnob& knob);
    /// The same for every knob held.
    void endRigPreviews();

    /// Control thread (lock-free, never waits): part `part` of the effect
    /// whose identifier is `id` in the chain at `place` heard alone from the
    /// audio thread's next block on (an equaliser's band while its node is
    /// held, ADR-0424), or none with `std::nullopt`, found as previewEffect()
    /// finds it. Never in the song: an offline render never hears it, and a
    /// song loaded again plays every part. Returns whether it was handed over.
    bool soloEffect(const core::ChainPlace& place, core::EffectId id,
                    std::optional<std::size_t> part) noexcept;

    /// Control thread: a meter of `point` (ADR-0386), read on any one
    /// thread: the audio thread copies the point's frames for it from its
    /// next block on, and stops once it is gone. A track, a bus or a rig the
    /// song does not play reads silence, as does a point around an effect or
    /// a block that is gone, until it is back. None when 16 meters read
    /// already.
    [[nodiscard]] std::optional<Meter> meter(MeterPoint point);

    /// Control thread (lock-free, never waits): the identifiers (ADR-0415)
    /// of the effects of the chain at `place` in the song last loaded, in
    /// the order the sound goes through them, written to the start of `ids`
    /// as far as it goes: whose gain reduction a meter's reading of that
    /// chain's point carries at each place (MeterReading::gainReduction), so
    /// that a display names an effect by its identifier, never its place
    /// (ADR-0413). Returns how many the chain holds; 0 with nothing loaded
    /// or for a place the song has not.
    std::size_t effectIds(const core::ChainPlace& place,
                          std::span<core::EffectId> ids) const noexcept;

    /// Moves to `seconds` (clamped to the song), silencing what sounds.
    /// Notes that started earlier are not struck again.
    void seek(double seconds) noexcept;

    /// Goes on from where `other` is: its position and loop, playing or paused
    /// as it is (a count-in under way is skipped). For a player made at a
    /// device's new sample rate in place of `other`; call it after load().
    void takeOver(const Player& other) noexcept;

    /// True from play() until pause() or the end of the song.
    [[nodiscard]] bool isPlaying() const noexcept;

    /// Seconds from the start, as far as the audio thread has rendered (or the
    /// position asked for by seek(), until the audio thread has taken it).
    /// While it stands where seek() put it, or at the end, it is exactly those
    /// seconds and not its frame's, which may fall just short of them: what
    /// starts there, a measure above all, has started. Control thread.
    [[nodiscard]] double position() const noexcept;

    /// Seconds of the song last loaded.
    [[nodiscard]] double duration() const noexcept { return duration_; }

    /// Frees songs the audio thread no longer uses, settling any handover
    /// before freeing its previous mix targets, and lets go of the knobs
    /// endRigPreview() could not at once. load() calls it too.
    void tidy() noexcept;

    /// Audition one kit stroke on the built-in synth while stopped.
    void previewDrum(int id, bool brushes) noexcept;
    /// Control thread: plays `phrase`, interleaved stereo at the player's rate
    /// rendered beforehand (OfflineRenderer), once and over what rings, while
    /// stopped: a symbol heard before it is put on (ADR-0478), an instrument
    /// before its track is added (ADR-0485). It takes the
    /// place of the phrase before; an empty one ends it, and so does playback.
    /// The audio thread only adds it to its output.
    void playPhrase(std::vector<float> phrase);
    /// Whether a phrase handed over is still to end.
    [[nodiscard]] bool isPhrasePlaying() const noexcept;
    /// Audio thread: writes the next frames to `left` and `right`, which have
    /// the same size.
    void render(std::span<float> left, std::span<float> right) noexcept override;

    /// True when the last render() rendered active audio or ringing voices.
    [[nodiscard]] bool wasActive() const noexcept override {
        return active_.load(std::memory_order_relaxed);
    }

    struct Loaded;
    struct KeptSound;
    struct RecordingSlot;

private:
    /// Renders up to the size of `left`, stopping early at the end of the
    /// loop, where the next pass starts; returns the frames rendered, at least
    /// one.
    std::size_t renderBlock(std::span<float> left, std::span<float> right, std::uint64_t transport,
                            bool& active) noexcept;
    void start(const CountIn& countIn, std::int64_t interval) noexcept;
    /// The frame `seconds` round to: where playback stands when it is asked to
    /// be there, and the song's end for duration().
    [[nodiscard]] std::int64_t frameAt(double seconds) const noexcept;
    /// The song handed over with publishAtLoop(), dropped when `drop` and the
    /// audio thread has not taken it; when it has, the control thread's song
    /// is that one from now on.
    void settleAtLoop(bool drop) noexcept;

    double sampleRate_;
    std::size_t maxBlockFrames_;
    Synth drumPreview_{Timbre::Drums, sampleRate_, 8};
    std::atomic<int> previewRequest_{-1};
    bool ringingPreview_ = false; // audio thread
    detail::SlotHandover<std::vector<float>> phrases_{};
    std::uint64_t phrasesAsked_ = 0;            // control thread
    std::atomic<std::uint64_t> phraseEnded_{0}; // the last heard to its end
    std::uint64_t phraseNow_ = 0;               // audio thread, as the rest
    std::size_t phraseFrame_ = 0;
    std::array<float, 2> phraseLast_{}; // its last frame, faded when it is cut
    // Adds the phrase to `left` and `right`; returns whether it sounded.
    bool renderPhrase(std::span<float> left, std::span<float> right, bool playing) noexcept;
    double duration_ = 0.0;                           // control thread
    double askedFor_ = 0.0;                           // control thread: the last seek()'s seconds
    std::shared_ptr<const SoundBank> bank_;           // control thread
    std::shared_ptr<const CaptureSource> captures_{}; // control thread
    std::shared_ptr<const CostStore> costs_{};        // control thread
    double rigBudget_ = kRigBudget;                   // control thread
    // The probes of the instruments the rigs play, kept by bank and program
    // across songs (ADR-0410, section 12); shared with the workers that
    // prepare songs.
    std::shared_ptr<InputLevels> levels_ = std::make_shared<InputLevels>();
    std::vector<KeptSound> kept_; // control thread: each track's sound
    // Control thread: the buses of the song last loaded, from which the next
    // song's keep the effects an edit leaves in place (ADR-0340).
    std::shared_ptr<const detail::Buses> keptBuses_;

    Loaded* latest_ = nullptr; // control thread: the song last loaded
    // The rigs timed (measureRig()), by track and identifier.
    std::vector<std::pair<std::size_t, core::RigId>> measured_; // control thread
    // Turns on the timing of the rigs measured_ names in `loaded`.
    void measureIn(Loaded& loaded) const;
    // A knob a hand holds (previewRig()) and what it holds: the parameters of
    // blocks and their values (a macro's, each it drives), or a trim.
    struct HeldKnob {
        // Where a value is heard: in the rig's blocks, or in the track's
        // sound, which a whammy's pedal and the levels of its layers move.
        enum class Where : std::uint8_t { Rig, Pedal, Level };
        struct Value {
            Where where = Where::Rig;
            core::RigBlockId block = 0;
            std::size_t parameter = 0;
            double value = 0.0;
        };
        RigKnob knob{};
        std::vector<Value> values{};
        double trim = 0.0;
        bool ending = false; // let go once the song published is taken
    };
    std::vector<HeldKnob> heldKnobs_; // control thread
    // Holds in `loaded` what `held` holds, or lets go of it; returns whether
    // `loaded` has it. The levels of an octaver or a whammy are let go only.
    static bool holdIn(Loaded& loaded, const HeldKnob& held, bool on) noexcept;
    // Holds in `loaded` the levels `layers` give the rig of `knob`.
    static bool holdLevelIn(Loaded& loaded, const RigKnob& knob,
                            const detail::TrackLayers& layers) noexcept;
    // Lets go of what `held` holds in the songs loaded.
    void letGo(const HeldKnob& held) noexcept;
    // Holds in `loaded`, about to be handed over, every knob held.
    void holdAllIn(Loaded& loaded) const noexcept;
    // Lets go of the knobs that are ending, unless a song waits to be taken.
    void settleHeld() noexcept;
    Loaded* atLoopLatest_ = nullptr;        // control thread: handed over for the loop
    double atLoopDuration_ = 0.0;           // control thread: its duration
    bool tookAtLoop_ = false;               // control thread: taken, not yet told
    std::atomic<Loaded*> pending_{nullptr}; // control -> audio
    std::atomic<Loaded*> retired_{nullptr}; // audio -> control, for tidy()
    std::atomic<Loaded*> atLoop_{nullptr};  // control -> audio, at the loop's start
    std::atomic<std::uint64_t> loopPasses_{0};
    std::atomic<std::uint64_t> transport_{0}; // start generation, playing and count-in bits
    std::atomic<std::int64_t> seekTo_{-1};    // frame, -1 for none
    std::atomic<std::int64_t> position_{0};
    // The count-in of the next start, written before publishing it.
    std::atomic<int> countInClicks_{0};
    std::atomic<std::int64_t> countInInterval_{0}; // frames
    std::atomic<int> countInMeasure_{0};           // clicks a measure
    // The loop as two 32-bit frames, from in the high half; 0 for none.
    std::atomic<std::uint64_t> loop_{0};
    // Where the audio thread copies what meters read (ADR-0386); shared with
    // them, so that one outliving the player reads nothing more.
    std::shared_ptr<detail::MeterTaps> meters_;

    // Audio thread only.
    Loaded* current_ = nullptr;
    RecordingSlot* latestRecording_ = nullptr; // control thread
    std::atomic<RecordingSlot*> pendingRecording_{nullptr};
    std::atomic<RecordingSlot*> retiredRecording_{nullptr};
    std::atomic<bool> hasRecording_{false};
    RecordingSlot* currentRecording_ = nullptr; // audio thread
    // Audio thread: the frames after the block in which the recording may
    // still be heard once the song stops: its fade, late by the master's chain.
    std::int64_t recordingLeft_ = 0;
    std::int64_t frame_ = 0;
    bool wasPlaying_ = false;
    std::uint64_t startGeneration_ = 0;
    int clicks_ = 0;              // of the count-in under way
    int perMeasure_ = 0;          // and of each of its measures
    std::int64_t interval_ = 0;   // frames between its clicks
    std::int64_t countedIn_ = 0;  // frames of it played
    std::int64_t countInEnd_ = 0; // frames it lasts
    std::atomic<float> clickGain_{1.0f};
    float clickGainNow_ = 1.0f; // audio thread: of the block before
    std::atomic<double> masterVolume_{1.0};
    float masterGainNow_ = 1.0f;
    std::atomic<bool> active_{false};
};

} // namespace ghostnote::audio

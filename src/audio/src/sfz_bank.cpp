// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/drive.hpp>
#include <ghostnote/audio/flac_reader.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/files/file_name.hpp>

#include "audio_budgets.hpp"
#include "lanes4.hpp"
#include "sfz_path.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <map>
#include <mutex>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

namespace ghostnote::audio {

namespace {

namespace f4 = detail::f4;

/// Full scale over a whole number of 16 bits.
constexpr float kNarrowScale = 1.0f / 32768.0f;

/// The frames of one channel, read from where a Side holds them.
struct Frames {
    const float* wide = nullptr;          ///< null when `narrow` has them
    const std::int16_t* narrow = nullptr; ///< in steps of kNarrowScale

    [[nodiscard]] bool none() const noexcept { return wide == nullptr && narrow == nullptr; }
    [[nodiscard]] float operator[](std::size_t i) const noexcept {
        return narrow != nullptr ? static_cast<float>(narrow[i]) * kNarrowScale : wide[i];
    }
    /// Four in a row from `i` on.
    [[nodiscard]] f4::F4 four(std::int64_t i) const noexcept {
        return narrow != nullptr ? f4::loadu(narrow + i) * f4::all(kNarrowScale)
                                 : f4::loadu(wide + i);
    }
};

/// One channel of a sample in memory.
class Side {
public:
    /// Keeps `read` in 16 bits when they hold every frame exactly, as those of
    /// a file of 16 bits, and as it is when not.
    void hold(std::vector<float> read) {
        const auto fits = [](float frame) {
            const float whole = frame / kNarrowScale;
            return whole >= -32768.0f && whole <= 32767.0f &&
                   static_cast<float>(static_cast<std::int16_t>(whole)) == whole;
        };
        if (!std::ranges::all_of(read, fits)) {
            wide_ = std::move(read);
            return;
        }
        narrow_.resize(read.size());
        std::ranges::transform(read, narrow_.begin(), [](float frame) {
            return static_cast<std::int16_t>(frame / kNarrowScale);
        });
    }

    [[nodiscard]] std::size_t size() const noexcept { return wide_.size() + narrow_.size(); }
    [[nodiscard]] std::size_t bytes() const noexcept {
        return wide_.size() * sizeof(float) + narrow_.size() * sizeof(std::int16_t);
    }
    [[nodiscard]] Frames frames() const noexcept {
        return {.wide = wide_.empty() ? nullptr : wide_.data(),
                .narrow = narrow_.empty() ? nullptr : narrow_.data()};
    }

private:
    std::vector<float> wide_; ///< empty when `narrow_` has them
    std::vector<std::int16_t> narrow_;
};

} // namespace

/// A sample in memory. Generators are one looping period, played at the
/// frequency of the region's key centre.
struct SfzSample {
    explicit SfzSample(std::shared_ptr<SampleBudget> budget = {}) noexcept
        : share(std::move(budget)) {}

    [[nodiscard]] std::size_t bytes() const noexcept { return left.bytes() + right.bytes(); }

    Side left;              ///< the only one of a mono sample
    Side right;             ///< as long as `left`, or empty
    double rate = 0.0;      ///< frames per second (0 for a generator)
    bool generator = false; ///< loops over all its frames, pitched from its period
    SampleShare share;      ///< what it takes of the memory of all the instruments
};

std::shared_ptr<const SfzSample> SharedSamples::find(const std::string& key) {
    const std::scoped_lock lock(mutex_);
    const auto found = samples_.find(key);
    return found == samples_.end() ? nullptr : found->second.lock();
}

std::shared_ptr<const SfzSample> SharedSamples::share(const std::string& key,
                                                      const std::shared_ptr<SfzSample>& read) {
    const std::scoped_lock lock(mutex_);
    std::weak_ptr<const SfzSample>& known = samples_[key];
    if (auto sample = known.lock()) {
        return sample;
    }
    if (!read->share.take(read->bytes())) {
        return nullptr;
    }
    known = read;
    return read;
}

void SharedSamples::tidy() {
    const std::scoped_lock lock(mutex_);
    std::erase_if(samples_, [](const auto& entry) { return entry.second.expired(); });
}

void SharedSamples::expect(std::size_t files) {
    const std::scoped_lock lock(mutex_);
    if (reading_.read == reading_.asked) {
        reading_ = {};
    }
    reading_.asked += files;
}

void SharedSamples::settle(std::size_t files) {
    const std::scoped_lock lock(mutex_);
    reading_.read += files;
}

ReadingProgress SharedSamples::reading() const {
    const std::scoped_lock lock(mutex_);
    return reading_;
}

/// Files read together, counted one by one, and the rest as it ends: it may be
/// told to stop halfway.
class ReadingBatch {
public:
    ReadingBatch(SharedSamples& shared, std::size_t files) : shared_(shared), left_(files) {
        shared_.expect(files);
    }
    ~ReadingBatch() { shared_.settle(left_); }
    ReadingBatch(const ReadingBatch&) = delete;
    ReadingBatch& operator=(const ReadingBatch&) = delete;
    ReadingBatch(ReadingBatch&&) = delete;
    ReadingBatch& operator=(ReadingBatch&&) = delete;

    void one() {
        --left_;
        shared_.settle(1);
    }

private:
    SharedSamples& shared_;
    std::atomic<std::size_t> left_;
};

/// The samples of a bank that reads each once a song plays it (ADR-0512). What
/// was read stays as long as the bank.
class SampleShelf {
public:
    /// `samples` with null for each to be read later from its file of `files`.
    SampleShelf(std::vector<std::shared_ptr<const SfzSample>> samples,
                std::vector<std::filesystem::path> files, const LoadLimits& limits,
                std::size_t maxBytes);

    /// Sample `i`, or null while it has not been read. Real-time safe.
    [[nodiscard]] const SfzSample* ready(std::size_t i) const noexcept {
        return ready_[i].load(std::memory_order_acquire);
    }
    /// Reads sample `i` unless it was before, or waits for the thread that is
    /// reading it; whether it is there.
    bool read(std::size_t i) noexcept;
    /// Reads every sample marked in `wanted`, one mark for each, on every core.
    void read(const std::vector<bool>& wanted) noexcept;

    [[nodiscard]] std::size_t size() const noexcept { return ready_.size(); }
    /// How many could not be read, or did not fit in memory.
    [[nodiscard]] std::size_t failed() const noexcept { return failed_.load(); }
    /// How many strokes another sample played for want of their own.
    [[nodiscard]] std::size_t missed() const noexcept { return missed_.load(); }
    void miss() noexcept { missed_.fetch_add(1, std::memory_order_relaxed); }

private:
    std::vector<std::filesystem::path> files_;
    std::shared_ptr<SampleBudget> memory_;
    std::shared_ptr<SharedSamples> shared_;
    SampleBudget own_;
    bool sides_;
    std::vector<std::shared_ptr<const SfzSample>> held_;
    std::vector<std::once_flag> once_; ///< each is read, or tried, once
    std::vector<std::atomic<const SfzSample*>> ready_;
    std::atomic<std::size_t> failed_{0};
    std::atomic<std::size_t> missed_{0};
};

/// Everything a bank's sounds share: the regions, their samples, and which
/// regions each key can strike. Never changes once made, but for the samples
/// that come to its shelf.
struct SfzData {
    std::string name;
    SfzProgram program;
    std::vector<std::shared_ptr<const SfzSample>> samples; ///< null for one no region plays
    std::unique_ptr<SampleShelf> shelf;      ///< has them instead when they are read as played
    std::vector<std::uint32_t> standIns;     ///< then, by region, the one that plays for it unread
    bool stereo = false;                     ///< a sample has two sides
    std::vector<std::uint32_t> regionSample; ///< per region
    /// Regions struck by a key going down.
    std::array<std::vector<std::uint32_t>, core::kMidiValues> onKey;
    /// Regions struck by a key coming up.
    std::array<std::vector<std::uint32_t>, core::kMidiValues> offKey;
    std::array<bool, core::kMidiValues> switches{}; ///< keys in a keyswitch range
    int defaultSwitch = -1;
    int stringController = -1;
    int strokeController = -1;
    int hatController = -1;
    // Optional sw_label conventions. Resolve once, off the audio thread.
    int strumDown = -1, strumUp = -1, strumMute = -1;
    int hammer = -1, pull = -1, slideUp = -1, slideDown = -1;
    int dragUp = -1, dragDown = -1;
    int slideIn = -1, slideOut = -1, pinch = -1, accent = -1;
    int slideInUp = -1, slideInDown = -1;   // the whole slide into a note, from below or above
    int slideOutUp = -1, slideOutDown = -1; // the whole slide off one, up the neck or down
    int rattle = -1, barReturn = -1; // a slack string on the frets, and the springs of the bar
    int handDown = -1;               // the palm as it lands: "palm" in a label names its mutes
    int sustain = -1;
    int scrape = -1; ///< the key named PickScrape
    /// Whether region `r` is a pluck whose sample opens with the rub of the
    /// pick, up to its offset: a Sustain take, or a whole slide into a note, of a
    /// library that tells strings apart.
    [[nodiscard]] bool rubs(std::uint32_t r) const noexcept {
        const SfzRegion& region = program.regions[r];
        return stringController >= 0 && region.swLast >= 0 &&
               (region.swLast == sustain || region.swLast == slideInUp ||
                region.swLast == slideInDown) &&
               region.offset > 0 && region.trigger != SfzTrigger::Release;
    }
    /// Some region says what the palm takes from its string (ADR-0523).
    bool palmed = false;
    /// Whether region `r` opens with the finger dragging the note it leaves.
    [[nodiscard]] bool drags(std::uint32_t r) const noexcept {
        const int key = program.regions[r].swLast;
        return key >= 0 && (key == dragUp || key == dragDown);
    }
    SfzTechniques techniques;
    std::vector<std::string> missing;
    std::vector<KitKey> kit; ///< the keys a percussion track can play
    /// Those of the places a drummer who chooses strikes (ADR-0514), -1 for one it has not.
    int hatEdge = -1, rimshot = -1, offCentre = -1;
    std::vector<KitMicrophone> microphones; ///< the volumes it has besides, by controller

    /// The sample of `region`, null while it has not been read.
    [[nodiscard]] const SfzSample* sampleOf(std::uint32_t region) const noexcept {
        const std::uint32_t sample = regionSample[region];
        return shelf ? shelf->ready(sample) : samples[sample].get();
    }
    /// The one that plays for `region` now: its own, or the one always read for
    /// its place.
    [[nodiscard]] const SfzSample* heardOf(std::uint32_t region) const noexcept {
        const SfzSample* const own = sampleOf(region);
        return own != nullptr || !shelf ? own : sampleOf(standIns[region]);
    }
    /// Reads the samples of `region`, if that was left for later.
    void want(std::uint32_t region) const noexcept {
        if (shelf) {
            shelf->read(regionSample[region]);
        }
    }
};

namespace {

constexpr std::size_t kVoices = 128;
constexpr int kSustainController = 64; // MIDI's sustain pedal, 127 down
constexpr std::size_t kHatVoices = 8;  // samples of one hi-hat's opening, as its microphones
constexpr std::size_t kGeneratorFrames = 2048;
constexpr std::uint32_t kMostShuffled = 32; // takes of one drum; more go by turns
// A stroke of our guitars one recorded force softer has 1.3 dB less from 4 kHz up: as this
// low-pass.
constexpr double kEased = 7000.0;
constexpr double kSilent = 1e-4;      // -80 dB: a release ends here
constexpr double kFastOff = 0.006;    // seconds a voice silenced by its group takes
constexpr double kChoke = 0.05;       // ...and a cymbal a hand stops
constexpr double kFaderMoves = 0.01;  // seconds for what rings to follow a fader
constexpr double kStringTaken = 0.05; // ...and a note let go, once its string is struck
constexpr double kHatMoves = 0.03;    // ...and one opening of a hi-hat to become another
constexpr double kHatBlow = 0.03;     // seconds of a hat's sample that are the stick's
constexpr double kHatHeard = 0.02;    // ...and over which its level is taken
// How far a hand goes from the end a sound has, cutting it dry or, the other way, with care: how
// much faster the string falls, by doublings, and how much softer its tail and its rub are.
constexpr double kDryFall = 0.7;
constexpr double kDryTail = 6.0; // dB
constexpr double kDryRub = 8.0;  // dB
// dB a second that a palm laid on a string to stop it takes from all of it, over what the palm of
// a mute does: one leaves its body to ring, the other does not.
constexpr double kPalmStop = 600.0;
constexpr double kRubFall = 0.040;     // seconds a note takes to end under the next one's rub
constexpr double kStruckEarly = 0.030; // ...and a stroke may come before the end of the one before
constexpr double kBrushed = 0.016;     // seconds a brush touches the strings before its note
constexpr double kLeadIn = 0.005;      // the least of a joined take that is not heard
// A string under the whammy bar.
constexpr double kMostLate = 0.030;  // seconds its sample, read slower, stays behind it at most
constexpr double kSkipTakes = 0.015; // ...and those it takes to catch up
constexpr double kSlack = -600.0;    // cents down from which it meets the frets: half its tension
constexpr double kBarRests = -150.0; // ...and those a bar comes back from with a noise
constexpr double kUnheard = 300.0;   // dB
constexpr double kMatched = 0.025;   // seconds of a note a whole slide off it is matched to
constexpr double kSlideOff = 0.35;   // seconds a note takes to end as the finger slides off
constexpr double kMinRelease = 0.001;
constexpr double kMinPlaybackStep = 1.0 / 65536.0;
constexpr double kMaxPlaybackStep = 65536.0;
constexpr double kMaxGain = 10000.0;

// What std::isfinite() says, which MSVC asks of the C library with a call: too
// dear for every frame of every voice.
template <typename Float>
bool finite(Float x) noexcept {
    return x - x == Float{0};
}

double clampSampleRate(double rate) noexcept {
    if (!std::isfinite(rate) || rate <= 0.0) {
        return static_cast<double>(kDefaultSampleRate);
    }
    return std::clamp(rate, static_cast<double>(detail::kMinAudioSampleRate),
                      static_cast<double>(detail::kMaxAudioSampleRate));
}

double clampStep(double step) noexcept {
    if (!finite(step) || step <= 0.0) {
        return kMinPlaybackStep;
    }
    return std::clamp(step, kMinPlaybackStep, kMaxPlaybackStep);
}

// Wraps `position` into `[loopStart, loopEnd)` in O(1); returns negative when
// the loop bounds or position are unusable.
double wrapLoopPosition(double position, double loopStart, double loopEnd) noexcept {
    const double loopLength = loopEnd - loopStart;
    if (!finite(position) || !finite(loopStart) || !finite(loopEnd) || loopLength <= 0.0) {
        return -1.0;
    }
    if (position < loopEnd) {
        return std::max(position, loopStart);
    }
    const double wrapped = loopStart + std::fmod(position - loopStart, loopLength);
    if (!finite(wrapped)) {
        return -1.0;
    }
    if (wrapped >= loopEnd) {
        return loopStart;
    }
    return std::max(wrapped, loopStart);
}

double keyFrequency(double key) noexcept {
    return 440.0 * std::exp2((key - 69.0) / 12.0);
}

double decibels(double db) noexcept {
    return std::pow(10.0, db / 20.0);
}

// The gain of a velocity on a region's curve: its amp_velcurve_N points with
// straight lines between them, or the square of the velocity.
double velocityCurve(const SfzRegion& region, int velocity) noexcept {
    const double v = core::clampMidi(velocity);
    if (region.ampVelcurve.empty()) {
        return (v * v) / (127.0 * 127.0);
    }
    double fromVelocity = 0.0;
    double fromGain = 0.0;
    for (const auto& [atVelocity, gain] : region.ampVelcurve) {
        if (v <= atVelocity) {
            const double span = atVelocity - fromVelocity;
            return span <= 0.0 ? gain : fromGain + (gain - fromGain) * (v - fromVelocity) / span;
        }
        fromVelocity = atVelocity;
        fromGain = gain;
    }
    const double span = 127.0 - fromVelocity;
    return span <= 0.0 ? fromGain : fromGain + (1.0 - fromGain) * (v - fromVelocity) / span;
}

double velocityGain(const SfzRegion& region, int velocity) noexcept {
    const double track = std::clamp(region.ampVeltrack / 100.0, -1.0, 1.0);
    const double curve =
        track >= 0.0 ? velocityCurve(region, velocity) : velocityCurve(region, 128 - velocity);
    const double amount = std::abs(track);
    return (1.0 - amount) + amount * curve;
}

// One coefficient per frame that takes a level down by `ratio` over `frames`.
double coefficient(double ratio, double frames) noexcept {
    return frames <= 1.0 ? 0.0 : std::exp(std::log(ratio) / frames);
}

// A level a frame on, `factor` of its way from `rest` left.
double nearer(double level, double rest, double factor) noexcept {
    return rest + (level - rest) * factor;
}

// Four-point Hermite at `t` between `y1` and `y2`, in each lane. One frame
// alone goes through the lanes too, so that it rounds as four at a time do
// where the compiler fuses a product and a sum of plain numbers, as on ARM64.
f4::F4 hermite(f4::F4 y0, f4::F4 y1, f4::F4 y2, f4::F4 y3, f4::F4 t) noexcept {
    const f4::F4 half = f4::all(0.5f);
    const f4::F4 c1 = half * (y2 - y0);
    const f4::F4 c2 = y0 - f4::all(2.5f) * y1 + f4::all(2.0f) * y2 - half * y3;
    const f4::F4 c3 = half * (y3 - y0) + f4::all(1.5f) * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
}

enum class Stage : std::uint8_t { Off, Delay, Attack, Hold, Decay, Sustain, Release };

struct Voice {
    Stage stage = Stage::Off;
    std::uint16_t id = 0; ///< which strike of the key it plays (ADR-0486)
    int key = -1;
    bool held = false;      ///< its key is down and it follows the key
    bool loops = false;     ///< it wraps from loopEnd to loopStart...
    bool loopsHeld = false; ///< ...only while its key is held (loop_sustain)
    bool oneShot = false;   ///< it ignores its key coming up
    std::uint32_t region = 0;
    std::int64_t offBy = 0;
    bool offFast = true;
    std::uint64_t order = 0; ///< when it started, for taking the oldest
    Frames left;
    Frames right;     ///< none for a mono sample
    double end = 0.0; ///< one past the last frame it plays
    double loopStart = 0.0;
    double loopEnd = 0.0; ///< one past the last frame of the loop
    double position = 0.0;
    double step = 0.0;     ///< frames per output frame at its pitch now
    double baseStep = 0.0; ///< ...with no glide
    bool periodic = false; ///< a generator: its frames repeat both ways
    double centsTarget = 0.0;
    double offset = 0.0;     ///< cents it sounds above the key it answers to (a joined note)
    double stepFactor = 1.0; ///< a glide multiplies the step by this each frame
    std::int64_t glide = 0;  ///< frames of glide left
    float gain = 0.0f;
    // A directional join keeps the outgoing string audible while the new take
    // comes in, independently of both amplitude envelopes.
    bool outgoing = false;
    bool inStep = false; ///< the two waves go together, so their levels add up, not their powers
    double joinPhase = 1.0;
    double joinStep = 0.0;
    std::int64_t wait = 0; ///< frames until it starts
    double falling = 1.0;  ///< what is left of it under the next note's rub or drag...
    double fallStep = 0.0; ///< ...which takes this much of it each frame
    bool slidOff = false;  ///< it falls as the finger slides off it: with the square
    std::int8_t string =
        0; ///< the one it was let go on, which its next stroke takes; 0 for none...
    std::uint8_t staff = 0; ///< ...and the staff of that string
    bool leaves = false;    ///< a slide off its note, which rings on...
    bool over = false;      ///< ...past its end, until the staff's next stroke
    // The envelope.
    double level = 0.0;
    std::int64_t stageLeft = 0;
    double attackStep = 0.0;
    std::int64_t holdFrames = 0;
    std::int64_t decayFrames = 0;
    double decayCoefficient = 0.0;
    double sustain = 1.0;
    double releaseCoefficient = 0.0;
    double tail = 0.0; ///< the level from which the release goes on by `tailCoefficient`, once let
                       ///< go; before, the share of the level it has then
    double tailCoefficient = 0.0;
    float fade = 1.0f;     ///< the power it has of its own as one sound takes over from another
    float fadeStep = 0.0f; ///< ...and what it gains each frame, below 0 as it leaves
    // Its gain as a fader of its microphones moves it (ADR-0515).
    float whole = 0.0f;          ///< with their controllers full
    float gainTo = 0.0f;         ///< where it goes...
    float gainStep = 0.0f;       ///< ...what it gains each frame
    std::int64_t gainFrames = 0; ///< ...and for how many
    // A touch: a damping that shortens the note and a low-pass that darkens it.
    double damp = 1.0;
    double dampCoefficient = 1.0;
    float lowPass = 1.0f; ///< 1: open
    float filtered = 0.0f;
    float filteredRight = 0.0f;
    // A part of the palm on its string (ADR-0523), with the damping above: its highs go through
    // four shelves alike, whose gain falls evenly in dB from the stroke on.
    float palmPole = 0.0f; ///< 0 for no palm
    double palm = 1.0;     ///< the gain of each shelf...
    double palmStep = 1.0; ///< ...which each frame takes this much of
    std::int64_t rub = 0;  ///< frames until the stroke, under which it does not fall yet
    std::array<std::array<float, 4>, 2> palmed{}; ///< by side
    // The whammy bar has slackened its string: it is read slower, but dies at its own pace
    // through a pickup that stays as it was.
    bool barred = false;
    double behind = 0.0;    ///< frames of its sample it is late by
    double skip = 0.0;      ///< ...of which it is making up for these...
    double skipped = 0.0;   ///< ...and how much of the way it is there, 0 to 1
    double resonance = 0.0; ///< of its pickup, in radians a second; 0 for none
    double resonanceQ = 1.0;
    int steady = 0; ///< frames its filter stays as it is
    std::array<float, 5> filter{};
    std::array<std::array<float, 2>, 2> memory{}; ///< by side
};

// The take of `takes` a drum plays on its stroke number `turn`, both from 0.
// Every take comes once a round, each round in an order of its own, and none
// comes twice running (ADR-0507). It hangs on the two numbers alone, so the
// regions of one stroke, which count apart, agree on it.
std::uint32_t shuffledTake(std::uint32_t turn, std::uint32_t takes) noexcept {
    if (takes < 3 || takes > kMostShuffled) {
        return turn % takes; // of two, only by turns does none repeat
    }
    std::array<std::uint8_t, kMostShuffled> order{};
    const auto shuffle = [&order, takes](std::uint32_t round) {
        std::iota(order.begin(), order.begin() + takes, std::uint8_t{0});
        std::uint64_t bits = (round + 1ULL) * 0x9E3779B97F4A7C15ULL;
        for (std::uint32_t left = takes; left > 1; --left) {
            bits ^= bits >> 12U;
            bits ^= bits << 25U;
            bits ^= bits >> 27U;
            std::swap(order[left - 1], order[(bits * 0x2545F4914F6CDD1DULL >> 32U) % left]);
        }
    };
    const std::uint32_t round = turn / takes;
    std::uint32_t last = takes; // what the round before ended on; none at first
    if (round > 0) {
        shuffle(round - 1);
        last = order[takes - 1]; // never moved below: there are three or more
    }
    shuffle(round);
    if (order[0] == last) {
        std::swap(order[0], order[1]);
    }
    return order[turn % takes];
}

// How a percussion track plays a stroke: at which level, and on which key of
// the bank; one the bank has nothing for but its cutting another short is
// `chokes`.
struct Stroke {
    core::DrumLevel level;
    int key = 0;
    bool chokes = false;
};

class SfzSound final : public InstrumentSound {
public:
    SfzSound(std::shared_ptr<const SfzData> data, double sampleRate, bool fretted)
        : data_(std::move(data)), rate_(clampSampleRate(sampleRate)), fretted_(fretted),
          sequence_(data_->program.regions.size(), 0), switch_(data_->defaultSwitch) {
        for (std::size_t cc = 0; cc < cc_.size(); ++cc) {
            cc_[cc] = data_->program.ccDefaults[cc];
        }
    }

    void configureDrums(const core::Instrument& instrument) {
        if (instrument.kind != core::InstrumentKind::Percussion) {
            return;
        }
        drums_ = std::make_unique<std::array<Stroke, core::kMidiValues>>();
        for (int id = 0; core::isMidi(id); ++id) {
            Stroke& stroke = (*drums_)[static_cast<std::size_t>(id)];
            stroke.level = core::drumMix(instrument, id);
            stroke.key = data_->program.percussion ? id : keyOf(id);
            const core::DrumSound hit = core::drumSound(id);
            stroke.chokes = hit.silent && stroke.key == hit.output;
        }
        if (!data_->microphones.empty()) {
            microphones_ = std::make_unique<MicrophoneLevels>();
            setMicrophones(core::drumMicrophones(instrument));
            for (const KitMicrophone& microphone : data_->microphones) {
                const auto cc = static_cast<std::size_t>(microphone.controller);
                cc_[cc] = (*microphones_)[cc].load(std::memory_order_relaxed);
            }
        }
    }
    void setMicrophones(std::span<const core::DrumMicrophone> levels) noexcept override {
        if (!microphones_) {
            return;
        }
        for (const KitMicrophone& microphone : data_->microphones) {
            const auto set =
                std::ranges::find(levels, microphone.controller, &core::DrumMicrophone::controller);
            (*microphones_)[static_cast<std::size_t>(microphone.controller)].store(
                core::clampMidi(set != levels.end() ? set->level : microphone.level),
                std::memory_order_relaxed);
        }
    }
    void setLevel(float gain) noexcept override { level_ = gain; }
    void rehearse() override {
        if (data_->shelf) {
            wanted_.assign(data_->shelf->size(), false);
        }
    }
    void goLive() noexcept override {
        if (rehearsing()) {
            data_->shelf->read(wanted_);
            wanted_.clear();
        }
        live_ = true;
    }
    bool stereo() const noexcept override { return drums_ != nullptr || data_->stereo; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        if (!stereo()) {
            InstrumentSound::renderStereo(left, right);
            return;
        }
        followMicrophones();
        for (Voice& voice : voices_) {
            if (voice.stage == Stage::Off) {
                continue;
            }
            float pan = 0.0f;
            if (drums_) {
                const auto& level = (*drums_)[static_cast<std::size_t>(voice.key)].level;
                pan = std::clamp(static_cast<float>(level.pan) * 0.01f, -1.0f, 1.0f);
            }
            if (!voice.right.none()) {
                play<true, true>(voice, left, right, pan);
            } else {
                play<true>(voice, left, right, pan);
            }
        }
        frame_ += static_cast<std::int64_t>(left.size());
    }
    void noteOn(NoteStrike note) noexcept override {
        if (!core::isMidi(note.key)) {
            return;
        }
        followMicrophones(); // one raised from nothing is in this stroke
        for (Voice& voice : voices_) {
            if (voice.over && voice.staff == note.staff) {
                fall(voice);
            }
        }
        player_ = note.player;
        // A key of the kit's own, when this is a kit that has it.
        const bool own = drums_ && note.string > 0 && !data_->program.percussion &&
                         (core::drumKitKey(note.string) || data_->hatController >= 0) &&
                         !data_->onKey[static_cast<std::size_t>(note.string)].empty();
        if (drums_ && !own && (*drums_)[static_cast<std::size_t>(note.key)].chokes) {
            choke(core::drumSound(note.key).cuts);
            return;
        }
        Attack attack = note.attack.type();
        int key = own ? note.string : struckKey(note.key);
        if (drums_) {
            if (const int place = placeOf(attack); place >= 0 && !own) {
                key = place;
            }
            attack = Attack::Auto;
        }
        const Touch touch = touchOf(note);
        int velocity = note.velocity;
        if (data_->switches[static_cast<std::size_t>(key)]) {
            switch_ = key;
        }
        const bool othersHeld = notes_.size() > 0;
        const SfzTechnique* const technique = libraryTechnique(note);
        Played played = onString(note, playing(touch, technique, switch_));
        if (fretted_ && data_->strokeController >= 0) {
            played.strokeController = static_cast<std::int8_t>(data_->strokeController);
            played.stroke =
                static_cast<std::int8_t>(alternated(pickStroke(attack), standingStroke()));
        }
        if (drums_ && data_->hatController >= 0 && core::drumOnPedal(note.key)) {
            played.hatController = static_cast<std::int8_t>(data_->hatController);
            played.hat = static_cast<std::int8_t>(
                note.hatPedal() >= 0 ? note.hatPedal() : core::hatPedalOf(note.key));
        }
        const auto ordinary = data_->program.defaultAttack;
        if (ordinary != Attack::Auto) {
            attack = touch == Touch::Harmonic ? Attack::Harmonic : alternated(attack, ordinary);
            played.attack = attack;
            if (attack == Attack::Harmonic) {
                played.touch = Touch::Normal;
            }
        }
        played.varied = note.varied;
        played.layer = note.written;
        played.eased = note.eased;
        const Played requested = played;
        played.chance = note.varied ? draw() : 0.0;
        const auto tryStrike = [&] {
            // An unrecorded stroke uses the bank's own, and an unrecorded
            // string its default position: the string is given up last.
            const auto strikeOnString = [&](std::int8_t stringController) {
                played.stringController = stringController;
                played.strokeController = requested.strokeController;
                if (strike(note, key, velocity, played, othersHeld)) {
                    return true;
                }
                if (played.strokeController < 0) {
                    return false;
                }
                played.strokeController = -1;
                return strike(note, key, velocity, played, othersHeld);
            };
            const auto strikeOnAnyString = [&] {
                return strikeOnString(requested.stringController) ||
                       (requested.stringController >= 0 && strikeOnString(-1));
            };
            played.sustained = note.sustained;
            if (strikeOnAnyString()) {
                return true;
            }
            if (!played.sustained) {
                return false;
            }
            // Not recorded with the pedal down: the note as it is with it up.
            played.sustained = false;
            return strikeOnAnyString();
        };
        const int special = specialSwitch(note, technique, switch_);
        bool struck = false;
        if (special >= 0) {
            played.keyswitch = special;
            played.touch = Touch::Normal;
            struck = tryStrike();
            if (!struck) {
                played.keyswitch = requested.keyswitch;
                played.touch = requested.touch;
            }
        }
        if (!struck) {
            struck = tryStrike();
        }
        // A plucked guitar may have one finger take per string, while a
        // bass can have separate index and middle takes.
        if (!struck && played.attack == Attack::Middle && ordinary != Attack::Finger) {
            played.attack = Attack::Finger;
            struck = tryStrike();
        }
        if (!struck && ordinary != Attack::Auto && played.attack != ordinary) {
            played.attack = ordinary;
            played.touch = touch;
            const auto instead = [attack](int force) {
                force = core::clampVelocity(force);
                return attack == Attack::Slap || attack == Attack::Pop ? std::min(127, force + 16)
                       : attack == Attack::Tap                         ? std::max(1, force * 3 / 4)
                                                                       : force;
            };
            velocity = instead(velocity);
            played.layer = played.layer > 0 ? instead(played.layer) : 0;
            struck = tryStrike();
        }
        if (!struck && technique != nullptr) {
            // The library's technique has nothing for this key: imitate a
            // touch, play the rest plain.
            played = {.touch = touch,
                      .stringController = requested.stringController,
                      .string = requested.string,
                      .strokeController = requested.strokeController,
                      .stroke = requested.stroke,
                      .keyswitch = switch_,
                      .cc = -1,
                      .chance = played.chance,
                      .varied = played.varied,
                      .eased = played.eased,
                      .layer = played.layer,
                      .palm = played.palm};
            tryStrike();
        }
        if (fretted_ && note.strum) {
            // A brush is a single unpitched contact. Never change the held
            // string's switch or consume a turn of a plain attack on C4.
            const int selector = touch == Touch::PalmMute || touch == Touch::Dead
                                     ? data_->strumMute
                                     : (note.strumUp ? data_->strumUp : data_->strumDown);
            if (selector >= 0) {
                constexpr int contact = 60;
                const Played noise{.keyswitch = selector,
                                   .chance = played.chance,
                                   .varied = note.varied,
                                   .layer = note.written};
                for (const auto r : data_->onKey[contact]) {
                    const auto& region = data_->program.regions[r];
                    if (region.swLast == selector && matches(r, region, velocity, noise)) {
                        if (Voice* const voice =
                                start(r, note, contact, velocity, noise, 1.0, false)) {
                            voice->wait = std::max<std::int64_t>(
                                voice->wait - std::llround(kBrushed * rate_), 0);
                        }
                        break;
                    }
                }
            }
        }
        notes_.add(note, frame_ + lead_, {.velocity = velocity, .lastKey = key, .played = played});
    }

    // As many frames as the longest rub of the takes that may answer it, when
    // every one of them has a rub.
    [[nodiscard]] std::int64_t leadOf(NoteStrike note) const noexcept override {
        const SfzTechnique* const technique = libraryTechnique(note);
        const int special = specialSwitch(note, technique, data_->defaultSwitch);
        if (!fretted_ || data_->sustain < 0 || note.string <= 0 || !core::isMidi(note.key) ||
            data_->program.defaultAttack != Attack::Auto || (special >= 0 && !note.slideJoin)) {
            return 0;
        }
        Played played = onString(
            note, playing(touchOf(note), technique, special >= 0 ? special : data_->defaultSwitch));
        played.layer = note.written;
        const Attack stroke = pickStroke(note.attack.type());
        double seconds = 0.0;
        // An unwritten stroke is down or up, or either of two fingers, by turns.
        for (const Attack turn : {stroke == Attack::Auto ? standingStroke() : stroke,
                                  stroke == Attack::Auto ? turned(standingStroke()) : stroke}) {
            if (data_->strokeController >= 0) {
                played.strokeController = static_cast<std::int8_t>(data_->strokeController);
                played.stroke = static_cast<std::int8_t>(turn);
            }
            bool answered = false;
            for (const std::uint32_t r : data_->onKey[static_cast<std::size_t>(note.key)]) {
                const SfzRegion& region = data_->program.regions[r];
                if (!isFor(region, note.velocity, played)) {
                    continue;
                }
                const SfzSample* const sample = data_->heardOf(r);
                if (!data_->rubs(r) || sample == nullptr) {
                    return 0;
                }
                answered = true;
                seconds = std::max(seconds, static_cast<double>(region.offset) /
                                                clampSampleRate(sample->rate));
            }
            if (!answered) {
                return 0;
            }
        }
        return std::llround(seconds * rate_);
    }

    void noteOnAhead(NoteStrike note, std::int64_t frames) noexcept override {
        lead_ = frames;
        // What its string was playing ends here: its release, still to come,
        // starts nothing.
        notes_.takeString(note, frame_ + lead_, [this](const auto& ended) {
            fall(ended.note);
            endBar(ended.note, ended.value);
        });
        takeString(note);
        noteOn(note);
        lead_ = 0;
    }

    void noteOffAhead(NoteRef note) noexcept override {
        if (const auto* const entry = notes_.find(note)) {
            endBar(note, entry->value);
        }
        notes_.drop(note);
        fall(note);
    }

    void noteOff(NoteRef note) noexcept override {
        const int key = note.key;
        if (!core::isMidi(key)) {
            return;
        }
        const auto* const entry = notes_.find(note);
        // The next stroke may come a little before its time.
        const bool struck =
            entry != nullptr && std::ranges::any_of(notes_, [&](const auto& other) {
                return other.note.staff == entry->note.staff &&
                       static_cast<double>(frame_ - other.frame) < kStruckEarly * rate_;
            });
        for (Voice& voice : voices_) {
            if (voice.leaves && voice.key == note.key && voice.id == note.id) {
                voice.over = true;
                if (struck) {
                    fall(voice);
                }
            }
        }
        const double dry = note.leaves != 0 ? (note.leaves - 8) / 7.0 : 0.0;
        bool dies = false;   // the string itself, not cut under a recorded end
        bool palmed = false; // ...by the palm of the picking hand: no finger is heard
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off && follows(voice, note)) {
                voice.held = false;
                const SfzRegion& region = data_->program.regions[voice.region];
                if (note.palmed && region.palmed() && !voice.oneShot) {
                    palmStops(voice, region);
                    palmed = true;
                } else if (voice.tail > 0.0 && voice.stage != Stage::Release && dry != 0.0) {
                    const double faster = std::exp2(kDryFall * dry);
                    voice.releaseCoefficient = std::pow(voice.releaseCoefficient, faster);
                    voice.tailCoefficient = std::pow(voice.tailCoefficient, faster);
                    voice.tail *= decibels(-kDryTail * dry);
                    dies = true;
                }
                // A drum rings on, whatever its note lasts.
                if (!voice.oneShot && (!drums_ || voice.loops)) {
                    release(voice);
                }
                if (fretted_ && entry != nullptr) {
                    voice.string = entry->note.string;
                    voice.staff = entry->note.staff;
                }
            }
        }
        if (entry == nullptr) {
            return;
        }
        const double held =
            std::clamp(static_cast<double>(frame_ - entry->frame) / rate_, 0.0, 86400.0);
        const int velocity = entry->value.velocity;
        const int lastKey = entry->value.lastKey;
        const Played played = entry->value.played.pedalUp();
        endBar(note, entry->value);
        // A mute has the palm there already, and one hand lands on the whole chord.
        if (palmed && played.palm == 0 && data_->handDown >= 0 &&
            std::exchange(handLanded_, frame_) != frame_) {
            handNoise(data_->handDown, note, entry->value, false,
                      [](const Voice&, std::uint32_t) { return 1.0; });
        }
        notes_.drop(note);
        // An unheard one still takes its turn, so the notes after it keep their takes.
        startReleases(note, lastKey, velocity, played, held,
                      note.hushed || palmed ? kUnheard : (dies ? kDryRub * dry : 0.0));
    }

    // A string sounds one note: what it goes on with of those let go before, however
    // long their release, ends under the stroke. The sounds of the finger that left them
    // (trigger=release) are not of the string and stay.
    void takeString(NoteStrike next) noexcept override {
        if (next.string <= 0) {
            return;
        }
        for (Voice& voice : voices_) {
            if (voice.stage == Stage::Release && voice.string == next.string &&
                voice.staff == next.staff) {
                voice.releaseCoefficient =
                    std::min(voice.releaseCoefficient, coefficient(kSilent, kStringTaken * rate_));
                voice.tail = 0.0;
            }
        }
    }

    void glide(NoteRef note, double cents, double seconds) noexcept override {
        if (!std::isfinite(cents) || !std::isfinite(seconds)) {
            return;
        }
        const double clampedCents = std::clamp(cents, -12700.0, 12700.0);
        const double frames = std::round(std::clamp(seconds, 0.0, 60.0) * rate_);
        for (Voice& voice : voices_) {
            if (voice.stage == Stage::Off || !follows(voice, note) ||
                !std::isfinite(voice.baseStep) || voice.baseStep <= 0.0 ||
                !std::isfinite(voice.step) || voice.step <= 0.0) {
                continue;
            }
            // A joined note sounds above the key: the glide is from its own.
            const double target = std::clamp(clampedCents - voice.offset, -12700.0, 12700.0);
            voice.centsTarget = target;
            voice.barred = voice.barred || note.barred;
            if (frames < 1.0) {
                voice.glide = 0;
                voice.step = clampStep(voice.baseStep * std::exp2(target / 1200.0));
            } else {
                // From where the pitch is now, which may be halfway through
                // another glide: a straight line in cents is a constant factor
                // on the step each frame.
                const double now = std::log2(voice.step / voice.baseStep) * 1200.0;
                const double factor = std::exp2((target - now) / 1200.0 / frames);
                if (!std::isfinite(factor) || factor <= 0.0) {
                    voice.glide = 0;
                    voice.step = clampStep(voice.baseStep * std::exp2(target / 1200.0));
                } else {
                    voice.stepFactor = factor;
                    voice.glide = static_cast<std::int64_t>(frames);
                }
            }
        }
        if (note.barred && fretted_) {
            barNoises(note, clampedCents, static_cast<std::int64_t>(frames));
        }
        // A slide off adds one unpitched scrape over the departing string, which falls.
        if (fretted_ && data_->slideOut >= 0 && frames > 0) {
            auto* const entry = notes_.find(note);
            if (entry != nullptr && entry->note.slideOut &&
                std::abs(clampedCents - 100.0 * (entry->value.lastKey - note.key)) >= 100.0) {
                Played out = entry->value.played;
                out.keyswitch = data_->slideOut;
                std::array<std::uint32_t, kVoices> regions{};
                const int key = entry->value.lastKey;
                const int velocity = entry->value.velocity;
                const auto count = joinedRegions(key, velocity, out, false, regions);
                for (Voice& voice : voices_) {
                    if (count > 0 && voice.stage != Stage::Off && follows(voice, note) &&
                        voice.fallStep <= 0.0) {
                        voice.fallStep = 1.0 / (kSlideOff * rate_);
                        voice.slidOff = true;
                    }
                }
                for (const auto r : std::span(regions).first(count)) {
                    start(r, note, key, velocity, out, 1.0, false);
                }
                if (count > 0) {
                    entry->note.slideOut = false;
                    entry->value.played = out;
                }
            }
        }
    }

    // The pedal of a hi-hat that rings goes to another opening (ADR-0511): the
    // sample of that one takes over, no louder than what rings, as a pedal
    // strikes nothing. Closing, it is entered where it has died down to that:
    // the rest is how a hat so closed dies.
    void pedal(NoteRef note, int pedal) noexcept override {
        auto* const entry = notes_.find(note);
        if (entry == nullptr || entry->value.played.hatController < 0) {
            return;
        }
        Held& hat = entry->value;
        const Played before = hat.played;
        hat.played.hat = static_cast<std::int8_t>(pedal);
        if (!live_) { // rehearsed, it has no voice
            wantStruck(hat.lastKey, hat.velocity, hat.played, false);
        }
        std::array<Voice*, kHatVoices> leaving{};
        std::size_t left = 0;
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off && follows(voice, note) && left < leaving.size() &&
                !answers(voice.region, hat.velocity, hat.played)) {
                leaving[left++] = &voice;
            }
        }
        if (left == 0) {
            return;
        }
        const int take = data_->program.regions[leaving[0]->region].seqPosition;
        std::array<std::uint32_t, kHatVoices> regions{};
        std::size_t found = 0;
        for (const std::uint32_t r : data_->onKey[static_cast<std::size_t>(hat.lastKey)]) {
            const SfzRegion& region = data_->program.regions[r];
            if (found < regions.size() && region.trigger == SfzTrigger::Attack &&
                (region.seqLength <= 1 ||
                 region.seqPosition == 1 + ((take - 1) % region.seqLength)) &&
                answers(r, hat.velocity, hat.played) && !answers(r, hat.velocity, before)) {
                regions[found++] = r;
            }
        }
        if (found == 0) {
            return; // no opening recorded there: it rings on
        }
        const auto step = static_cast<float>(1.0 / (kHatMoves * rate_));
        double rings = 0.0;
        for (Voice* voice : std::span(leaving).first(left)) {
            rings += power(*voice, voice->position) * voice->level * voice->level;
            voice->held = false;
            voice->offBy = 0; // what takes over does not cut it
            voice->fadeStep = -step;
        }
        std::array<Voice*, kHatVoices> arriving{};
        std::size_t came = 0;
        for (const std::uint32_t r : std::span(regions).first(found)) {
            Voice* const voice = start(r, note, hat.lastKey, hat.velocity, hat.played, 1.0, true);
            if (voice != nullptr) {
                voice->fade = 0.0f;
                voice->fadeStep = step;
                arriving[came++] = voice;
            }
        }
        const auto taking = std::span(arriving).first(came);
        const auto powerAt = [&](double age) {
            double sum = 0.0;
            for (const Voice* voice : taking) {
                sum += power(*voice, voice->position + (age * voice->step));
            }
            return sum;
        };
        double age = static_cast<double>(frame_ - entry->frame);
        double there = powerAt(age);
        if (there < rings) {
            double early = std::min(age, kHatBlow * rate_);
            for (int halving = 0; halving < 10; ++halving) {
                const double middle = (early + age) / 2.0;
                (powerAt(middle) < rings ? age : early) = middle;
            }
            age = early;
            there = powerAt(age);
        }
        const double gain = there > rings ? std::sqrt(rings / there) : 1.0;
        for (Voice* voice : taking) {
            voice->position += age * voice->step;
            voice->gain *= static_cast<float>(gain);
            voice->whole *= static_cast<float>(gain);
            voice->gainTo *= static_cast<float>(gain);
        }
    }

    void legato(NoteStrike note, double cents) noexcept override {
        if (!std::isfinite(cents)) {
            return;
        }
        player_ = note.player;
        const int key = note.key;
        const int velocity = note.velocity;
        const double clampedCents = std::clamp(cents, -12700.0, 12700.0);
        const int target = key + static_cast<int>(std::lround(clampedCents / 100.0));
        if (!core::isMidi(key) || !core::isMidi(target)) {
            glide(note, clampedCents, 0.0);
            return;
        }
        auto* const entry = notes_.find(note);
        if (!live_ && entry != nullptr) {
            // Playback may start between the two notes: it knows less of them then.
            const Played alone = afterSeek(note);
            for (const int selector :
                 {joinSwitch(note, key, target), data_->techniques.legato.keyswitch}) {
                if (selector >= 0) {
                    wantStruck(target, velocity, joinedBy(selector, alone), false);
                }
            }
            wantStruck(target, velocity, alone, true);
        }
        if (entry != nullptr && std::exchange(entry->value.dragged, false) && note.slideJoin) {
            // The finger is there already.
            entry->value.velocity = velocity;
            entry->value.played.layer = note.written;
            entry->note.slideOut = note.slideOut;
            glide(note, clampedCents, 0.0);
            return;
        }
        // The library's legato keyswitch, else its regions for a key going
        // down while another is held, played as the picked note was.
        // A joined note draws a random number of its own (lorand, hirand).
        // One joined to a note struck before a seek knows its string still.
        Played picked = entry != nullptr ? entry->value.played : afterSeek(note);
        picked.chance = picked.varied ? draw() : 0.0;
        picked.layer = note.written;
        picked.eased = false; // nothing picks it
        std::array<std::uint32_t, kVoices> regions{};
        const int direction =
            joinSwitch(note, entry != nullptr ? entry->value.lastKey : key, target);
        for (const int selector : {direction, data_->techniques.legato.keyswitch}) {
            if (selector < 0) {
                continue;
            }
            const Played played = joinedBy(selector, picked);
            const std::size_t count = joinedRegions(target, velocity, played, false, regions);
            if (count > 0) {
                join(note, target, clampedCents, velocity, played, std::span(regions).first(count),
                     selector == direction && played.string > 0);
                if (entry != nullptr && direction >= 0) {
                    entry->value.lastKey = target;
                    entry->value.velocity = velocity;
                    entry->value.played.layer = picked.layer;
                    entry->note.slideOut = note.slideOut;
                }
                return;
            }
        }
        const std::size_t count = joinedRegions(target, velocity, picked, true, regions);
        if (count == 0) {
            glide(note, clampedCents, 0.0);
            return;
        }
        join(note, target, clampedCents, velocity, picked, std::span(regions).first(count));
    }

    [[nodiscard]] bool drags(NoteStrike note, int key, bool up) const noexcept override {
        if (note.slideOut) {
            return takes(up ? data_->slideOutUp : data_->slideOutDown, note, key);
        }
        return takes(up ? data_->dragUp : data_->dragDown, note, key, note.slideIn);
    }

    [[nodiscard]] bool joins(NoteStrike note, int key, bool up) const noexcept override {
        if (note.slideIn) {
            return takes(up ? data_->slideInUp : data_->slideInDown, note, key);
        }
        return takes(up ? data_->hammer : data_->pull, note, key);
    }

    [[nodiscard]] int scrapeKey() const noexcept override { return fretted_ ? data_->scrape : -1; }

    void drag(NoteStrike note, double cents) noexcept override {
        if (note.slideOut) {
            leave(note, cents);
            return;
        }
        auto* const entry = notes_.find(note);
        const int target = note.key + static_cast<int>(std::lround(cents / 100.0));
        if (note.slideIn) {
            // Its string goes on: this is the finger alone, the fainter the longer it has rung.
            if (entry != nullptr && core::isMidi(target) && target != entry->value.lastKey) {
                const Played played =
                    joinedBy(target > entry->value.lastKey ? data_->dragUp : data_->dragDown,
                             entry->value.played);
                entry->value.lastKey = target;
                entry->value.dragged = true;
                startReleases(note, target, entry->value.velocity, played,
                              static_cast<double>(frame_ - entry->frame) / rate_);
            }
            return;
        }
        if (entry != nullptr && core::isMidi(target) && target != entry->value.lastKey) {
            entry->value.played.layer = note.written;
            const int from = entry->value.lastKey;
            const int selector = target > from ? data_->dragUp : data_->dragDown;
            const Played played = joinedBy(selector, entry->value.played);
            std::array<std::uint32_t, kVoices> regions{};
            const std::size_t count =
                played.keyswitch < 0 ? 0
                                     : joinedRegions(target, note.velocity, played, false, regions);
            if (count > 0 && data_->program.regions[regions.front()].dragFollow >= 0.0) {
                dragOn(note, target, played, std::span(regions).first(count));
            } else if (count > 0) {
                // Whole and at full level from its first frame, which rings on
                // with the note left, over the end of that note's own sound: in
                // step with it where the library has the finger's noise apart.
                const Voice left = takes(selector, note, target, true) ? loudest(note) : Voice{};
                fall(note);
                for (const std::uint32_t r : std::span(regions).first(count)) {
                    if (Voice* const voice =
                            start(r, note, target, note.velocity, played, 1.0, true)) {
                        voice->offset = 100.0 * (target - note.key);
                        if (left.stage != Stage::Off) {
                            voice->position +=
                                inStep(left, *voice, keyFrequency(std::min(from, target)));
                        }
                    }
                }
            }
            if (count > 0) {
                entry->value.velocity = note.velocity;
                entry->value.lastKey = target;
                entry->value.dragged = true;
                return;
            }
        }
        glide(note, cents, 0.0);
    }

    void releaseAll() noexcept override {
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off && voice.stage != Stage::Release) {
                voice.held = false;
                release(voice);
            }
        }
        notes_.clear();
    }

    void reset() noexcept override {
        for (Voice& voice : voices_) {
            voice.stage = Stage::Off;
        }
        lastStroke_ = -1;
        alternate_ = false;
        notes_.clear();
    }

    void render(std::span<float> out) noexcept override {
        followMicrophones();
        for (Voice& voice : voices_) {
            if (voice.stage == Stage::Off) {
                continue;
            }
            if (!voice.right.none()) {
                play<false, true>(voice, out);
            } else {
                play(voice, out);
            }
        }
        frame_ += static_cast<std::int64_t>(out.size());
    }

    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        return static_cast<std::size_t>(std::ranges::count_if(
            voices_, [](const Voice& voice) { return voice.stage != Stage::Off; }));
    }

private:
    // How a note is played: the touch the sampler imitates (Normal when the
    // library plays it), the keyswitch its regions answer to, and a
    // controller the library's technique turns up for it.
    struct Played {
        Attack attack = Attack::Auto;
        Touch touch = Touch::Normal;
        std::int8_t stringController = -1;
        std::int8_t string = 0;
        std::int8_t strokeController = -1;
        std::int8_t stroke = 0; ///< as Attack counts them: 1 down, 2 up, 3 and 4 the fingers
        std::int8_t hatController = -1;
        std::int8_t hat = 0; ///< core::HatPedal
        int keyswitch = -1;
        int cc = -1;
        double chance = 0.0;    ///< the note's random number in [0, 1) (lorand, hirand)
        bool varied = true;     ///< false: the first take, with nothing drawn (ADR-0495)
        bool eased = false;     ///< NoteStrike's: a softer pick
        int layer = 0;          ///< the velocity that chooses its regions, 0 for its own (ADR-0513)
        bool sustained = false; ///< with the sustain pedal down (ADR-0516)
        std::uint8_t palm = 0;  ///< percent of the palm on an open string, 0 for none (ADR-0523)

        // The note as it is let go: it rang until the pedal came up.
        [[nodiscard]] Played pedalUp() const noexcept {
            Played result = *this;
            result.sustained = false;
            return result;
        }

        // A controller's value for this note.
        [[nodiscard]] int value(const std::array<int, core::kMidiValues>& values,
                                int controller) const noexcept {
            if (controller == stringController) {
                return string;
            }
            if (controller == strokeController) {
                return stroke;
            }
            if (controller == hatController) {
                return hat;
            }
            if (controller == kSustainController && sustained) {
                return core::kMidiMax;
            }
            return controller == cc ? core::kMidiMax : values[static_cast<std::size_t>(controller)];
        }
    };

    // What a note held was struck with, for its release and those joined to it.
    struct Held {
        int velocity = 0;
        int lastKey = 0;
        bool dragged = false; ///< the finger was dragged to lastKey, ahead of the note there
        bool rattled = false; ///< its string has met the frets, slackened by the bar
        double bar = 0.0;     ///< where the bar has it, in cents
        double barLow = 0.0;  ///< the furthest down the bar has taken it
        Played played{};
    };

    // The key of the bank that plays the stroke `id`: the one a kit names after
    // it (`label_keyN`, "Rimshot"), or else the General MIDI key it is, sounds
    // as or belongs to, whichever the kit has. The keys past those hold what
    // each kit likes, so only a name says what is there.
    [[nodiscard]] int keyOf(int id) const noexcept {
        const core::DrumSound hit = core::drumSound(id);
        if (core::drumKnown(id)) {
            const auto named = std::ranges::find(data_->program.keyLabels, hit.name);
            if (named != data_->program.keyLabels.end()) {
                return static_cast<int>(named - data_->program.keyLabels.begin());
            }
        }
        // Of a stroke with no General MIDI key any take will do, the one on its number first.
        if (core::drumKitKey(id)) {
            const auto& kit = data_->kit;
            auto take = std::ranges::find(kit, id, &KitKey::key);
            if (take == kit.end() || take->stroke != id) {
                take = std::ranges::find(kit, id, &KitKey::stroke);
            }
            if (take != kit.end()) {
                return take->key;
            }
        }
        for (const int key :
             {core::drumExchangeKey(id), hit.output, core::drumExchangeKey(hit.piece)}) {
            if (!data_->onKey[static_cast<std::size_t>(key)].empty()) {
                return key;
            }
        }
        return hit.output;
    }

    // The key of the bank a note's key plays: its stroke's on a percussion track.
    [[nodiscard]] int struckKey(int key) const noexcept {
        return drums_ ? (*drums_)[static_cast<std::size_t>(key)].key : key;
    }

    // The key of the place a drummer chose, -1 when none was or the kit has it not.
    [[nodiscard]] int placeOf(Attack attack) const noexcept {
        switch (attack) {
        case Attack::HatEdge:
            return data_->hatEdge;
        case Attack::Rimshot:
            return data_->rimshot;
        case Attack::OffCentre:
            return data_->offCentre;
        default:
            return -1;
        }
    }

    // Stops what rings on the cymbal `piece`.
    void choke(int piece) noexcept {
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off && core::drumSound(voice.key).piece == piece) {
                voice.held = false;
                endIn(voice, kChoke);
            }
        }
    }

    // A note joined to one played as `picked`, by the takes of keyswitch `selector`.
    [[nodiscard]] static Played joinedBy(int selector, const Played& picked) noexcept {
        return {.touch = Touch::Normal,
                .stringController = picked.stringController,
                .string = picked.string,
                .strokeController = picked.strokeController,
                .stroke = picked.stroke,
                .keyswitch = selector,
                .cc = picked.cc,
                .chance = picked.chance,
                .varied = picked.varied,
                .layer = picked.layer,
                .sustained = picked.sustained};
    }

    // Whether keyswitch `selector` has a take of `key` on the string of `note`, struck so,
    // or with `released` a release region.
    [[nodiscard]] bool takes(int selector, const NoteStrike& note, int key,
                             bool released = false) const noexcept {
        if (!fretted_ || selector < 0 || !core::isMidi(key)) {
            return false;
        }
        Played played = joinedBy(
            selector, onString(note, playing(touchOf(note), libraryTechnique(note), selector)));
        played.layer = note.written;
        // A whole slide into a note is of the pick's stroke, but where its regions name the
        // fingers'.
        const Attack stroke = pickStroke(note.attack.type());
        const bool plucked = note.slideIn && !released && stroke >= Attack::Finger;
        if (plucked) {
            played.strokeController = static_cast<std::int8_t>(data_->strokeController);
            played.stroke = static_cast<std::int8_t>(stroke);
        }
        const auto fingers = [&](const SfzCcRange& range) {
            return range.cc == data_->strokeController &&
                   range.lo >= static_cast<int>(Attack::Finger);
        };
        const auto& regions = released ? data_->offKey : data_->onKey;
        return std::ranges::any_of(regions[static_cast<std::size_t>(key)], [&](std::uint32_t r) {
            const SfzRegion& region = data_->program.regions[r];
            return region.swLast == selector && isFor(region, note.velocity, played) &&
                   (!plucked || std::ranges::any_of(region.ccRanges, fingers));
        });
    }

    // The library's whole slide off `note` takes its place, as loud as it is
    // now, and rings on until the next stroke: later glides and the release are not its.
    void leave(NoteRef note, double cents) noexcept {
        auto* const entry = notes_.find(note);
        if (entry == nullptr) {
            return;
        }
        const int velocity = entry->value.velocity;
        const int key = entry->value.lastKey;
        const Played picked = entry->value.played;
        const bool up = cents > 100.0 * (key - note.key);
        const Played played = joinedBy(up ? data_->slideOutUp : data_->slideOutDown, picked);
        std::array<std::uint32_t, kVoices> regions{};
        const std::size_t count =
            played.keyswitch < 0 ? 0 : joinedRegions(key, velocity, played, false, regions);
        if (count == 0) {
            return;
        }
        const auto [left, power] = giveWay(note);
        for (const std::uint32_t r : std::span(regions).first(count)) {
            // Its region's volume, which brings a sample stored louder back to its
            // level, is no part of how loud it opens.
            const double opening = openingOf(data_->heardOf(r)) *
                                   std::pow(decibels(data_->program.regions[r].volume), 2.0);
            if (opening <= 0.0) {
                continue;
            }
            if (Voice* const voice =
                    start(r, note, key, velocity, played,
                          std::sqrt(power / opening) / static_cast<double>(level_), false)) {
                voice->position += inStep(left, *voice, keyFrequency(key));
                voice->leaves = true;
                voice->staff = entry->note.staff;
                beginJoin(*voice, false, true);
            }
        }
        entry->value.played = played;
    }

    // The next sample of a slide goes on with what the string of `note` sounds, as loud as
    // it is by then: the finger strikes nothing. One that has all but died is no softer than
    // the sample's own level less its `drag_follow`.
    void dragOn(const NoteStrike& note, int target, const Played& played,
                std::span<const std::uint32_t> regions) noexcept {
        const int from = notes_.find(note)->value.lastKey;
        const auto [left, power] = giveWay(note);
        for (const std::uint32_t r : regions) {
            Voice* const voice = start(r, note, target, note.velocity, played, 1.0, true, true);
            if (voice == nullptr) {
                continue;
            }
            voice->offset = 100.0 * (target - note.key);
            const auto first = static_cast<std::size_t>(voice->position);
            const auto last = static_cast<std::size_t>(
                std::min(voice->end, voice->position + (kMatched * rate_ * voice->step)));
            const double opening = meanSquare(voice->left, voice->right, first, last - first);
            if (opening > 0.0) {
                const double least = static_cast<double>(voice->gain) *
                                     decibels(-data_->program.regions[r].dragFollow);
                voice->gain = static_cast<float>(std::max(std::sqrt(power / opening), least));
            }
            if (power > 0.0) {
                voice->position += inStep(left, *voice, keyFrequency(from));
                beginJoin(*voice, false, true);
            }
        }
    }

    // What `note` sounds gives way to what its string goes on with: the loudest of its voices
    // as it is now, and the power of them all.
    std::pair<Voice, double> giveWay(NoteRef note) noexcept {
        double power = 0.0;
        double loudest = 0.0;
        Voice left;
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off && follows(voice, note)) {
                if (voice.joinPhase < 1.0) {
                    voice.gain *= joinGain(voice);
                }
                const double own = powerOf(voice);
                power += own;
                if (own > loudest) {
                    loudest = own;
                    left = voice;
                }
                voice.held = false;
                beginJoin(voice, true, true);
            }
        }
        return {left, power};
    }

    // The loudest of the voices of `note` as it is now, one that is off for none.
    [[nodiscard]] Voice loudest(NoteRef note) const noexcept {
        Voice left;
        double most = 0.0;
        for (const Voice& voice : voices_) {
            if (voice.stage != Stage::Off && follows(voice, note)) {
                if (const double own = powerOf(voice); own > most) {
                    most = own;
                    left = voice;
                }
            }
        }
        return left;
    }

    // How far into its first period, `hz` long, `next` has to start for its
    // wave to go on from that of `left` while one gives way to the other.
    [[nodiscard]] double inStep(const Voice& left, const Voice& next, double hz) const noexcept {
        std::array<float, 90> wave{};
        const double apart = kMatched * rate_ / static_cast<double>(wave.size());
        const bool looping = left.loops && (!left.loopsHeld || left.held);
        for (std::size_t k = 0; k < wave.size(); ++k) {
            double position = left.position + (static_cast<double>(k) * apart * left.step);
            if (looping && position >= left.loopEnd) {
                position = wrapLoopPosition(position, left.loopStart, left.loopEnd);
            }
            wave[k] = at(left, left.left, position, looping);
        }
        const double period = next.step * rate_ / hz;
        double best = 0.0;
        double offset = 0.0;
        for (int lag = 0; lag < 64; ++lag) {
            const double from = period * lag / 64.0;
            double alike = 0.0;
            for (std::size_t k = 0; k < wave.size(); ++k) {
                alike += static_cast<double>(wave[k]) *
                         static_cast<double>(
                             at(next, next.left,
                                next.position + from + (static_cast<double>(k) * apart * next.step),
                                false));
            }
            if (alike > best) {
                best = alike;
                offset = from;
            }
        }
        return offset;
    }

    // The mean square of the 25 ms `voice` has just played, at its gain of now.
    [[nodiscard]] double powerOf(const Voice& voice) const noexcept {
        const auto last = static_cast<std::size_t>(std::clamp(voice.position, 0.0, voice.end));
        const auto count = std::min(last, static_cast<std::size_t>(kMatched * rate_ * voice.step));
        const double gain = static_cast<double>(voice.gain) * voice.level * voice.damp *
                            (voice.slidOff ? voice.falling * voice.falling : voice.falling);
        return meanSquare(voice.left, voice.right, last - count, count) * gain * gain;
    }

    // The mean square of the first 25 ms of `sample`, 0 for none.
    [[nodiscard]] static double openingOf(const SfzSample* sample) noexcept {
        if (sample == nullptr) {
            return 0.0;
        }
        const auto count = static_cast<std::size_t>(kMatched * clampSampleRate(sample->rate));
        return meanSquare(sample->left.frames(), sample->right.frames(), 0,
                          std::min(count, sample->left.size()));
    }

    // Of both sides together, for a sample that has them.
    [[nodiscard]] static double meanSquare(const Frames& left, const Frames& right,
                                           std::size_t from, std::size_t count) noexcept {
        double sum = 0.0;
        for (std::size_t i = from; i < from + count; ++i) {
            const auto one = static_cast<double>(left[i]);
            const double other = right.none() ? one : static_cast<double>(right[i]);
            sum += ((one * one) + (other * other)) / 2.0;
        }
        return count == 0 ? 0.0 : sum / static_cast<double>(count);
    }

    // Ends `voice` in a straight line, under the rub or the drag of its string's next note.
    void fall(Voice& voice) const noexcept {
        voice.held = false;
        voice.fallStep = std::max(voice.fallStep, voice.falling / (kRubFall * rate_));
    }

    void fall(NoteRef note) noexcept {
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off && !voice.oneShot && follows(voice, note)) {
                fall(voice);
            }
        }
    }

    // Whether `voice` plays `note`, still held.
    [[nodiscard]] static bool follows(const Voice& voice, NoteRef note) noexcept {
        return voice.held && voice.key == note.key && voice.id == note.id;
    }

    // `played` on the string of `note`, where the library tells strings apart.
    [[nodiscard]] Played onString(const NoteStrike& note, Played played) const noexcept {
        if (fretted_ && data_->stringController >= 0 && note.string > 0) {
            played.stringController = static_cast<std::int8_t>(data_->stringController);
            played.string = note.string;
        }
        played.palm = pressesLess(note) ? note.palm : std::uint8_t{0};
        return played;
    }

    // The keyswitch of a gesture written on the note, before its touch, with the
    // library on `keyswitch`; -1 for none.
    [[nodiscard]] int specialSwitch(const NoteStrike& note, const SfzTechnique* technique,
                                    int keyswitch) const noexcept {
        if (fretted_ && note.artificial) {
            return data_->pinch;
        }
        if (!fretted_ || touchOf(note) != Touch::Normal || technique != nullptr ||
            keyswitch != data_->defaultSwitch) {
            return -1;
        }
        if (note.slideJoin) {
            return note.slideIn ? data_->slideInUp : data_->slideInDown;
        }
        return note.slideIn ? data_->slideIn : (note.velocity == 127 ? data_->accent : -1);
    }

    // Slaps, pops and taps are made with the fingers.
    [[nodiscard]] static Attack pickStroke(Attack written) noexcept {
        return written == Attack::Slap || written == Attack::Pop || written == Attack::Tap
                   ? Attack::Finger
                   : written;
    }

    // What the library starts an unwritten stroke with.
    [[nodiscard]] Attack standingStroke() const noexcept {
        return data_->strokeController >= 0 &&
                       data_->program
                               .ccDefaults[static_cast<std::size_t>(data_->strokeController)] >=
                           static_cast<int>(Attack::Finger)
                   ? Attack::Finger
                   : Attack::Down;
    }

    // The other of the two strokes that go by turns.
    [[nodiscard]] static Attack turned(Attack ordinary) noexcept {
        return ordinary == Attack::Down     ? Attack::Up
               : ordinary == Attack::Finger ? Attack::Middle
                                            : ordinary;
    }

    // The stroke of a note struck now: the one written, or else down and up, or
    // the two fingers, by turns. Notes struck at one time share a turn.
    Attack alternated(Attack written, Attack ordinary) noexcept {
        const std::int64_t time = frame_ + lead_;
        if (written == Attack::Auto) {
            if (lastStroke_ != time) {
                alternate_ = lastStroke_ >= 0 && !alternate_;
                lastStroke_ = time;
            }
            return alternate_ ? turned(ordinary) : ordinary;
        }
        if (written == Attack::Up || written == Attack::Down) {
            lastStroke_ = time;
            alternate_ = written == Attack::Up;
        }
        return written;
    }

    // A palm mute that presses less than all of it plays the open string, which start() damps by
    // that much, in a library that says how.
    [[nodiscard]] bool pressesLess(const NoteStrike& note) const noexcept {
        return data_->palmed && note.touch == Touch::PalmMute &&
               core::PalmMute::of(note.palm).partial();
    }
    [[nodiscard]] Touch touchOf(const NoteStrike& note) const noexcept {
        return pressesLess(note) ? Touch::Normal : note.touch;
    }

    // The library's control for the technique of `note`; null when it has none,
    // or the note is plain.
    [[nodiscard]] const SfzTechnique* libraryTechnique(const NoteStrike& note) const noexcept {
        NoteStrike as = note;
        as.touch = touchOf(note);
        const core::Technique technique = techniqueOf(as);
        if (technique == core::Technique::Plain) {
            return nullptr;
        }
        const SfzTechnique& found = data_->techniques.of(technique);
        return found.found() ? &found : nullptr;
    }

    // How a note of `touch` is played with the library on `keyswitch`.
    [[nodiscard]] static Played playing(Touch touch, const SfzTechnique* technique,
                                        int keyswitch) noexcept {
        if (technique == nullptr) {
            return {.touch = touch, .keyswitch = keyswitch, .cc = -1, .chance = 0.0};
        }
        return {.touch = Touch::Normal,
                .keyswitch = technique->keyswitch >= 0 ? technique->keyswitch : keyswitch,
                .cc = technique->cc,
                .chance = 0.0};
    }

    // How a note is played that is joined to one struck before a seek.
    [[nodiscard]] Played afterSeek(const NoteStrike& note) const noexcept {
        Played played = onString(note, playing(Touch::Normal, nullptr, switch_));
        played.attack = data_->program.defaultAttack;
        played.varied = note.varied;
        played.layer = note.written;
        return played;
    }

    // The keyswitch that joins `target` to `previous`, -1 for none.
    [[nodiscard]] int joinSwitch(const NoteStrike& note, int previous, int target) const noexcept {
        if (!fretted_ || target == previous) {
            return -1;
        }
        return note.slideJoin ? (target > previous ? data_->slideUp : data_->slideDown)
                              : (target > previous ? data_->hammer : data_->pull);
    }

    [[nodiscard]] bool rehearsing() const noexcept { return !wanted_.empty(); }

    // Has the sample of region `r`: now, or once the rehearsal ends.
    void want(std::uint32_t r) noexcept {
        if (rehearsing()) {
            wanted_[data_->regionSample[r]] = true;
        } else {
            data_->want(r);
        }
    }

    // Off the audio thread, has the samples `key` may play so, the legato ones
    // alone or all, and takes no turn of theirs.
    void wantStruck(int key, int velocity, const Played& played, bool legatoOnly) noexcept {
        for (const std::uint32_t r : data_->onKey[static_cast<std::size_t>(key)]) {
            if (!legatoOnly || data_->program.regions[r].trigger == SfzTrigger::Legato) {
                static_cast<void>(answers(r, velocity, played));
            }
        }
    }

    // Starts the regions `key` going down plays for `note`, played this way;
    // false when no region answers.
    bool strike(NoteRef note, int key, int velocity, const Played& played,
                bool othersHeld) noexcept {
        bool struck = false;
        for (const std::uint32_t r : data_->onKey[static_cast<std::size_t>(key)]) {
            const SfzRegion& region = data_->program.regions[r];
            if (!matches(r, region, velocity, played)) {
                continue;
            }
            // Every string of a fretted track is picked, chords included:
            // its notes are first notes, and legato only when joined
            // (legato()).
            const bool asLegato = othersHeld && !fretted_;
            if ((region.trigger == SfzTrigger::First && asLegato) ||
                (region.trigger == SfzTrigger::Legato && !asLegato)) {
                continue;
            }
            struck = true;
            start(r, note, key, velocity, played, 1.0, true);
        }
        return struck;
    }

    // Starts the release regions of `key` for `note`, played this way, each as much
    // fainter as its rt_decay says after the `held` seconds the note has sounded.
    void startReleases(NoteRef note, int key, int velocity, const Played& played, double held,
                       double softer = 0.0) noexcept {
        for (const std::uint32_t r : data_->offKey[static_cast<std::size_t>(key)]) {
            const SfzRegion& region = data_->program.regions[r];
            if (matches(r, region, velocity, played)) {
                const double decay = decibels(-region.rtDecay * held - softer);
                if (!std::isfinite(decay) || decay <= 0.0) {
                    continue;
                }
                Voice* const voice = start(r, note, key, velocity, played, decay, false);
                if (voice != nullptr && voice->palmPole > 0.0f) {
                    // The finger leaves a string the palm has been on since the stroke: whole,
                    // its noise would stand alone over what little still rings.
                    voice->damp *= std::pow(voice->dampCoefficient, held * rate_);
                    voice->palm *= std::pow(voice->palmStep, held * rate_);
                }
            }
        }
    }

    // The regions a note joined on `target` plays, played this way: every
    // one but the release regions, or only the legato ones. Takes the
    // regions' turns in their round robins.
    std::size_t joinedRegions(int target, int velocity, const Played& played, bool legatoOnly,
                              std::span<std::uint32_t> regions) noexcept {
        std::size_t count = 0;
        for (const std::uint32_t r : data_->onKey[static_cast<std::size_t>(target)]) {
            const SfzRegion& region = data_->program.regions[r];
            if (count == regions.size() || region.trigger == SfzTrigger::Release ||
                (legatoOnly && region.trigger != SfzTrigger::Legato) ||
                !matches(r, region, velocity, played)) {
                continue;
            }
            regions[count++] = r;
        }
        return count;
    }

    // The string's direction-specific takes share a choke group. Only bridge
    // a live voice in that group, never a seek, a different strike or a
    // generic legato layer. A quick second join starts at the current gain.
    void join(NoteRef note, int target, double cents, int velocity, const Played& played,
              std::span<const std::uint32_t> regions, bool directional = false) noexcept {
        const auto group = directional ? data_->program.regions[regions.front()].group : 0;
        bool bridge = false;
        Voice ringing; // the loudest of its voices
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off && follows(voice, note)) {
                voice.held = false;
                if (group != 0 && voice.offBy == group && voice.level > 0.0) {
                    if (voice.joinPhase < 1.0) {
                        voice.gain *= joinGain(voice);
                    }
                    if (!bridge || static_cast<double>(voice.gain) * voice.level >
                                       static_cast<double>(ringing.gain) * ringing.level) {
                        ringing = voice;
                    }
                    beginJoin(voice, true, true, 0.0);
                    bridge = true;
                    continue;
                }
                endIn(voice, kFastOff);
            }
        }
        const double offset = 100.0 * (target - note.key);
        for (const std::uint32_t r : regions) {
            Voice* voice = start(r, note, target, velocity, played, 1.0, true, bridge);
            if (voice == nullptr) {
                continue;
            }
            voice->offset = offset;
            voice->centsTarget = std::clamp(cents - offset, -12700.0, 12700.0);
            voice->step = clampStep(voice->baseStep * std::exp2(voice->centsTarget / 1200.0));
            if (bridge && data_->program.regions[r].group == group) {
                // Past its lead-in, which is not heard: waited for, it made the note late.
                std::array<float, 64> unheard{};
                for (std::int64_t left = std::llround(leadInOf(r) * rate_); left > 0; left -= 64) {
                    play(*voice, std::span(unheard).first(
                                     static_cast<std::size_t>(std::min<std::int64_t>(left, 64))));
                }
                voice->position += inStep(ringing, *voice, keyFrequency(target));
                beginJoin(*voice, false, true, 0.0);
            }
        }
    }

    // Starts what the bank has of `label`, a noise of the bar or of a hand under `note`;
    // `made(voice, region)` says how loud each is and does the rest.
    template <typename Made>
    void handNoise(int label, NoteRef note, const Held& held, bool rings, Made&& made) noexcept {
        const Played played = joinedBy(label, held.played);
        for (const std::uint32_t r : data_->offKey[static_cast<std::size_t>(held.lastKey)]) {
            if (matches(r, data_->program.regions[r], held.velocity, played)) {
                if (Voice* const voice =
                        start(r, note, held.lastKey, held.velocity, played, 1.0, rings)) {
                    voice->gain *= static_cast<float>(made(*voice, r));
                }
            }
        }
    }

    // What the bar adds to `note` as it takes it to `cents` in `frames`: a string gone slack on
    // the frets, under what it rings by then, and the springs once it is back.
    void barNoises(NoteRef note, double cents, std::int64_t frames) noexcept {
        auto* const entry = notes_.find(note);
        if (entry == nullptr) {
            return;
        }
        Held& held = entry->value;
        if (cents > kSlack / 2.0) {
            held.rattled = false;
        } else if (cents <= kSlack && !held.rattled && data_->rattle >= 0) {
            held.rattled = true;
            double power = 0.0;
            for (const Voice& voice : voices_) {
                if (voice.stage != Stage::Off && follows(voice, note)) {
                    power += powerOf(voice);
                }
            }
            const double since = static_cast<double>(frame_ - entry->frame) / rate_;
            handNoise(data_->rattle, note, held, true, [&](Voice& voice, std::uint32_t r) {
                voice.offset = 100.0 * (held.lastKey - note.key);
                voice.centsTarget = cents - voice.offset;
                voice.step = clampStep(voice.baseStep * std::exp2(voice.centsTarget / 1200.0));
                const double opening = openingOf(data_->heardOf(r));
                return opening > 0.0 ? std::sqrt(power / opening) / static_cast<double>(level_) *
                                           decibels(-data_->program.regions[r].rtDecay * since)
                                     : 0.0;
            });
        }
        held.bar = cents;
        held.barLow = std::min(held.barLow, cents);
        barLow_ = std::min(barLow_, cents);
        if (cents > kBarRests / 10.0) {
            springs(note, held, frames);
        }
    }

    // The springs of the bridge in `frames`, once the bar is back from well down: one bar for
    // all the strings of a chord.
    void springs(NoteRef note, const Held& held, std::int64_t frames) noexcept {
        const double low = std::exchange(barLow_, 0.0);
        if (low < kBarRests && data_->barReturn >= 0) {
            handNoise(data_->barReturn, note, held, false, [&](Voice& voice, std::uint32_t) {
                voice.wait += frames;
                return std::min(low / kSlack, 1.0);
            });
        }
    }

    // A note ends with the bar on its way back: it gets there, unheard but for the springs.
    void endBar(NoteRef note, const Held& held) noexcept {
        if (held.barLow < 0.0 && held.bar > held.barLow / 2.0) {
            springs(note, held, 0);
        }
        if (held.barLow < 0.0) {
            barLow_ = 0.0;
        }
    }

    // The mean power of `voice` from `position` in its sample on, before its envelope.
    [[nodiscard]] double power(const Voice& voice, double position) const noexcept {
        const double heard = kHatHeard * rate_ * voice.step;
        if (voice.loops && position + heard > voice.loopEnd) {
            position = std::max(voice.loopStart, voice.loopEnd - heard); // it goes on so
        }
        const double last = std::min(voice.end, position + heard);
        if (voice.left.none() || !(position >= 0.0) || !(last - position >= 1.0)) {
            return 0.0;
        }
        const auto from = static_cast<std::size_t>(position);
        const auto count = static_cast<std::size_t>(last) - from;
        double sum = 0.0;
        for (std::size_t i = from; i < from + count; ++i) {
            const auto one = static_cast<double>(voice.left[i]);
            const double other = voice.right.none() ? one : static_cast<double>(voice.right[i]);
            sum += (one * one) + (other * other);
        }
        const double gain = static_cast<double>(voice.gain) * voice.damp;
        return sum / (2.0 * static_cast<double>(count)) * gain * gain;
    }

    // How many seconds into region `r` a join starts it: 5 ms, or where its attack comes
    // later, the first frame over 5% of the loudest of its first 25 ms, 20 ms at most.
    [[nodiscard]] double leadInOf(std::uint32_t r) const noexcept {
        const SfzRegion& region = data_->program.regions[r];
        const SfzSample* const sample = data_->heardOf(r);
        const auto offset = static_cast<std::size_t>(std::max<std::int64_t>(0, region.offset));
        if (sample == nullptr || sample->generator || offset >= sample->left.size()) {
            return kLeadIn;
        }
        const Frames frames = sample->left.frames();
        const std::size_t end = offset + std::min(sample->left.size() - offset,
                                                  static_cast<std::size_t>(0.025 * sample->rate));
        float peak = 0.0f;
        for (std::size_t i = offset; i < end; ++i) {
            peak = std::max(peak, std::abs(frames[i]));
        }
        std::size_t onset = offset;
        while (onset < end && !(std::abs(frames[onset]) > peak * 0.05f)) {
            ++onset;
        }
        return std::clamp(region.ampegDelay + (static_cast<double>(onset - offset) / sample->rate),
                          kLeadIn, 0.020);
    }

    // Has `voice` give way to another, or take over, at equal power; one whose wave goes in
    // step with the other's, after `alone` seconds of the other.
    void beginJoin(Voice& voice, bool outgoing, bool inStep = false,
                   double alone = kLeadIn) const noexcept {
        voice.outgoing = outgoing;
        voice.inStep = inStep;
        voice.joinPhase = inStep ? -alone / 0.015 : 0.0;
        voice.joinStep = 1.0 / (0.015 * rate_);
    }

    static float joinGain(const Voice& voice) noexcept {
        const double t = std::clamp(voice.joinPhase, 0.0, 1.0);
        const double power = t * t * (3.0 - 2.0 * t);
        const double share = voice.outgoing ? 1.0 - power : power;
        return static_cast<float>(voice.inStep ? share : std::sqrt(share));
    }

    // Whether a region is for a note of this velocity played so: its velocity
    // range, controllers and keyswitch, whatever its takes' turns and chances.
    [[nodiscard]] bool isFor(const SfzRegion& region, int velocity,
                             const Played& played) const noexcept {
        const int layer = played.layer > 0 ? played.layer : velocity;
        if (region.attack != played.attack || layer < region.loVel || layer > region.hiVel) {
            return false;
        }
        for (const SfzCcRange& range : region.ccRanges) {
            if (core::isMidi(range.cc)) {
                const int value = played.value(cc_, range.cc);
                if (value < range.lo || value > range.hi) {
                    return false;
                }
            }
        }
        return region.swLast < 0 || region.swLast == played.keyswitch;
    }

    // Whether region `r` is for such a note, and its chance come. Off the audio
    // thread its sample is read then, whatever turn or chance has it wait: next
    // time it may be its own.
    [[nodiscard]] bool answers(std::uint32_t r, int velocity, const Played& played) noexcept {
        const SfzRegion& region = data_->program.regions[r];
        if (!isFor(region, velocity, played)) {
            return false;
        }
        if (!live_) {
            want(r);
        }
        return played.chance >= region.loRand && played.chance < region.hiRand;
    }

    // Whether a region plays a note now: whether it is for it, and its turn in
    // its round robin.
    bool matches(std::uint32_t r, const SfzRegion& region, int velocity,
                 const Played& played) noexcept {
        if (!answers(r, velocity, played)) {
            return false;
        }
        if (region.seqLength > 1 && !played.varied) {
            return region.seqPosition == 1;
        }
        if (region.seqLength > 1) {
            const std::uint32_t turn = player_ + sequence_[r]++;
            const auto takes = static_cast<std::uint32_t>(region.seqLength);
            return static_cast<int>(drums_ ? shuffledTake(turn, takes) : turn % takes) ==
                   region.seqPosition - 1;
        }
        return true;
    }

    // start() for a region whose sample is not there: the one always read for
    // its place, as loud as this stroke is.
    Voice* startStandIn(std::uint32_t r, NoteRef note, int key, int velocity, const Played& played,
                        double extraGain, bool held, bool bridge) noexcept {
        if (!data_->shelf) {
            return nullptr;
        }
        data_->shelf->miss();
        const std::uint32_t other = data_->standIns[r];
        if (data_->sampleOf(other) == nullptr) {
            return nullptr;
        }
        return start(other, note, key, velocity, played, extraGain, held, bridge);
    }

    // Starts a region on `key` for `note`; the voice it took, or null when the
    // region is silent.
    Voice* start(std::uint32_t r, NoteRef note, int key, int velocity, const Played& played,
                 double extraGain, bool held, bool bridge = false) noexcept {
        if (rehearsing()) {
            return nullptr;
        }
        const SfzSample* const sample = data_->sampleOf(r);
        if (sample == nullptr) {
            return startStandIn(r, note, key, velocity, played, extraGain, held, bridge);
        }
        const SfzRegion& region = data_->program.regions[r];
        const Touch touch = played.touch;
        // Its own curve holds for the velocity it was chosen by. From there on, as a player strays
        // (ADR-0513) or as it stands in for another, it is louder by the square.
        if (const int recorded = std::clamp(played.layer > 0 ? played.layer : velocity,
                                            region.loVel, std::max(region.loVel, region.hiVel));
            recorded != velocity) {
            const double force = static_cast<double>(velocity) / std::max(recorded, 1);
            extraGain = extraGain * force * force;
            velocity = recorded;
        }
        const bool rubbed = lead_ > 0 && data_->rubs(r);
        const bool gently = rubbed || data_->drags(r);
        if (region.group != 0) {
            for (Voice& other : voices_) {
                if (other.stage != Stage::Off && other.offBy == region.group) {
                    if (bridge && other.outgoing && other.id == note.id && other.key == note.key) {
                        continue;
                    }
                    other.held = false;
                    if (gently) {
                        fall(other);
                        continue;
                    }
                    if (other.offFast) {
                        endIn(other, kFastOff);
                    } else {
                        release(other);
                    }
                }
            }
        }
        // A region its controllers turn down to nothing (a unison layer while
        // its switch is off) takes no voice.
        double audible = region.amplitude;
        for (const SfzCcModulation& modulation : region.ccModulations) {
            if (modulation.target == SfzTarget::Amplitude) {
                audible *= modulation.depth * played.value(cc_, modulation.cc);
            }
        }
        if (!(audible > 0.0) || !(extraGain > 0.0) || !std::isfinite(audible) ||
            !std::isfinite(extraGain)) {
            return nullptr;
        }
        if (sample->left.size() == 0) {
            return nullptr;
        }
        const auto frames = static_cast<double>(sample->left.size());
        Voice& voice = freeVoice();
        voice = Voice{};
        voice.key = note.key;
        voice.id = note.id;
        voice.held = held;
        voice.region = r;
        voice.offBy = region.offBy;
        voice.offFast = region.offFast;
        voice.order = ++order_;
        voice.left = sample->left.frames();
        voice.right = sample->right.frames();

        double sampleRate = clampSampleRate(sample->rate);
        if (sample->generator) {
            sampleRate = static_cast<double>(kGeneratorFrames) *
                         keyFrequency(core::clampMidi(region.keyCenter));
            voice.end = frames;
            voice.loops = true;
            voice.periodic = true;
            voice.loopStart = 0.0;
            voice.loopEnd = frames;
        } else {
            voice.end =
                region.end >= 0 ? std::min(frames, static_cast<double>(region.end) + 1.0) : frames;
            if (voice.end <= 0.0) {
                return nullptr;
            }
            double offset = static_cast<double>(region.offset);
            if (played.varied && region.offsetRandom > 0) {
                offset += std::floor(random() * static_cast<double>(region.offsetRandom + 1));
            }
            voice.position = std::clamp(offset, 0.0, voice.end);
            voice.resonance = 2.0 * std::numbers::pi * region.pickupResonance;
            voice.resonanceQ = region.pickupResonanceQ;
            const bool looping = region.loopMode == SfzLoopMode::Continuous ||
                                 region.loopMode == SfzLoopMode::Sustain;
            voice.loopStart =
                region.loopStart >= 0
                    ? std::clamp(static_cast<double>(region.loopStart), 0.0, voice.end)
                    : 0.0;
            voice.loopEnd =
                region.loopEnd >= 0
                    ? std::clamp(static_cast<double>(region.loopEnd) + 1.0, 0.0, voice.end)
                    : voice.end;
            voice.loops = looping && voice.loopEnd - voice.loopStart >= 2.0;
            voice.loopsHeld = region.loopMode == SfzLoopMode::Sustain;
            voice.oneShot = region.loopMode == SfzLoopMode::OneShot;
            if (voice.loops && voice.position >= voice.loopEnd) {
                voice.position = wrapLoopPosition(voice.position, voice.loopStart, voice.loopEnd);
                if (voice.position < 0.0) {
                    return nullptr;
                }
            } else if (!voice.loops && voice.position >= voice.end) {
                return nullptr;
            }
        }
        // What the controllers move, at their values now.
        double amplitude = region.amplitude / 100.0;
        double volume = region.volume;
        double tune = region.tune;
        double delay = region.ampegDelay;
        double attackTime = region.ampegAttack;
        double hold = region.ampegHold;
        double decay = region.ampegDecay;
        double sustain = region.ampegSustain;
        double releaseTime = region.ampegRelease;
        const Played released = played.pedalUp();
        for (const SfzCcModulation& modulation : region.ccModulations) {
            const Played& at = modulation.target == SfzTarget::AmpegRelease ? released : played;
            const double amount = modulation.depth * at.value(cc_, modulation.cc) / 127.0;
            switch (modulation.target) {
            case SfzTarget::Amplitude:
                amplitude *= amount / 100.0;
                break;
            case SfzTarget::Volume:
                volume += amount;
                break;
            case SfzTarget::Tune:
                tune += amount;
                break;
            case SfzTarget::AmpegDelay:
                delay += amount;
                break;
            case SfzTarget::AmpegAttack:
                attackTime += amount;
                break;
            case SfzTarget::AmpegHold:
                hold += amount;
                break;
            case SfzTarget::AmpegDecay:
                decay += amount;
                break;
            case SfzTarget::AmpegSustain:
                sustain += amount;
                break;
            case SfzTarget::AmpegRelease:
                releaseTime += amount;
                break;
            }
        }
        // Drawn only where asked for, so every other library keeps its takes.
        if (played.varied && region.ampRandom > 0.0) {
            volume += random() * region.ampRandom;
        }
        if (played.varied && region.pitchRandom > 0.0) {
            tune += (2.0 * random() - 1.0) * region.pitchRandom;
        }
        amplitude = clampTargetValue(SfzTarget::Amplitude, amplitude);
        volume = clampTargetValue(SfzTarget::Volume, volume);
        tune = clampTargetValue(SfzTarget::Tune, tune);
        delay = clampTargetValue(SfzTarget::AmpegDelay, delay);
        attackTime = clampTargetValue(SfzTarget::AmpegAttack, attackTime);
        hold = clampTargetValue(SfzTarget::AmpegHold, hold);
        decay = clampTargetValue(SfzTarget::AmpegDecay, decay);
        sustain = clampTargetValue(SfzTarget::AmpegSustain, sustain);
        releaseTime = clampTargetValue(SfzTarget::AmpegRelease, releaseTime);

        const double rawSemitones = (key - region.keyCenter) * region.pitchKeytrack / 100.0 +
                                    region.transpose + tune / 100.0;
        if (!std::isfinite(rawSemitones)) {
            return nullptr;
        }
        const double semitones = std::clamp(rawSemitones, -144.0, 144.0);
        const double rawStep = sampleRate / rate_ * std::exp2(semitones / 12.0);
        if (!std::isfinite(rawStep) || rawStep <= 0.0) {
            return nullptr;
        }
        voice.baseStep = clampStep(rawStep);
        voice.step = voice.baseStep;

        const double keyTrackDb =
            std::clamp(region.ampKeytrack * (key - region.ampKeycenter), -144.0, 48.0);
        double gain = decibels(volume) * amplitude * velocityGain(region, velocity) *
                      decibels(keyTrackDb) * extraGain;
        if (!std::isfinite(gain) || gain < 0.0) {
            return nullptr;
        }
        gain = std::clamp(gain, 0.0, kMaxGain);
        double t60 = 0.0;
        double cutoff = 0.0;
        switch (touch) {
        case Touch::Normal:
            cutoff = played.eased ? kEased : 0.0;
            break;
        case Touch::PalmMute: // the picking hand damps the string: darker and short
            t60 = 0.3;
            cutoff = 900.0;
            gain *= 0.85;
            break;
        case Touch::Dead: // a muted string: a click that dies at once
            t60 = 0.04;
            cutoff = 2500.0;
            gain *= 0.6;
            break;
        case Touch::Harmonic: // a node touched: only the partial, softer
            gain *= 0.8;
            break;
        }
        if (drums_) {
            const auto& level = (*drums_)[static_cast<std::size_t>(note.key)].level;
            gain *= level.mute ? 0.0 : level.volume * 0.01;
        }
        voice.gain = level_ * static_cast<float>(gain);
        if (microphones_) {
            const float up = microphonesUp(region); // over 0: it would not be heard otherwise
            voice.whole = voice.gain / up;
            voice.gainTo = voice.whole * up;
        }
        if (t60 > 0.0) {
            voice.dampCoefficient = coefficient(1e-3, t60 * rate_);
        }
        if (cutoff > 0.0) {
            voice.lowPass =
                static_cast<float>(1.0 - std::exp(-2.0 * std::numbers::pi * cutoff / rate_));
        }

        if (played.palm > 0 && region.palmed()) {
            const double part = played.palm / 100.0;
            const double loss = -region.palmLoss * part;
            const double damp =
                -region.palmDamp * part / static_cast<double>(voice.palmed[0].size());
            voice.dampCoefficient = decibels(loss / rate_);
            voice.palmStep = decibels(damp / rate_);
            voice.palmPole = palmPole(region);
        }

        // The envelope, in frames.
        const auto framesOf = [this](double seconds) {
            return static_cast<std::int64_t>(std::llround(std::max(seconds, 0.0) * rate_));
        };
        voice.sustain = std::clamp(sustain / 100.0, 0.0, 1.0);
        const std::int64_t attack = framesOf(attackTime);
        voice.attackStep = attack > 0 ? 1.0 / static_cast<double>(attack) : 1.0;
        voice.holdFrames = framesOf(hold);
        voice.decayFrames = framesOf(decay);
        voice.decayCoefficient = coefficient(1e-3, static_cast<double>(voice.decayFrames));
        voice.releaseCoefficient = coefficient(kSilent, std::max(releaseTime, kMinRelease) * rate_);
        if (region.releaseTailTime > 0.0) {
            voice.tail = region.releaseTail / 100.0;
            voice.tailCoefficient = coefficient(kSilent, region.releaseTailTime * rate_);
        }
        if (lead_ > 0) {
            // From the first frame of its rub, or as far into it as the time
            // left asks. Its hold counts from the note, and a take with no rub
            // waits for it.
            const double early =
                rubbed ? std::min(static_cast<double>(lead_), voice.position / voice.step) : 0.0;
            voice.position = std::max(voice.position - early * voice.step, 0.0);
            voice.wait = lead_ - std::llround(early);
            voice.holdFrames += std::llround(early);
            voice.rub = voice.palmPole > 0.0f ? std::llround(early) : 0;
        }
        voice.stageLeft = framesOf(delay);
        voice.stage = voice.stageLeft > 0 ? Stage::Delay : Stage::Attack;
        // A release region has no key to wait for: one that would loop for
        // ever (a generator, a loop) is let go as soon as it starts.
        if (!held && voice.loops && !voice.loopsHeld) {
            release(voice);
        }
        return &voice;
    }

    // The voice a new note takes: a silent one, or else the quietest released
    // one, or else the oldest.
    Voice& freeVoice() noexcept {
        Voice* best = nullptr;
        for (Voice& voice : voices_) {
            if (voice.stage == Stage::Off) {
                return voice;
            }
            if (voice.stage == Stage::Release &&
                (best == nullptr || best->stage != Stage::Release || voice.level < best->level)) {
                best = &voice;
            } else if (best == nullptr ||
                       (best->stage != Stage::Release && voice.order < best->order)) {
                best = &voice;
            }
        }
        return *best;
    }

    // The next number of the sound's own generator, in [0, 1): the same
    // sequence for every sound of one player, so that the output depends only on
    // the calls (xorshift64*).
    double random() noexcept {
        random_ ^= random_ >> 12U;
        random_ ^= random_ << 25U;
        random_ ^= random_ >> 27U;
        const std::uint64_t bits =
            (random_ ^ (player_ * 0x9E3779B97F4A7C15ULL)) * 0x2545F4914F6CDD1DULL;
        return static_cast<double>(bits >> 11U) * 0x1.0p-53;
    }

    // A note's own number: at least a quarter of the way round from the last
    // one, so that of four takes chosen by chance none comes twice running.
    double draw() noexcept {
        chance_ += 0.25 + 0.5 * random();
        chance_ -= std::floor(chance_);
        return chance_;
    }

    static void release(Voice& voice) noexcept {
        if (voice.stage != Stage::Off && voice.stage != Stage::Release) {
            voice.stage = Stage::Release;
            voice.tail *= voice.level;
        }
    }

    // The palm of the picking hand comes down on a string that rings: it dies as its mute does,
    // the highs first, only faster.
    void palmStops(Voice& voice, const SfzRegion& region) const noexcept {
        voice.releaseCoefficient = decibels(-(region.palmLoss + kPalmStop) / rate_);
        voice.tail = 0.0;
        voice.palmStep =
            decibels(-region.palmDamp / static_cast<double>(voice.palmed[0].size()) / rate_);
        voice.palmPole = palmPole(region);
    }

    [[nodiscard]] float palmPole(const SfzRegion& region) const noexcept {
        return static_cast<float>(
            1.0 - std::exp(-2.0 * std::numbers::pi * region.palmDampFrequency / rate_));
    }

    // Ends a voice in `seconds`, whatever its release is.
    void endIn(Voice& voice, double seconds) const noexcept {
        voice.releaseCoefficient = coefficient(kSilent, seconds * rate_);
        voice.tail = 0.0;
        voice.stage = Stage::Release;
    }

    // The envelope's level for the next frame.
    static double envelope(Voice& voice) noexcept {
        switch (voice.stage) {
        case Stage::Off:
            return 0.0;
        case Stage::Delay:
            if (--voice.stageLeft <= 0) {
                voice.stage = Stage::Attack;
            }
            return 0.0;
        case Stage::Attack:
            voice.level += voice.attackStep;
            if (voice.level >= 1.0) {
                voice.level = 1.0;
                voice.stage = Stage::Hold;
                voice.stageLeft = voice.holdFrames;
            }
            return voice.level;
        case Stage::Hold:
            if (--voice.stageLeft < 0) {
                voice.stage = Stage::Decay;
                voice.stageLeft = voice.decayFrames;
            }
            return voice.level;
        case Stage::Decay:
            voice.level = nearer(voice.level, voice.sustain, voice.decayCoefficient);
            if (--voice.stageLeft <= 0) {
                voice.level = voice.sustain;
                voice.stage = Stage::Sustain;
            }
            return voice.level;
        case Stage::Sustain:
            if (voice.sustain <= 0.0) {
                voice.stage = Stage::Off;
            }
            return voice.level;
        case Stage::Release:
            voice.level = nearer(voice.level, 0.0, voice.releaseCoefficient);
            if (voice.level < kSilent) {
                voice.stage = Stage::Off;
                return 0.0;
            }
            if (voice.level < voice.tail) {
                voice.releaseCoefficient = voice.tailCoefficient;
                voice.tail = 0.0;
            }
            return voice.level;
        }
        return 0.0;
    }

    // The sample at a fractional position: four-point Hermite between the
    // frames around it, which wrap at the loop while it loops.
    static float at(const Voice& voice, const Frames& side, double position,
                    bool looping) noexcept {
        if (side.none() || !finite(position) || position < 0.0 || !finite(voice.end) ||
            voice.end <= 0.0 || position >= voice.end) {
            return 0.0f;
        }
        // A position is never negative, so truncating floors it.
        const auto index = static_cast<std::size_t>(position);
        const auto base = static_cast<double>(index);
        const auto t = static_cast<float>(position - base);
        float y0 = 0.0f;
        float y1 = 0.0f;
        float y2 = 0.0f;
        float y3 = 0.0f;
        if (index >= 1 && base + 2.0 < (looping ? voice.loopEnd : voice.end)) {
            // Inside the sample, and the loop: four frames in a row, as nearly
            // every frame of a note reads them.
            y0 = side[index - 1];
            y1 = side[index];
            y2 = side[index + 1];
            y3 = side[index + 2];
        } else {
            const auto frame = [&](double spot) -> float {
                if (looping && spot >= voice.loopEnd) {
                    spot = wrapLoopPosition(spot, voice.loopStart, voice.loopEnd);
                } else if (voice.periodic && spot < 0.0) {
                    spot += voice.loopEnd; // a generator's period has no start
                }
                if (!finite(spot) || spot < 0.0 || spot >= voice.end) {
                    return 0.0f;
                }
                return side[static_cast<std::size_t>(spot)];
            };
            y0 = frame(base - 1.0);
            y1 = frame(base);
            y2 = frame(base + 1.0);
            y3 = frame(base + 2.0);
        }
        const float value =
            f4::first(hermite(f4::all(y0), f4::all(y1), f4::all(y2), f4::all(y3), f4::all(t)));
        return finite(value) ? value : 0.0f;
    }

    // What `voice` sounds now of `frames`, its side `side`, before its gain.
    [[nodiscard]] static float unshaped(const Voice& voice, const Frames& frames,
                                        bool looping) noexcept {
        const float value = at(voice, frames, voice.position, looping);
        if (voice.skip == 0.0) {
            return value;
        }
        const double t = voice.skipped;
        return std::lerp(value, at(voice, frames, voice.position + voice.skip, looping),
                         static_cast<float>(t * t * (3.0 - (2.0 * t))));
    }

    [[nodiscard]] float sounded(Voice& voice, const Frames& frames, std::size_t side,
                                bool looping) const noexcept {
        if (!voice.barred) [[likely]] {
            return at(voice, frames, voice.position, looping);
        }
        const float in = unshaped(voice, frames, looping);
        if (voice.resonance <= 0.0) {
            return in;
        }
        if (side == 0 && --voice.steady <= 0) {
            holdPickup(voice);
        }
        const auto& [b0, b1, b2, a1, a2] = voice.filter;
        std::array<float, 2>& memory = voice.memory[side];
        const float out = (b0 * in) + memory[0];
        memory[0] = (b1 * in) - (a1 * out) + memory[1];
        memory[1] = (b2 * in) - (a2 * out);
        return out;
    }

    // What the palm has left of a frame's highs by now.
    [[nodiscard]] static float underPalm(Voice& voice, float value, std::size_t side) noexcept {
        const auto left = static_cast<float>(voice.palm);
        for (float& low : voice.palmed[side]) {
            low += voice.palmPole * (value - low);
            value = low + left * (value - low);
        }
        return value;
    }

    // The resonance of the pickup went down with the sample, read slower: takes it off where it
    // is by now and puts it back where it was. The string is as much slower under it, too.
    void holdPickup(Voice& voice) const noexcept {
        constexpr int kSteady = 64;
        voice.steady = kSteady;
        const double moved = std::clamp(voice.step / voice.baseStep, 0.1, 4.0);
        const double k = 2.0 * rate_;
        const auto side = [&](double w) { // s-plane: 1 + s / (Q w) + (s / w) squared
            const double second = k * k / (w * w);
            const double first = k / (voice.resonanceQ * w);
            return std::array{1.0 + first + second, 2.0 - (2.0 * second), 1.0 - first + second};
        };
        const auto over = side(voice.resonance * moved);
        const auto under = side(voice.resonance);
        const double gain = std::sqrt(moved) / under[0];
        voice.filter = {static_cast<float>(over[0] * gain), static_cast<float>(over[1] * gain),
                        static_cast<float>(over[2] * gain), static_cast<float>(under[1] / under[0]),
                        static_cast<float>(under[2] / under[0])};
    }

    // A string under the bar dies and darkens at the pace it had: its sample, read slower,
    // goes on from further into it each time it is late, a whole number of periods on. Read
    // faster, from further back.
    void keepUp(Voice& voice, bool looping) const noexcept {
        voice.behind += voice.baseStep - voice.step;
        if (voice.skip != 0.0) {
            voice.skipped += 1.0 / (kSkipTakes * rate_);
            if (voice.skipped >= 1.0) {
                voice.position += voice.skip;
                voice.behind -= voice.skip;
                voice.skip = 0.0;
            }
            return;
        }
        if (std::abs(voice.behind) < kMostLate * rate_ * voice.baseStep) {
            return;
        }
        const double hz = keyFrequency(voice.key) * std::exp2(voice.offset / 1200.0);
        const double period = voice.baseStep * rate_ / hz;
        Voice there = voice;
        there.position += voice.behind - (period / 2.0);
        const double needs = (kMatched + kSkipTakes) * rate_ * voice.baseStep;
        const double last = there.position + period + needs;
        if (there.position < 0.0 ||
            voice.position + needs > (looping ? voice.loopStart : voice.end) ||
            last > (looping ? voice.loopStart : voice.end)) {
            voice.behind = 0.0; // its loop is one moment held: its envelope alone goes on
            return;
        }
        voice.skip = there.position + inStep(voice, there, hz * voice.step / voice.baseStep) -
                     voice.position;
        voice.skipped = 0.0;
    }

    // Whether only the position and the level of a voice move from here, as in
    // most of any note.
    static bool settled(const Voice& voice) noexcept {
        return voice.stage > Stage::Attack && voice.glide <= 0 && !(voice.lowPass < 1.0f) &&
               voice.dampCoefficient == 1.0 && voice.fadeStep == 0.0f && voice.joinPhase >= 1.0 &&
               voice.fallStep == 0.0 && voice.gainFrames == 0 && !voice.barred &&
               voice.palmPole == 0.0f;
    }

    // The microphones a fader moved: what is struck from now on is as loud as
    // they are now, and what rings goes there in a straight line.
    void followMicrophones() noexcept {
        if (!microphones_) {
            return;
        }
        bool moved = false;
        for (const KitMicrophone& microphone : data_->microphones) {
            const auto cc = static_cast<std::size_t>(microphone.controller);
            const int level = (*microphones_)[cc].load(std::memory_order_relaxed);
            moved |= level != cc_[cc];
            cc_[cc] = level;
        }
        if (!moved) {
            return;
        }
        const std::int64_t frames = std::max<std::int64_t>(1, std::llround(kFaderMoves * rate_));
        for (Voice& voice : voices_) {
            if (voice.stage == Stage::Off) {
                continue;
            }
            const float to =
                std::min(voice.whole * microphonesUp(data_->program.regions[voice.region]),
                         static_cast<float>(kMaxGain));
            if (to != voice.gainTo) {
                voice.gainTo = to;
                voice.gainStep = (to - voice.gain) / static_cast<float>(frames);
                voice.gainFrames = frames;
            }
        }
    }

    // How far up the microphones of `region` are; 1 for one with none.
    [[nodiscard]] float microphonesUp(const SfzRegion& region) const noexcept {
        float up = 1.0f;
        for (const SfzCcModulation& modulation : region.ccModulations) {
            if (modulation.target == SfzTarget::Amplitude &&
                std::ranges::contains(data_->microphones, modulation.cc,
                                      &KitMicrophone::controller)) {
                up *= static_cast<float>(cc_[static_cast<std::size_t>(modulation.cc)]) / 127.0f;
            }
        }
        return up;
    }

    // The next frames of a settled voice, four at a time; how many of `out` it
    // made. A loop's seam, the end of a stage and that of the sample are left to
    // play(), which makes frames one by one. A frame is the same either way,
    // bit for bit. With `Sides`, `right` has the frames of the other one.
    template <bool Sides>
    static std::size_t steady(Voice& voice, std::span<float> out, std::span<float> right,
                              bool looping) noexcept {
        auto most = static_cast<std::int64_t>(out.size());
        bool moves = false; // its level, by `factor` nearer to `rest` each frame
        double rest = 0.0;
        double factor = 0.0;
        switch (voice.stage) {
        case Stage::Off:
        case Stage::Delay:
        case Stage::Attack:
            return 0;
        case Stage::Hold:
            most = std::min(most, voice.stageLeft);
            break;
        case Stage::Decay: // its last frame starts the sustain
            most = std::min(most, voice.stageLeft - 1);
            moves = true;
            rest = voice.sustain;
            factor = voice.decayCoefficient;
            break;
        case Stage::Sustain:
            if (voice.sustain <= 0.0) {
                return 0;
            }
            break;
        case Stage::Release:
            moves = true;
            factor = voice.releaseCoefficient;
            break;
        }
        if (voice.left.none() || !(voice.position >= 1.0) || !(voice.step > 0.0)) {
            return 0;
        }
        const double limit = looping ? voice.loopEnd : voice.end;
        const f4::F4 gain = f4::all(voice.gain);
        std::size_t made = 0;
        for (; static_cast<std::int64_t>(made) + 4 <= most; made += 4) {
            const double p0 = voice.position;
            const double p1 = p0 + voice.step;
            const double p2 = p1 + voice.step;
            const double p3 = p2 + voice.step;
            const double next = p3 + voice.step;
            if (!(p3 + 2.0 < limit) || !(next < limit)) {
                break;
            }
            double l0 = voice.level;
            double l1 = l0;
            double l2 = l0;
            double l3 = l0;
            if (moves) {
                l0 = nearer(l0, rest, factor);
                l1 = nearer(l0, rest, factor);
                l2 = nearer(l1, rest, factor);
                l3 = nearer(l2, rest, factor);
                if (voice.stage == Stage::Release && l3 < std::max(kSilent, voice.tail)) {
                    break;
                }
            }
            const auto i0 = static_cast<std::int64_t>(p0);
            const auto i1 = static_cast<std::int64_t>(p1);
            const auto i2 = static_cast<std::int64_t>(p2);
            const auto i3 = static_cast<std::int64_t>(p3);
            const f4::F4 t = f4::of(static_cast<float>(p0 - static_cast<double>(i0)),
                                    static_cast<float>(p1 - static_cast<double>(i1)),
                                    static_cast<float>(p2 - static_cast<double>(i2)),
                                    static_cast<float>(p3 - static_cast<double>(i3)));
            const f4::F4 level =
                f4::of(static_cast<float>(l0 * voice.damp), static_cast<float>(l1 * voice.damp),
                       static_cast<float>(l2 * voice.damp), static_cast<float>(l3 * voice.damp));
            const auto four = [&](const Frames& side) {
                f4::F4 y0 = side.four(i0 - 1);
                f4::F4 y1 = side.four(i1 - 1);
                f4::F4 y2 = side.four(i2 - 1);
                f4::F4 y3 = side.four(i3 - 1);
                f4::transpose(y0, y1, y2, y3);
                return hermite(y0, y1, y2, y3, t) * gain * level;
            };
            const f4::F4 value = four(voice.left);
            if (f4::zeros(value - value) != 0xFU) {
                break; // one is not finite
            }
            if constexpr (Sides) {
                const f4::F4 other = four(voice.right);
                if (f4::zeros(other - other) != 0xFU) {
                    break;
                }
                f4::storeu(right.data() + made, other);
            }
            f4::storeu(out.data() + made, value);
            voice.position = next;
            voice.level = l3;
        }
        if (voice.stage == Stage::Hold || voice.stage == Stage::Decay) {
            voice.stageLeft -= static_cast<std::int64_t>(made);
        }
        return made;
    }

    // Adds a voice to `out`, or to the two sides of `Stereo`. A voice with a
    // sample of `Sides` plays each on its own, averaged for `out` alone.
    template <bool Stereo = false, bool Sides = false>
    void play(Voice& voice, std::span<float> out, std::span<float> right = {},
              float pan = 0.0f) const noexcept {
        if (voice.wait > 0) {
            const auto waited = std::min(voice.wait, static_cast<std::int64_t>(out.size()));
            voice.wait -= waited;
            out = out.subspan(static_cast<std::size_t>(waited));
            if constexpr (Stereo) {
                right = right.subspan(static_cast<std::size_t>(waited));
            }
        }
        const bool looping = voice.loops && (!voice.loopsHeld || voice.held);
        const auto add = [&](std::size_t frame, float value, [[maybe_unused]] float other) {
            if constexpr (Stereo) {
                out[frame] += value * (1.0f - pan) * 0.5f;
                right[frame] += other * (1.0f + pan) * 0.5f;
            } else {
                out[frame] += value;
            }
        };
        std::array<float, 64> run{};
        std::array<float, 64> runRight{};
        for (std::size_t n = 0; n < out.size(); ++n) {
            for (std::size_t made = 1; made > 0 && settled(voice); n += made) {
                made =
                    steady<Sides>(voice, std::span(run).first(std::min(run.size(), out.size() - n)),
                                  runRight, looping);
                for (std::size_t i = 0; i < made; ++i) {
                    if constexpr (Sides && Stereo) {
                        add(n + i, run[i], runRight[i]);
                    } else if constexpr (Sides) {
                        add(n + i, 0.5f * (run[i] + runRight[i]), 0.0f);
                    } else {
                        add(n + i, run[i], run[i]);
                    }
                }
            }
            if (n == out.size()) {
                return;
            }
            if (voice.left.none() || !finite(voice.position) || voice.position < 0.0 ||
                !finite(voice.step) || voice.step <= 0.0 || !finite(voice.end) ||
                voice.end <= 0.0) {
                voice.stage = Stage::Off;
                return;
            }
            if (looping && voice.position >= voice.loopEnd) {
                const double wrapped =
                    wrapLoopPosition(voice.position, voice.loopStart, voice.loopEnd);
                if (wrapped < 0.0) {
                    voice.stage = Stage::Off;
                    return;
                }
                voice.position = wrapped;
            } else if (!looping && voice.position >= voice.end) {
                voice.stage = Stage::Off;
                return;
            }
            double level = envelope(voice);
            if (voice.stage == Stage::Off) {
                return;
            }
            if (voice.fadeStep != 0.0f) [[unlikely]] {
                voice.fade += voice.fadeStep;
                if (voice.fade <= 0.0f) {
                    voice.stage = Stage::Off;
                    return;
                }
                if (voice.fade >= 1.0f) {
                    voice.fade = 1.0f;
                    voice.fadeStep = 0.0f;
                }
                level *= static_cast<double>(std::sqrt(voice.fade));
            }
            if (voice.joinPhase < 1.0) [[unlikely]] {
                level *= static_cast<double>(joinGain(voice));
                voice.joinPhase += voice.joinStep;
                if (voice.outgoing && voice.joinPhase >= 1.0) {
                    voice.stage = Stage::Off;
                    return;
                }
            }
            if (voice.fallStep > 0.0) [[unlikely]] {
                voice.falling -= voice.fallStep;
                if (voice.falling <= 0.0) {
                    voice.stage = Stage::Off;
                    return;
                }
                level *= voice.slidOff ? voice.falling * voice.falling : voice.falling;
            }
            if (voice.gainFrames > 0) [[unlikely]] {
                voice.gain = --voice.gainFrames == 0 ? voice.gainTo : voice.gain + voice.gainStep;
            }
            float value = sounded(voice, voice.left, 0, looping) * voice.gain *
                          static_cast<float>(level * voice.damp);
            float other = 0.0f;
            if constexpr (Sides) {
                other = sounded(voice, voice.right, 1, looping) * voice.gain *
                        static_cast<float>(level * voice.damp);
                if constexpr (!Stereo) {
                    value = 0.5f * (value + other);
                }
            }
            if (voice.lowPass < 1.0f) {
                voice.filtered += voice.lowPass * (value - voice.filtered);
                value = voice.filtered;
                if constexpr (Stereo && Sides) {
                    voice.filteredRight += voice.lowPass * (other - voice.filteredRight);
                    other = voice.filteredRight;
                }
            }
            if (voice.palmPole > 0.0f) [[unlikely]] {
                value = underPalm(voice, value, 0);
                if constexpr (Stereo && Sides) {
                    other = underPalm(voice, other, 1);
                }
            }
            if constexpr (!Sides) {
                other = value;
            }
            if (!finite(value) || !finite(other)) {
                voice.stage = Stage::Off;
                return;
            }
            add(n, value, other);
            if (voice.rub > 0) [[unlikely]] {
                --voice.rub;
            } else {
                voice.damp *= voice.dampCoefficient;
                voice.palm *= voice.palmStep;
            }
            if (voice.glide > 0) {
                voice.step = clampStep(voice.step * voice.stepFactor);
                if (--voice.glide == 0) {
                    voice.step = clampStep(voice.baseStep * std::exp2(voice.centsTarget / 1200.0));
                }
            }
            voice.position += voice.step;
            if (voice.barred) [[unlikely]] {
                keepUp(voice, looping);
            }
            if (looping && voice.position >= voice.loopEnd) {
                const double wrapped =
                    wrapLoopPosition(voice.position, voice.loopStart, voice.loopEnd);
                if (wrapped < 0.0) {
                    voice.stage = Stage::Off;
                    return;
                }
                voice.position = wrapped;
            } else if (!looping && (!finite(voice.position) || voice.position >= voice.end)) {
                voice.stage = Stage::Off;
                return;
            }
            if (voice.damp < kSilent * kSilent) {
                voice.stage = Stage::Off;
                return;
            }
        }
    }

    std::shared_ptr<const SfzData> data_;
    double rate_;
    std::unique_ptr<std::array<Stroke, core::kMidiValues>> drums_; ///< by a stroke's id
    float level_ = 1.0f;                                           ///< of every voice struck
    bool fretted_;             ///< every note is picked: legato only when joined
    bool live_ = false;        ///< on the audio thread: no file is read
    std::vector<bool> wanted_; ///< by sample, those a rehearsal has asked for; empty out of one
    std::array<Voice, kVoices> voices_{};
    std::int64_t lastStroke_ = -1;
    bool alternate_ = false;
    std::vector<std::uint32_t> sequence_; ///< per region: notes it has matched
    std::array<int, core::kMidiValues> cc_{};
    // How loud each group of microphones is to be, by controller: written by the
    // control thread, read by the audio thread before each stroke and render. Null for a
    // kit without them.
    using MicrophoneLevels = std::array<std::atomic<int>, core::kMidiValues>;
    std::unique_ptr<MicrophoneLevels> microphones_;
    int switch_ = -1;
    NoteTable<Held> notes_; ///< the notes held
    std::int64_t frame_ = 0;
    std::int64_t lead_ = 0; ///< frames until the time of the note being struck (noteOnAhead())
    std::uint64_t order_ = 0;
    std::uint64_t random_ = 0x9E3779B97F4A7C15ULL;
    double chance_ = 0.0; ///< the last note's own number, of draw()
    double barLow_ = 0.0; ///< the furthest down the bar has been since it last was back, in cents
    std::int64_t handLanded_ = -1; ///< the frame the palm last came down at
    std::uint32_t player_ = 0;     ///< NoteStrike::player of the last note
};

// Makes `audio` the `sample` a bank keeps: with two sides when it has two
// channels that differ and `sides` are wanted, else its channels averaged.
void keep(SfzSample& sample, WavAudio audio, bool sides) {
    sample.rate = clampSampleRate(audio.format.sampleRate);
    if (sides && audio.format.channels == 2) {
        const std::size_t frames = audio.frames();
        for (std::size_t i = 0; i < frames; ++i) {
            if (audio.samples[2 * i] != audio.samples[(2 * i) + 1]) {
                std::vector<float> left(frames);
                std::vector<float> right(frames);
                for (std::size_t f = 0; f < frames; ++f) {
                    left[f] = audio.samples[2 * f];
                    right[f] = audio.samples[(2 * f) + 1];
                }
                sample.left.hold(std::move(left));
                sample.right.hold(std::move(right));
                return;
            }
        }
    }
    sample.left.hold(std::move(audio).intoMono());
}

// What a sample is known by: its resolved file, that file's size and time, so
// that a file written again is another sample, and whether it may have two sides.
std::string sampleKey(const std::filesystem::path& file, bool sides) {
    std::error_code error;
    const std::filesystem::directory_entry entry(file, error); // one question on Windows
    const auto size = entry.file_size(error);
    const auto time = entry.last_write_time(error);
    return std::format("{}|{}|{}|{}", files::genericUtf8(file), size,
                       static_cast<long long>(time.time_since_epoch().count()), sides ? 2 : 1);
}

std::string togetherMessage(const SampleBudget& memory) {
    return std::format("the sampled instruments open together exceed {} MiB of memory",
                       memory.limit() >> 20U);
}

enum class Refused : std::uint8_t { No, Own, Together }; // by which memory

// The sample of `file`: the one another instrument holds, or read now. Null for
// one that cannot be read or holds nothing, and for one `refused`: over the
// instrument's `own` limit, or the `memory` all share.
std::shared_ptr<const SfzSample> readSample(const std::filesystem::path& file,
                                            SharedSamples& shared,
                                            const std::shared_ptr<SampleBudget>& memory,
                                            SampleBudget& own, bool sides, Refused& refused) {
    const std::string key = sampleKey(file, sides);
    std::shared_ptr<const SfzSample> sample = shared.find(key);
    std::shared_ptr<SfzSample> read;
    if (!sample) {
        auto wav = readAudioFile(file);
        if (!wav || wav->frames() == 0) {
            return nullptr;
        }
        read = std::make_shared<SfzSample>(memory);
        keep(*read, *std::move(wav), sides);
    }
    if (!own.take(sample ? sample->bytes() : read->bytes())) {
        refused = Refused::Own;
        return nullptr;
    }
    if (read) {
        sample = shared.share(key, read);
        if (!sample) {
            refused = Refused::Together;
        }
    }
    return sample;
}

// The samples a program names, read on every core (the program's worker
// pool). Each task makes its file the sample kept as soon as it is decoded,
// so what was decoded is let go before the task reads another: loading holds
// the final samples and only the files in flight.
// A file another instrument holds is not read again. Each counts in the
// instrument's own limit, `maxBytes`, and those read here take their part of the
// memory all share; none is read after one that does not fit or once `limits`
// say to stop.
struct ReadSamplesResult {
    std::vector<std::shared_ptr<const SfzSample>> samples; // null for one missing or empty
    std::string error;    // empty when all were read or are missing
    bool overOwn = false; // the error: more than the bank may take
};

ReadSamplesResult readSamples(const std::vector<std::filesystem::path>& paths,
                              const LoadLimits& limits, std::size_t maxBytes, bool sides) {
    enum class Ended : std::uint8_t { Read, Stopped, OverOwn, OverTogether };
    ReadSamplesResult result;
    result.samples.resize(paths.size());
    SampleBudget own(maxBytes);
    SharedSamples alone; // for an instrument opened by itself
    SharedSamples& shared = limits.samples ? *limits.samples : alone;
    std::atomic<Ended> ended{Ended::Read};
    ReadingBatch batch(shared, paths.size());
    const auto readOne = [&](std::size_t i) {
        if (ended.load(std::memory_order_relaxed) != Ended::Read) {
            return;
        }
        if (limits.stop()) {
            ended.store(Ended::Stopped, std::memory_order_relaxed);
            return;
        }
        auto refused = Refused::No;
        result.samples[i] = readSample(paths[i], shared, limits.memory, own, sides, refused);
        batch.one();
        if (refused != Refused::No) {
            ended.store(refused == Refused::Own ? Ended::OverOwn : Ended::OverTogether,
                        std::memory_order_relaxed);
        }
    };
    core::forEachIndex(0, paths.size(), core::threadsFor(0, paths.size(), 2, paths.size()),
                       readOne);
    switch (ended.load(std::memory_order_relaxed)) {
    case Ended::Read:
        break;
    case Ended::Stopped:
        result.error = "no longer wanted";
        break;
    case Ended::OverOwn:
        result.overOwn = true;
        result.error = std::format("SFZ bank exceeds the {} byte sample limit", maxBytes);
        break;
    case Ended::OverTogether:
        result.error = togetherMessage(*limits.memory);
        break;
    }
    return result;
}

// Whether a library's name for a control holds one of `words`, in any case.
bool names(std::string_view label, std::initializer_list<std::string_view> words) {
    std::string lower(label);
    std::ranges::transform(lower, lower.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return std::ranges::any_of(
        words, [&lower](std::string_view word) { return lower.find(word) != std::string::npos; });
}

// Whether a region's choice or its sound depends on controller `cc`.
bool listensTo(const SfzProgram& program, int cc) {
    return std::ranges::any_of(program.regions, [cc](const SfzRegion& region) {
        return std::ranges::any_of(region.ccRanges,
                                   [cc](const SfzCcRange& range) { return range.cc == cc; }) ||
               std::ranges::any_of(region.ccModulations, [cc](const SfzCcModulation& modulation) {
                   return modulation.cc == cc;
               });
    });
}

// The library's keyswitches and controllers for the techniques, by their names:
// the first keyswitch named for each, and for a palm mute without one, a
// controller named for muting that some region listens to.
SfzTechniques findTechniques(const SfzProgram& program) {
    SfzTechniques found;
    // The keyswitch plain notes play on: the one the library starts on.
    int started = -1;
    for (const SfzRegion& region : program.regions) {
        if (region.swDefault >= 0) {
            started = region.swDefault;
            break;
        }
    }
    for (const SfzRegion& region : program.regions) {
        if (region.swLast < 0) {
            continue;
        }
        SfzTechnique* technique = nullptr;
        if (names(region.swLabel, {"harm"})) {
            technique = &found.of(core::Technique::Harmonic);
        } else if (names(region.swLabel, {"dead", "ghost"})) {
            technique = &found.of(core::Technique::Dead);
        } else if (names(region.swLabel, {"palm", "mute"})) {
            technique = &found.of(core::Technique::PalmMute);
        } else if (names(region.swLabel, {"legato", "hammer", "pull", "slur"})) {
            technique = &found.legato;
        } else if (names(region.swLabel, {"slap"})) {
            technique = &found.of(core::Technique::Slap);
        } else if (names(region.swLabel, {"pop"})) {
            technique = &found.of(core::Technique::Pop);
        } else if (names(region.swLabel, {"tap"})) {
            technique = &found.of(core::Technique::Tap);
        } else if (region.swLast == started ||
                   names(region.swLabel, {"sustain", "normal", "open", "plain"})) {
            // The keyswitch of plain notes, which brings them back (ADR-0445).
            technique = &found.of(core::Technique::Plain);
        }
        if (technique != nullptr && !technique->found()) {
            *technique = {.keyswitch = region.swLast, .cc = -1, .label = region.swLabel};
        }
    }
    SfzTechnique& palmMute = found.of(core::Technique::PalmMute);
    for (int cc = 0; cc <= core::kMidiMax && !palmMute.found(); ++cc) {
        const std::string& label = program.ccLabels[static_cast<std::size_t>(cc)];
        if (names(label, {"palm", "mut"}) && listensTo(program, cc)) {
            palmMute = {.keyswitch = -1, .cc = cc, .label = label};
        }
    }
    return found;
}

std::vector<float> generator(std::string_view name) {
    if (name == "*sine") {
        std::vector<float> frames(kGeneratorFrames);
        for (std::size_t i = 0; i < frames.size(); ++i) {
            frames[i] =
                static_cast<float>(std::sin(2.0 * std::numbers::pi * static_cast<double>(i) /
                                            static_cast<double>(kGeneratorFrames)));
        }
        return frames;
    }
    if (name == "*silence") {
        return std::vector<float>(kGeneratorFrames, 0.0f);
    }
    return {};
}

std::expected<std::shared_ptr<const SfzBank>, std::string>
finishBank(std::shared_ptr<SfzData> data, SfzProgram program,
           std::span<const std::uint32_t> sampleOfRegion);

std::expected<std::shared_ptr<const SfzBank>, std::string>
loadSfzBankImpl(SfzProgram program, const detail::SfzRoot* preopenedRoot,
                const std::filesystem::path& folder, std::string name,
                const detail::SfzBudget& budget, const LoadLimits& limits) {
    if (program.regions.size() > budget.maxRegions) {
        return std::unexpected(
            std::format("SFZ bank exceeds the {} region limit", budget.maxRegions));
    }
    auto data = std::make_shared<SfzData>();
    data->name = std::move(name);

    // Deduplicate sample names after lexically_normal() (and generator names verbatim).
    std::map<std::string, std::uint32_t> keyIndexOf;
    std::vector<std::string> uniqueKeys;
    std::vector<std::uint32_t> regionKey(program.regions.size(), 0);
    for (std::size_t r = 0; r < program.regions.size(); ++r) {
        const std::string& rawSample = program.regions[r].sample;
        std::string key =
            rawSample.starts_with('*') ? rawSample : detail::normalizeLexicalSamplePath(rawSample);
        const auto [it, inserted] =
            keyIndexOf.try_emplace(key, static_cast<std::uint32_t>(uniqueKeys.size()));
        if (inserted) {
            uniqueKeys.push_back(std::move(key));
        }
        regionKey[r] = it->second;
    }

    // Resolve paths, on every core (each asks the system several times), and
    // deduplicate again by canonical resolved path so aliases/symlinks pointing
    // to the same file are decoded and stored once.
    std::vector<std::filesystem::path> files;
    std::map<std::filesystem::path, std::size_t> fileIndexOf;
    std::vector<std::size_t> fileOf(uniqueKeys.size(), uniqueKeys.size());
    const bool hasFileSamples = std::ranges::any_of(
        uniqueKeys, [](const std::string& sampleName) { return !sampleName.starts_with('*'); });
    std::optional<detail::SfzRoot> ownedRoot;
    const detail::SfzRoot* root = preopenedRoot;
    if (root == nullptr && hasFileSamples) {
        if (auto opened = detail::SfzRoot::open(folder); opened) {
            ownedRoot = std::move(*opened);
            root = &*ownedRoot;
        }
    }
    std::vector<std::filesystem::path> resolved(uniqueKeys.size()); // empty for none
    core::forEachIndex(0, uniqueKeys.size(),
                       core::threadsFor(0, uniqueKeys.size(), 2, uniqueKeys.size()),
                       [&](std::size_t i) {
                           if (!uniqueKeys[i].starts_with('*') && root != nullptr) {
                               resolved[i] = root->resolve(uniqueKeys[i]).value_or("");
                           }
                       });
    for (std::size_t i = 0; i < uniqueKeys.size(); ++i) {
        if (!resolved[i].empty()) {
            const auto [it, inserted] = fileIndexOf.try_emplace(resolved[i], files.size());
            if (inserted) {
                files.push_back(std::move(resolved[i]));
            }
            fileOf[i] = it->second;
        }
    }
    if (files.size() > budget.maxSamples) {
        return std::unexpected(
            std::format("SFZ bank exceeds the {} sample file limit", budget.maxSamples));
    }

    ReadSamplesResult read;
    if (!limits.asPlayed) {
        read = readSamples(files, limits, budget.maxBytes, limits.sides);
    }
    if (read.overOwn && limits.sides) {
        // Too large with both sides: averaged it may fit.
        read.samples.clear();
        read = readSamples(files, limits, budget.maxBytes, false);
    }
    if (!read.error.empty()) {
        return std::unexpected(std::move(read.error));
    }

    std::vector<std::uint32_t> sampleOfFile(files.size(), UINT32_MAX);
    std::vector<std::uint32_t> sampleOfKey(uniqueKeys.size(), UINT32_MAX);
    std::vector<bool> usableKey(uniqueKeys.size(), false);
    std::vector<std::filesystem::path> later; // by sample, with `asPlayed`
    for (std::size_t i = 0; i < uniqueKeys.size(); ++i) {
        if (uniqueKeys[i].starts_with('*')) {
            std::vector<float> frames = generator(uniqueKeys[i]);
            if (!frames.empty()) {
                sampleOfKey[i] = static_cast<std::uint32_t>(data->samples.size());
                const auto sample = std::make_shared<SfzSample>();
                sample->left.hold(std::move(frames));
                sample->generator = true;
                data->samples.push_back(sample);
                usableKey[i] = true;
            }
        } else if (fileOf[i] < files.size()) {
            const std::size_t fileIdx = fileOf[i];
            if (sampleOfFile[fileIdx] != UINT32_MAX) {
                sampleOfKey[i] = sampleOfFile[fileIdx];
                usableKey[i] = true;
            } else if (limits.asPlayed || read.samples[fileIdx]) {
                const std::uint32_t sampleIdx = static_cast<std::uint32_t>(data->samples.size());
                if (limits.asPlayed) {
                    later.resize(sampleIdx + 1);
                    later.back() = files[fileIdx];
                    data->samples.push_back(nullptr);
                } else {
                    data->samples.push_back(std::move(read.samples[fileIdx]));
                }
                sampleOfFile[fileIdx] = sampleIdx;
                sampleOfKey[i] = sampleIdx;
                usableKey[i] = true;
            }
        }
    }

    for (auto& index : regionKey) {
        index = usableKey[index] ? sampleOfKey[index] : UINT32_MAX;
    }
    if (limits.asPlayed) {
        later.resize(data->samples.size());
        data->shelf = std::make_unique<SampleShelf>(std::move(data->samples), std::move(later),
                                                    limits, budget.maxBytes);
        data->samples.clear();
    }
    SfzData& made = *data; // the bank's from here on, but for what is said below
    auto bank = finishBank(std::move(data), std::move(program), regionKey);
    if (bank && made.shelf) {
        // What plays for a sample unread is read with the instrument.
        std::vector<std::uint32_t> first(made.standIns);
        std::ranges::sort(first);
        first.erase(std::ranges::unique(first).begin(), first.end());
        core::forEachIndex(0, first.size(), core::threadsFor(0, first.size(), 2, first.size()),
                           [&](std::size_t i) {
                               if (!limits.stop()) {
                                   made.want(first[i]);
                               }
                           });
        if (limits.stop()) {
            return std::unexpected("no longer wanted");
        }
        // The others are taken to be as these are.
        made.stereo = std::ranges::any_of(first, [&made](std::uint32_t region) {
            const SfzSample* const sample = made.sampleOf(region);
            return sample != nullptr && sample->right.size() > 0;
        });
        if (made.shelf->failed() == first.size()) {
            return std::unexpected(
                std::format("no sample could be read: {}", made.program.regions[0].sample));
        }
    }
    return bank;
}

// By region, the one whose sample plays for it while its own is not read: of the
// same key and, on a hi-hat, opening (`hat` is its pedal's controller), the
// plainest, at a middling force and on its first take. A guitar has dozens of
// ways to play a key: one for each would be most of its samples.
std::vector<std::uint32_t> standInsOf(const SfzProgram& program, int defaultSwitch, int hat) {
    constexpr int kMiddling = 80;
    const std::vector<SfzRegion>& regions = program.regions;
    // How many of its conditions a plain note does not meet.
    const auto unmet = [&](const SfzRegion& region) {
        const auto out = std::ranges::count_if(region.ccRanges, [&](const SfzCcRange& range) {
            if (!core::isMidi(range.cc)) {
                return false;
            }
            const int value = program.ccDefaults[static_cast<std::size_t>(range.cc)];
            return value < range.lo || value > range.hi;
        });
        return out + (region.swLast >= 0 && region.swLast != defaultSwitch ? 1 : 0);
    };
    const auto opening = [hat](const SfzRegion& region) {
        const auto range = std::ranges::find(region.ccRanges, hat, &SfzCcRange::cc);
        return hat < 0 || range == region.ccRanges.end() ? std::pair(0, core::kMidiMax)
                                                         : std::pair(range->lo, range->hi);
    };
    const auto better = [&](const SfzRegion& a, const SfzRegion& b) {
        const auto from = [](const SfzRegion& region) {
            return std::max({region.loVel - kMiddling, kMiddling - region.hiVel, 0});
        };
        return std::tuple(unmet(a), from(a), a.seqPosition, a.loRand) <
               std::tuple(unmet(b), from(b), b.seqPosition, b.loRand);
    };
    const auto same = [&](const SfzRegion& a, const SfzRegion& b) {
        return a.loKey == b.loKey && a.hiKey == b.hiKey && a.trigger == b.trigger &&
               opening(a) == opening(b);
    };
    std::vector<std::uint32_t> places; // the best of each so far
    std::vector<std::size_t> placeOf(regions.size());
    for (std::uint32_t r = 0; r < regions.size(); ++r) {
        const auto found = std::ranges::find_if(
            places, [&](std::uint32_t best) { return same(regions[best], regions[r]); });
        placeOf[r] = static_cast<std::size_t>(found - places.begin());
        if (found == places.end()) {
            places.push_back(r);
        } else if (better(regions[r], regions[*found])) {
            *found = r;
        }
    }
    std::vector<std::uint32_t> standIns(regions.size());
    std::ranges::transform(placeOf, standIns.begin(),
                           [&places](std::size_t place) { return places[place]; });
    return standIns;
}

// The keys of `program` a percussion track can play, each under the name the
// kit gives it: a stroke, or one and what tells this take of it from others,
// `label_key99=Half-open hi-hat: tip 2`. A key without a name is its General
// MIDI stroke. None for a program whose keys are strokes already.
// `hat` is the controller of the hi-hat's pedal, -1 for none.
std::vector<KitKey> kitOf(const SfzProgram& program,
                          std::span<const std::vector<std::uint32_t>> onKey, int hat) {
    std::vector<KitKey> kit;
    for (int key = 1; core::isMidi(key) && !program.percussion; ++key) {
        const auto at = static_cast<std::size_t>(key);
        if (onKey[at].empty()) {
            continue;
        }
        const std::string_view label = program.keyLabels[at];
        const std::size_t colon = label.find(": ");
        KitKey& named =
            kit.emplace_back(KitKey{.key = key, .stroke = core::drumNamed(label.substr(0, colon))});
        if (named.stroke == 0) {
            named.name = label;
        } else if (colon != std::string_view::npos) {
            named.name = label.substr(colon + 2);
        }
        if (label.empty() && !core::drumKitKey(key) && core::drumKnown(key)) {
            named.stroke = key;
        }
        named.pedal = hat >= 0 && core::drumOnPedal(named.stroke) &&
                      std::ranges::any_of(onKey[at], [&](std::uint32_t region) {
                          return std::ranges::contains(program.regions[region].ccRanges, hat,
                                                       &SfzCcRange::cc);
                      });
    }
    return kit;
}

// The groups of microphones of `program`, by controller: each controller it
// names that turns the amplitude of some region up (`label_cc25=Room` and
// `amplitude_oncc25`), where it has them. The hi-hat's pedal, `hat`, is none.
std::vector<KitMicrophone> microphonesOf(const SfzProgram& program, int hat) {
    std::vector<KitMicrophone> found;
    for (int cc = 0; core::isMidi(cc); ++cc) {
        const auto at = static_cast<std::size_t>(cc);
        if (program.ccLabels[at].empty() || cc == hat) {
            continue;
        }
        double depth = 0.0; // of the region it turns up most
        for (const SfzRegion& region : program.regions) {
            for (const SfzCcModulation& modulation : region.ccModulations) {
                if (modulation.cc == cc && modulation.target == SfzTarget::Amplitude) {
                    depth = std::max(depth, modulation.depth);
                }
            }
        }
        if (depth > 0.0) {
            found.push_back({.controller = cc,
                             .level = program.ccDefaults[at],
                             .full = depth / 100.0,
                             .name = program.ccLabels[at]});
        }
    }
    return found;
}

std::expected<std::shared_ptr<const SfzBank>, std::string>
finishBank(std::shared_ptr<SfzData> data, SfzProgram kept,
           std::span<const std::uint32_t> sampleOfRegion) {
    // The regions whose sample was read, and the keys that strike them.
    auto regions = std::move(kept.regions);
    kept.regions.clear();
    kept.regions.reserve(regions.size());
    std::set<std::string> missing;
    for (std::size_t idx = 0; idx < regions.size(); ++idx) {
        auto& rawRegion = regions[idx];
        if (sampleOfRegion[idx] == UINT32_MAX) {
            missing.insert(rawRegion.sample);
            continue;
        }
        if (rawRegion.end == 0) {
            continue;
        }
        SfzRegion region = std::move(rawRegion);
        clampRegionBounds(region);
        const auto r = static_cast<std::uint32_t>(kept.regions.size());
        data->regionSample.push_back(sampleOfRegion[idx]);
        const int lo = core::clampMidi(region.loKey);
        const int hi = core::clampMidi(region.hiKey);
        for (int key = lo; key <= hi; ++key) {
            auto& list = region.trigger == SfzTrigger::Release
                             ? data->offKey[static_cast<std::size_t>(key)]
                             : data->onKey[static_cast<std::size_t>(key)];
            list.push_back(r);
        }
        if (region.scrape) {
            data->scrape = lo;
        }
        if (region.swLoKey >= 0 && region.swHiKey >= region.swLoKey) {
            for (int key = region.swLoKey; key <= std::min(region.swHiKey, core::kMidiMax); ++key) {
                data->switches[static_cast<std::size_t>(key)] = true;
            }
        }
        if (core::isMidi(region.swLast)) {
            data->switches[static_cast<std::size_t>(region.swLast)] = true;
            const auto select = [&](std::string_view label, int& key) {
                if (key < 0 && region.swLabel == label) {
                    key = region.swLast;
                }
            };
            select("Sustain", data->sustain);
            select("HammerOn", data->hammer);
            select("PullOff", data->pull);
            select("SlideUp", data->slideUp);
            select("StrumDown", data->strumDown);
            select("StrumUp", data->strumUp);
            select("StrumDamped", data->strumMute);
            select("SlideDown", data->slideDown);
            select("DragUp", data->dragUp);
            select("DragDown", data->dragDown);
            select("SlideIn", data->slideIn);
            select("SlideInUp", data->slideInUp);
            select("SlideInDown", data->slideInDown);
            select("SlideOut", data->slideOut);
            select("SlideOutUp", data->slideOutUp);
            select("SlideOutDown", data->slideOutDown);
            select("Pinch", data->pinch);
            select("BarRattle", data->rattle);
            select("BarReturn", data->barReturn);
            select("HandDown", data->handDown);
            select("Accent", data->accent);
        }
        if (data->defaultSwitch < 0 && region.swDefault >= 0) {
            data->defaultSwitch = region.swDefault;
        }
        kept.regions.push_back(std::move(region));
    }
    data->missing.assign(missing.begin(), missing.end());
    if (kept.regions.empty()) {
        return std::unexpected(data->missing.empty() ? std::string("no region with a sample")
                                                     : std::format("no sample could be read: {}",
                                                                   data->missing.front()));
    }
    if (!data->shelf) {
        std::vector<bool> usedSample(data->samples.size(), false);
        for (const std::uint32_t sampleIdx : data->regionSample) {
            usedSample[sampleIdx] = true;
        }
        for (std::size_t i = 0; i < data->samples.size(); ++i) {
            if (!usedSample[i]) {
                data->samples[i].reset();
            }
        }
        data->stereo = std::ranges::any_of(
            data->samples, [](const auto& sample) { return sample && sample->right.size() > 0; });
    }
    data->techniques = sfzTechniques(kept);
    const auto& labels = kept.ccLabels;
    const auto labelled = [&](std::string_view label) {
        const auto it = std::ranges::find(labels, label);
        return it != labels.end() ? static_cast<int>(it - labels.begin()) : -1;
    };
    data->stringController = labelled("StringNumber");
    data->strokeController = labelled("Stroke");
    data->hatController = labelled("HiHatPedal");
    data->palmed = std::ranges::any_of(kept.regions, &SfzRegion::palmed);
    if (data->shelf) {
        data->standIns = standInsOf(kept, data->defaultSwitch, data->hatController);
    }
    data->kit = kitOf(kept, data->onKey, data->hatController);
    // The edge of a hi-hat is one key, also closed, when its pedal opens it.
    const auto closes = [&](const KitKey& key) {
        return key.stroke == 42 ||
               (key.pedal &&
                std::ranges::any_of(data->onKey[static_cast<std::size_t>(key.key)],
                                    [&](std::uint32_t r) {
                                        return std::ranges::all_of(
                                            kept.regions[r].ccRanges, [&](const SfzCcRange& range) {
                                                const int at = core::hatPedalOf(42);
                                                return range.cc != data->hatController ||
                                                       (range.lo <= at && at <= range.hi);
                                            });
                                    }));
    };
    for (const KitKey& key : data->kit) {
        if (data->hatEdge < 0 && names(key.name, {"edge", "shank", "shoulder"}) && closes(key)) {
            data->hatEdge = key.key;
        } else if (data->rimshot < 0 && key.stroke == 91) {
            data->rimshot = key.key;
        } else if (data->offCentre < 0 && key.stroke == 38 &&
                   names(key.name, {"off centre", "off-centre", "off center", "off-center"})) {
            data->offCentre = key.key;
        }
    }
    data->microphones = microphonesOf(kept, data->hatController);
    data->program = std::move(kept);
    return std::make_shared<const SfzBank>(std::move(data));
}

} // namespace

SampleShelf::SampleShelf(std::vector<std::shared_ptr<const SfzSample>> samples,
                         std::vector<std::filesystem::path> files, const LoadLimits& limits,
                         std::size_t maxBytes)
    : files_(std::move(files)), memory_(limits.memory),
      shared_(limits.samples ? limits.samples : std::make_shared<SharedSamples>()), own_(maxBytes),
      sides_(limits.sides), held_(std::move(samples)), once_(held_.size()), ready_(held_.size()) {
    for (std::size_t i = 0; i < held_.size(); ++i) {
        ready_[i].store(held_[i].get(), std::memory_order_relaxed);
    }
}

void SampleShelf::read(const std::vector<bool>& wanted) noexcept {
    const auto missing = [&](std::size_t i) {
        return wanted[i] && ready(i) == nullptr;
    };
    try {
        std::vector<std::size_t> now;
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            if (missing(i)) {
                now.push_back(i);
            }
        }
        ReadingBatch batch(*shared_, now.size());
        core::forEachIndex(0, now.size(), core::threadsFor(0, now.size(), 2, now.size()),
                           [&](std::size_t i) {
                               read(now[i]);
                               batch.one();
                           });
    } catch (const std::exception&) { // no memory for the list, or no thread: one by one
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            if (missing(i)) {
                read(i);
            }
        }
    }
}

bool SampleShelf::read(std::size_t i) noexcept {
    if (ready(i) != nullptr) {
        return true;
    }
    std::call_once(once_[i], [&] {
        try {
            auto refused = Refused::No;
            held_[i] = readSample(files_[i], *shared_, memory_, own_, sides_, refused);
        } catch (const std::exception&) { // no memory, or a file system that fails
            held_[i] = nullptr;
        }
        if (held_[i]) {
            ready_[i].store(held_[i].get(), std::memory_order_release);
        } else {
            failed_.fetch_add(1);
        }
    });
    return ready(i) != nullptr;
}

std::expected<std::shared_ptr<const SfzBank>, std::string>
SfzBank::fromSamples(SfzProgram program, std::map<std::string, MonoRecording> samples,
                     std::string name, const LoadLimits& limits) {
    const detail::SfzBudget budget;
    if (program.regions.size() > budget.maxRegions || samples.size() > budget.maxSamples) {
        return std::unexpected("instrument exceeds sampler limits");
    }
    SampleBudget own(budget.maxBytes);
    auto data = std::make_shared<SfzData>();
    data->name = std::move(name);
    std::map<std::string, std::uint32_t> ids;
    data->samples.reserve(samples.size());
    for (auto& [key, recording] : samples) {
        if (recording.frames.empty() || !std::isfinite(recording.rate) || recording.rate <= 0) {
            return std::unexpected("invalid recording");
        }
        const auto sample = std::make_shared<SfzSample>(limits.memory);
        sample->left.hold(std::move(recording.frames));
        sample->rate = clampSampleRate(recording.rate);
        if (!own.take(sample->bytes())) {
            return std::unexpected("sampler memory limit reached");
        }
        if (!sample->share.take(sample->bytes())) {
            return std::unexpected(togetherMessage(*limits.memory));
        }
        ids.emplace(key, static_cast<std::uint32_t>(data->samples.size()));
        data->samples.push_back(sample);
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(program.regions.size());
    for (const auto& region : program.regions) {
        auto found = ids.find(region.sample);
        if (found == ids.end()) {
            return std::unexpected("recording missing from instrument");
        }
        indices.push_back(found->second);
    }
    return finishBank(std::move(data), std::move(program), indices);
}

std::expected<std::shared_ptr<const SfzBank>, std::string>
SfzBank::open(const std::filesystem::path& path, const LoadLimits& limits) {
    return detail::openSfzBankBounded(path, {}, limits);
}

namespace detail {

std::expected<std::shared_ptr<const SfzBank>, std::string>
loadSfzBankBounded(SfzProgram program, const std::filesystem::path& folder, std::string name,
                   const SfzBudget& budget, const LoadLimits& limits) {
    return loadSfzBankImpl(std::move(program), nullptr, folder, std::move(name), budget, limits);
}

std::expected<std::shared_ptr<const SfzBank>, std::string>
openSfzBankBounded(const std::filesystem::path& path, const SfzBudget& budget,
                   const LoadLimits& limits) {
    auto read = readSfzWithRoot(path, budget);
    if (!read) {
        return std::unexpected(std::move(read.error()));
    }
    auto bank = loadSfzBankImpl(std::move(read->program), &read->root, {}, files::utf8(path.stem()),
                                budget, limits);
    if (!bank) {
        return std::unexpected(std::format("{}: {}", files::genericUtf8(path), bank.error()));
    }
    return bank;
}

} // namespace detail

std::expected<std::shared_ptr<const SfzBank>, std::string>
SfzBank::load(SfzProgram program, const std::filesystem::path& folder, std::string name,
              const LoadLimits& limits) {
    return detail::loadSfzBankBounded(std::move(program), folder, std::move(name), {}, limits);
}

SfzBank::SfzBank(std::shared_ptr<const SfzData> data) : data_(std::move(data)) {}

std::weak_ptr<const void> SfzBank::samples() const noexcept {
    return data_;
}

core::TrackTechniques SfzTechniques::controls() const noexcept {
    core::TrackTechniques written;
    for (std::size_t i = 0; i < techniques.size(); ++i) {
        written.controls[i] = {.keyswitch = static_cast<std::int16_t>(techniques[i].keyswitch),
                               .cc = static_cast<std::int16_t>(techniques[i].cc)};
    }
    return written;
}

SfzTechniques sfzTechniques(const SfzProgram& program) {
    return findTechniques(program);
}

std::expected<SfzTechniques, std::string> readSfzTechniques(const std::filesystem::path& path) {
    auto program = readSfz(path);
    if (!program) {
        return std::unexpected(program.error());
    }
    return sfzTechniques(*program);
}

bool sfzPlays(SfzTracks tracks, const core::Instrument& instrument) noexcept {
    if (instrument.kind == core::InstrumentKind::Percussion) {
        return tracks == SfzTracks::Percussion;
    }
    switch (tracks) {
    case SfzTracks::Pitched:
        return true;
    case SfzTracks::Percussion:
        return false;
    case SfzTracks::Guitars:
        return instrument.midiProgram >= 24 && instrument.midiProgram <= 31;
    case SfzTracks::Basses:
        return instrument.midiProgram >= 32 && instrument.midiProgram <= 39;
    }
    return false;
}

std::string_view sfzTracksName(SfzTracks tracks) noexcept {
    switch (tracks) {
    case SfzTracks::Pitched:
        return "pitched";
    case SfzTracks::Guitars:
        return "guitars";
    case SfzTracks::Basses:
        return "basses";
    case SfzTracks::Percussion:
        return "percussion";
    }
    return "pitched";
}

std::optional<SfzTracks> sfzTracksFromName(std::string_view name) noexcept {
    for (const SfzTracks tracks :
         {SfzTracks::Pitched, SfzTracks::Guitars, SfzTracks::Basses, SfzTracks::Percussion}) {
        if (name == sfzTracksName(tracks)) {
            return tracks;
        }
    }
    return std::nullopt;
}

const std::string& SfzBank::name() const noexcept {
    return data_->name;
}

const SfzProgram& SfzBank::program() const noexcept {
    return data_->program;
}

const std::vector<std::string>& SfzBank::missingSamples() const noexcept {
    return data_->missing;
}

namespace {

// Calls `each` with every sample of `data` in memory that a file gave.
template <typename Each>
void forSamples(const SfzData& data, Each each) {
    const std::size_t count = data.shelf ? data.shelf->size() : data.samples.size();
    for (std::size_t i = 0; i < count; ++i) {
        const SfzSample* const sample = data.shelf ? data.shelf->ready(i) : data.samples[i].get();
        if (sample != nullptr && !sample->generator) {
            each(*sample);
        }
    }
}

} // namespace

std::size_t SfzBank::sampleCount() const noexcept {
    std::size_t count = 0;
    forSamples(*data_, [&count](const SfzSample&) { ++count; });
    return count;
}

std::size_t SfzBank::sampleBytes() const noexcept {
    std::size_t bytes = 0;
    forSamples(*data_, [&bytes](const SfzSample& sample) { bytes += sample.bytes(); });
    return bytes;
}

std::size_t SfzBank::unreadSamples() const noexcept {
    return data_->missing.size() + (data_->shelf ? data_->shelf->failed() : 0);
}

std::size_t SfzBank::missedStrokes() const noexcept {
    return data_->shelf ? data_->shelf->missed() : 0;
}

const SfzTechniques& SfzBank::techniques() const noexcept {
    return data_->techniques;
}

SoundChoice SfzBank::choose(const core::Instrument& instrument) const {
    return {.name = data_->name,
            .origin = SoundOrigin::Library,
            .library = data_->name,
            .drive = namesADrive(data_->name) ? std::nullopt : driveFor(instrument),
            .techniques = data_->techniques.controls(),
            .kit = instrument.kind == core::InstrumentKind::Percussion
                       ? std::span<const KitKey>(data_->kit)
                       : std::span<const KitKey>{},
            .microphones = instrument.kind == core::InstrumentKind::Percussion
                               ? std::span<const KitMicrophone>(data_->microphones)
                               : std::span<const KitMicrophone>{},
            .missingSamples = unreadSamples(),
            .asPlayed = data_->shelf != nullptr,
            .stereo = instrument.kind == core::InstrumentKind::Percussion || data_->stereo,
            .sources = {data_.get()}};
}

std::unique_ptr<TrackSound> SfzBank::make(const core::Instrument& instrument, double sampleRate,
                                          bool driven) const {
    const double safeRate = clampSampleRate(sampleRate);
    auto sound = std::make_unique<SfzSound>(data_, safeRate,
                                            instrument.kind == core::InstrumentKind::Fretted);
    sound->configureDrums(instrument);
    std::unique_ptr<TrackSound> answering = instrument.kind == core::InstrumentKind::Fretted
                                                ? soundByString(std::move(sound))
                                                : soundByKey(std::move(sound));
    if (const auto drive = driveFor(instrument); driven && drive && !namesADrive(data_->name)) {
        return drivenSound(std::move(answering), *drive, safeRate);
    }
    return answering;
}

} // namespace ghostnote::audio

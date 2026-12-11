// SPDX-License-Identifier: AGPL-3.0-or-later
#include "source_layers.hpp"

#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "effect_processor.hpp"
#include "program_set.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace ghostnote::audio::detail {
namespace {

constexpr int kKeys = core::kMidiMax + 1;
constexpr auto kGrid = static_cast<std::int64_t>(kGlideFrames);

// The block of `kind` that `rig` makes at its source, if it is not bypassed.
const core::RigBlock* sourceBlock(const core::Rig* rig, core::EffectKind kind) noexcept {
    if (rig == nullptr) {
        return nullptr;
    }
    for (const core::RigBlock& block : rig->blocks) {
        if (!core::madeAtSource(block.effect.kind)) {
            break;
        }
        if (block.effect.kind == kind && !block.effect.bypassed) {
            return &block;
        }
    }
    return nullptr;
}

// One side of a pair that makes a layer: the dry sound or a layer of one of
// the two pedals.
struct Part {
    double interval = 0.0;
    bool whammy = false;
    double level = 1.0;
};

bool validKey(int key) noexcept {
    return key >= 0 && key < kKeys;
}

} // namespace

bool SourceLayers::sameShape(const SourceLayers& other) const noexcept {
    return plain() == other.plain() &&
           std::ranges::equal(layers, other.layers,
                              [](const Layer& a, const Layer& b) {
                                  return a.interval == b.interval && a.whammy == b.whammy;
                              }) &&
           heel == other.heel && toe == other.toe && follows == other.follows && lane == other.lane;
}

std::optional<core::LaneSource> whammyFollows(const core::Rig* rig) {
    const core::RigBlock* whammy = sourceBlock(rig, core::EffectKind::Whammy);
    if (whammy == nullptr) {
        return std::nullopt;
    }
    for (const core::RigFollow& follow : whammy->follows) {
        if (follow.parameter == core::WhammyParameter::kPosition) {
            return follow.source;
        }
    }
    return std::nullopt;
}

std::optional<std::span<const MixPoint>> sourceLane(const Sequence& sequence, std::size_t track,
                                                    const core::Rig* rig) {
    if (const std::optional<core::LaneSource> source = whammyFollows(rig)) {
        return sequence.scoreLane(track, *source);
    }
    return std::nullopt;
}

SourceLayers sourceLayersOf(const core::Rig* rig, std::optional<std::span<const MixPoint>> lane) {
    using Oct = core::OctaverParameter;
    using Wha = core::WhammyParameter;
    SourceLayers made;
    std::vector<Part> octaver{Part{}};
    if (const core::RigBlock* block = sourceBlock(rig, core::EffectKind::Octaver)) {
        const std::vector<double>& v = block->effect.values;
        octaver = {{.level = v[Oct::kDry] / 100.0},
                   {.interval = v[Oct::kFirst], .level = v[Oct::kFirstLevel] / 100.0},
                   {.interval = v[Oct::kSecond], .level = v[Oct::kSecondLevel] / 100.0}};
    }
    std::vector<Part> whammy{Part{}};
    if (const core::RigBlock* block = sourceBlock(rig, core::EffectKind::Whammy)) {
        const std::vector<double>& v = block->effect.values;
        whammy = {{.level = v[Wha::kDry] / 100.0},
                  {.whammy = true, .level = v[Wha::kLevel] / 100.0}};
        made.heel = v[Wha::kHeel];
        made.toe = v[Wha::kToe];
        made.position = v[Wha::kPosition] / 100.0;
        made.follows = whammyFollows(rig).has_value();
        if (made.follows && lane) {
            made.lane.assign(lane->begin(), lane->end());
        }
    }
    made.layers.clear();
    for (const Part& o : octaver) {
        for (const Part& w : whammy) {
            if (const double level = o.level * w.level; level > 0.0) {
                made.layers.push_back({.interval = o.interval, .whammy = w.whammy, .level = level});
            }
        }
    }
    if (std::ranges::none_of(made.layers, &SourceLayers::Layer::whammy)) {
        // Nothing follows the pedal: where it stands makes no difference.
        made.heel = 0.0;
        made.toe = 0.0;
        made.position = 1.0;
        made.follows = false;
        made.lane.clear();
    }
    if (made.layers.empty()) {
        // Every level down: the dry sound, silent.
        made.layers.push_back({.level = 0.0});
    }
    return made;
}

LayeredSound::LayeredSound(std::vector<std::unique_ptr<TrackSound>> sounds,
                           const SourceLayers& layers, double sampleRate)
    : levels_(layers.layers.size()), bends_(kKeys), held_(kKeys, 0), lane_(layers.lane),
      scratchLeft_(static_cast<std::size_t>(kGrid), 0.0f), rate_(sampleRate), heel_(layers.heel),
      toe_(layers.toe), position_(layers.position) {
    // A whammy's layer is struck where the pedal mostly stands: where it is
    // set by hand, or mid-way along a lane it follows, the rest glided.
    const double home =
        lane_.empty() ? heel_ + ((toe_ - heel_) * layers.position) : (heel_ + toe_) / 2.0;
    members_.reserve(sounds.size());
    for (std::size_t i = 0; i < sounds.size(); ++i) {
        const SourceLayers::Layer& layer = layers.layers[i];
        members_.push_back(
            {.sound = std::move(sounds[i]),
             .interval = layer.interval,
             .whammy = layer.whammy,
             .shift = static_cast<int>(std::lround(layer.interval + (layer.whammy ? home : 0.0))),
             .gain = layer.level,
             .gainTo = layer.level});
        levels_[i].store(layer.level, std::memory_order_relaxed);
    }
    stereo_ = std::ranges::all_of(members_, [](const Member& m) { return m.sound->stereo(); });
    if (stereo_) {
        scratchRight_.assign(static_cast<std::size_t>(kGrid), 0.0f);
    }
    whammy_ = std::ranges::any_of(members_, &Member::whammy);
    follows_ = layers.follows;
}

bool LayeredSound::fits(const SourceLayers& layers) const noexcept {
    return !layers.plain() && layers.layers.size() == members_.size() &&
           std::ranges::equal(members_, layers.layers,
                              [](const Member& m, const SourceLayers::Layer& layer) {
                                  return m.interval == layer.interval && m.whammy == layer.whammy;
                              }) &&
           layers.heel == heel_ && layers.toe == toe_ && layers.follows == follows_;
}

LayeredSound::~LayeredSound() = default;

void LayeredSound::take(const SourceLayers& layers) noexcept {
    for (std::size_t i = 0; i < levels_.size() && i < layers.layers.size(); ++i) {
        levels_[i].store(layers.layers[i].level, std::memory_order_relaxed);
    }
    position_.store(layers.position, std::memory_order_relaxed);
}

double LayeredSound::wetAt(std::int64_t frame) const noexcept {
    const double hand = position_.load(std::memory_order_relaxed);
    const double position =
        lane_.empty()
            ? hand
            : std::clamp(mixValueAt(lane_, static_cast<double>(frame) / rate_, hand), 0.0, 1.0);
    return heel_ + ((toe_ - heel_) * position);
}

double LayeredSound::wetNow() const noexcept {
    if (stepEnd_ <= stepStart_ || wetFrom_ == wetTo_) {
        return wetTo_;
    }
    const double into = static_cast<double>(frame_ - stepStart_);
    return wetFrom_ +
           ((wetTo_ - wetFrom_) * std::min(into / static_cast<double>(stepEnd_ - stepStart_), 1.0));
}

double LayeredSound::bendAt(int key, std::int64_t frame) const noexcept {
    const Bend& bend = bends_[static_cast<std::size_t>(key)];
    if (bend.length <= 0 || frame >= bend.start + bend.length) {
        return bend.to;
    }
    if (frame <= bend.start) {
        return bend.from;
    }
    return bend.from + ((bend.to - bend.from) * static_cast<double>(frame - bend.start) /
                        static_cast<double>(bend.length));
}

namespace {

// Cents `member` sounds off the key it is struck on when the whammy's
// interval is `wet`.
template <typename M>
double rest(const M& member, double wet) noexcept {
    return (member.interval + (member.whammy ? wet : 0.0) - member.shift) * 100.0;
}

} // namespace

void LayeredSound::noteOn(int key, int velocity, Touch touch) noexcept {
    if (!validKey(key)) {
        return;
    }
    held_[static_cast<std::size_t>(key)] = 1;
    bends_[static_cast<std::size_t>(key)] = {.start = frame_};
    const double wet = wetNow();
    const bool moving = wetFrom_ != wetTo_;
    const double toStep = static_cast<double>(stepEnd_ - frame_) / rate_;
    for (Member& m : members_) {
        const int struck = key + m.shift;
        if (!validKey(struck)) {
            continue;
        }
        m.sound->noteOn(struck, velocity, touch);
        if (const double cents = rest(m, wet); cents != 0.0) {
            m.sound->glide(struck, cents, 0.0);
        }
        if (m.whammy && moving) {
            m.sound->glide(struck, rest(m, wetTo_), toStep);
        }
    }
}

void LayeredSound::noteOff(int key) noexcept {
    if (!validKey(key)) {
        return;
    }
    held_[static_cast<std::size_t>(key)] = 0;
    for (const Member& m : members_) {
        if (const int struck = key + m.shift; validKey(struck)) {
            m.sound->noteOff(struck);
        }
    }
}

void LayeredSound::glide(int key, double cents, double seconds) noexcept {
    if (!validKey(key) || !std::isfinite(cents) || !std::isfinite(seconds)) {
        return;
    }
    const std::int64_t length = std::llround(std::max(seconds, 0.0) * rate_);
    bends_[static_cast<std::size_t>(key)] = {
        .from = bendAt(key, frame_), .to = cents, .start = frame_, .length = length};
    const bool moving = wetFrom_ != wetTo_;
    const double toStep = static_cast<double>(stepEnd_ - frame_) / rate_;
    for (const Member& m : members_) {
        const int struck = key + m.shift;
        if (!validKey(struck)) {
            continue;
        }
        if (m.whammy && moving) {
            // The pedal moves too: both together, step by step of the grid.
            if (length == 0) {
                m.sound->glide(struck, cents + rest(m, wetNow()), 0.0);
            }
            m.sound->glide(struck, bendAt(key, stepEnd_) + rest(m, wetTo_), toStep);
        } else {
            m.sound->glide(struck, cents + rest(m, wetTo_), seconds);
        }
    }
}

void LayeredSound::legato(int key, double cents, int velocity) noexcept {
    if (!validKey(key) || !std::isfinite(cents)) {
        return;
    }
    held_[static_cast<std::size_t>(key)] = 1;
    bends_[static_cast<std::size_t>(key)] = {.from = cents, .to = cents, .start = frame_};
    const double wet = wetNow();
    const bool moving = wetFrom_ != wetTo_;
    const double toStep = static_cast<double>(stepEnd_ - frame_) / rate_;
    for (const Member& m : members_) {
        const int struck = key + m.shift;
        if (!validKey(struck)) {
            continue;
        }
        m.sound->legato(struck, cents + rest(m, wet), velocity);
        if (m.whammy && moving) {
            m.sound->glide(struck, cents + rest(m, wetTo_), toStep);
        }
    }
}

void LayeredSound::changeProgram(int program) noexcept {
    for (const Member& m : members_) {
        m.sound->changeProgram(program);
    }
}

void LayeredSound::releaseAll() noexcept {
    for (const Member& m : members_) {
        m.sound->releaseAll();
    }
    std::ranges::fill(held_, std::uint8_t{0});
}

void LayeredSound::reset() noexcept {
    for (const Member& m : members_) {
        m.sound->reset();
    }
    std::ranges::fill(held_, std::uint8_t{0});
    jumped_ = true;
}

void LayeredSound::position(std::int64_t frame) noexcept {
    if (frame != frame_) {
        frame_ = frame;
        jumped_ = true;
    }
}

void LayeredSound::step() noexcept {
    const bool snap = jumped_;
    jumped_ = false;
    const std::int64_t into = ((frame_ % kGrid) + kGrid) % kGrid;
    stepStart_ = frame_;
    stepEnd_ = frame_ - into + kGrid;
    if (whammy_) {
        const double to = wetAt(stepEnd_);
        wetFrom_ = snap ? to : wetTo_;
        wetTo_ = to;
        const bool moving = wetFrom_ != wetTo_;
        if (snap || moving || wasMoving_) {
            const double toStep = static_cast<double>(stepEnd_ - frame_) / rate_;
            for (int key = 0; key < kKeys; ++key) {
                if (held_[static_cast<std::size_t>(key)] == 0) {
                    continue;
                }
                const Bend& bend = bends_[static_cast<std::size_t>(key)];
                const std::int64_t bendEnd = bend.start + bend.length;
                for (const Member& m : members_) {
                    const int struck = key + m.shift;
                    if (!m.whammy || !validKey(struck)) {
                        continue;
                    }
                    if (moving) {
                        m.sound->glide(struck, bendAt(key, stepEnd_) + rest(m, wetTo_), toStep);
                        continue;
                    }
                    if (snap) {
                        m.sound->glide(struck, bendAt(key, frame_) + rest(m, wetTo_), 0.0);
                    }
                    // Standing again: the rest of the sequencer's glide.
                    if (bendEnd > frame_) {
                        m.sound->glide(struck, bend.to + rest(m, wetTo_),
                                       static_cast<double>(bendEnd - frame_) / rate_);
                    }
                }
            }
        }
        wasMoving_ = moving;
    }
    const std::int64_t frames = stepEnd_ - frame_;
    for (std::size_t i = 0; i < members_.size(); ++i) {
        Member& m = members_[i];
        const double level = levels_[i].load(std::memory_order_relaxed);
        if (snap) {
            m.gain = level;
            m.gainTo = level;
            m.gainLeft = 0;
        } else if (level != m.gainTo) {
            m.gainTo = level;
            m.gainStep = (level - m.gain) / static_cast<double>(frames);
            m.gainLeft = frames;
        }
    }
}

void LayeredSound::playPiece(std::span<float> left, std::span<float> right) noexcept {
    const std::size_t n = left.size();
    for (Member& m : members_) {
        if (m.gainLeft == 0 && m.gain == 1.0) {
            // At its full level, straight into the frames.
            if (stereo_) {
                m.sound->renderStereo(left, right);
            } else {
                m.sound->render(left);
            }
            continue;
        }
        const std::span<float> l = std::span(scratchLeft_).first(n);
        const std::span<float> r = stereo_ ? std::span(scratchRight_).first(n) : std::span<float>();
        std::ranges::fill(l, 0.0f);
        std::ranges::fill(r, 0.0f);
        if (stereo_) {
            m.sound->renderStereo(l, r);
        } else {
            m.sound->render(l);
        }
        for (std::size_t i = 0; i < n; ++i) {
            if (m.gainLeft > 0) {
                m.gain += m.gainStep;
                if (--m.gainLeft == 0) {
                    m.gain = m.gainTo;
                }
            }
            const auto gain = static_cast<float>(m.gain);
            left[i] += gain * l[i];
            if (stereo_) {
                right[i] += gain * r[i];
            }
        }
    }
}

void LayeredSound::play(std::span<float> left, std::span<float> right) noexcept {
    std::size_t at = 0;
    while (at < left.size()) {
        if (jumped_ || frame_ >= stepEnd_) {
            step();
        }
        const std::size_t count =
            std::min(left.size() - at, static_cast<std::size_t>(stepEnd_ - frame_));
        playPiece(left.subspan(at, count), right.empty() ? right : right.subspan(at, count));
        at += count;
        frame_ += static_cast<std::int64_t>(count);
    }
}

void LayeredSound::render(std::span<float> out) noexcept {
    if (stereo_) {
        // Mono asked of a stereo sound: its two sides, added up.
        std::size_t at = 0;
        while (at < out.size()) {
            const std::size_t count = std::min(out.size() - at, static_cast<std::size_t>(kGrid));
            std::array<float, static_cast<std::size_t>(kGrid)> right{};
            play(out.subspan(at, count), std::span(right).first(count));
            for (std::size_t i = 0; i < count; ++i) {
                out[at + i] += right[i];
            }
            at += count;
        }
        return;
    }
    play(out, {});
}

void LayeredSound::renderStereo(std::span<float> left, std::span<float> right) noexcept {
    if (!stereo_) {
        play(left, {});
        return;
    }
    play(left, right);
}

std::size_t LayeredSound::activeVoices() const noexcept {
    std::size_t voices = 0;
    for (const Member& m : members_) {
        voices += m.sound->activeVoices();
    }
    return voices;
}

namespace {

// A block made at the source, in its rig: the sound passes through.
class SourceBlock final : public EffectProcessor {
public:
    explicit SourceBlock(const core::Effect& effect) : EffectProcessor(effect) { takeFirst(); }

protected:
    void take(std::span<const double> /*values*/, bool /*snap*/) noexcept override {}
    [[nodiscard]] bool changes() const noexcept override { return false; }
    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return 0; }
    void process(std::span<float> /*left*/, std::span<float> /*right*/) noexcept override {}
    void clear() noexcept override {}
};

} // namespace

std::unique_ptr<EffectProcessor> makeSourceBlock(const core::Effect& effect) {
    return std::make_unique<SourceBlock>(effect);
}

std::unique_ptr<TrackSound> layeredSoundFor(const SoundBank& bank,
                                            const core::Instrument& instrument,
                                            std::span<const int> programs, double sampleRate,
                                            bool undriven, const SourceLayers& layers) {
    if (layers.plain()) {
        return soundFor(bank, instrument, programs, sampleRate, undriven);
    }
    std::vector<std::unique_ptr<TrackSound>> sounds;
    sounds.reserve(layers.layers.size());
    for (std::size_t i = 0; i < layers.layers.size(); ++i) {
        sounds.push_back(soundFor(bank, instrument, programs, sampleRate, undriven));
    }
    return std::make_unique<LayeredSound>(std::move(sounds), layers, sampleRate);
}

} // namespace ghostnote::audio::detail

// SPDX-License-Identifier: AGPL-3.0-or-later
#include "source_layers.hpp"

#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "effect_processor.hpp"
#include "program_set.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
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

// Whether the whammy's position may move during the song, by a macro that
// has a lane or that a snapshot sets, a lane of the block's own or a snapshot
// that holds it: the rig alone says whether, without the sequence
// (SourceLayers::follows).
bool positionMoves(const core::Rig& rig, const core::RigBlock& block) noexcept {
    constexpr std::size_t kPosition = core::WhammyParameter::kPosition;
    if (std::ranges::any_of(block.effect.changes, [](const core::EffectChange& change) {
            return change.parameter == kPosition;
        })) {
        return true;
    }
    if (std::ranges::any_of(rig.snapshots, [&](const core::RigSnapshot& snapshot) {
            return std::ranges::any_of(snapshot.values, [&](const core::SnapshotValue& held) {
                return held.block == block.id && held.parameter == kPosition;
            });
        })) {
        return true;
    }
    const core::MacroDriver driver = core::macroDriving(rig, block.id, kPosition);
    return driver.macro != nullptr &&
           (!driver.macro->changes.empty() ||
            std::ranges::any_of(rig.snapshots, [&](const core::RigSnapshot& snapshot) {
                return std::ranges::any_of(snapshot.macros, [&](const core::SnapshotMacro& held) {
                    return held.macro == driver.macro->slot;
                });
            }));
}

// Where no hand holds a level or a pedal (LayeredSound::holdLevels()).
constexpr double kNotHeld = std::numeric_limits<double>::quiet_NaN();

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

std::optional<std::vector<MixPoint>> sourceLane(const Sequence& sequence, std::size_t track,
                                                const core::Rig* rig) {
    if (const std::optional<core::LaneSource> source = whammyFollows(rig)) {
        if (const auto lane = sequence.scoreLane(track, *source)) {
            return std::vector<MixPoint>(lane->begin(), lane->end());
        }
        return std::nullopt;
    }
    const core::RigBlock* whammy = sourceBlock(rig, core::EffectKind::Whammy);
    if (whammy == nullptr) {
        return std::nullopt;
    }
    // What a macro, a lane of its own or a snapshot makes of the position
    // (Sequence::sourceMotion()), in percent: a position, 0 to 1.
    for (const RigMotionLane& lane : sequence.sourceMotion(track, rig->id)) {
        if (lane.block == whammy->id && lane.parameter == core::WhammyParameter::kPosition) {
            std::vector<MixPoint> made(lane.points);
            for (MixPoint& point : made) {
                point.value /= 100.0;
            }
            return made;
        }
    }
    return std::nullopt;
}

SourceLayers sourceLayersOf(const core::Rig* given, std::optional<std::span<const MixPoint>> lane) {
    using Oct = core::OctaverParameter;
    using Wha = core::WhammyParameter;
    // The rig as it stands: what its macros drive at their values, no
    // changes during the song (those are lanes, Sequence::sourceMotion()).
    std::optional<core::Rig> own;
    const core::Rig* rig = given;
    if (given != nullptr &&
        (!given->macros.empty() || std::ranges::any_of(given->blocks, [](const core::RigBlock& b) {
            return !b.effect.changes.empty();
        }))) {
        rig = &own.emplace(core::rigValues(*given));
    }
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
        const core::RigBlock* asGiven = given->find(block->id);
        made.follows = whammyFollows(rig).has_value() ||
                       (asGiven != nullptr && positionMoves(*given, *asGiven));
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

bool TrackLayers::plain() const noexcept {
    return members.size() == 1 && members[0] == Member{} &&
           std::ranges::all_of(rigs, [](const Played& rig) {
               return rig.levels.size() == 1 && rig.levels[0] == 1.0;
           });
}

bool TrackLayers::fits(const TrackLayers& other) const noexcept {
    const auto samePedal = [](const Pedal& a, const Pedal& b) {
        return a.heel == b.heel && a.toe == b.toe && a.follows == b.follows;
    };
    const auto sameRig = [](const Played& a, const Played& b) {
        return a.id == b.id && std::ranges::equal(a.levels, b.levels, [](double x, double y) {
                   return (x > 0.0) == (y > 0.0);
               });
    };
    return plain() == other.plain() && members == other.members &&
           std::ranges::equal(pedals, other.pedals, samePedal) &&
           std::ranges::equal(rigs, other.rigs, sameRig);
}

bool TrackLayers::sameShape(const TrackLayers& other) const noexcept {
    return fits(other) &&
           std::ranges::equal(pedals, other.pedals,
                              [](const Pedal& a, const Pedal& b) { return a.lane == b.lane; }) &&
           std::ranges::equal(rigs, other.rigs,
                              [](const Played& a, const Played& b) { return a.share == b.share; });
}

namespace {

// Adds `layers`, one rig's, to `made`: its whammy a pedal of its own, each
// layer a member, shared with the rigs before when it moves by the same
// fixed interval. Returns the rig's levels by member, those it makes.
std::vector<std::pair<std::size_t, double>> addRig(TrackLayers& made, const SourceLayers& layers) {
    std::size_t pedal = TrackLayers::kNoPedal;
    if (std::ranges::any_of(layers.layers, &SourceLayers::Layer::whammy)) {
        made.pedals.push_back({.heel = layers.heel,
                               .toe = layers.toe,
                               .position = layers.position,
                               .follows = layers.follows,
                               .lane = layers.lane});
        pedal = made.pedals.size() - 1;
    }
    std::vector<std::pair<std::size_t, double>> levels;
    for (const SourceLayers::Layer& layer : layers.layers) {
        if (layer.level <= 0.0) {
            continue;
        }
        const TrackLayers::Member member{.interval = layer.interval,
                                         .pedal = layer.whammy ? pedal : TrackLayers::kNoPedal};
        auto at = std::ranges::find(made.members, member);
        if (at == made.members.end()) {
            made.members.push_back(member);
            at = std::prev(made.members.end());
        }
        levels.emplace_back(static_cast<std::size_t>(at - made.members.begin()), layer.level);
    }
    return levels;
}

// `made`'s rigs' levels, from those addRig() gave each.
void setLevels(TrackLayers& made,
               const std::vector<std::vector<std::pair<std::size_t, double>>>& levels) {
    if (made.members.empty()) {
        // Every level down: the dry sound, silent.
        made.members.push_back({});
    }
    for (std::size_t r = 0; r < made.rigs.size(); ++r) {
        made.rigs[r].levels.assign(made.members.size(), 0.0);
        for (const auto& [member, level] : levels[r]) {
            made.rigs[r].levels[member] = level;
        }
    }
}

} // namespace

TrackLayers trackLayersOf(const SourceLayers& layers) {
    TrackLayers made{.members = {}, .pedals = {}, .rigs = {TrackLayers::Played{}}};
    setLevels(made, {addRig(made, layers)});
    return made;
}

namespace {

TrackLayers layersOf(std::span<const core::Rig> rigs, std::span<const core::RigChange> changes,
                     const Sequence* sequence, std::size_t t) {
    if (rigs.empty()) {
        return {};
    }
    TrackLayers made{.members = {}, .pedals = {}, .rigs = {}};
    const std::span<const RigLane> lanes =
        sequence != nullptr ? sequence->rigLanes(t) : std::span<const RigLane>();
    std::vector<std::vector<std::pair<std::size_t, double>>> levels;
    for (const std::size_t r : core::usedRigs(rigs, changes)) {
        const core::Rig& rig = rigs[r];
        const std::optional<std::vector<MixPoint>> pedalLane =
            sequence != nullptr ? sourceLane(*sequence, t, &rig) : std::nullopt;
        levels.push_back(addRig(
            made,
            sourceLayersOf(&rig, pedalLane ? std::optional<std::span<const MixPoint>>(*pedalLane)
                                           : std::nullopt)));
        TrackLayers::Played played{.id = rig.id};
        if (const auto lane = std::ranges::find(lanes, rig.id, &RigLane::rig);
            lane != lanes.end()) {
            played.share = lane->points;
        }
        made.rigs.push_back(std::move(played));
    }
    setLevels(made, levels);
    return made;
}

} // namespace

TrackLayers trackLayersOf(const core::Track& track, const Sequence* sequence, std::size_t t) {
    return layersOf(track.rigs(), track.rigChanges(), sequence, t);
}

TrackLayers trackLayersOf(std::span<const core::Rig> rigs,
                          std::span<const core::RigChange> changes) {
    return layersOf(rigs, changes, nullptr, 0);
}

LayeredSound::LayeredSound(std::vector<std::unique_ptr<TrackSound>> sounds,
                           const SourceLayers& layers, double sampleRate)
    : LayeredSound(std::move(sounds), trackLayersOf(layers), sampleRate) {}

LayeredSound::LayeredSound(std::vector<std::unique_ptr<TrackSound>> sounds,
                           const TrackLayers& layers, double sampleRate)
    : levels_(layers.rigs.size() * layers.members.size()), hands_(layers.pedals.size()),
      heldLevels_(layers.rigs.size() * layers.members.size()), heldHands_(layers.pedals.size()),
      gains_(layers.rigs.size() * layers.members.size()),
      scratchLeft_(static_cast<std::size_t>(kGrid), 0.0f),
      gainFrames_(static_cast<std::size_t>(kGrid), 0.0f), rate_(sampleRate) {
    const std::size_t count = layers.members.size();
    for (std::vector<std::atomic<double>>* held : {&heldLevels_, &heldHands_}) {
        for (std::atomic<double>& one : *held) {
            one.store(kNotHeld, std::memory_order_relaxed);
        }
    }
    // A whammy's layers are struck where its pedal mostly stands: where it
    // is set by hand, or mid-way along a lane it follows, the rest glided.
    std::vector<double> homes;
    for (std::size_t p = 0; p < layers.pedals.size(); ++p) {
        const TrackLayers::Pedal& pedal = layers.pedals[p];
        pedals_.push_back(
            {.heel = pedal.heel, .toe = pedal.toe, .follows = pedal.follows, .lane = pedal.lane});
        hands_[p].store(pedal.position, std::memory_order_relaxed);
        homes.push_back(pedal.lane.empty()
                            ? pedal.heel + ((pedal.toe - pedal.heel) * pedal.position)
                            : (pedal.heel + pedal.toe) / 2.0);
    }
    for (std::size_t r = 0; r < layers.rigs.size(); ++r) {
        const TrackLayers::Played& rig = layers.rigs[r];
        rigIds_.push_back(rig.id);
        // In the sound's own frames: a change of rig is made there as the
        // rigs' inputs are fed it (TrackRigs).
        shares_.push_back(RigShare::of(rig.share, r == 0 ? 1.0f : 0.0f, sampleRate, 0));
        for (std::size_t m = 0; m < count; ++m) {
            const double level = m < rig.levels.size() ? rig.levels[m] : 0.0;
            levels_[(r * count) + m].store(level, std::memory_order_relaxed);
            gains_[(r * count) + m] = {.gain = level, .to = level};
        }
    }
    members_.reserve(count);
    for (std::size_t m = 0; m < count; ++m) {
        const TrackLayers::Member& member = layers.members[m];
        Member made{.sound = std::move(sounds[m]),
                    .interval = member.interval,
                    .pedal = member.pedal,
                    .shift = static_cast<int>(std::lround(
                        member.interval +
                        (member.pedal != TrackLayers::kNoPedal ? homes[member.pedal] : 0.0)))};
        for (std::size_t r = 0; r < layers.rigs.size(); ++r) {
            if (m < layers.rigs[r].levels.size() && layers.rigs[r].levels[m] > 0.0) {
                made.rigs.push_back(r);
            }
        }
        // It sounds while one of its rigs is fed any of the sound: where
        // the shares change, and the fades after, cut the song into spans
        // along which each share moves one way.
        std::vector<std::int64_t> bounds;
        for (const std::size_t r : made.rigs) {
            for (const std::int64_t frame : shares_[r].frames) {
                bounds.push_back(frame);
                bounds.push_back(frame + kRigFadeFrames);
            }
        }
        std::ranges::sort(bounds);
        bounds.erase(std::ranges::unique(bounds).begin(), bounds.end());
        const auto fed = [&](std::int64_t first, std::int64_t last) {
            return std::ranges::any_of(made.rigs, [&](std::size_t r) {
                return shares_[r].at(first) > 0.0f || shares_[r].at(last) > 0.0f;
            });
        };
        made.awakeFirst =
            std::ranges::any_of(made.rigs, [&](std::size_t r) { return shares_[r].start > 0.0f; });
        bool state = made.awakeFirst;
        for (std::size_t b = 0; b < bounds.size(); ++b) {
            const std::int64_t last = b + 1 < bounds.size() ? bounds[b + 1] - 1 : bounds[b];
            if (const bool now = fed(bounds[b], last); now != state) {
                made.toggles.push_back(bounds[b]);
                state = now;
            }
        }
        made.awake = awakeAt(made, frame_);
        members_.push_back(std::move(made));
    }
    stereo_ = std::ranges::any_of(members_, [](const Member& m) { return m.sound->stereo(); });
    if (stereo_) {
        scratchRight_.assign(static_cast<std::size_t>(kGrid), 0.0f);
    }
}

bool LayeredSound::fits(const TrackLayers& layers) const noexcept {
    if (layers.plain() || layers.members.size() != members_.size() ||
        layers.pedals.size() != pedals_.size() || layers.rigs.size() != rigIds_.size()) {
        return false;
    }
    for (std::size_t p = 0; p < pedals_.size(); ++p) {
        const TrackLayers::Pedal& pedal = layers.pedals[p];
        if (pedal.heel != pedals_[p].heel || pedal.toe != pedals_[p].toe ||
            pedal.follows != pedals_[p].follows) {
            return false;
        }
    }
    for (std::size_t m = 0; m < members_.size(); ++m) {
        const Member& member = members_[m];
        if (layers.members[m].interval != member.interval ||
            layers.members[m].pedal != member.pedal) {
            return false;
        }
        for (std::size_t r = 0; r < rigIds_.size(); ++r) {
            const bool makes = std::ranges::find(member.rigs, r) != member.rigs.end();
            const std::vector<double>& levels = layers.rigs[r].levels;
            if (layers.rigs[r].id != rigIds_[r] ||
                (m < levels.size() && levels[m] > 0.0) != makes) {
                return false;
            }
        }
    }
    return true;
}

LayeredSound::~LayeredSound() = default;

void LayeredSound::take(const TrackLayers& layers) noexcept {
    const std::size_t count = members_.size();
    for (std::size_t r = 0; r < rigIds_.size() && r < layers.rigs.size(); ++r) {
        const std::vector<double>& levels = layers.rigs[r].levels;
        for (std::size_t m = 0; m < count && m < levels.size(); ++m) {
            levels_[(r * count) + m].store(levels[m], std::memory_order_relaxed);
        }
    }
    for (std::size_t p = 0; p < hands_.size() && p < layers.pedals.size(); ++p) {
        hands_[p].store(layers.pedals[p].position, std::memory_order_relaxed);
    }
}

bool LayeredSound::holdPosition(core::RigId rig, std::optional<double> position) noexcept {
    const auto r = static_cast<std::size_t>(std::ranges::find(rigIds_, rig) - rigIds_.begin());
    bool held = false;
    for (const Member& m : members_) {
        // A whammy's layers are its own rig's.
        if (m.pedal != TrackLayers::kNoPedal && std::ranges::contains(m.rigs, r)) {
            heldHands_[m.pedal].store(position.value_or(kNotHeld), std::memory_order_release);
            held = true;
        }
    }
    return held;
}

bool LayeredSound::holdLevels(core::RigId rig, const TrackLayers& layers) noexcept {
    const auto r = static_cast<std::size_t>(std::ranges::find(rigIds_, rig) - rigIds_.begin());
    if (r == rigIds_.size() || !fits(layers)) {
        return false;
    }
    const std::vector<double>& levels = layers.rigs[r].levels;
    const std::size_t count = members_.size();
    for (std::size_t m = 0; m < count && m < levels.size(); ++m) {
        heldLevels_[(r * count) + m].store(levels[m], std::memory_order_release);
    }
    return true;
}

void LayeredSound::letGoLevels(core::RigId rig) noexcept {
    const auto r = static_cast<std::size_t>(std::ranges::find(rigIds_, rig) - rigIds_.begin());
    const std::size_t count = members_.size();
    for (std::size_t m = 0; r < rigIds_.size() && m < count; ++m) {
        heldLevels_[(r * count) + m].store(kNotHeld, std::memory_order_release);
    }
}

double LayeredSound::wetAt(std::size_t p, std::int64_t frame) const noexcept {
    const Pedal& pedal = pedals_[p];
    // Read before the one by hand, as EffectProcessor::prepare() does.
    if (const double held = heldHands_[p].load(std::memory_order_acquire); !std::isnan(held)) {
        return pedal.heel + ((pedal.toe - pedal.heel) * held);
    }
    const double hand = hands_[p].load(std::memory_order_relaxed);
    const double position =
        pedal.lane.empty()
            ? hand
            : std::clamp(mixValueAt(pedal.lane, static_cast<double>(frame) / rate_, hand), 0.0,
                         1.0);
    return pedal.heel + ((pedal.toe - pedal.heel) * position);
}

double LayeredSound::wetNow(std::size_t p) const noexcept {
    const Pedal& pedal = pedals_[p];
    if (stepEnd_ <= stepStart_ || pedal.wetFrom == pedal.wetTo) {
        return pedal.wetTo;
    }
    const double into = static_cast<double>(frame_ - stepStart_);
    return pedal.wetFrom + ((pedal.wetTo - pedal.wetFrom) *
                            std::min(into / static_cast<double>(stepEnd_ - stepStart_), 1.0));
}

double LayeredSound::rest(const Member& m, bool atEnd) const noexcept {
    double wet = 0.0;
    if (m.pedal != TrackLayers::kNoPedal) {
        wet = atEnd ? pedals_[m.pedal].wetTo : wetNow(m.pedal);
    }
    return (m.interval + wet - m.shift) * 100.0;
}

bool LayeredSound::moving(const Member& m) const noexcept {
    return m.pedal != TrackLayers::kNoPedal && pedals_[m.pedal].wetFrom != pedals_[m.pedal].wetTo;
}

double LayeredSound::bendAt(const Bend& bend, std::int64_t frame) noexcept {
    if (bend.length <= 0 || frame >= bend.start + bend.length) {
        return bend.to;
    }
    if (frame <= bend.start) {
        return bend.from;
    }
    return bend.from + ((bend.to - bend.from) * static_cast<double>(frame - bend.start) /
                        static_cast<double>(bend.length));
}

bool LayeredSound::awakeAt(const Member& m, std::int64_t frame) noexcept {
    const auto past = std::ranges::upper_bound(m.toggles, frame) - m.toggles.begin();
    return m.awakeFirst != (past % 2 == 1);
}

std::int64_t LayeredSound::nextToggle(const Member& m, std::int64_t frame,
                                      std::int64_t limit) noexcept {
    const auto next = std::ranges::upper_bound(m.toggles, frame);
    return next != m.toggles.end() && *next < limit ? *next : limit;
}

void LayeredSound::strike(Member& m, const NoteTable<Bend>::Entry& held) noexcept {
    const int struck = held.note.key + m.shift;
    if (!validKey(struck)) {
        return;
    }
    NoteStrike note = held.note;
    note.key = static_cast<std::int8_t>(struck);
    m.sound->noteOn(note);
    const Bend& bend = held.value;
    if (const double cents = bendAt(bend, frame_) + rest(m, false); cents != 0.0) {
        m.sound->glide(note, cents, 0.0);
    }
    if (moving(m)) {
        m.sound->glide(note, bendAt(bend, stepEnd_) + rest(m, true),
                       static_cast<double>(stepEnd_ - frame_) / rate_);
    } else if (const std::int64_t bendEnd = bend.start + bend.length; bendEnd > frame_) {
        // The rest of the sequencer's glide.
        m.sound->glide(note, bend.to + rest(m, true),
                       static_cast<double>(bendEnd - frame_) / rate_);
    }
}

void LayeredSound::noteOn(NoteStrike note) noexcept {
    if (!validKey(note.key)) {
        return;
    }
    held_.takeString(note, frame_, [](const auto&) {}); // each member's sound ends them itself
    const auto& held = held_.add(note, frame_, {.start = frame_});
    for (Member& m : members_) {
        if (m.awake) {
            strike(m, held);
        }
    }
}

void LayeredSound::noteOff(NoteRef note) noexcept {
    if (!validKey(note.key)) {
        return;
    }
    held_.drop(note);
    for (const Member& m : members_) {
        if (const int struck = note.key + m.shift; m.awake && validKey(struck)) {
            NoteRef own = note;
            own.key = struck;
            m.sound->noteOff(own);
        }
    }
}

void LayeredSound::takeString(NoteStrike next) noexcept {
    held_.takeString(next, frame_, [](const auto&) {});
    for (const Member& m : members_) {
        m.sound->takeString(next);
    }
}

void LayeredSound::glide(NoteRef note, double cents, double seconds) noexcept {
    auto* const held = held_.find(note);
    if (held == nullptr || !std::isfinite(cents) || !std::isfinite(seconds)) {
        return;
    }
    const std::int64_t length = std::llround(std::max(seconds, 0.0) * rate_);
    Bend& bend = held->value;
    bend = {.from = bendAt(bend, frame_), .to = cents, .start = frame_, .length = length};
    const double toStep = static_cast<double>(stepEnd_ - frame_) / rate_;
    for (const Member& m : members_) {
        const NoteRef struck(note.key + m.shift, note.id);
        if (!m.awake || !validKey(struck.key)) {
            continue;
        }
        if (moving(m)) {
            // The pedal moves too: both together, step by step of the grid.
            if (length == 0) {
                m.sound->glide(struck, cents + rest(m, false), 0.0);
            }
            m.sound->glide(struck, bendAt(bend, stepEnd_) + rest(m, true), toStep);
        } else {
            m.sound->glide(struck, cents + rest(m, true), seconds);
        }
    }
}

void LayeredSound::pedal(NoteRef note, int pedal) noexcept {
    for (const Member& m : members_) {
        if (m.awake) {
            m.sound->pedal(NoteRef(note.key + m.shift, note.id), pedal);
        }
    }
}

void LayeredSound::legato(NoteStrike note, double cents) noexcept {
    if (!validKey(note.key) || !std::isfinite(cents)) {
        return;
    }
    auto* held = held_.find(note);
    if (held == nullptr) {
        held = &held_.add(note, frame_); // joined to one struck before a seek
    }
    held->note.velocity = note.velocity;
    held->note.written = note.written;
    held->value = {.from = cents, .to = cents, .start = frame_};
    const double toStep = static_cast<double>(stepEnd_ - frame_) / rate_;
    for (const Member& m : members_) {
        const int struck = note.key + m.shift;
        if (!m.awake || !validKey(struck)) {
            continue;
        }
        NoteStrike joined = note;
        joined.key = static_cast<std::int8_t>(struck);
        m.sound->legato(joined, cents + rest(m, false));
        if (moving(m)) {
            m.sound->glide(joined, cents + rest(m, true), toStep);
        }
    }
}

void LayeredSound::changeProgram(int program) noexcept {
    // Every member, asleep or not: the one that wakes plays it.
    for (const Member& m : members_) {
        m.sound->changeProgram(program);
    }
}

void LayeredSound::releaseAll() noexcept {
    for (const Member& m : members_) {
        if (m.awake) {
            m.sound->releaseAll();
        }
    }
    held_.clear();
}

void LayeredSound::reset() noexcept {
    for (const Member& m : members_) {
        m.sound->reset();
    }
    held_.clear();
    jumped_ = true;
}

void LayeredSound::position(std::int64_t frame) noexcept {
    if (frame != frame_) {
        frame_ = frame;
        jumped_ = true;
    }
}

void LayeredSound::wake() noexcept {
    for (Member& m : members_) {
        const bool now = awakeAt(m, frame_);
        if (now == m.awake) {
            continue;
        }
        m.awake = now;
        if (!now) {
            // Its rigs' shares are down: silent already, its voices freed.
            // A sound may free them only as it next runs (FluidSynth), so it
            // runs one frame, silent, and is not run again until it wakes.
            m.sound->reset();
            std::array<float, 1> left{};
            std::array<float, 1> right{};
            if (stereo_) {
                m.sound->renderStereo(left, right);
            } else {
                m.sound->render(left);
            }
            continue;
        }
        // A rig that makes it is fed from here: the notes held now, struck.
        for (const auto& held : held_) {
            strike(m, held);
        }
    }
}

void LayeredSound::step() noexcept {
    const bool snap = jumped_;
    jumped_ = false;
    const std::int64_t into = ((frame_ % kGrid) + kGrid) % kGrid;
    stepStart_ = frame_;
    stepEnd_ = frame_ - into + kGrid;
    const double toStep = static_cast<double>(stepEnd_ - frame_) / rate_;
    for (std::size_t p = 0; p < pedals_.size(); ++p) {
        Pedal& pedal = pedals_[p];
        const double to = wetAt(p, stepEnd_);
        pedal.wetFrom = snap ? to : pedal.wetTo;
        pedal.wetTo = to;
        const bool moves = pedal.wetFrom != pedal.wetTo;
        if (snap || moves || pedal.wasMoving) {
            for (const auto& [note, struckAt, bend] : held_) {
                const std::int64_t bendEnd = bend.start + bend.length;
                for (const Member& m : members_) {
                    const NoteRef struck(note.key + m.shift, note.id);
                    if (m.pedal != p || !m.awake || !validKey(struck.key)) {
                        continue;
                    }
                    if (moves) {
                        m.sound->glide(struck, bendAt(bend, stepEnd_) + rest(m, true), toStep);
                        continue;
                    }
                    if (snap) {
                        m.sound->glide(struck, bendAt(bend, frame_) + rest(m, true), 0.0);
                    }
                    // Standing again: the rest of the sequencer's glide.
                    if (bendEnd > frame_) {
                        m.sound->glide(struck, bend.to + rest(m, true),
                                       static_cast<double>(bendEnd - frame_) / rate_);
                    }
                }
            }
        }
        pedal.wasMoving = moves;
    }
    const std::int64_t frames = stepEnd_ - frame_;
    for (std::size_t i = 0; i < gains_.size(); ++i) {
        Gain& g = gains_[i];
        const double held = heldLevels_[i].load(std::memory_order_acquire);
        const double level = std::isnan(held) ? levels_[i].load(std::memory_order_relaxed) : held;
        if (snap) {
            g = {.gain = level, .to = level};
        } else if (level != g.to) {
            g.to = level;
            g.step = (level - g.gain) / static_cast<double>(frames);
            g.left = frames;
        }
    }
}

namespace {

// The next of `count` frames of a gain gliding to its level.
template <typename G>
void advance(G& g, std::int64_t count) noexcept {
    if (g.left <= 0) {
        return;
    }
    if (count >= g.left) {
        g.gain = g.to;
        g.left = 0;
        return;
    }
    g.gain += g.step * static_cast<double>(count);
    g.left -= count;
}

} // namespace

void LayeredSound::playPiece(std::span<float> left, std::span<float> right) noexcept {
    const std::size_t n = left.size();
    const std::size_t count = members_.size();
    for (std::size_t i = 0; i < count; ++i) {
        Member& m = members_[i];
        if (!m.awake) {
            for (const std::size_t r : m.rigs) {
                advance(gains_[(r * count) + i], static_cast<std::int64_t>(n));
            }
            continue;
        }
        // Its level on each frame: its rigs' levels times their shares.
        bool flat = true;
        double level = 0.0;
        for (const std::size_t r : m.rigs) {
            float share = 0.0f;
            flat = flat && shares_[r].steady(frame_, n, share) && gains_[(r * count) + i].left == 0;
            level += static_cast<double>(share) * gains_[(r * count) + i].gain;
        }
        if (flat && level == 1.0) {
            // At its full level, straight into the frames.
            if (stereo_) {
                m.sound->renderStereo(left, right);
            } else {
                m.sound->render(left);
            }
            continue;
        }
        const std::span<float> gain = std::span(gainFrames_).first(n);
        if (flat) {
            std::ranges::fill(gain, static_cast<float>(level));
        } else {
            std::ranges::fill(gain, 0.0f);
            for (const std::size_t r : m.rigs) {
                Gain& g = gains_[(r * count) + i];
                float share = 0.0f;
                const bool even = shares_[r].steady(frame_, n, share);
                for (std::size_t f = 0; f < n; ++f) {
                    advance(g, 1);
                    const float s =
                        even ? share : shares_[r].at(frame_ + static_cast<std::int64_t>(f));
                    gain[f] += s * static_cast<float>(g.gain);
                }
            }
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
        for (std::size_t f = 0; f < n; ++f) {
            left[f] += gain[f] * l[f];
            if (stereo_) {
                right[f] += gain[f] * r[f];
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
        wake();
        std::int64_t until = stepEnd_;
        for (const Member& m : members_) {
            until = nextToggle(m, frame_, until);
        }
        const std::size_t count =
            std::min(left.size() - at, static_cast<std::size_t>(until - frame_));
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

void LayeredSound::setLevel(float gain) noexcept {
    for (const Member& m : members_) {
        m.sound->setLevel(gain);
    }
}

void LayeredSound::rehearse() {
    for (Member& m : members_) {
        m.awake = true; // it plays the notes of wherever its rig is on
        m.sound->rehearse();
    }
}

void LayeredSound::goLive() noexcept {
    for (const Member& m : members_) {
        m.sound->goLive();
    }
}

void LayeredSound::setMicrophones(std::span<const core::DrumMicrophone> levels) noexcept {
    for (const Member& m : members_) {
        m.sound->setMicrophones(levels);
    }
}

void LayeredSound::renderStereo(std::span<float> left, std::span<float> right) noexcept {
    if (!stereo_) {
        renderInMiddle(*this, left, right);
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

std::size_t LayeredSound::awakeLayers() const noexcept {
    return static_cast<std::size_t>(std::ranges::count_if(members_, &Member::awake));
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
                                            bool driven, const SourceLayers& layers) {
    return layeredSoundFor(bank, instrument, programs, sampleRate, driven, trackLayersOf(layers));
}

std::unique_ptr<TrackSound> layeredSoundFor(const SoundBank& bank,
                                            const core::Instrument& instrument,
                                            std::span<const int> programs, double sampleRate,
                                            bool driven, const TrackLayers& layers) {
    if (layers.plain()) {
        return soundFor(bank, instrument, programs, sampleRate, driven);
    }
    std::vector<std::unique_ptr<TrackSound>> sounds;
    sounds.reserve(layers.members.size());
    for (std::size_t i = 0; i < layers.members.size(); ++i) {
        sounds.push_back(soundFor(bank, instrument, programs, sampleRate, driven));
    }
    return std::make_unique<LayeredSound>(std::move(sounds), layers, sampleRate);
}

} // namespace ghostnote::audio::detail

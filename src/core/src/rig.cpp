// SPDX-License-Identifier: AGPL-3.0-or-later
// The guitar rig (ADR-0410): the checks a track's rigs pass, how cables run
// and are joined, and the edits of a track's rigs.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/placed_changes.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "held_bytes.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

std::string sourceText(const RigCable& cable) {
    return cable.from ? std::format("block {}", *cable.from) : std::string("the rig's input");
}

// `cables` without a cable written twice, in their order.
void dropRepeats(std::vector<RigCable>& cables) {
    std::vector<RigCable> kept;
    kept.reserve(cables.size());
    for (const RigCable& cable : cables) {
        if (std::ranges::find(kept, cable) == kept.end()) {
            kept.push_back(cable);
        }
    }
    cables = std::move(kept);
}

// Block `index` of `rig`: its identifier, effect, cables and place.
void checkBlock(const Rig& rig, std::size_t index) {
    const RigBlock& block = rig.blocks[index];
    if (block.id == 0 || block.id >= rig.nextBlock) {
        throw std::invalid_argument(
            std::format("block {}: a block's identifier is from 1 and below the next one, {}",
                        block.id, rig.nextBlock));
    }
    for (std::size_t i = 0; i < index; ++i) {
        if (rig.blocks[i].id == block.id) {
            throw std::invalid_argument(std::format("two blocks {} in rig {}", block.id, rig.id));
        }
    }
    checkEffects(std::span(&block.effect, 1));
    const BlockFiles files = blockFiles(block.effect.kind);
    if (block.files.size() > files.most) {
        throw std::invalid_argument(std::format("block {}: a {} plays at most {} files, not {}",
                                                block.id, nameOf(block.effect.kind), files.most,
                                                block.files.size()));
    }
    for (const AssetRef& file : block.files) {
        if (!file) {
            throw std::invalid_argument(std::format("block {}: an empty file", block.id));
        }
        if (file->kind() != files.kind) {
            throw std::invalid_argument(std::format("block {}: a {} plays {} files, not {}",
                                                    block.id, nameOf(block.effect.kind),
                                                    nameOf(files.kind), nameOf(file->kind())));
        }
    }
    if (!block.effect.changes.empty()) {
        throw std::invalid_argument(
            std::format("block {}: a block's parameters do not change during the song", block.id));
    }
    const std::span<const EffectParameter> parameters = effectParameters(block.effect.kind);
    if (!block.follows.empty() &&
        (block.effect.kind == EffectKind::Split || block.effect.kind == EffectKind::Mix)) {
        throw std::invalid_argument(
            std::format("block {}: a {} routes the sound and cannot follow a lane", block.id,
                        nameOf(block.effect.kind)));
    }
    for (std::size_t f = 0; f < block.follows.size(); ++f) {
        const RigFollow& follow = block.follows[f];
        if (follow.parameter >= parameters.size()) {
            throw std::invalid_argument(std::format("block {}: a {} has no parameter {}", block.id,
                                                    nameOf(block.effect.kind), follow.parameter));
        }
        if (!parameters[follow.parameter].glides()) {
            throw std::invalid_argument(
                std::format("block {}: {} does not glide, so it cannot follow a lane", block.id,
                            parameters[follow.parameter].name));
        }
        if (static_cast<std::size_t>(follow.source) >= kEnumCount<LaneSource>) {
            throw std::invalid_argument(std::format("block {}: no such lane", block.id));
        }
        for (std::size_t other = 0; other < f; ++other) {
            if (block.follows[other].parameter == follow.parameter) {
                throw std::invalid_argument(std::format("block {}: {} follows two lanes", block.id,
                                                        parameters[follow.parameter].name));
            }
        }
    }
    for (std::size_t c = 0; c < block.from.size(); ++c) {
        const RigCable& cable = block.from[c];
        if (cable.from) {
            const std::optional<std::size_t> source = rig.indexOf(*cable.from);
            if (!source || *source >= index) {
                throw std::invalid_argument(
                    std::format("a cable into block {} comes from block {}, which is not before it",
                                block.id, *cable.from));
            }
        }
        const std::size_t outputs =
            cable.from ? blockOutputs(rig.find(*cable.from)->effect.kind) : 1;
        if (cable.fromPort >= outputs) {
            throw std::invalid_argument(
                std::format("a cable into block {}: {} has {} output{}, not a port {}", block.id,
                            sourceText(cable), outputs, outputs == 1 ? "" : "s", cable.fromPort));
        }
        const std::size_t inputs = blockInputs(block.effect.kind);
        if (cable.toPort >= inputs) {
            throw std::invalid_argument(std::format(
                "a cable into block {}: a {} has {} input{}, not a port {}", block.id,
                nameOf(block.effect.kind), inputs, inputs == 1 ? "" : "s", cable.toPort));
        }
        if (std::ranges::find(block.from.begin(),
                              block.from.begin() + static_cast<std::ptrdiff_t>(c),
                              cable) != block.from.begin() + static_cast<std::ptrdiff_t>(c)) {
            throw std::invalid_argument(
                std::format("two cables from {} into block {}", sourceText(cable), block.id));
        }
    }
    if (block.at && (block.at->x < -kMaxBoardCell || block.at->x > kMaxBoardCell ||
                     block.at->y < -kMaxBoardCell || block.at->y > kMaxBoardCell)) {
        throw std::invalid_argument(std::format("block {}: a place on the board is from -{} to {}",
                                                block.id, kMaxBoardCell, kMaxBoardCell));
    }
}

// The rigs of track `track` and the place of rig `rig` among them.
struct FoundRig {
    std::vector<Rig> rigs;
    std::size_t at = 0;

    Rig& rig() { return rigs[at]; }
};

FoundRig rigsWith(const Song& song, std::size_t track, RigId rig) {
    const std::vector<Rig>& now = song.track(track).rigs();
    for (std::size_t i = 0; i < now.size(); ++i) {
        if (now[i].id == rig) {
            return {.rigs = now, .at = i};
        }
    }
    throw std::out_of_range(std::format("no rig {} on track {}", rig, track));
}

std::size_t blockAt(const Rig& rig, RigBlockId block) {
    if (const std::optional<std::size_t> index = rig.indexOf(block)) {
        return *index;
    }
    throw std::out_of_range(std::format("no block {} in rig {}", block, rig.id));
}

RigId nextRigId(std::span<const Rig> rigs) {
    RigId highest = 0;
    for (const Rig& rig : rigs) {
        highest = std::max(highest, rig.id);
    }
    if (highest == std::numeric_limits<RigId>::max()) {
        throw std::invalid_argument("no rig identifier is left");
    }
    return highest + 1;
}

// Puts `block` into `rig` in front of block `before`, taking what it took
// while it takes `block`; with none, after the last block, taking it.
void putRigBlock(Rig& rig, RigBlock block, std::optional<RigBlockId> before) {
    if (!before) {
        block.from.clear();
        rig.blocks.push_back(std::move(block));
    } else {
        const std::size_t at = blockAt(rig, *before);
        block.from = std::move(rig.blocks[at].from);
        rig.blocks[at].from.clear();
        rig.blocks.insert(rig.blocks.begin() + static_cast<std::ptrdiff_t>(at), std::move(block));
    }
    tidyRigCables(rig);
}

// The rigs changed as `name` says, as one undo step.
std::unique_ptr<Command> edited(std::size_t track, std::vector<Rig> rigs, std::string name) {
    checkRigs(rigs);
    return std::make_unique<SetRigs>(track, std::move(rigs), std::move(name));
}

} // namespace

const RigBlock* Rig::find(RigBlockId block) const noexcept {
    const auto found = std::ranges::find(blocks, block, &RigBlock::id);
    return found == blocks.end() ? nullptr : &*found;
}

std::optional<std::size_t> Rig::indexOf(RigBlockId block) const noexcept {
    const auto found = std::ranges::find(blocks, block, &RigBlock::id);
    if (found == blocks.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - blocks.begin());
}

std::vector<RigCable> cablesInto(const Rig& rig, std::size_t index) {
    const RigBlock& block = rig.blocks.at(index);
    if (!block.from.empty()) {
        return block.from;
    }
    return {index == 0 ? RigCable::ofInput() : RigCable::ofBlock(rig.blocks[index - 1].id)};
}

std::size_t blockInputs(EffectKind kind) noexcept {
    return kind == EffectKind::Mix ? MixBlockParameter::kInputs : 1;
}

std::size_t blockOutputs(EffectKind kind) noexcept {
    return kind == EffectKind::Split ? 2 : 1;
}

BlockFiles blockFiles(EffectKind kind) noexcept {
    if (kind == EffectKind::Cabinet) {
        return {.kind = AssetKind::ImpulseResponse, .most = kMaxBlockFiles};
    }
    if (kind == EffectKind::Capture) {
        return {.kind = AssetKind::Capture, .most = 1};
    }
    return {};
}

std::size_t rigPaths(const Rig& rig) {
    // Each output taken: the place in the list of the block that gives it (0
    // for the rig's input, block i at i + 1) and the last block taking it.
    struct Taken {
        RigCable source;
        std::size_t given = 0;
        std::size_t last = 0;
    };
    std::vector<Taken> taken;
    for (std::size_t i = 0; i < rig.blocks.size(); ++i) {
        for (RigCable cable : cablesInto(rig, i)) {
            cable.toPort = 0;
            const auto found = std::ranges::find(taken, cable, &Taken::source);
            if (found != taken.end()) {
                found->last = i + 1;
                continue;
            }
            const std::optional<std::size_t> from =
                cable.from ? rig.indexOf(*cable.from) : std::nullopt;
            taken.push_back({.source = cable, .given = from ? *from + 1 : 0, .last = i + 1});
        }
    }
    // Between block i - 1 and block i: outputs given before, taken from i on.
    std::size_t most = 0;
    for (std::size_t i = 1; i <= rig.blocks.size(); ++i) {
        const auto open = std::ranges::count_if(
            taken, [i](const Taken& t) { return t.given < i && t.last >= i; });
        most = std::max(most, static_cast<std::size_t>(open));
    }
    return most;
}

bool inARow(const Rig& rig) noexcept {
    for (std::size_t i = 0; i < rig.blocks.size(); ++i) {
        const std::vector<RigCable>& from = rig.blocks[i].from;
        if (from.empty()) {
            continue; // the block before it, as no cable written says
        }
        const RigCable before =
            i == 0 ? RigCable::ofInput() : RigCable::ofBlock(rig.blocks[i - 1].id);
        if (from.size() != 1 || from.front() != before) {
            return false;
        }
    }
    return true;
}

void checkRig(const Rig& rig) {
    if (rig.id == 0) {
        throw std::invalid_argument("a rig's identifier is from 1");
    }
    if (rig.name.empty()) {
        throw std::invalid_argument(std::format("rig {} has no name", rig.id));
    }
    if (!(std::abs(rig.trim) <= kMaxRigTrim)) {
        throw std::invalid_argument(std::format("rig {}'s trim is from {} to {} dB, not {}", rig.id,
                                                -kMaxRigTrim, kMaxRigTrim, rig.trim));
    }
    if (rig.blocks.size() > kMaxRigBlocks) {
        throw std::invalid_argument(
            std::format("a rig holds at most {} blocks, not {}", kMaxRigBlocks, rig.blocks.size()));
    }
    for (std::size_t i = 0; i < rig.blocks.size(); ++i) {
        checkBlock(rig, i);
    }
    // An octaver and a whammy pedal are made at the source (ADR-0410,
    // section 7): they stand at the rig's input, in a row before every other
    // block, one of each at most.
    for (std::size_t i = 0; i < rig.blocks.size(); ++i) {
        const RigBlock& block = rig.blocks[i];
        if (!madeAtSource(block.effect.kind)) {
            continue;
        }
        const bool inRow =
            std::ranges::all_of(
                rig.blocks.begin(), rig.blocks.begin() + static_cast<std::ptrdiff_t>(i),
                [](const RigBlock& before) { return madeAtSource(before.effect.kind); }) &&
            cablesInto(rig, i) ==
                std::vector{i == 0 ? RigCable::ofInput() : RigCable::ofBlock(rig.blocks[i - 1].id)};
        if (!inRow) {
            throw std::invalid_argument(std::format(
                "block {}: the {} is made from the notes and stands at the rig's input, before "
                "every other block",
                block.id, nameOf(block.effect.kind)));
        }
        for (std::size_t other = 0; other < i; ++other) {
            if (rig.blocks[other].effect.kind == block.effect.kind) {
                throw std::invalid_argument(std::format("block {}: a rig holds one {} at most",
                                                        block.id, nameOf(block.effect.kind)));
            }
        }
    }
    // Every block reaches the output, the last block's: walked back from it,
    // since cables only go forward.
    std::vector<bool> reaches(rig.blocks.size(), false);
    for (std::size_t i = rig.blocks.size(); i-- > 0;) {
        if (i + 1 == rig.blocks.size()) {
            reaches[i] = true;
        }
        if (!reaches[i]) {
            throw std::invalid_argument(
                std::format("block {} reaches no output", rig.blocks[i].id));
        }
        for (const RigCable& cable : cablesInto(rig, i)) {
            if (cable.from) {
                reaches[*rig.indexOf(*cable.from)] = true;
            }
        }
    }
    if (const std::size_t paths = rigPaths(rig); paths > kMaxRigPaths) {
        throw std::invalid_argument(std::format("rig {} runs {} paths side by side, at most {}",
                                                rig.id, paths, kMaxRigPaths));
    }
}

void checkRigs(std::span<const Rig> rigs) {
    if (rigs.size() > kMaxRigs) {
        throw std::invalid_argument(
            std::format("a track holds at most {} rigs, not {}", kMaxRigs, rigs.size()));
    }
    for (std::size_t r = 0; r < rigs.size(); ++r) {
        checkRig(rigs[r]);
        for (std::size_t other = 0; other < r; ++other) {
            if (rigs[other].id == rigs[r].id) {
                throw std::invalid_argument(std::format("two rigs {} on one track", rigs[r].id));
            }
        }
    }
}

const Rig* findRig(std::span<const Rig> rigs, RigId rig) noexcept {
    const auto found = std::ranges::find(rigs, rig, &Rig::id);
    return found == rigs.end() ? nullptr : &*found;
}

void takeOutRigBlock(Rig& rig, std::size_t index) {
    const std::vector<RigCable> took = cablesInto(rig, index);
    const RigBlockId gone = rig.blocks[index].id;
    // The block after it, taking it with no cable written, takes what it took.
    if (index + 1 < rig.blocks.size() && rig.blocks[index + 1].from.empty()) {
        rig.blocks[index + 1].from = took;
    }
    for (std::size_t j = index + 1; j < rig.blocks.size(); ++j) {
        std::vector<RigCable>& from = rig.blocks[j].from;
        if (std::ranges::none_of(from, [gone](const RigCable& c) { return c.from == gone; })) {
            continue;
        }
        std::vector<RigCable> joined;
        joined.reserve(from.size() + took.size());
        for (const RigCable& cable : from) {
            if (cable.from != gone) {
                joined.push_back(cable);
                continue;
            }
            for (RigCable source : took) {
                source.toPort = cable.toPort;
                joined.push_back(source);
            }
        }
        dropRepeats(joined);
        from = std::move(joined);
    }
    rig.blocks.erase(rig.blocks.begin() + static_cast<std::ptrdiff_t>(index));
    tidyRigCables(rig);
}

void tidyRigCables(Rig& rig) {
    for (std::size_t i = 0; i < rig.blocks.size(); ++i) {
        std::vector<RigCable>& from = rig.blocks[i].from;
        const RigCable before =
            i == 0 ? RigCable::ofInput() : RigCable::ofBlock(rig.blocks[i - 1].id);
        if (from.size() == 1 && from.front() == before) {
            from.clear();
        }
    }
}

void SetRigs::swapWith(Song& song) {
    const Track& part = song.track(track_);
    // Whether a name a rig change shows changes.
    bool drawn = false;
    if (!part.rigChanges().empty()) {
        for (const RigChange& change : part.rigChanges()) {
            const Rig* was = findRig(part.rigs(), change.rig);
            const Rig* is = findRig(rigs_, change.rig);
            drawn = drawn || was == nullptr || is == nullptr || was->name != is->name;
        }
    }
    song.swapRigs(track_, rigs_);
    drawn_ = drawn;
}

std::size_t SetRigChanges::heldBytes() const noexcept {
    return detail::heapBytes(changes_);
}

std::size_t SetRigs::heldBytes() const noexcept {
    std::size_t bytes = detail::heapBytes(rigs_);
    for (const Rig& rig : rigs_) {
        bytes += detail::heapBytes(rig.name) + detail::heapBytes(rig.blocks);
        for (const RigBlock& block : rig.blocks) {
            bytes += detail::heapBytes(block.effect.values) + detail::heapBytes(block.from) +
                     detail::heapBytes(block.files);
        }
    }
    return bytes;
}

std::unique_ptr<Command> addRig(const Song& song, std::size_t track, std::string name) {
    std::vector<Rig> rigs = song.track(track).rigs();
    if (rigs.size() >= kMaxRigs) {
        throw std::invalid_argument(std::format("a track holds at most {} rigs", kMaxRigs));
    }
    const RigId id = nextRigId(rigs);
    rigs.push_back(Rig{.id = id, .name = std::move(name)});
    return edited(track, std::move(rigs), "Add rig");
}

std::unique_ptr<Command> copyRig(const Song& song, std::size_t track, RigId rig, std::string name) {
    FoundRig found = rigsWith(song, track, rig);
    if (found.rigs.size() >= kMaxRigs) {
        throw std::invalid_argument(std::format("a track holds at most {} rigs", kMaxRigs));
    }
    Rig copy = found.rig();
    copy.id = nextRigId(found.rigs);
    copy.name = std::move(name);
    found.rigs.insert(found.rigs.begin() + static_cast<std::ptrdiff_t>(found.at + 1),
                      std::move(copy));
    return edited(track, std::move(found.rigs), "Copy rig");
}

std::unique_ptr<Command> renameRig(const Song& song, std::size_t track, RigId rig,
                                   std::string name) {
    FoundRig found = rigsWith(song, track, rig);
    if (found.rig().name == name) {
        return nullptr;
    }
    found.rig().name = std::move(name);
    return edited(track, std::move(found.rigs), "Rename rig");
}

std::unique_ptr<Command> trimRig(const Song& song, std::size_t track, RigId rig, double decibels) {
    if (!(std::abs(decibels) <= kMaxRigTrim)) {
        throw std::invalid_argument(
            std::format("a trim is from {} to {} dB, not {}", -kMaxRigTrim, kMaxRigTrim, decibels));
    }
    FoundRig found = rigsWith(song, track, rig);
    if (found.rig().trim == decibels) {
        return nullptr;
    }
    found.rig().trim = decibels;
    return edited(track, std::move(found.rigs), "Trim rig");
}

std::unique_ptr<Command> removeRig(const Song& song, std::size_t track, RigId rig) {
    FoundRig found = rigsWith(song, track, rig);
    found.rigs.erase(found.rigs.begin() + static_cast<std::ptrdiff_t>(found.at));
    std::unique_ptr<Command> rigs = edited(track, std::move(found.rigs), "Remove rig");
    const std::vector<RigChange>& changes = song.track(track).rigChanges();
    if (std::ranges::none_of(changes,
                             [rig](const RigChange& change) { return change.rig == rig; })) {
        return rigs;
    }
    // The changes to it go first, so that no change names a rig not there.
    std::vector<RigChange> kept;
    kept.reserve(changes.size());
    std::ranges::copy_if(changes, std::back_inserter(kept),
                         [rig](const RigChange& change) { return change.rig != rig; });
    std::vector<std::unique_ptr<Command>> steps;
    steps.push_back(std::make_unique<SetRigChanges>(track, std::move(kept)));
    steps.push_back(std::move(rigs));
    return std::make_unique<CommandGroup>("Remove rig", std::move(steps));
}

std::unique_ptr<Command> changeRig(const Song& song, std::size_t track, std::size_t measure,
                                   const Fraction& offset, std::optional<RigId> rig) {
    const Track& part = song.track(track);
    if (rig && findRig(part.rigs(), *rig) == nullptr) {
        throw std::out_of_range(std::format("no rig {} on track {}", *rig, track));
    }
    const RigChange wanted{.measure = measure, .offset = offset, .rig = rig.value_or(0)};
    std::optional<std::vector<RigChange>> changes = withChangeAt(
        std::span<const RigChange>(part.rigChanges()), wanted, rig.has_value(), rigChangeBefore);
    if (!changes) {
        return nullptr;
    }
    return std::make_unique<SetRigChanges>(track, std::move(*changes));
}

bool rigChangeBefore(const RigChange& a, const RigChange& b) noexcept {
    if (a.measure != b.measure) {
        return a.measure < b.measure;
    }
    return a.offset < b.offset;
}

std::vector<std::size_t> usedRigs(std::span<const Rig> rigs, std::span<const RigChange> changes) {
    std::vector<std::size_t> used;
    for (std::size_t r = 0; r < rigs.size(); ++r) {
        if (r == 0 || std::ranges::any_of(changes, [&](const RigChange& change) {
                return change.rig == rigs[r].id;
            })) {
            used.push_back(r);
        }
    }
    return used;
}

std::vector<std::size_t> rigChangeMeasures(std::span<const Rig> wasRigs,
                                           std::span<const RigChange> wasChanges,
                                           std::span<const Rig> isRigs,
                                           std::span<const RigChange> isChanges) {
    // What a change draws: its place, its rig's name and its snapshot.
    const auto drawn = [](std::span<const Rig> rigs, const RigChange& change) {
        const Rig* rig = findRig(rigs, change.rig);
        return std::tuple(change.offset, rig != nullptr ? std::string_view(rig->name) : "",
                          change.snapshot);
    };
    std::vector<std::size_t> measures;
    const auto differ = [&](std::span<const RigChange> one, std::span<const Rig> oneRigs,
                            std::span<const RigChange> other, std::span<const Rig> otherRigs) {
        for (const RigChange& change : one) {
            const auto same = std::ranges::find_if(other, [&](const RigChange& there) {
                return there.measure == change.measure &&
                       drawn(otherRigs, there) == drawn(oneRigs, change);
            });
            if (same == other.end()) {
                measures.push_back(change.measure);
            }
        }
    };
    differ(wasChanges, wasRigs, isChanges, isRigs);
    differ(isChanges, isRigs, wasChanges, wasRigs);
    std::ranges::sort(measures);
    const auto [first, last] = std::ranges::unique(measures);
    measures.erase(first, last);
    return measures;
}

std::unique_ptr<Command> addRigBlock(const Song& song, std::size_t track, RigId rig,
                                     EffectKind kind, std::optional<RigBlockId> before) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    if (target.blocks.size() >= kMaxRigBlocks) {
        throw std::invalid_argument(std::format("a rig holds at most {} blocks", kMaxRigBlocks));
    }
    if (target.nextBlock == std::numeric_limits<RigBlockId>::max()) {
        throw std::invalid_argument("no block identifier is left in this rig");
    }
    RigBlock block{.id = target.nextBlock, .effect = Effect::of(kind)};
    ++target.nextBlock;
    if (madeAtSource(kind) && !before) {
        // Made at the source: it goes where it stands, at the rig's input,
        // after the others made there (ADR-0410, section 7).
        const auto first = std::ranges::find_if_not(
            target.blocks, [](const RigBlock& other) { return madeAtSource(other.effect.kind); });
        if (first != target.blocks.end()) {
            before = first->id;
        }
    }
    putRigBlock(target, std::move(block), before);
    return edited(track, std::move(found.rigs), "Add block");
}

std::unique_ptr<Command> removeRigBlock(const Song& song, std::size_t track, RigId rig,
                                        RigBlockId block) {
    FoundRig found = rigsWith(song, track, rig);
    takeOutRigBlock(found.rig(), blockAt(found.rig(), block));
    return edited(track, std::move(found.rigs), "Remove block");
}

std::unique_ptr<Command> moveRigBlock(const Song& song, std::size_t track, RigId rig,
                                      RigBlockId block, std::optional<RigBlockId> before) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const std::size_t from = blockAt(target, block);
    if (before) {
        (void)blockAt(target, *before);
        if (*before == block) {
            return nullptr;
        }
    }
    RigBlock moved = target.blocks[from];
    takeOutRigBlock(target, from);
    putRigBlock(target, std::move(moved), before);
    if (target == song.track(track).rigs()[found.at]) {
        return nullptr;
    }
    return edited(track, std::move(found.rigs), "Move block");
}

std::unique_ptr<Command> setRigBlockParameter(const Song& song, std::size_t track, RigId rig,
                                              RigBlockId block, std::size_t parameter,
                                              double value) {
    FoundRig found = rigsWith(song, track, rig);
    Effect& effect = found.rig().blocks[blockAt(found.rig(), block)].effect;
    if (parameter >= effectParameters(effect.kind).size()) {
        throw std::out_of_range(
            std::format("a {} has no parameter {}", nameOf(effect.kind), parameter));
    }
    if (effect.values[parameter] == value) {
        return nullptr;
    }
    effect.values[parameter] = value;
    return edited(track, std::move(found.rigs), "Change block");
}

std::unique_ptr<Command> followRigBlockLane(const Song& song, std::size_t track, RigId rig,
                                            RigBlockId block, std::size_t parameter,
                                            std::optional<LaneSource> source) {
    FoundRig found = rigsWith(song, track, rig);
    RigBlock& target = found.rig().blocks[blockAt(found.rig(), block)];
    const std::span<const EffectParameter> parameters = effectParameters(target.effect.kind);
    if (parameter >= parameters.size()) {
        throw std::out_of_range(
            std::format("a {} has no parameter {}", nameOf(target.effect.kind), parameter));
    }
    if (source &&
        (target.effect.kind == EffectKind::Split || target.effect.kind == EffectKind::Mix)) {
        throw std::invalid_argument(std::format("a {} routes the sound and cannot follow a lane",
                                                nameOf(target.effect.kind)));
    }
    if (source && !parameters[parameter].glides()) {
        throw std::invalid_argument(std::format("{} does not glide, so it cannot follow a lane",
                                                parameters[parameter].name));
    }
    std::vector<RigFollow>& follows = target.follows;
    const auto at = std::ranges::find(follows, parameter, &RigFollow::parameter);
    if (!source) {
        if (at == follows.end()) {
            return nullptr;
        }
        follows.erase(at);
        return edited(track, std::move(found.rigs), "Stop following lane");
    }
    if (at != follows.end()) {
        if (at->source == *source) {
            return nullptr;
        }
        at->source = *source;
    } else {
        follows.push_back({.parameter = parameter, .source = *source});
        std::ranges::sort(follows, {}, &RigFollow::parameter);
    }
    return edited(track, std::move(found.rigs), "Follow lane");
}

std::unique_ptr<Command> bypassRigBlock(const Song& song, std::size_t track, RigId rig,
                                        RigBlockId block, bool bypassed) {
    FoundRig found = rigsWith(song, track, rig);
    Effect& effect = found.rig().blocks[blockAt(found.rig(), block)].effect;
    if (effect.bypassed == bypassed) {
        return nullptr;
    }
    effect.bypassed = bypassed;
    return edited(track, std::move(found.rigs), bypassed ? "Bypass block" : "Turn block on");
}

std::unique_ptr<Command> setRigBlockFile(const Song& song, std::size_t track, RigId rig,
                                         RigBlockId block, std::size_t slot,
                                         std::shared_ptr<const Asset> file) {
    FoundRig found = rigsWith(song, track, rig);
    std::vector<AssetRef>& files = found.rig().blocks[blockAt(found.rig(), block)].files;
    if (slot > files.size() || (slot == files.size() && slot >= kMaxBlockFiles)) {
        throw std::invalid_argument(
            std::format("block {} has {} files: no file {}", block, files.size(), slot + 1));
    }
    if (!file) {
        if (slot == files.size()) {
            return nullptr;
        }
        files.erase(files.begin() + static_cast<std::ptrdiff_t>(slot));
        return edited(track, std::move(found.rigs), "Remove block file");
    }
    const AssetRef ref(std::move(file));
    if (slot < files.size() && files[slot] == ref) {
        return nullptr;
    }
    if (slot == files.size()) {
        files.push_back(ref);
    } else {
        files[slot] = ref;
    }
    return edited(track, std::move(found.rigs), "Set block file");
}

std::unique_ptr<Command> loadRig(const Song& song, std::size_t track, Rig rig) {
    std::vector<Rig> rigs = song.track(track).rigs();
    if (rigs.size() >= kMaxRigs) {
        throw std::invalid_argument(std::format("a track holds at most {} rigs", kMaxRigs));
    }
    rig.id = nextRigId(rigs);
    rigs.push_back(std::move(rig));
    return edited(track, std::move(rigs), "Load rig");
}

std::unique_ptr<Command> addRigCable(const Song& song, std::size_t track, RigId rig,
                                     RigBlockId block, const RigCable& cable) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const std::size_t into = blockAt(target, block);
    if (cable.from) {
        (void)blockAt(target, *cable.from);
    }
    std::vector<RigCable> cables = cablesInto(target, into);
    if (std::ranges::find(cables, cable) != cables.end()) {
        return nullptr;
    }
    cables.push_back(cable);
    target.blocks[into].from = std::move(cables);
    tidyRigCables(target);
    return edited(track, std::move(found.rigs), "Add cable");
}

std::unique_ptr<Command> removeRigCable(const Song& song, std::size_t track, RigId rig,
                                        RigBlockId block, const RigCable& cable) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const std::size_t into = blockAt(target, block);
    std::vector<RigCable> cables = cablesInto(target, into);
    const auto at = std::ranges::find(cables, cable);
    if (at == cables.end()) {
        throw std::invalid_argument(
            std::format("block {} takes no cable from {}", block, sourceText(cable)));
    }
    if (cables.size() == 1) {
        throw std::invalid_argument(
            std::format("block {} takes nothing else: a block takes at least one cable", block));
    }
    cables.erase(at);
    target.blocks[into].from = std::move(cables);
    tidyRigCables(target);
    return edited(track, std::move(found.rigs), "Remove cable");
}

} // namespace ghostnote::core

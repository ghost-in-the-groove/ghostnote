// SPDX-License-Identifier: AGPL-3.0-or-later
// The guitar rig (ADR-0410): the checks a track's rigs pass, how cables run
// and are joined, and the edits of a track's rigs.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/parameter_scale.hpp>
#include <ghostnote/core/placed_changes.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "held_bytes.hpp"

#include <algorithm>
#include <array>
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
    for (const EffectChange& change : block.effect.changes) {
        if (!rigParameterMoves(block.effect.kind, change.parameter)) {
            throw std::invalid_argument(
                std::format("block {}: {} of a {} does not change during the song", block.id,
                            change.parameter < effectParameters(block.effect.kind).size()
                                ? effectParameters(block.effect.kind)[change.parameter].name
                                : std::string_view("a parameter it lacks"),
                            nameOf(block.effect.kind)));
        }
        if (std::ranges::any_of(block.follows, [&change](const RigFollow& follow) {
                return follow.parameter == change.parameter;
            })) {
            throw std::invalid_argument(std::format(
                "block {}: a parameter follows a score lane or changes during the song, not both",
                block.id));
        }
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
                throw RigRefused(
                    RigRefusal::NotBefore,
                    std::format("a cable into block {} comes from block {}, which is not before it",
                                block.id, *cable.from));
            }
        }
        const std::size_t outputs =
            cable.from ? blockOutputs(rig.find(*cable.from)->effect.kind) : 1;
        if (cable.fromPort >= outputs) {
            throw RigRefused(RigRefusal::NoOutputPort,
                             std::format("a cable into block {}: {} has {} output{}, not a port {}",
                                         block.id, sourceText(cable), outputs,
                                         outputs == 1 ? "" : "s", cable.fromPort));
        }
        const std::size_t inputs = blockInputs(block.effect.kind);
        if (cable.toPort >= inputs) {
            throw RigRefused(
                RigRefusal::NoInputPort,
                std::format("a cable into block {}: a {} has {} input{}, not a port {}", block.id,
                            nameOf(block.effect.kind), inputs, inputs == 1 ? "" : "s",
                            cable.toPort));
        }
        if (std::ranges::find(block.from.begin(),
                              block.from.begin() + static_cast<std::ptrdiff_t>(c),
                              cable) != block.from.begin() + static_cast<std::ptrdiff_t>(c)) {
            throw RigRefused(RigRefusal::CableTaken, std::format("two cables from {} into block {}",
                                                                 sourceText(cable), block.id));
        }
    }
    if (block.at && (block.at->x < -kMaxBoardCell || block.at->x > kMaxBoardCell ||
                     block.at->y < -kMaxBoardCell || block.at->y > kMaxBoardCell)) {
        throw RigRefused(RigRefusal::BoardCell,
                         std::format("block {}: a place on the board is from -{} to {}", block.id,
                                     kMaxBoardCell, kMaxBoardCell));
    }
}

// A macro's changes during the song (ADR-0342): of its parameter 0, to values
// from 0 to 1, in order, one to a place.
void checkMacroChanges(const RigMacro& macro) {
    for (std::size_t i = 0; i < macro.changes.size(); ++i) {
        const EffectChange& change = macro.changes[i];
        if (change.parameter != 0) {
            throw std::invalid_argument(
                std::format("macro {}: a macro has only its value to change", macro.slot));
        }
        if (!(change.value >= 0.0 && change.value <= 1.0)) {
            throw std::invalid_argument(std::format(
                "macro {}: a macro's value is from 0 to 1, not {}", macro.slot, change.value));
        }
        if (i > 0 && !effectChangeBefore(macro.changes[i - 1], change)) {
            throw std::invalid_argument(
                std::format("macro {}: two changes at one place in measure {}, or out of order",
                            macro.slot, change.measure + 1));
        }
    }
}

// The macros and snapshots of `rig` (ADR-0410, section 2): in order of slot,
// each well formed, and every parameter a macro drives free of a lane, a
// snapshot value, a followed score lane and another macro.
void checkMotion(const Rig& rig) {
    if (rig.macros.size() > kMaxMacros) {
        throw std::invalid_argument(
            std::format("a rig holds at most {} macros, not {}", kMaxMacros, rig.macros.size()));
    }
    if (rig.snapshots.size() > kMaxSnapshots) {
        throw std::invalid_argument(std::format("a rig holds at most {} snapshots, not {}",
                                                kMaxSnapshots, rig.snapshots.size()));
    }
    const auto parameterOf = [&rig](RigBlockId id, std::size_t parameter,
                                    const char* what) -> const EffectParameter& {
        const RigBlock* block = rig.find(id);
        if (block == nullptr) {
            throw std::invalid_argument(
                std::format("{} names block {}, which is not in rig {}", what, id, rig.id));
        }
        const std::span<const EffectParameter> parameters = effectParameters(block->effect.kind);
        if (parameter >= parameters.size() || !rigParameterMoves(block->effect.kind, parameter)) {
            throw std::invalid_argument(std::format("{}: a {} has no parameter {} that moves", what,
                                                    nameOf(block->effect.kind), parameter));
        }
        return parameters[parameter];
    };
    for (std::size_t m = 0; m < rig.macros.size(); ++m) {
        const RigMacro& macro = rig.macros[m];
        const std::string what = std::format("macro {}", macro.slot);
        if (macro.slot >= kMaxMacros || (m > 0 && rig.macros[m - 1].slot >= macro.slot)) {
            throw std::invalid_argument(std::format(
                "{}: macro slots are from 0 to {}, in order, each once", what, kMaxMacros - 1));
        }
        if (macro.name.empty()) {
            throw std::invalid_argument(std::format("{} needs a name", what));
        }
        if (!(macro.value >= 0.0 && macro.value <= 1.0)) {
            throw std::invalid_argument(
                std::format("{}: a macro's value is from 0 to 1, not {}", what, macro.value));
        }
        if (macro.targets.size() > kMaxMacroTargets) {
            throw std::invalid_argument(std::format("{} drives at most {} parameters, not {}", what,
                                                    kMaxMacroTargets, macro.targets.size()));
        }
        checkMacroChanges(macro);
        for (const MacroTarget& target : macro.targets) {
            const EffectParameter& parameter =
                parameterOf(target.block, target.parameter, what.c_str());
            if (!parameter.glides()) {
                throw std::invalid_argument(std::format(
                    "{}: {} does not glide, so no macro can drive it", what, parameter.name));
            }
            if (!parameter.allows(target.from) || !parameter.allows(target.to)) {
                throw std::invalid_argument(std::format("{}: {}'s range must lie from {} to {}",
                                                        what, parameter.name, parameter.min,
                                                        parameter.max));
            }
            const RigBlock& block = *rig.find(target.block);
            const auto driven = macroDriving(rig, target.block, target.parameter);
            if (driven.macro != &macro || driven.target != &target) {
                throw std::invalid_argument(std::format(
                    "{}: {} is driven by another macro, or twice", what, parameter.name));
            }
            if (std::ranges::any_of(block.effect.changes,
                                    [&](const EffectChange& change) {
                                        return change.parameter == target.parameter;
                                    }) ||
                std::ranges::any_of(block.follows,
                                    [&](const RigFollow& follow) {
                                        return follow.parameter == target.parameter;
                                    }) ||
                std::ranges::any_of(rig.snapshots, [&](const RigSnapshot& snapshot) {
                    return std::ranges::any_of(snapshot.values, [&](const SnapshotValue& value) {
                        return value.block == target.block && value.parameter == target.parameter;
                    });
                })) {
                throw std::invalid_argument(std::format(
                    "{}: {} takes its value from the macro alone: it has no lane, followed "
                    "lane or snapshot value of its own",
                    what, parameter.name));
            }
        }
    }
    for (std::size_t n = 0; n < rig.snapshots.size(); ++n) {
        const RigSnapshot& snapshot = rig.snapshots[n];
        const std::string what = std::format("snapshot {}", snapshot.slot);
        if (snapshot.slot >= kMaxSnapshots ||
            (n > 0 && rig.snapshots[n - 1].slot >= snapshot.slot)) {
            throw std::invalid_argument(
                std::format("{}: snapshot slots are from 0 to {}, in order, each once", what,
                            kMaxSnapshots - 1));
        }
        if (snapshot.name.empty()) {
            throw std::invalid_argument(std::format("{} needs a name", what));
        }
        for (std::size_t v = 0; v < snapshot.values.size(); ++v) {
            const SnapshotValue& value = snapshot.values[v];
            const EffectParameter& parameter =
                parameterOf(value.block, value.parameter, what.c_str());
            if (!parameter.allows(value.value)) {
                throw std::invalid_argument(std::format("{}: {} must be from {} to {}, not {}",
                                                        what, parameter.name, parameter.min,
                                                        parameter.max, value.value));
            }
            if (macroDriving(rig, value.block, value.parameter).macro != nullptr) {
                throw std::invalid_argument(
                    std::format("{}: {} is driven by a macro and has no snapshot value of its own",
                                what, parameter.name));
            }
            for (std::size_t other = 0; other < v; ++other) {
                if (snapshot.values[other].block == value.block &&
                    snapshot.values[other].parameter == value.parameter) {
                    throw std::invalid_argument(std::format("{}: {} twice", what, parameter.name));
                }
            }
        }
        for (std::size_t v = 0; v < snapshot.macros.size(); ++v) {
            const SnapshotMacro& macro = snapshot.macros[v];
            if (rig.macro(macro.macro) == nullptr) {
                throw std::invalid_argument(
                    std::format("{}: macro {} is not in the rig", what, macro.macro));
            }
            if (!(macro.value >= 0.0 && macro.value <= 1.0)) {
                throw std::invalid_argument(
                    std::format("{}: a macro's value is from 0 to 1, not {}", what, macro.value));
            }
            for (std::size_t other = 0; other < v; ++other) {
                if (snapshot.macros[other].macro == macro.macro) {
                    throw std::invalid_argument(
                        std::format("{}: macro {} twice", what, macro.macro));
                }
            }
        }
        for (std::size_t v = 0; v < snapshot.switches.size(); ++v) {
            const SnapshotSwitch& entry = snapshot.switches[v];
            const RigBlock* block = rig.find(entry.block);
            if (block == nullptr || !rigBlockSwitches(block->effect.kind)) {
                throw std::invalid_argument(
                    std::format("{}: block {} is not one a snapshot switches", what, entry.block));
            }
            for (std::size_t other = 0; other < v; ++other) {
                if (snapshot.switches[other].block == entry.block) {
                    throw std::invalid_argument(
                        std::format("{}: block {} twice", what, entry.block));
                }
            }
        }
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

// ---- Files that are here in the whole song or in none of it (ADR-0447) -----

template <typename Rigs, typename Body>
void forEachFile(Rigs& rigs, Body body) {
    for (auto& rig : rigs) {
        for (auto& block : rig.blocks) {
            for (std::size_t slot = 0; slot < block.files.size(); ++slot) {
                if (block.files[slot]) {
                    body(rig, block, slot);
                }
            }
        }
    }
}

// `found` as the place that missed it says it is, which is what the player
// stated; what that place does not say, as `found` says it.
AssetRef foundAs(const Asset& missed, const Asset& found) {
    AssetAbout about = missed.about();
    const auto fill = [](std::string& text, const std::string& with) {
        if (text.empty()) {
            text = with;
        }
    };
    fill(about.name, found.about().name);
    fill(about.author, found.about().author);
    fill(about.licence, found.about().licence);
    return found.withAbout(std::move(about));
}

// Gives each missing file of `rigs` the bytes of the one of `found` with its
// hash; whether any was.
bool giveFiles(std::vector<Rig>& rigs, std::span<const AssetRef> found) {
    bool gave = false;
    forEachFile(rigs, [&](Rig&, RigBlock& block, std::size_t slot) {
        AssetRef& file = block.files[slot];
        if (!file->missing()) {
            return;
        }
        const auto same = std::ranges::find_if(
            found, [&](const AssetRef& one) { return one->hash() == file->hash(); });
        if (same != found.end()) {
            file = foundAs(*file, **same);
            gave = true;
        }
    });
    return gave;
}

// The files of `rigs` that are here, by hash, or that are missing.
std::vector<AssetRef> filesOf(const std::vector<Rig>& rigs, bool missing) {
    std::vector<AssetRef> files;
    forEachFile(rigs, [&](const Rig&, const RigBlock& block, std::size_t slot) {
        const AssetRef& file = block.files[slot];
        if (file->missing() == missing && std::ranges::none_of(files, [&](const AssetRef& one) {
                return one->hash() == file->hash();
            })) {
            files.push_back(file);
        }
    });
    return files;
}

// Gives the missing files of `rigs`, about to enter `song`, the bytes the song
// has of them.
void giveSongFiles(const Song& song, std::vector<Rig>& rigs) {
    if (filesOf(rigs, true).empty()) {
        return;
    }
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        giveFiles(rigs, filesOf(song.track(t).rigs(), false));
    }
}

// The steps that give `found` to every track of `song` that misses one, but
// `except`.
std::vector<std::unique_ptr<Command>> givenToTracks(const Song& song,
                                                    std::span<const AssetRef> found,
                                                    std::optional<std::size_t> except,
                                                    std::string_view name) {
    std::vector<std::unique_ptr<Command>> steps;
    for (std::size_t t = 0; t < song.trackCount() && !found.empty(); ++t) {
        if (t == except || filesOf(song.track(t).rigs(), true).empty()) {
            continue;
        }
        std::vector<Rig> rigs = song.track(t).rigs();
        if (giveFiles(rigs, found)) {
            steps.push_back(edited(t, std::move(rigs), std::string(name)));
        }
    }
    return steps;
}

// edited() for rigs that bring files into the song: the bytes they bring go
// to every place that misses them, in the same step.
std::unique_ptr<Command> editedWithFiles(const Song& song, std::size_t track, std::vector<Rig> rigs,
                                         std::string_view name) {
    giveSongFiles(song, rigs);
    const std::vector<AssetRef> here = filesOf(rigs, false);
    giveFiles(rigs, here);
    std::vector<std::unique_ptr<Command>> steps = givenToTracks(song, here, track, name);
    std::unique_ptr<Command> own = edited(track, std::move(rigs), std::string(name));
    if (steps.empty()) {
        return own;
    }
    steps.insert(steps.begin(), std::move(own));
    return std::make_unique<CommandGroup>(std::string(name), std::move(steps));
}

} // namespace

std::vector<AssetRef> playedFiles(const RigBlock& block) {
    std::vector<AssetRef> files;
    files.reserve(block.files.size());
    for (const AssetRef& file : block.files) {
        if (file && !file->missing()) {
            files.push_back(file);
        }
    }
    return files;
}

bool playsAFile(const RigBlock& block) noexcept {
    return std::ranges::any_of(block.files,
                               [](const AssetRef& file) { return file && !file->missing(); });
}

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

const RigMacro* Rig::macro(std::uint8_t slot) const noexcept {
    const auto found = std::ranges::find(macros, slot, &RigMacro::slot);
    return found == macros.end() ? nullptr : &*found;
}

const RigSnapshot* Rig::snapshot(std::uint8_t slot) const noexcept {
    const auto found = std::ranges::find(snapshots, slot, &RigSnapshot::slot);
    return found == snapshots.end() ? nullptr : &*found;
}

bool rigParameterMoves(EffectKind kind, std::size_t parameter) noexcept {
    if (kind == EffectKind::Split || kind == EffectKind::Mix) {
        return false;
    }
    // The octaver and the whammy pedal are read by the sound the notes make,
    // not run in the chain: only the whammy's position, which bends the
    // layer's voices, is moved by a lane (ADR-0434); the levels and the
    // octaver's intervals set which sounds are made.
    if (madeAtSource(kind)) {
        return kind == EffectKind::Whammy && parameter == WhammyParameter::kPosition;
    }
    return parameter < effectParameters(kind).size();
}

bool rigBlockSwitches(EffectKind kind) noexcept {
    return kind != EffectKind::Split && kind != EffectKind::Mix && !madeAtSource(kind);
}

MacroDriver macroDriving(const Rig& rig, RigBlockId block, std::size_t parameter) noexcept {
    for (const RigMacro& macro : rig.macros) {
        for (const MacroTarget& target : macro.targets) {
            if (target.block == block && target.parameter == parameter) {
                return {.macro = &macro, .target = &target};
            }
        }
    }
    return {};
}

double rigMacroValue(const Rig& rig, const RigMacro& macro, const RigMoment& moment) noexcept {
    for (const RigMacroLaneValue& lane : moment.macroLanes) {
        if (lane.macro == macro.slot) {
            return lane.value;
        }
    }
    if (moment.snapshot) {
        if (const RigSnapshot* snapshot = rig.snapshot(*moment.snapshot)) {
            for (const SnapshotMacro& value : snapshot->macros) {
                if (value.macro == macro.slot) {
                    return value.value;
                }
            }
        }
    }
    return macro.value;
}

double rigValue(const Rig& rig, std::size_t block, std::size_t parameter,
                const RigMoment& moment) noexcept {
    const RigBlock& held = rig.blocks[block];
    // 1. its macro's value through the macro's range
    if (const MacroDriver driver = macroDriving(rig, held.id, parameter); driver.macro != nullptr) {
        const double at = std::clamp(rigMacroValue(rig, *driver.macro, moment), 0.0, 1.0);
        return driver.target->from + (at * (driver.target->to - driver.target->from));
    }
    // 2. its own lane, where it has begun
    for (const RigLaneValue& lane : moment.lanes) {
        if (lane.block == held.id && lane.parameter == parameter) {
            return lane.value;
        }
    }
    // 3. the snapshot in force
    if (moment.snapshot) {
        if (const RigSnapshot* snapshot = rig.snapshot(*moment.snapshot)) {
            for (const SnapshotValue& value : snapshot->values) {
                if (value.block == held.id && value.parameter == parameter) {
                    return value.value;
                }
            }
        }
    }
    // 4. the rig's
    return held.effect.values[parameter];
}

bool rigBypassed(const Rig& rig, std::size_t block, const RigMoment& moment) noexcept {
    const RigBlock& held = rig.blocks[block];
    if (moment.snapshot) {
        if (const RigSnapshot* snapshot = rig.snapshot(*moment.snapshot)) {
            for (const SnapshotSwitch& entry : snapshot->switches) {
                if (entry.block == held.id) {
                    return entry.bypassed;
                }
            }
        }
    }
    return held.effect.bypassed;
}

Rig rigValues(const Rig& rig, const RigMoment& moment) {
    Rig out = rig;
    for (std::size_t b = 0; b < out.blocks.size(); ++b) {
        Effect& effect = out.blocks[b].effect;
        for (std::size_t p = 0; p < effect.values.size(); ++p) {
            effect.values[p] = rigValue(rig, b, p, moment);
        }
        effect.bypassed = rigBypassed(rig, b, moment);
        effect.changes.clear();
    }
    for (RigMacro& macro : out.macros) {
        macro.value = rigMacroValue(rig, macro, moment);
        macro.changes.clear();
    }
    return out;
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
            throw RigRefused(
                RigRefusal::MadeAtSource,
                std::format(
                    "block {}: the {} is made from the notes and stands at the rig's input, before "
                    "every other block",
                    block.id, nameOf(block.effect.kind)));
        }
        for (std::size_t other = 0; other < i; ++other) {
            if (rig.blocks[other].effect.kind == block.effect.kind) {
                throw RigRefused(RigRefusal::OneOfAKind,
                                 std::format("block {}: a rig holds one {} at most", block.id,
                                             nameOf(block.effect.kind)));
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
            throw RigRefused(RigRefusal::ReachesNoOutput,
                             std::format("block {} reaches no output", rig.blocks[i].id));
        }
        for (const RigCable& cable : cablesInto(rig, i)) {
            if (cable.from) {
                reaches[*rig.indexOf(*cable.from)] = true;
            }
        }
    }
    if (const std::size_t paths = rigPaths(rig); paths > kMaxRigPaths) {
        throw RigRefused(RigRefusal::TooManyPaths,
                         std::format("rig {} runs {} paths side by side, at most {}", rig.id, paths,
                                     kMaxRigPaths));
    }
    checkMotion(rig);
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
            if (!drawn && change.snapshot) {
                const RigSnapshot* wasSnapshot = was->snapshot(*change.snapshot);
                const RigSnapshot* isSnapshot = is->snapshot(*change.snapshot);
                drawn = wasSnapshot == nullptr || isSnapshot == nullptr ||
                        wasSnapshot->name != isSnapshot->name;
            }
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
        bytes += detail::heapBytes(rig.name) + detail::heapBytes(rig.blocks) +
                 detail::heapBytes(rig.macros) + detail::heapBytes(rig.snapshots);
        for (const RigBlock& block : rig.blocks) {
            bytes += detail::heapBytes(block.effect.values) + detail::heapBytes(block.from) +
                     detail::heapBytes(block.files) + detail::heapBytes(block.effect.changes);
        }
        for (const RigMacro& macro : rig.macros) {
            bytes += detail::heapBytes(macro.name) + detail::heapBytes(macro.targets) +
                     detail::heapBytes(macro.changes);
        }
        for (const RigSnapshot& snapshot : rig.snapshots) {
            bytes += detail::heapBytes(snapshot.name) + detail::heapBytes(snapshot.values) +
                     detail::heapBytes(snapshot.macros) + detail::heapBytes(snapshot.switches);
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
    return edited(track, std::move(rigs), std::string(edit_names::kAddRig));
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
    return edited(track, std::move(found.rigs), std::string(edit_names::kCopyRig));
}

std::unique_ptr<Command> renameRig(const Song& song, std::size_t track, RigId rig,
                                   std::string name) {
    FoundRig found = rigsWith(song, track, rig);
    if (found.rig().name == name) {
        return nullptr;
    }
    found.rig().name = std::move(name);
    return edited(track, std::move(found.rigs), std::string(edit_names::kRenameRig));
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
    return edited(track, std::move(found.rigs), std::string(edit_names::kTrimRig));
}

std::unique_ptr<Command> removeRig(const Song& song, std::size_t track, RigId rig) {
    FoundRig found = rigsWith(song, track, rig);
    found.rigs.erase(found.rigs.begin() + static_cast<std::ptrdiff_t>(found.at));
    std::unique_ptr<Command> rigs =
        edited(track, std::move(found.rigs), std::string(edit_names::kRemoveRig));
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
    return std::make_unique<CommandGroup>(std::string(edit_names::kRemoveRig), std::move(steps));
}

std::unique_ptr<Command> changeRig(const Song& song, std::size_t track, std::size_t measure,
                                   const Fraction& offset, std::optional<RigId> rig,
                                   std::optional<std::uint8_t> snapshot) {
    const Track& part = song.track(track);
    const Rig* found = rig ? findRig(part.rigs(), *rig) : nullptr;
    if (rig && found == nullptr) {
        throw std::out_of_range(std::format("no rig {} on track {}", *rig, track));
    }
    if (!rig) {
        snapshot.reset();
    }
    if (snapshot && found->snapshot(*snapshot) == nullptr) {
        throw std::invalid_argument(
            std::format("rig {} has no snapshot {}", found->id, static_cast<int>(*snapshot)));
    }
    const RigChange wanted{
        .measure = measure, .offset = offset, .rig = rig.value_or(0), .snapshot = snapshot};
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

const Rig* rigInForceAt(std::span<const Rig> rigs, std::span<const RigChange> changes,
                        std::size_t measure) noexcept {
    if (rigs.empty()) {
        return nullptr;
    }
    const Rig* now = &rigs.front();
    for (const RigChange& change : changes) {
        if (change.measure > measure) {
            break;
        }
        if (const Rig* named = findRig(rigs, change.rig)) {
            now = named;
        }
    }
    return now;
}

std::vector<std::size_t> rigChangeMeasures(std::span<const Rig> wasRigs,
                                           std::span<const RigChange> wasChanges,
                                           std::span<const Rig> isRigs,
                                           std::span<const RigChange> isChanges) {
    // What a change draws: its place, its rig's name and its snapshot.
    const auto drawn = [](std::span<const Rig> rigs, const RigChange& change) {
        const Rig* rig = findRig(rigs, change.rig);
        const RigSnapshot* snapshot =
            rig != nullptr && change.snapshot ? rig->snapshot(*change.snapshot) : nullptr;
        return std::tuple(change.offset, rig != nullptr ? std::string_view(rig->name) : "",
                          change.snapshot,
                          snapshot != nullptr ? std::string_view(snapshot->name) : "");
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
                                     EffectKind kind, std::optional<RigBlockId> before,
                                     std::shared_ptr<const Asset> file,
                                     std::span<const double> start) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    if (file) {
        const BlockFiles plays = blockFiles(kind);
        if (plays.most == 0 || plays.kind != file->kind()) {
            throw std::invalid_argument(std::format("a {} block does not play {} files",
                                                    nameOf(kind), nameOf(file->kind())));
        }
    }
    if (target.blocks.size() >= kMaxRigBlocks) {
        throw RigRefused(RigRefusal::TooManyBlocks,
                         std::format("a rig holds at most {} blocks", kMaxRigBlocks));
    }
    if (target.nextBlock == std::numeric_limits<RigBlockId>::max()) {
        throw RigRefused(RigRefusal::NoIdentifier, "no block identifier is left in this rig");
    }
    RigBlock block{.id = target.nextBlock, .effect = Effect::of(kind)};
    if (!start.empty()) {
        if (start.size() != block.effect.values.size()) {
            throw std::invalid_argument(std::format("a {} has {} values, not {}", nameOf(kind),
                                                    block.effect.values.size(), start.size()));
        }
        const std::span<const EffectParameter> parameters = effectParameters(kind);
        for (std::size_t p = 0; p < start.size(); ++p) {
            block.effect.values[p] = clampParameterValue(parameters[p], start[p]);
        }
    }
    if (file) {
        block.files.emplace_back(std::move(file));
    }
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
    const bool brings = !block.files.empty();
    putRigBlock(target, std::move(block), before);
    if (brings) {
        return editedWithFiles(song, track, std::move(found.rigs), edit_names::kAddBlock);
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kAddBlock));
}

std::unique_ptr<Command> removeRigBlock(const Song& song, std::size_t track, RigId rig,
                                        RigBlockId block) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    takeOutRigBlock(target, blockAt(target, block));
    // What names the block goes with it: the macros' targets, the snapshots'
    // values and switches.
    for (RigMacro& macro : target.macros) {
        std::erase_if(macro.targets,
                      [block](const MacroTarget& held) { return held.block == block; });
    }
    for (RigSnapshot& snapshot : target.snapshots) {
        std::erase_if(snapshot.values,
                      [block](const SnapshotValue& value) { return value.block == block; });
        std::erase_if(snapshot.switches,
                      [block](const SnapshotSwitch& entry) { return entry.block == block; });
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kRemoveBlock));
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
    return edited(track, std::move(found.rigs), std::string(edit_names::kMoveBlock));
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
    return edited(track, std::move(found.rigs), std::string(edit_names::kChangeBlock));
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
        return edited(track, std::move(found.rigs), std::string(edit_names::kStopFollowingLane));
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
    return edited(track, std::move(found.rigs), std::string(edit_names::kFollowLane));
}

std::unique_ptr<Command> bypassRigBlock(const Song& song, std::size_t track, RigId rig,
                                        RigBlockId block, bool bypassed) {
    FoundRig found = rigsWith(song, track, rig);
    Effect& effect = found.rig().blocks[blockAt(found.rig(), block)].effect;
    if (effect.bypassed == bypassed) {
        return nullptr;
    }
    effect.bypassed = bypassed;
    return edited(track, std::move(found.rigs),
                  std::string(bypassed ? edit_names::kBypassBlock : edit_names::kTurnBlockOn));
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
        return edited(track, std::move(found.rigs), std::string(edit_names::kRemoveBlockFile));
    }
    AssetRef ref(std::move(file));
    if (slot < files.size()) {
        if (files[slot]->missing() && !ref->missing() && files[slot]->hash() == ref->hash()) {
            ref = foundAs(*files[slot], *ref); // the file it misses, found
        }
        if (files[slot] == ref) {
            return nullptr;
        }
    }
    if (slot == files.size()) {
        files.push_back(ref);
    } else {
        files[slot] = ref;
    }
    return editedWithFiles(song, track, std::move(found.rigs), edit_names::kSetBlockFile);
}

std::unique_ptr<Command> describeRigBlockFile(const Song& song, std::size_t track, RigId rig,
                                              RigBlockId block, std::size_t slot,
                                              AssetAbout about) {
    FoundRig found = rigsWith(song, track, rig);
    std::vector<AssetRef>& files = found.rig().blocks[blockAt(found.rig(), block)].files;
    if (slot >= files.size()) {
        throw std::invalid_argument(
            std::format("block {} has {} files: no file {}", block, files.size(), slot + 1));
    }
    const AssetAbout& now = files[slot]->about();
    if (about.kind != now.kind || about.extension != now.extension) {
        throw std::invalid_argument("a file's kind and type cannot be changed");
    }
    const bool name = about.name != now.name;
    const bool author = about.author != now.author;
    const bool licence = about.licence != now.licence;
    if (!name && !author && !licence) {
        return nullptr;
    }
    files[slot] = AssetRef(files[slot]->withAbout(std::move(about)));
    std::string_view named = edit_names::kDescribeFile;
    if (name && !author && !licence) {
        named = edit_names::kNameFile;
    } else if (author && !name && !licence) {
        named = edit_names::kCreditFile;
    } else if (licence && !name && !author) {
        named = edit_names::kLicenceFile;
    }
    return edited(track, std::move(found.rigs), std::string(named));
}

std::vector<MissingFile> missingFiles(const Song& song) {
    std::vector<MissingFile> missing;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        forEachFile(song.track(t).rigs(),
                    [&](const Rig& rig, const RigBlock& block, std::size_t slot) {
                        if (block.files[slot]->missing()) {
                            missing.push_back({.track = t,
                                               .rig = rig.id,
                                               .block = block.id,
                                               .slot = slot,
                                               .file = block.files[slot]});
                        }
                    });
    }
    return missing;
}

std::unique_ptr<Command> findRigFile(const Song& song, const Asset& file) {
    if (file.missing()) {
        throw std::invalid_argument("a file found has its bytes");
    }
    const std::array<AssetRef, 1> found{file.withAbout(file.about())};
    std::vector<std::unique_ptr<Command>> steps =
        givenToTracks(song, found, std::nullopt, edit_names::kFindFile);
    if (steps.empty()) {
        return nullptr;
    }
    if (steps.size() == 1) {
        return std::move(steps.front());
    }
    return std::make_unique<CommandGroup>(std::string(edit_names::kFindFile), std::move(steps));
}

// ---- Macros, snapshots and lanes (ADR-0410, section 2) ----------------------

namespace {

std::uint8_t slotIn(std::size_t slot, std::size_t most, std::string_view what) {
    if (slot >= most) {
        throw std::out_of_range(std::format("a rig has {} {}s, from 0 to {}: no {} {}", most, what,
                                            most - 1, what, slot));
    }
    return static_cast<std::uint8_t>(slot);
}

RigMacro& macroAt(Rig& rig, std::size_t slot) {
    const std::uint8_t at = slotIn(slot, kMaxMacros, "macro");
    const auto found = std::ranges::find(rig.macros, at, &RigMacro::slot);
    if (found == rig.macros.end()) {
        throw std::out_of_range(std::format("rig {} has no macro {}", rig.id, slot));
    }
    return *found;
}

RigSnapshot& snapshotAt(Rig& rig, std::size_t slot) {
    const std::uint8_t at = slotIn(slot, kMaxSnapshots, "snapshot");
    const auto found = std::ranges::find(rig.snapshots, at, &RigSnapshot::slot);
    if (found == rig.snapshots.end()) {
        throw std::out_of_range(std::format("rig {} has no snapshot {}", rig.id, slot));
    }
    return *found;
}

// A parameter a macro drove, standing where the macro has it now: its own
// value, so that taking the macro off leaves what was heard.
void settleDriven(Rig& rig, const MacroTarget& target) {
    if (const std::optional<std::size_t> at = rig.indexOf(target.block)) {
        rig.blocks[*at].effect.values[target.parameter] = rigValue(rig, *at, target.parameter);
    }
}

void checkPlace(const Song& song, std::size_t measure, const Fraction& offset) {
    if (measure >= song.measureCount()) {
        throw std::invalid_argument(
            std::format("no measure {} in a song of {}", measure, song.measureCount()));
    }
    if (offset < Fraction(0) ||
        offset >= song.measureHeader(measure).timeSignature.measureLength()) {
        throw std::invalid_argument(std::format("the change is outside measure {}", measure));
    }
}

} // namespace

std::unique_ptr<Command> setRigMacro(const Song& song, std::size_t track, RigId rig,
                                     std::size_t slot, std::string name, double value) {
    FoundRig found = rigsWith(song, track, rig);
    const std::uint8_t at = slotIn(slot, kMaxMacros, "macro");
    std::vector<RigMacro>& macros = found.rig().macros;
    auto place = std::ranges::lower_bound(macros, at, {}, &RigMacro::slot);
    if (place != macros.end() && place->slot == at) {
        if (place->name == name && place->value == value) {
            return nullptr;
        }
        place->name = std::move(name);
        place->value = value;
    } else {
        macros.insert(place, RigMacro{.slot = at, .name = std::move(name), .value = value});
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kSetMacro));
}

std::unique_ptr<Command> clearRigMacro(const Song& song, std::size_t track, RigId rig,
                                       std::size_t slot) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const RigMacro macro = macroAt(target, slot);
    for (const MacroTarget& driven : macro.targets) {
        settleDriven(target, driven);
    }
    std::erase_if(target.macros, [&](const RigMacro& held) { return held.slot == macro.slot; });
    for (RigSnapshot& snapshot : target.snapshots) {
        std::erase_if(snapshot.macros,
                      [&](const SnapshotMacro& held) { return held.macro == macro.slot; });
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kClearMacro));
}

std::unique_ptr<Command> assignRigMacro(const Song& song, std::size_t track, RigId rig,
                                        std::size_t slot, RigBlockId block, std::size_t parameter,
                                        double from, double to) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    RigMacro& macro = macroAt(target, slot);
    const RigBlock& held = target.blocks[blockAt(target, block)];
    if (parameter >= effectParameters(held.effect.kind).size()) {
        throw std::out_of_range(
            std::format("a {} has no parameter {}", nameOf(held.effect.kind), parameter));
    }
    const auto at = std::ranges::find_if(macro.targets, [&](const MacroTarget& driven) {
        return driven.block == block && driven.parameter == parameter;
    });
    if (at != macro.targets.end()) {
        if (at->from == from && at->to == to) {
            return nullptr;
        }
        at->from = from;
        at->to = to;
    } else {
        macro.targets.push_back({.block = block, .parameter = parameter, .from = from, .to = to});
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kAssignMacro));
}

std::unique_ptr<Command> unassignRigMacro(const Song& song, std::size_t track, RigId rig,
                                          std::size_t slot, RigBlockId block,
                                          std::size_t parameter) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    RigMacro& macro = macroAt(target, slot);
    const auto at = std::ranges::find_if(macro.targets, [&](const MacroTarget& driven) {
        return driven.block == block && driven.parameter == parameter;
    });
    if (at == macro.targets.end()) {
        return nullptr;
    }
    const MacroTarget driven = *at;
    settleDriven(target, driven);
    macro.targets.erase(at);
    return edited(track, std::move(found.rigs), std::string(edit_names::kUnassignMacro));
}

std::unique_ptr<Command> changeRigMacro(const Song& song, std::size_t track, RigId rig,
                                        std::size_t slot, std::size_t measure,
                                        const Fraction& offset, std::optional<double> value,
                                        bool gradual) {
    FoundRig found = rigsWith(song, track, rig);
    RigMacro& macro = macroAt(found.rig(), slot);
    checkPlace(song, measure, offset);
    const EffectChange wanted{.measure = measure,
                              .offset = offset,
                              .parameter = 0,
                              .value = value.value_or(0.0),
                              .gradual = value.has_value() && gradual};
    std::optional<std::vector<EffectChange>> changes =
        withChangeAt(std::span<const EffectChange>(macro.changes), wanted, value.has_value(),
                     effectChangeBefore);
    if (!changes) {
        return nullptr;
    }
    macro.changes = std::move(*changes);
    return edited(track, std::move(found.rigs), std::string(edit_names::kChangeMacroChanges));
}

std::unique_ptr<Command> changeRigBlock(const Song& song, std::size_t track, RigId rig,
                                        RigBlockId block, std::size_t parameter,
                                        std::size_t measure, const Fraction& offset,
                                        std::optional<double> value, bool gradual) {
    FoundRig found = rigsWith(song, track, rig);
    Effect& effect = found.rig().blocks[blockAt(found.rig(), block)].effect;
    if (parameter >= effectParameters(effect.kind).size()) {
        throw std::out_of_range(
            std::format("a {} has no parameter {}", nameOf(effect.kind), parameter));
    }
    checkPlace(song, measure, offset);
    const EffectChange wanted{.measure = measure,
                              .offset = offset,
                              .parameter = parameter,
                              .value = value.value_or(0.0),
                              .gradual = value.has_value() && gradual};
    std::optional<std::vector<EffectChange>> changes =
        withChangeAt(std::span<const EffectChange>(effect.changes), wanted, value.has_value(),
                     effectChangeBefore);
    if (!changes) {
        return nullptr;
    }
    effect.changes = std::move(*changes);
    return edited(track, std::move(found.rigs), std::string(edit_names::kChangeBlockChanges));
}

std::unique_ptr<Command> storeRigSnapshot(const Song& song, std::size_t track, RigId rig,
                                          std::size_t slot, std::string name) {
    FoundRig found = rigsWith(song, track, rig);
    const std::uint8_t at = slotIn(slot, kMaxSnapshots, "snapshot");
    std::vector<RigSnapshot>& snapshots = found.rig().snapshots;
    auto place = std::ranges::lower_bound(snapshots, at, {}, &RigSnapshot::slot);
    if (place != snapshots.end() && place->slot == at) {
        if (place->name == name) {
            return nullptr;
        }
        place->name = std::move(name);
    } else {
        snapshots.insert(place, RigSnapshot{.slot = at, .name = std::move(name)});
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kStoreSnapshot));
}

std::unique_ptr<Command> setRigSnapshotValue(const Song& song, std::size_t track, RigId rig,
                                             std::size_t slot, RigBlockId block,
                                             std::size_t parameter, std::optional<double> value) {
    FoundRig found = rigsWith(song, track, rig);
    RigSnapshot& snapshot = snapshotAt(found.rig(), slot);
    (void)blockAt(found.rig(), block);
    const auto at = std::ranges::find_if(snapshot.values, [&](const SnapshotValue& held) {
        return held.block == block && held.parameter == parameter;
    });
    if (!value) {
        if (at == snapshot.values.end()) {
            return nullptr;
        }
        snapshot.values.erase(at);
    } else if (at != snapshot.values.end()) {
        if (at->value == *value) {
            return nullptr;
        }
        at->value = *value;
    } else {
        snapshot.values.push_back({.block = block, .parameter = parameter, .value = *value});
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kChangeSnapshot));
}

std::unique_ptr<Command> setRigSnapshotMacro(const Song& song, std::size_t track, RigId rig,
                                             std::size_t slot, std::size_t macro,
                                             std::optional<double> value) {
    FoundRig found = rigsWith(song, track, rig);
    RigSnapshot& snapshot = snapshotAt(found.rig(), slot);
    const std::uint8_t which = slotIn(macro, kMaxMacros, "macro");
    const auto at = std::ranges::find(snapshot.macros, which, &SnapshotMacro::macro);
    if (!value) {
        if (at == snapshot.macros.end()) {
            return nullptr;
        }
        snapshot.macros.erase(at);
    } else if (at != snapshot.macros.end()) {
        if (at->value == *value) {
            return nullptr;
        }
        at->value = *value;
    } else {
        snapshot.macros.push_back({.macro = which, .value = *value});
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kChangeSnapshot));
}

std::unique_ptr<Command> setRigSnapshotSwitch(const Song& song, std::size_t track, RigId rig,
                                              std::size_t slot, RigBlockId block,
                                              std::optional<bool> bypassed) {
    FoundRig found = rigsWith(song, track, rig);
    RigSnapshot& snapshot = snapshotAt(found.rig(), slot);
    (void)blockAt(found.rig(), block);
    const auto at = std::ranges::find(snapshot.switches, block, &SnapshotSwitch::block);
    if (!bypassed) {
        if (at == snapshot.switches.end()) {
            return nullptr;
        }
        snapshot.switches.erase(at);
    } else if (at != snapshot.switches.end()) {
        if (at->bypassed == *bypassed) {
            return nullptr;
        }
        at->bypassed = *bypassed;
    } else {
        snapshot.switches.push_back({.block = block, .bypassed = *bypassed});
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kChangeSnapshot));
}

std::unique_ptr<Command> setRigSnapshotValues(const Song& song, std::size_t track, RigId rig,
                                              std::size_t slot, RigBlockId block,
                                              std::span<const ParameterValue> values) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    RigSnapshot& snapshot = snapshotAt(target, slot);
    const std::size_t place = blockAt(target, block);
    Effect& effect = target.blocks[place].effect;
    const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
    for (const ParameterValue& set : values) {
        if (set.parameter >= parameters.size()) {
            throw std::out_of_range(
                std::format("a {} has no parameter {}", nameOf(effect.kind), set.parameter));
        }
        if (macroDriving(target, block, set.parameter).macro != nullptr) {
            throw std::invalid_argument(std::format("a macro drives {}'s {}: turn the macro",
                                                    nameOf(effect.kind), set.parameter));
        }
    }
    bool changed = false;
    for (const ParameterValue& set : values) {
        const double kept = clampParameterValue(parameters[set.parameter], set.value);
        double& own = effect.values[set.parameter];
        const auto held = std::ranges::find_if(snapshot.values, [&](const SnapshotValue& each) {
            return each.block == block && each.parameter == set.parameter;
        });
        if (!rigParameterMoves(effect.kind, set.parameter)) {
            // Not a thing a snapshot holds: the rig's own, for the whole rig.
            if (own != kept) {
                own = kept;
                changed = true;
            }
        } else if (kept == own) {
            if (held != snapshot.values.end()) {
                snapshot.values.erase(held);
                changed = true;
            }
        } else if (held != snapshot.values.end()) {
            if (held->value != kept) {
                held->value = kept;
                changed = true;
            }
        } else {
            snapshot.values.push_back({.block = block, .parameter = set.parameter, .value = kept});
            changed = true;
        }
    }
    if (!changed) {
        return nullptr;
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kChangeSnapshot));
}

std::unique_ptr<Command> resetRigSnapshot(const Song& song, std::size_t track, RigId rig,
                                          std::size_t slot) {
    FoundRig found = rigsWith(song, track, rig);
    RigSnapshot& snapshot = snapshotAt(found.rig(), slot);
    if (snapshot.values.empty() && snapshot.macros.empty() && snapshot.switches.empty()) {
        return nullptr;
    }
    snapshot.values.clear();
    snapshot.macros.clear();
    snapshot.switches.clear();
    return edited(track, std::move(found.rigs), std::string(edit_names::kStoreSnapshot));
}

std::unique_ptr<Command> clearRigSnapshot(const Song& song, std::size_t track, RigId rig,
                                          std::size_t slot) {
    FoundRig found = rigsWith(song, track, rig);
    const RigSnapshot gone = snapshotAt(found.rig(), slot);
    std::erase_if(found.rig().snapshots,
                  [&](const RigSnapshot& held) { return held.slot == gone.slot; });
    std::unique_ptr<Command> rigs =
        edited(track, std::move(found.rigs), std::string(edit_names::kClearSnapshot));
    const std::vector<RigChange>& changes = song.track(track).rigChanges();
    const auto names = [&](const RigChange& change) {
        return change.rig == rig && change.snapshot == gone.slot;
    };
    if (std::ranges::none_of(changes, names)) {
        return rigs;
    }
    // The changes that named it play the rig as it stands, first, so that
    // none names a snapshot not there.
    std::vector<RigChange> kept = changes;
    for (RigChange& change : kept) {
        if (names(change)) {
            change.snapshot.reset();
        }
    }
    std::vector<std::unique_ptr<Command>> steps;
    steps.push_back(std::make_unique<SetRigChanges>(track, std::move(kept)));
    steps.push_back(std::move(rigs));
    return std::make_unique<CommandGroup>(std::string(edit_names::kClearSnapshot),
                                          std::move(steps));
}

std::unique_ptr<Command> loadRig(const Song& song, std::size_t track, Rig rig) {
    std::vector<Rig> rigs = song.track(track).rigs();
    if (rigs.size() >= kMaxRigs) {
        throw std::invalid_argument(std::format("a track holds at most {} rigs", kMaxRigs));
    }
    rig.id = nextRigId(rigs);
    rigs.push_back(std::move(rig));
    return editedWithFiles(song, track, std::move(rigs), edit_names::kLoadRig);
}

std::unique_ptr<Command> replaceRig(const Song& song, std::size_t track, RigId rig, Rig with) {
    FoundRig found = rigsWith(song, track, rig);
    const Rig& was = found.rig();
    std::vector<Rig> coming;
    coming.push_back(std::move(with));
    giveSongFiles(song, coming);
    with = std::move(coming.front());
    with.id = rig;
    for (RigBlock& block : with.blocks) {
        block.effect.changes.clear();
    }
    for (RigMacro& macro : with.macros) {
        const RigMacro* old = was.macro(macro.slot);
        macro.changes = old != nullptr ? old->changes : std::vector<EffectChange>{};
    }
    if (with == was) {
        return nullptr;
    }
    found.rig() = std::move(with);
    const Rig now = found.rig();
    std::unique_ptr<Command> rigs =
        editedWithFiles(song, track, std::move(found.rigs), edit_names::kChangeRig);
    const std::vector<RigChange>& changes = song.track(track).rigChanges();
    const auto lacks = [&](const RigChange& change) {
        return change.rig == rig && change.snapshot && now.snapshot(*change.snapshot) == nullptr;
    };
    if (std::ranges::none_of(changes, lacks)) {
        return rigs;
    }
    // The changes that named a snapshot the rig lacks play it as it stands,
    // first, so that none names a snapshot not there.
    std::vector<RigChange> kept = changes;
    for (RigChange& change : kept) {
        if (lacks(change)) {
            change.snapshot.reset();
        }
    }
    std::vector<std::unique_ptr<Command>> steps;
    steps.push_back(std::make_unique<SetRigChanges>(track, std::move(kept)));
    steps.push_back(std::move(rigs));
    return std::make_unique<CommandGroup>(std::string(edit_names::kChangeRig), std::move(steps));
}

std::size_t lanesLostByReplacing(const Song& song, std::size_t track, RigId rig, const Rig& with) {
    const FoundRig found = rigsWith(song, track, rig);
    const Rig& was = found.rigs[found.at];
    std::size_t lost = 0;
    for (const RigBlock& block : was.blocks) {
        if (!block.effect.changes.empty()) {
            ++lost;
        }
    }
    for (const RigMacro& macro : was.macros) {
        if (!macro.changes.empty() && with.macro(macro.slot) == nullptr) {
            ++lost;
        }
    }
    return lost;
}

std::unique_ptr<Command> reorderRigs(const Song& song, std::size_t track,
                                     std::span<const RigId> order) {
    const std::vector<Rig>& now = song.track(track).rigs();
    std::vector<Rig> rigs;
    rigs.reserve(now.size());
    for (const RigId id : order) {
        const Rig* held = findRig(now, id);
        if (held == nullptr) {
            throw std::invalid_argument(std::format("no rig {} on track {}", id, track));
        }
        if (findRig(rigs, id) != nullptr) {
            throw std::invalid_argument(std::format("rig {} is named twice", id));
        }
        rigs.push_back(*held);
    }
    if (rigs.size() != now.size()) {
        throw std::invalid_argument(
            std::format("the order names {} of the track's {} rigs", rigs.size(), now.size()));
    }
    if (rigs == now) {
        return nullptr;
    }
    return edited(track, std::move(rigs), std::string(edit_names::kReorderRigs));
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
    return edited(track, std::move(found.rigs), std::string(edit_names::kAddCable));
}

std::unique_ptr<Command> removeRigCable(const Song& song, std::size_t track, RigId rig,
                                        RigBlockId block, const RigCable& cable) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const std::size_t into = blockAt(target, block);
    std::vector<RigCable> cables = cablesInto(target, into);
    const auto at = std::ranges::find(cables, cable);
    if (at == cables.end()) {
        throw RigRefused(RigRefusal::NoSuchCable,
                         std::format("block {} takes no cable from {}", block, sourceText(cable)));
    }
    if (cables.size() == 1) {
        throw RigRefused(
            RigRefusal::LastCable,
            std::format("block {} takes nothing else: a block takes at least one cable", block));
    }
    cables.erase(at);
    target.blocks[into].from = std::move(cables);
    tidyRigCables(target);
    return edited(track, std::move(found.rigs), std::string(edit_names::kRemoveCable));
}

namespace {

// Writes down the cables every block takes, so that blocks can be moved
// without changing what feeds what: a block that took the one before it by
// not saying so keeps taking it.
void writeCables(Rig& rig) {
    for (std::size_t i = 0; i < rig.blocks.size(); ++i) {
        rig.blocks[i].from = cablesInto(rig, i);
    }
}

// Whether each block of `rig` takes the sound of block `start` (or is it),
// through cables written down.
std::vector<bool> fedBy(const Rig& rig, std::size_t start) {
    std::vector<bool> fed(rig.blocks.size(), false);
    fed[start] = true;
    for (std::size_t i = start + 1; i < rig.blocks.size(); ++i) {
        for (const RigCable& cable : rig.blocks[i].from) {
            const std::optional<std::size_t> source =
                cable.from ? rig.indexOf(*cable.from) : std::nullopt;
            if (source && fed[*source]) {
                fed[i] = true;
                break;
            }
        }
    }
    return fed;
}

// With the cables of `rig` written down: moves block `into` and every block
// it feeds, that stand before a block it takes a cable from, to behind the
// last of those, in their order, so that cables go forward again. Throws
// std::invalid_argument when a block it takes a cable from is one it feeds:
// that would be a loop.
void orderForCables(Rig& rig, RigBlockId into) {
    const std::size_t at = *rig.indexOf(into);
    std::optional<std::size_t> last;
    for (const RigCable& cable : rig.blocks[at].from) {
        if (!cable.from) {
            continue;
        }
        const std::size_t source = *rig.indexOf(*cable.from);
        if (source >= at) {
            last = std::max(last.value_or(source), source);
        }
    }
    if (!last) {
        return;
    }
    const std::vector<bool> fed = fedBy(rig, at);
    for (const RigCable& cable : rig.blocks[at].from) {
        if (!cable.from) {
            continue;
        }
        const std::size_t source = *rig.indexOf(*cable.from);
        if (source == at || (source > at && fed[source])) {
            throw RigRefused(
                RigRefusal::Loop,
                source == at
                    ? std::format("a cable from block {} into itself would be a loop", into)
                    : std::format("a cable from block {} into block {} would be a loop: "
                                  "block {} feeds block {}",
                                  *cable.from, into, into, *cable.from));
        }
    }
    std::vector<RigBlock> ordered;
    std::vector<RigBlock> moved;
    ordered.reserve(rig.blocks.size());
    for (std::size_t i = 0; i < rig.blocks.size(); ++i) {
        if (i >= at && i <= *last && fed[i]) {
            moved.push_back(std::move(rig.blocks[i]));
            continue;
        }
        ordered.push_back(std::move(rig.blocks[i]));
        if (i == *last) {
            std::ranges::move(moved, std::back_inserter(ordered));
            moved.clear();
        }
    }
    rig.blocks = std::move(ordered);
}

RigBlock newRigBlock(Rig& rig, EffectKind kind) {
    if (rig.blocks.size() >= kMaxRigBlocks) {
        throw RigRefused(RigRefusal::TooManyBlocks,
                         std::format("a rig holds at most {} blocks", kMaxRigBlocks));
    }
    if (rig.nextBlock == std::numeric_limits<RigBlockId>::max()) {
        throw RigRefused(RigRefusal::NoIdentifier, "no block identifier is left in this rig");
    }
    RigBlock block{.id = rig.nextBlock, .effect = Effect::of(kind)};
    ++rig.nextBlock;
    return block;
}

// The cable of block `into` that is `cable`, in `cables`.
std::vector<RigCable>::iterator wireOf(std::vector<RigCable>& cables, RigBlockId into,
                                       const RigCable& cable) {
    const auto found = std::ranges::find(cables, cable);
    if (found == cables.end()) {
        throw RigRefused(RigRefusal::NoSuchCable,
                         std::format("block {} takes no cable from {}", into, sourceText(cable)));
    }
    return found;
}

} // namespace

std::unique_ptr<Command> insertRigBlockOnCable(const Song& song, std::size_t track, RigId rig,
                                               EffectKind kind, RigBlockId into,
                                               const RigCable& cable) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const std::size_t at = blockAt(target, into);
    std::vector<RigCable> cables = cablesInto(target, at);
    const auto wire = wireOf(cables, into, cable);
    RigBlock block = newRigBlock(target, kind);
    block.from = {RigCable{.from = cable.from, .fromPort = cable.fromPort, .toPort = 0}};
    RigCable joined = RigCable::ofBlock(block.id);
    joined.toPort = cable.toPort;
    *wire = joined;
    target.blocks[at].from = std::move(cables);
    target.blocks.insert(target.blocks.begin() + static_cast<std::ptrdiff_t>(at), std::move(block));
    tidyRigCables(target);
    return edited(track, std::move(found.rigs), std::string(edit_names::kAddBlock));
}

std::unique_ptr<Command> appendRigBlock(const Song& song, std::size_t track, RigId rig,
                                        EffectKind kind) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    // With no cable written it takes the block before it: the last one.
    target.blocks.push_back(newRigBlock(target, kind));
    tidyRigCables(target);
    return edited(track, std::move(found.rigs), std::string(edit_names::kAddBlock));
}

std::unique_ptr<Command> moveRigBlockOntoCable(const Song& song, std::size_t track, RigId rig,
                                               RigBlockId block, RigBlockId into,
                                               const RigCable& cable) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const std::size_t from = blockAt(target, block);
    std::vector<RigCable> asked = cablesInto(target, blockAt(target, into));
    (void)wireOf(asked, into, cable);
    if (into == block || cable.from == block) {
        return nullptr; // it stands there already
    }
    RigBlock moved = target.blocks[from];
    takeOutRigBlock(target, from);
    const std::size_t at = blockAt(target, into);
    std::vector<RigCable> cables = cablesInto(target, at);
    const auto wire = wireOf(cables, into, cable);
    moved.from = {RigCable{.from = cable.from, .fromPort = cable.fromPort, .toPort = 0}};
    moved.at.reset();
    RigCable joined = RigCable::ofBlock(moved.id);
    joined.toPort = cable.toPort;
    *wire = joined;
    target.blocks[at].from = std::move(cables);
    target.blocks.insert(target.blocks.begin() + static_cast<std::ptrdiff_t>(at), std::move(moved));
    tidyRigCables(target);
    return edited(track, std::move(found.rigs), std::string(edit_names::kMoveBlock));
}

std::unique_ptr<Command> connectRigBlocks(const Song& song, std::size_t track, RigId rig,
                                          RigBlockId into, const RigCable& cable) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const std::size_t at = blockAt(target, into);
    if (cable.from) {
        (void)blockAt(target, *cable.from);
    }
    std::vector<RigCable> cables = cablesInto(target, at);
    if (std::ranges::find(cables, cable) != cables.end()) {
        throw RigRefused(
            RigRefusal::CableTaken,
            std::format("block {} takes a cable from {} already", into, sourceText(cable)));
    }
    writeCables(target);
    target.blocks[at].from = std::move(cables);
    target.blocks[at].from.push_back(cable);
    orderForCables(target, into);
    tidyRigCables(target);
    return edited(track, std::move(found.rigs), std::string(edit_names::kConnectBlocks));
}

std::unique_ptr<Command> moveRigCableSource(const Song& song, std::size_t track, RigId rig,
                                            RigBlockId into, const RigCable& cable,
                                            const RigCable& source) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const std::size_t at = blockAt(target, into);
    if (source.from) {
        (void)blockAt(target, *source.from);
    }
    std::vector<RigCable> cables = cablesInto(target, at);
    const auto wire = wireOf(cables, into, cable);
    const RigCable moved{.from = source.from, .fromPort = source.fromPort, .toPort = cable.toPort};
    if (moved == cable) {
        return nullptr;
    }
    if (std::ranges::find(cables, moved) != cables.end()) {
        throw RigRefused(
            RigRefusal::CableTaken,
            std::format("block {} takes a cable from {} already", into, sourceText(moved)));
    }
    *wire = moved;
    writeCables(target);
    target.blocks[at].from = std::move(cables);
    orderForCables(target, into);
    tidyRigCables(target);
    return edited(track, std::move(found.rigs), std::string(edit_names::kMoveCable));
}

std::unique_ptr<Command> moveRigCableTarget(const Song& song, std::size_t track, RigId rig,
                                            RigBlockId into, const RigCable& cable, RigBlockId to,
                                            std::uint8_t toPort) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const std::size_t at = blockAt(target, into);
    const std::size_t destination = blockAt(target, to);
    std::vector<RigCable> cables = cablesInto(target, at);
    const auto wire = wireOf(cables, into, cable);
    RigCable moved = cable;
    moved.toPort = toPort;
    if (to == into) {
        if (moved == cable) {
            return nullptr;
        }
        if (std::ranges::find(cables, moved) != cables.end()) {
            throw RigRefused(
                RigRefusal::CableTaken,
                std::format("block {} takes a cable from {} already", into, sourceText(moved)));
        }
        *wire = moved;
        writeCables(target);
        target.blocks[at].from = std::move(cables);
        tidyRigCables(target);
        return edited(track, std::move(found.rigs), std::string(edit_names::kMoveCable));
    }
    if (cables.size() == 1) {
        throw RigRefused(
            RigRefusal::LastCable,
            std::format("block {} takes nothing else: a block takes at least one cable", into));
    }
    cables.erase(wire);
    std::vector<RigCable> into2 = cablesInto(target, destination);
    if (std::ranges::find(into2, moved) != into2.end()) {
        throw RigRefused(
            RigRefusal::CableTaken,
            std::format("block {} takes a cable from {} already", to, sourceText(moved)));
    }
    into2.push_back(moved);
    writeCables(target);
    target.blocks[at].from = std::move(cables);
    target.blocks[destination].from = std::move(into2);
    orderForCables(target, to);
    tidyRigCables(target);
    return edited(track, std::move(found.rigs), std::string(edit_names::kMoveCable));
}

std::unique_ptr<Command> addRigPath(const Song& song, std::size_t track, RigId rig,
                                    RigBlockId first, RigBlockId last) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    const std::size_t from = blockAt(target, first);
    const std::size_t to = blockAt(target, last);
    if (from > to) {
        throw RigRefused(
            RigRefusal::PathOrder,
            std::format("block {} stands after block {}: a path goes beside blocks from the "
                        "first to the last",
                        first, last));
    }
    if (target.blocks.size() + 2 > kMaxRigBlocks) {
        throw RigRefused(
            RigRefusal::PathRoom,
            std::format("a path needs a split and a mix, and a rig holds at most {} blocks",
                        kMaxRigBlocks));
    }
    writeCables(target);
    RigBlock split = newRigBlock(target, EffectKind::Split);
    RigBlock mix = newRigBlock(target, EffectKind::Mix);
    split.from = std::move(target.blocks[from].from);
    target.blocks[from].from = {RigCable::ofBlock(split.id)};
    mix.from = {RigCable::ofBlock(last), RigCable{.from = split.id, .fromPort = 1, .toPort = 1}};
    // What took the last block takes the mix.
    for (std::size_t i = to + 1; i < target.blocks.size(); ++i) {
        for (RigCable& cable : target.blocks[i].from) {
            if (cable.from == last) {
                cable.from = mix.id;
                cable.fromPort = 0;
            }
        }
    }
    target.blocks.insert(target.blocks.begin() + static_cast<std::ptrdiff_t>(to + 1),
                         std::move(mix));
    target.blocks.insert(target.blocks.begin() + static_cast<std::ptrdiff_t>(from),
                         std::move(split));
    tidyRigCables(target);
    return edited(track, std::move(found.rigs), std::string(edit_names::kAddPath));
}

std::unique_ptr<Command> placeRigBlock(const Song& song, std::size_t track, RigId rig,
                                       RigBlockId block, std::optional<BoardCell> cell) {
    FoundRig found = rigsWith(song, track, rig);
    RigBlock& held = found.rig().blocks[blockAt(found.rig(), block)];
    if (held.at == cell) {
        return nullptr;
    }
    held.at = cell;
    return edited(track, std::move(found.rigs), std::string(edit_names::kPlaceBlock));
}

std::unique_ptr<Command> layOutRig(const Song& song, std::size_t track, RigId rig) {
    FoundRig found = rigsWith(song, track, rig);
    bool any = false;
    for (RigBlock& block : found.rig().blocks) {
        any = any || block.at.has_value();
        block.at.reset();
    }
    if (!any) {
        return nullptr;
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kLayOutRig));
}

// ---- What a block's card needs (ADR-0441, section 10.4).

namespace {

// Sets `values` in block `block`, each held to what its parameter allows when
// `hold` is set; with it not, a value out of range is refused by checkRigs().
std::unique_ptr<Command> setBlockValues(const Song& song, std::size_t track, RigId rig,
                                        RigBlockId block, std::span<const ParameterValue> values,
                                        std::string_view name, bool hold) {
    FoundRig found = rigsWith(song, track, rig);
    Effect& effect = found.rig().blocks[blockAt(found.rig(), block)].effect;
    const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
    for (const ParameterValue& set : values) {
        if (set.parameter >= parameters.size()) {
            throw std::out_of_range(
                std::format("a {} has no parameter {}", nameOf(effect.kind), set.parameter));
        }
    }
    bool changed = false;
    for (const ParameterValue& set : values) {
        const double kept =
            hold ? clampParameterValue(parameters[set.parameter], set.value) : set.value;
        double& at = effect.values[set.parameter];
        if (at != kept) {
            at = kept;
            changed = true;
        }
    }
    if (!changed) {
        return nullptr;
    }
    return edited(track, std::move(found.rigs), std::string(name));
}

} // namespace

std::unique_ptr<Command> setRigBlockParameters(const Song& song, std::size_t track, RigId rig,
                                               RigBlockId block,
                                               std::span<const ParameterValue> values,
                                               std::string_view name) {
    return setBlockValues(song, track, rig, block, values, name, false);
}

std::unique_ptr<Command> setRigBlockMacro(const Song& song, std::size_t track, RigId rig,
                                          RigBlockId block, std::size_t macro, double position) {
    const FoundRig found = rigsWith(song, track, rig);
    const Effect& effect = found.rigs[found.at].blocks[blockAt(found.rigs[found.at], block)].effect;
    const std::span<const Macro> macros = effectMacros(effect.kind);
    if (macro >= macros.size()) {
        throw std::out_of_range(std::format("a {} has no macro {}", nameOf(effect.kind), macro));
    }
    const MacroValues set = macroValues(effect, macros[macro], position);
    return setBlockValues(song, track, rig, block, set.span(), edit_names::kChangeBlock, true);
}

std::unique_ptr<Command> setRigBlockPreset(const Song& song, std::size_t track, RigId rig,
                                           RigBlockId block, std::size_t preset) {
    const FoundRig found = rigsWith(song, track, rig);
    const Effect& effect = found.rigs[found.at].blocks[blockAt(found.rigs[found.at], block)].effect;
    const std::span<const EffectPreset> presets = effectPresets(effect.kind);
    if (preset >= presets.size()) {
        throw std::out_of_range(std::format("a {} has no preset {}", nameOf(effect.kind), preset));
    }
    return setBlockValues(song, track, rig, block, presets[preset].values, edit_names::kApplyPreset,
                          true);
}

std::unique_ptr<Command> resetRigBlock(const Song& song, std::size_t track, RigId rig,
                                       RigBlockId block, std::span<const std::size_t> parameters) {
    FoundRig found = rigsWith(song, track, rig);
    Effect& effect = found.rig().blocks[blockAt(found.rig(), block)].effect;
    const std::span<const EffectParameter> known = effectParameters(effect.kind);
    for (const std::size_t p : parameters) {
        if (p >= known.size()) {
            throw std::out_of_range(
                std::format("a {} has no parameter {}", nameOf(effect.kind), p));
        }
    }
    if (effectAtDefaults(effect, parameters)) {
        return nullptr;
    }
    const auto put = [&](std::size_t p) {
        effect.values[p] = known[p].initial;
    };
    if (parameters.empty()) {
        for (std::size_t p = 0; p < known.size(); ++p) {
            put(p);
        }
    } else {
        for (const std::size_t p : parameters) {
            put(p);
        }
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kResetBlock));
}

std::unique_ptr<Command> changeRigBlockKind(const Song& song, std::size_t track, RigId rig,
                                            RigBlockId block, EffectKind kind) {
    FoundRig found = rigsWith(song, track, rig);
    Rig& target = found.rig();
    RigBlock& held = target.blocks[blockAt(target, block)];
    if (held.effect.kind == kind) {
        return nullptr;
    }
    Effect effect = Effect::of(kind);
    effect.id = held.effect.id;
    effect.bypassed = held.effect.bypassed;
    held.effect = std::move(effect);
    held.follows.clear();
    held.files.clear();
    // What names the old kind's parameters goes; a snapshot's switch does not
    // depend on the kind and stays.
    for (RigMacro& macro : target.macros) {
        std::erase_if(macro.targets,
                      [block](const MacroTarget& target_) { return target_.block == block; });
    }
    for (RigSnapshot& snapshot : target.snapshots) {
        std::erase_if(snapshot.values,
                      [block](const SnapshotValue& value) { return value.block == block; });
    }
    return edited(track, std::move(found.rigs), std::string(edit_names::kChangeBlockKind));
}

std::unique_ptr<Command> giveRigSnapshotValueToRig(const Song& song, std::size_t track, RigId rig,
                                                   std::size_t slot, RigBlockId block,
                                                   std::size_t parameter) {
    FoundRig found = rigsWith(song, track, rig);
    RigSnapshot& snapshot = snapshotAt(found.rig(), slot);
    Effect& effect = found.rig().blocks[blockAt(found.rig(), block)].effect;
    const auto at = std::ranges::find_if(snapshot.values, [&](const SnapshotValue& held) {
        return held.block == block && held.parameter == parameter;
    });
    if (at == snapshot.values.end()) {
        return nullptr;
    }
    if (parameter >= effect.values.size()) {
        throw std::out_of_range(
            std::format("a {} has no parameter {}", nameOf(effect.kind), parameter));
    }
    effect.values[parameter] = at->value;
    snapshot.values.erase(at);
    return edited(track, std::move(found.rigs), std::string(edit_names::kGiveToRig));
}

} // namespace ghostnote::core

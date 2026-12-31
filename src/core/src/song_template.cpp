// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/builtin_captures.hpp>
#include <ghostnote/core/song_template.hpp>
#include <ghostnote/core/well_formed.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

template <typename Change>
std::vector<Change> filterPlacedChanges(const std::vector<Change>& changes, const Song& target,
                                        bool includeStructure) {
    std::vector<Change> kept;
    if (!includeStructure) {
        return kept;
    }
    kept.reserve(changes.size());
    for (const Change& change : changes) {
        if (change.measure >= target.measureCount()) {
            continue;
        }
        const Fraction length = target.measureHeader(change.measure).timeSignature.measureLength();
        if (change.offset < Fraction(0) || change.offset >= length ||
            change.offset.denominator() > kMaxOffsetDenominator) {
            continue;
        }
        kept.push_back(change);
    }
    return kept;
}

std::vector<Effect> sanitizeEffects(const std::vector<Effect>& effects, const Song& target,
                                    bool includeStructure) {
    std::vector<Effect> clean = effects;
    for (Effect& effect : clean) {
        effect.changes = filterPlacedChanges(effect.changes, target, includeStructure);
    }
    return clean;
}

void appendMissingSound(std::vector<std::string>& missingSounds, std::string_view trackName,
                        std::string_view rigName, const RigBlock& block, const Asset& asset) {
    const std::string_view assetName = asset.about().name.empty()
                                           ? nameOf(block.effect.kind)
                                           : std::string_view(asset.about().name);
    std::string label;
    if (!trackName.empty() && !rigName.empty()) {
        label = std::format("{} / {}: {}", trackName, rigName, assetName);
    } else if (!trackName.empty()) {
        label = std::format("{}: {}", trackName, assetName);
    } else {
        label = std::string(assetName);
    }
    if (std::ranges::find(missingSounds, label) == missingSounds.end()) {
        missingSounds.push_back(std::move(label));
    }
}

// A file of the player's own, not one that comes with Ghostnote.
bool isPlayersFile(const AssetRef& file) {
    return file && builtinNameOf(*file).empty();
}

std::vector<Rig> sanitizeRigs(const std::vector<Rig>& rigs, const Song& target,
                              bool includeStructure, std::string_view trackName,
                              std::vector<std::string>& missingSounds) {
    std::vector<Rig> clean = rigs;
    for (Rig& rig : clean) {
        for (RigBlock& block : rig.blocks) {
            if (std::ranges::any_of(block.files, isPlayersFile)) {
                for (const AssetRef& file : block.files) {
                    if (isPlayersFile(file)) {
                        appendMissingSound(missingSounds, trackName, rig.name, block, *file);
                    }
                }
                block.files.clear();
                block.effect.bypassed = true;
            }
            block.effect.changes =
                filterPlacedChanges(block.effect.changes, target, includeStructure);
        }
        for (RigMacro& macro : rig.macros) {
            macro.changes = filterPlacedChanges(macro.changes, target, includeStructure);
        }
    }
    return clean;
}

std::vector<RigChange> sanitizeRigChanges(const std::vector<RigChange>& changes,
                                          const std::vector<Rig>& rigs, const Song& target,
                                          bool includeStructure) {
    if (!includeStructure) {
        return {};
    }
    std::vector<RigChange> filtered = filterPlacedChanges(changes, target, true);
    std::vector<RigChange> kept;
    kept.reserve(filtered.size());
    for (const RigChange& change : filtered) {
        const auto rigIt = std::ranges::find(rigs, change.rig, &Rig::id);
        if (rigIt == rigs.end()) {
            continue;
        }
        RigChange sanitized = change;
        if (sanitized.snapshot && rigIt->snapshot(*sanitized.snapshot) == nullptr) {
            sanitized.snapshot.reset();
        }
        kept.push_back(std::move(sanitized));
    }
    return kept;
}

} // namespace

SongTemplate extractSongTemplate(const Song& source, const SongTemplateOptions& options,
                                 const TemplateViewHints& viewHints, std::string name,
                                 std::string description) {
    SongTemplate tmpl{
        .formatVersion = kSongTemplateVersion,
        .id = {},
        .name = std::move(name),
        .description = std::move(description),
        .included = options,
        .viewHints = options.includeScoreSetup ? viewHints : TemplateViewHints{},
        .song = Song{},
    };

    Song& out = tmpl.song;
    const std::size_t targetMeasures =
        options.includeStructure && source.measureCount() > 0 ? source.measureCount() : 1;
    if (out.measureCount() < targetMeasures) {
        out.appendMeasures(targetMeasures - out.measureCount());
    } else if (out.measureCount() > targetMeasures) {
        out.removeMeasures(targetMeasures, out.measureCount() - targetMeasures);
    }

    if (options.includeStructure) {
        for (std::size_t m = 0; m < std::min(source.measureCount(), out.measureCount()); ++m) {
            out.measureHeader(m) = source.measureHeader(m);
            if (m == 0 && !options.includeScoreSetup) {
                out.measureHeader(0).timeSignature = TimeSignature{};
                out.measureHeader(0).keySignature = KeySignature{};
                // A tempo change past the end of the 4/4 measure goes with it.
                std::erase_if(out.measureHeader(0).tempoChanges, [](const TempoChange& change) {
                    return change.offset >= TimeSignature{}.measureLength();
                });
            }
        }
        if (!source.loops().empty()) {
            std::vector<NamedLoop> loops;
            for (const NamedLoop& loop : source.loops()) {
                if (loop.first <= loop.last && loop.last < out.measureCount()) {
                    loops.push_back(loop);
                }
            }
            if (!loops.empty()) {
                out.setLoops(std::move(loops));
            }
        }
        if (options.includeScoreSetup && source.measureCount() == out.measureCount() &&
            source.measureLayouts(LayoutScope::song()).hasValue()) {
            out.setMeasureLayouts(LayoutScope::song(), source.measureLayouts(LayoutScope::song()));
        }
    } else if (options.includeScoreSetup && source.measureCount() > 0) {
        MeasureHeader& first = out.measureHeader(0);
        first.timeSignature = source.measureHeader(0).timeSignature;
        first.keySignature = source.measureHeader(0).keySignature;
    }

    if (options.includeScoreSetup) {
        out.setStartTempo(source.startTempo());
        out.setLayoutSettings(source.layoutSettings());
    }

    if (options.includeEnsemble) {
        for (std::size_t t = 0; t < source.trackCount(); ++t) {
            const Track& srcTrack = source.track(t);
            std::vector<Staff> staves;
            staves.reserve(srcTrack.staffCount());
            for (std::size_t s = 0; s < srcTrack.staffCount(); ++s) {
                const Staff& srcStaff = srcTrack.staff(s);
                staves.emplace_back(srcStaff.clef(), srcStaff.tuning(), srcStaff.capo());
            }
            Track dstTrack(srcTrack.name(), srcTrack.instrument(), std::move(staves));
            dstTrack.setShortName(srcTrack.shortName());
            dstTrack.setIcon(srcTrack.icon());
            dstTrack.setPlayingStyle(srcTrack.playingStyle());
            dstTrack.setVariedTakes(srcTrack.variedTakes());
            dstTrack.setDoubled(srcTrack.doubled());
            dstTrack.setHumanTouch(srcTrack.humanTouch());
            dstTrack.setSmartArticulations(srcTrack.smartArticulations());
            if (srcTrack.hasColour()) {
                dstTrack.setColour(srcTrack.colour());
            }
            if (options.includeSound) {
                dstTrack.setMix(srcTrack.mix());
                dstTrack.setSends(srcTrack.sends());
            }

            const std::size_t addedIndex = out.addTrack(std::move(dstTrack));
            Track& outTrack = out.track(addedIndex);
            for (std::size_t s = 0; s < srcTrack.staffCount(); ++s) {
                const Staff& srcStaff = srcTrack.staff(s);
                Staff& outStaff = outTrack.staff(s);
                const std::size_t copyCount =
                    std::min(srcStaff.measureCount(), outStaff.measureCount());
                for (std::size_t m = 0; m < copyCount; ++m) {
                    const Measure& srcMeasure = srcStaff.measure(m);
                    const bool copyTuning =
                        options.includeStructure && srcMeasure.tuning.hasValue();
                    const bool copyClef = options.includeStructure && srcMeasure.clef.has_value();
                    const bool copyMusic = options.includeMusic;
                    const bool copyRepeat = options.includeMusic && options.includeStructure &&
                                            srcMeasure.repeat != MeasureRepeat::None;
                    if (!copyTuning && !copyClef && !copyMusic && !copyRepeat) {
                        continue;
                    }
                    Measure& dstMeasure = outStaff.measure(m);
                    if (copyTuning) {
                        dstMeasure.tuning = srcMeasure.tuning;
                    }
                    if (copyClef) {
                        dstMeasure.clef = srcMeasure.clef;
                    }
                    if (copyMusic) {
                        dstMeasure.voices = srcMeasure.voices;
                        dstMeasure.repeat = copyRepeat ? srcMeasure.repeat : MeasureRepeat::None;
                    }
                }
            }

            if (options.includeStructure && options.includeScoreSetup &&
                source.measureCount() == out.measureCount() &&
                srcTrack.measureLayouts().hasValue()) {
                out.setMeasureLayouts(LayoutScope::ofTrack(addedIndex), srcTrack.measureLayouts());
            }

            if (options.includeSound) {
                auto mixChanges =
                    filterPlacedChanges(srcTrack.mixChanges(), out, options.includeStructure);
                if (!mixChanges.empty()) {
                    out.setMixChanges(addedIndex, std::move(mixChanges));
                }
                auto trackEffects =
                    sanitizeEffects(srcTrack.effects(), out, options.includeStructure);
                if (!trackEffects.empty()) {
                    out.setEffects(ChainPlace::ofTrack(addedIndex), std::move(trackEffects));
                }
                auto rigs = sanitizeRigs(srcTrack.rigs(), out, options.includeStructure,
                                         srcTrack.name(), tmpl.missingSounds);
                if (!rigs.empty()) {
                    auto rigChanges = sanitizeRigChanges(srcTrack.rigChanges(), rigs, out,
                                                         options.includeStructure);
                    out.setRigs(addedIndex, std::move(rigs));
                    if (!rigChanges.empty()) {
                        out.setRigChanges(addedIndex, std::move(rigChanges));
                    }
                }
            }
        }
    }

    if (options.includeSound) {
        for (const Bus bus : enumValues<Bus>()) {
            auto busEffects = sanitizeEffects(source.effects(ChainPlace::ofBus(bus)), out,
                                              options.includeStructure);
            if (!busEffects.empty()) {
                out.setEffects(ChainPlace::ofBus(bus), std::move(busEffects));
            }
        }
    }

    return tmpl;
}

Song instantiateSongTemplate(const SongTemplate& tmpl) {
    Song out = tmpl.song;
    out.info() = SongInfo{};
    out.setRecording(std::nullopt);
    return out;
}

std::optional<std::string> validateSongTemplate(const SongTemplate& tmpl) {
    if (tmpl.formatVersion != kSongTemplateVersion) {
        return std::format("unsupported song template formatVersion {}", tmpl.formatVersion);
    }
    if (tmpl.song.info() != SongInfo{}) {
        return std::string("song template must exclude song title and credits");
    }
    if (tmpl.song.recording().has_value()) {
        return std::string("song template must exclude linked recordings");
    }
    for (std::size_t t = 0; t < tmpl.song.trackCount(); ++t) {
        for (const Rig& rig : tmpl.song.track(t).rigs()) {
            for (const RigBlock& block : rig.blocks) {
                if (std::ranges::any_of(block.files, isPlayersFile)) {
                    return std::string("song template rig blocks must not carry file assets");
                }
            }
        }
    }
    return malformation(tmpl.song);
}

} // namespace ghostnote::core

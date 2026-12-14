// SPDX-License-Identifier: AGPL-3.0-or-later
#include "import_finish.hpp"

#include <ghostnote/core/names.hpp>
#include <ghostnote/core/well_formed.hpp>

#include "utf8.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <format>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::io::detail {

namespace {

bool repairInPlace(std::string& text) {
    if (isValidUtf8(text)) {
        return false;
    }
    sanitizeUtf8InPlace(text);
    return true;
}

bool measureHasInvalidUtf8(const core::Measure& measure, const void*& lastChord,
                           const void*& lastText, const void*& lastLyrics) {
    for (const core::Voice& voice : measure.voices) {
        for (const core::Beat& beat : voice.beats) {
            if (beat.chord && beat.chord.operator->() != lastChord) {
                if (!beat.chord->name.empty() && !isValidUtf8(beat.chord->name)) {
                    return true;
                }
                lastChord = beat.chord.operator->();
            }
            if (beat.text && beat.text.operator->() != lastText) {
                if (!isValidUtf8(*beat.text)) {
                    return true;
                }
                lastText = beat.text.operator->();
            }
            if (beat.lyrics && beat.lyrics.operator->() != lastLyrics) {
                for (const core::Syllable& syllable : *beat.lyrics) {
                    if (!syllable.text.empty() && !isValidUtf8(syllable.text)) {
                        return true;
                    }
                }
                lastLyrics = beat.lyrics.operator->();
            }
        }
    }
    return false;
}

void repairMeasureBeats(core::Measure& measure) {
    for (core::Voice& voice : measure.voices) {
        for (core::Beat& beat : voice.beats) {
            if (beat.chord && !beat.chord->name.empty() && !isValidUtf8(beat.chord->name)) {
                core::ChordSymbol symbol = *beat.chord;
                sanitizeUtf8InPlace(symbol.name);
                beat.chord = core::SharedOptional<core::ChordSymbol>(std::move(symbol));
            }
            if (beat.text && !isValidUtf8(*beat.text)) {
                std::string clean = *beat.text;
                sanitizeUtf8InPlace(clean);
                beat.text = core::SharedOptional<std::string>(std::move(clean));
            }
            if (beat.lyrics) {
                const bool dirty =
                    std::ranges::any_of(*beat.lyrics, [](const core::Syllable& syllable) {
                        return !syllable.text.empty() && !isValidUtf8(syllable.text);
                    });
                if (dirty) {
                    std::vector<core::Syllable> clean = *beat.lyrics;
                    for (core::Syllable& syllable : clean) {
                        sanitizeUtf8InPlace(syllable.text);
                    }
                    beat.lyrics =
                        core::SharedOptional<std::vector<core::Syllable>>(std::move(clean));
                }
            }
        }
    }
}

void repairTrackInstrumentName(core::Song& song, std::size_t index) {
    const core::Track& track = std::as_const(song).track(index);
    std::vector<core::Staff> staves;
    staves.reserve(track.staffCount());
    for (std::size_t s = 0; s < track.staffCount(); ++s) {
        staves.push_back(track.staff(s));
    }
    core::Instrument inst = track.instrument();
    sanitizeUtf8InPlace(inst.name);
    core::Track rebuilt(track.name(), std::move(inst), std::move(staves));
    if (track.hasColour()) {
        rebuilt.setColour(track.colour());
    }
    rebuilt.setMix(track.mix());
    rebuilt.setSends(track.sends());
    auto mixChanges = track.mixChanges();
    auto layouts = track.measureLayouts();
    auto effects = track.effects();
    auto rigs = track.rigs();
    auto rigChanges = track.rigChanges();
    song.takeTrack(index);
    song.insertTrack(index, std::move(rebuilt));
    if (!mixChanges.empty()) {
        song.setMixChanges(index, std::move(mixChanges));
    }
    if (layouts.hasValue()) {
        song.setMeasureLayouts(core::LayoutScope::ofTrack(index), std::move(layouts));
    }
    if (!effects.empty()) {
        song.setEffects(core::ChainPlace::ofTrack(index), std::move(effects));
    }
    if (!rigs.empty()) {
        song.setRigs(index, std::move(rigs));
    }
    if (!rigChanges.empty()) {
        song.setRigChanges(index, std::move(rigChanges));
    }
}

bool repairTrackRigs(core::Song& song, std::size_t index) {
    const auto& current = std::as_const(song).track(index).rigs();
    const bool dirty = std::ranges::any_of(current, [](const core::Rig& rig) {
        if (!isValidUtf8(rig.name)) {
            return true;
        }
        return std::ranges::any_of(rig.macros,
                                   [](const core::RigMacro& m) { return !isValidUtf8(m.name); }) ||
               std::ranges::any_of(rig.snapshots,
                                   [](const core::RigSnapshot& s) { return !isValidUtf8(s.name); });
    });
    if (!dirty) {
        return false;
    }
    std::vector<core::Rig> updated = current;
    for (core::Rig& rig : updated) {
        sanitizeUtf8InPlace(rig.name);
        for (core::RigMacro& macro : rig.macros) {
            sanitizeUtf8InPlace(macro.name);
        }
        for (core::RigSnapshot& snapshot : rig.snapshots) {
            sanitizeUtf8InPlace(snapshot.name);
        }
    }
    song.setRigs(index, std::move(updated));
    return true;
}

} // namespace

void repairInvalidUtf8(core::Song& song, std::vector<std::string>& warnings) {
    bool repaired = false;
    for (const core::Credit credit : core::enumValues<core::Credit>()) {
        std::string& text = core::creditOf(song.info(), credit);
        if (!text.empty()) {
            repaired = repairInPlace(text) || repaired;
        }
    }
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        if (!std::as_const(song).measureHeader(m).section.empty() &&
            !isValidUtf8(std::as_const(song).measureHeader(m).section)) {
            sanitizeUtf8InPlace(song.measureHeader(m).section);
            repaired = true;
        }
    }
    if (const auto& loops = std::as_const(song).loops(); !loops.empty()) {
        const bool dirty = std::ranges::any_of(
            loops, [](const core::NamedLoop& loop) { return !isValidUtf8(loop.name); });
        if (dirty) {
            std::vector<core::NamedLoop> updated = loops;
            for (core::NamedLoop& loop : updated) {
                sanitizeUtf8InPlace(loop.name);
            }
            song.setLoops(std::move(updated));
            repaired = true;
        }
    }
    if (const auto& recording = std::as_const(song).recording();
        recording && !isValidUtf8(recording->path)) {
        core::RecordingAttachment updated = *recording;
        sanitizeUtf8InPlace(updated.path);
        song.setRecording(std::move(updated));
        repaired = true;
    }

    const void* lastChord = nullptr;
    const void* lastText = nullptr;
    const void* lastLyrics = nullptr;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        if (!std::as_const(song).track(t).name().empty() &&
            !isValidUtf8(std::as_const(song).track(t).name())) {
            std::string name = std::as_const(song).track(t).name();
            sanitizeUtf8InPlace(name);
            song.track(t).setName(std::move(name));
            repaired = true;
        }
        if (!std::as_const(song).track(t).instrument().name.empty() &&
            !isValidUtf8(std::as_const(song).track(t).instrument().name)) {
            repairTrackInstrumentName(song, t);
            repaired = true;
        }
        if (repairTrackRigs(song, t)) {
            repaired = true;
        }
        const core::Track& track = std::as_const(song).track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const core::Staff& staff = track.staff(s);
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                if (measureHasInvalidUtf8(staff.measure(m), lastChord, lastText, lastLyrics)) {
                    repairMeasureBeats(song.track(t).staff(s).measure(m));
                    repaired = true;
                }
            }
        }
    }
    if (repaired) {
        warnings.emplace_back("replaced invalid UTF-8 bytes in text");
    }
}

void validateImportedSong(const core::Song& song, std::string_view format) {
    if (const std::optional<std::string> what = core::malformation(song)) {
        throw FormatError{std::format("{}: invalid song invariant: {}", format, *what)};
    }
}

FormatError caughtFormatError(std::string_view format) {
    try {
        throw;
    } catch (const FormatError& error) {
        return error;
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception& error) {
        return FormatError{std::format("{}: {}", format, error.what())};
    }
}

} // namespace ghostnote::io::detail

// SPDX-License-Identifier: AGPL-3.0-or-later
// Internal: the warnings readers and writers give for what a format cannot hold.
#pragma once

#include <ghostnote/core/colour.hpp>
#include <ghostnote/core/layout_settings.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/loss.hpp>

#include "key_index.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::io::detail {

/// Dropped or changed features, one line per (part, feature) with where it first
/// happened and how often, capped at `kMaxEntries` distinct warnings.
class Warnings {
public:
    static constexpr std::size_t kMaxEntries = 1000;

    using Location = core::LossPlace;

    /// `who` is a part or track name, empty for the whole score; `location` is
    /// where it first happened.
    void add(std::string_view who, LossPhrase what, Location location) {
        addEntry(who, what.text(), {}, location, 1);
    }

    /// `who` is a part or track name, empty for the whole score; `measure` is 0-based,
    /// nullopt for problems of the file rather than of a measure.
    void add(std::string_view who, LossPhrase what,
             std::optional<std::size_t> measure = std::nullopt) {
        add(who, what, measure ? Location::atMeasure(*measure) : Location::none());
    }

    /// add() with the values that go in the phrase's `{}`.
    void addWith(std::string_view who, LossPhrase what, const std::vector<std::string>& args,
                 Location location = {}) {
        addEntry(who, what.text(), args, location, 1);
    }

    /// Adds `count` occurrences at `location` in O(1).
    void addMany(std::string_view who, LossPhrase what, Location location, std::size_t count) {
        if (count > 0) {
            addEntry(who, what.text(), {}, location, count);
        }
    }

    /// Adds `other`'s entries after these (parts are merged in score order), as if
    /// they had been added here: an entry already present counts them instead.
    void append(const Warnings& other) {
        for (const core::Loss& entry : other.entries_) {
            appendEntry(entry);
        }
        suppressed_ += other.suppressed_;
    }

    /// Adds the entries of `parts` (each read on its own, measure by measure, as
    /// staves read on several threads are) in the order one reading measure by
    /// measure, part after part, would have added them: by the measure they
    /// first happened in, then by part. Entries without a measure come last.
    void appendByMeasure(std::span<const Warnings> parts) {
        struct Ref {
            std::size_t measure;
            std::size_t part;
            const core::Loss* entry;
        };
        std::vector<Ref> refs;
        for (std::size_t p = 0; p < parts.size(); ++p) {
            for (const core::Loss& entry : parts[p].entries_) {
                const std::size_t measure =
                    entry.first.kind == Location::Kind::Measure ? entry.first.index : SIZE_MAX;
                refs.push_back(Ref{measure, p, &entry});
            }
        }
        std::ranges::stable_sort(refs, {},
                                 [](const Ref& ref) { return std::pair(ref.measure, ref.part); });
        for (const Ref& ref : refs) {
            appendEntry(*ref.entry);
        }
        for (const Warnings& part : parts) {
            suppressed_ += part.suppressed_;
        }
    }

    [[nodiscard]] bool empty() const noexcept { return entries_.empty() && suppressed_ == 0; }
    [[nodiscard]] std::size_t entryCount() const noexcept { return entries_.size(); }
    [[nodiscard]] std::size_t suppressedCount() const noexcept { return suppressed_; }

    /// What was added, one entry per (part, feature, values), then how many
    /// more the cap left out.
    [[nodiscard]] std::vector<core::Loss> losses() const {
        std::vector<core::Loss> result;
        result.reserve(entries_.size() + (suppressed_ > 0 ? 1U : 0U));
        result.insert(result.end(), entries_.begin(), entries_.end());
        if (suppressed_ == 1) {
            result.push_back(lossOf("1 more warning dropped"));
        } else if (suppressed_ > 1) {
            result.push_back(lossOf("{} more warnings dropped", {std::to_string(suppressed_)}));
        }
        return result;
    }

private:
    [[nodiscard]] static std::size_t hashKey(std::string_view who, std::string_view what,
                                             std::span<const std::string> args) noexcept {
        std::size_t hash = hashCombine(hashText(who), hashText(what));
        for (const std::string& arg : args) {
            hash = hashCombine(hash, hashText(arg));
        }
        return hash;
    }

    void appendEntry(const core::Loss& entry) {
        addEntry(entry.who, entry.what, entry.args, entry.first, entry.count);
    }

    void addEntry(std::string_view who, std::string_view what, std::span<const std::string> args,
                  Location location, std::size_t count) {
        const std::size_t found = index_.find(
            entries_.size(), [&] { return hashKey(who, what, args); },
            [&](std::size_t i) {
                return entries_[i].who == who && entries_[i].what == what &&
                       std::ranges::equal(entries_[i].args, args);
            });
        if (found != KeyIndex::kNotFound) {
            entries_[found].count += count;
            return;
        }
        if (entries_.size() >= kMaxEntries) {
            suppressed_ += count;
            return;
        }
        entries_.push_back(core::Loss{.who = std::string(who),
                                      .what = what,
                                      .args = {args.begin(), args.end()},
                                      .first = location,
                                      .count = count});
        index_.record(entries_.size(), [&](std::size_t i) {
            return hashKey(entries_[i].who, entries_[i].what, entries_[i].args);
        });
    }

    std::vector<core::Loss> entries_;
    KeyIndex index_;
    std::size_t suppressed_ = 0;
};

/// Adds what a format without layout adjustments (ADR-0152) leaves out of
/// `song`: its stored system and page breaks and measure spacings, the song's
/// under no name and each track's under the track's, once per measure, and its
/// layout settings (the paper, the density, the last system's fill) when they
/// are not the defaults.
inline void reportLayoutDropped(const core::Song& song, Warnings& warnings) {
    if (song.layoutSettings() != core::LayoutSettings{}) {
        warnings.add({}, "layout settings dropped");
    }
    const auto report = [&warnings](std::string_view who, const core::MeasureLayouts& layouts) {
        if (!layouts) {
            return;
        }
        for (std::size_t m = 0; m < layouts->size(); ++m) {
            const core::MeasureLayout& layout = (*layouts)[m];
            // A break before the first measure means nothing.
            if (m > 0 && layout.breakBefore != core::Break::Auto) {
                warnings.add(who, "system and page breaks dropped", m);
            }
            if (layout.spacing != core::MeasureLayout::kDefaultSpacing) {
                warnings.add(who, "measure spacing dropped", m);
            }
        }
    };
    report({}, song.measureLayouts(core::LayoutScope::song()));
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        report(song.track(t).name(), song.track(t).measureLayouts());
    }
}

/// Adds the named loops (ADR-0197) of `song` that a format with no place for
/// them leaves out.
inline void reportLoopsDropped(const core::Song& song, Warnings& warnings) {
    if (!song.loops().empty()) {
        warnings.add({}, "named loops dropped");
    }
}

/// Adds what only Ghostnote's own file holds of `song` beside its music: the
/// icons chosen for its tracks (ADR-0474), colours a reader would not give them
/// back (ADR-0419), how they are played (ADR-0495, ADR-0513, ADR-0514) and the
/// attached recording. `played` for a file written as it sounds, whose notes have
/// the human touch.
inline void reportOwnDataDropped(const core::Song& song, Warnings& warnings, bool played = false) {
    // A reader adds the tracks one by one, each taking the next of these.
    const std::span<const core::Colour> colours = core::trackColours();
    bool icons = false;
    bool ownColours = false;
    bool styles = false;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        icons = icons || !song.track(t).icon().empty();
        ownColours = ownColours || song.track(t).colour() != colours[t % colours.size()];
        styles = styles || song.track(t).playingStyle() != core::PlayingStyle::Auto ||
                 !song.track(t).variedTakes() || song.track(t).doubled() ||
                 (song.track(t).humanTouch() && !played) || song.track(t).smartArticulations();
    }
    // Once for the song: nearly every Guitar Pro file colours all its tracks.
    if (icons) {
        warnings.add({}, "track icons dropped");
    }
    if (ownColours) {
        warnings.add({}, "track colours dropped");
    }
    if (styles) {
        warnings.add({}, "playing styles dropped");
    }
    if (song.recording()) {
        warnings.add({}, "attached recording dropped");
    }
}

/// Whether a rig of `track` changes its sound (core::blockChangesSound()).
inline bool hasSoundingRig(const core::Track& track) {
    return std::ranges::any_of(track.rigs(), [](const core::Rig& rig) {
        return std::ranges::any_of(rig.blocks, core::blockChangesSound);
    });
}

/// Adds what a format without a place for `track`'s drum kit (ADR-0458) leaves
/// out of it: its mixer, its brushes and its map of sources.
inline void reportDrumKitDropped(const core::Track& track, Warnings& warnings) {
    const auto& kit = track.instrument().kit;
    if (!kit) {
        return;
    }
    if (!kit->microphones.empty() ||
        std::ranges::any_of(
            kit->levels, [](const core::DrumLevel& level) { return level != core::DrumLevel{}; })) {
        warnings.add(track.name(), "drum kit mixer dropped", 0);
    }
    if (kit->brushes) {
        warnings.add(track.name(), "drum brushes dropped", 0);
    }
    if (!kit->sources.empty()) {
        warnings.add(track.name(), "drum kit sources dropped", 0);
    }
}

/// Adds what a format that holds no mixing effects (ADR-0340) leaves out of
/// `song`: each track's reverb and delay sends, its effects and rigs that
/// change the sound, and the same of the reverb, delay and master buses. An effect that
/// leaves the sound as it is (bypassed, or at settings that change nothing)
/// is not reported.
inline void reportEffectsDropped(const core::Song& song, Warnings& warnings) {
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& track = song.track(t);
        // A send that stands still or moves (ADR-0456).
        if (track.sends().reverb > 0.0 || core::hasChanges(track, core::MixParameter::ReverbSend)) {
            warnings.add(track.name(), "reverb send dropped");
        }
        if (track.sends().delay > 0.0 || core::hasChanges(track, core::MixParameter::DelaySend)) {
            warnings.add(track.name(), "delay send dropped");
        }
        if (std::ranges::any_of(track.effects(), core::changesSound)) {
            warnings.add(track.name(), "effects dropped");
        }
        if (hasSoundingRig(track)) {
            warnings.add(track.name(), "rig dropped");
        }
    }
    for (const core::Bus bus : core::enumValues<core::Bus>()) {
        const std::vector<core::Effect>& chain = song.effects(core::ChainPlace::ofBus(bus));
        if (std::ranges::any_of(chain, core::changesSound)) {
            warnings.addWith({}, "{} effects dropped", {std::string(core::nameOf(bus))});
        }
    }
}

} // namespace ghostnote::io::detail

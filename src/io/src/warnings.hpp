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

#include "key_index.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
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

    /// Where the first instance of a warning happened (0-based index).
    struct Location {
        enum class Kind : std::uint8_t { None, Measure, Line, Track };

        Kind kind = Kind::None;
        std::size_t index = 0;

        [[nodiscard]] static constexpr Location none() noexcept { return {}; }
        [[nodiscard]] static constexpr Location atMeasure(std::size_t measure) noexcept {
            return {.kind = Kind::Measure, .index = measure};
        }
        [[nodiscard]] static constexpr Location atLine(std::size_t line) noexcept {
            return {.kind = Kind::Line, .index = line};
        }
        [[nodiscard]] static constexpr Location atTrack(std::size_t track) noexcept {
            return {.kind = Kind::Track, .index = track};
        }
    };

    /// `who` is a part or track name, empty for the whole score; `location` is
    /// where it first happened.
    void add(std::string_view who, std::string_view what, Location location) {
        addEntry(who, what, location, 1);
    }

    /// `who` is a part or track name, empty for the whole score; `measure` is 0-based,
    /// nullopt for problems of the file rather than of a measure.
    void add(std::string_view who, std::string_view what,
             std::optional<std::size_t> measure = std::nullopt) {
        add(who, what, measure ? Location::atMeasure(*measure) : Location::none());
    }

    /// Adds `count` occurrences at `location` in O(1).
    void addMany(std::string_view who, std::string_view what, Location location,
                 std::size_t count) {
        if (count > 0) {
            addEntry(who, what, location, count);
        }
    }

    /// Adds `other`'s entries after these (parts are merged in score order), as if
    /// they had been added here: a line already present counts them instead.
    void append(const Warnings& other) {
        for (const Entry& entry : other.entries_) {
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
            const Entry* entry;
        };
        std::vector<Ref> refs;
        for (std::size_t p = 0; p < parts.size(); ++p) {
            for (const Entry& entry : parts[p].entries_) {
                const std::size_t measure = entry.location.kind == Location::Kind::Measure
                                                ? entry.location.index
                                                : SIZE_MAX;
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

    /// "Part: feature (measure N)" or "Part: feature (K times, first in measure N)";
    /// likewise for line/track locations, or without a location: "Part: feature" or
    /// "Part: feature (K times)".
    [[nodiscard]] std::vector<std::string> lines() const {
        std::vector<std::string> result;
        result.reserve(entries_.size() + (suppressed_ > 0 ? 1U : 0U));
        for (const Entry& entry : entries_) {
            std::string where;
            switch (entry.location.kind) {
            case Location::Kind::None:
                if (entry.count > 1) {
                    where = std::format(" ({} times)", entry.count);
                }
                break;
            case Location::Kind::Measure:
                where = entry.count == 1 ? std::format(" (measure {})", entry.location.index + 1)
                                         : std::format(" ({} times, first in measure {})",
                                                       entry.count, entry.location.index + 1);
                break;
            case Location::Kind::Line:
                where = entry.count == 1 ? std::format(" (line {})", entry.location.index + 1)
                                         : std::format(" ({} times, first on line {})", entry.count,
                                                       entry.location.index + 1);
                break;
            case Location::Kind::Track:
                where = entry.count == 1 ? std::format(" (track {})", entry.location.index + 1)
                                         : std::format(" ({} times, first in track {})",
                                                       entry.count, entry.location.index + 1);
                break;
            }
            result.push_back(entry.who.empty()
                                 ? std::format("{}{}", entry.what, where)
                                 : std::format("{}: {}{}", entry.who, entry.what, where));
        }
        if (suppressed_ > 0) {
            result.push_back(suppressed_ == 1
                                 ? std::string("1 more warning dropped")
                                 : std::format("{} more warnings dropped", suppressed_));
        }
        return result;
    }

private:
    struct Entry {
        std::string who;
        std::string what;
        Location location{};
        std::size_t count = 0;
    };

    [[nodiscard]] static std::size_t hashKey(std::string_view who, std::string_view what) noexcept {
        return hashCombine(hashText(who), hashText(what));
    }

    void appendEntry(const Entry& entry) {
        addEntry(entry.who, entry.what, entry.location, entry.count);
    }

    void addEntry(std::string_view who, std::string_view what, Location location,
                  std::size_t count) {
        const std::size_t found = index_.find(
            entries_.size(), [&] { return hashKey(who, what); },
            [&](std::size_t i) { return entries_[i].who == who && entries_[i].what == what; });
        if (found != KeyIndex::kNotFound) {
            entries_[found].count += count;
            return;
        }
        if (entries_.size() >= kMaxEntries) {
            suppressed_ += count;
            return;
        }
        entries_.push_back(Entry{std::string(who), std::string(what), location, count});
        index_.record(entries_.size(),
                      [&](std::size_t i) { return hashKey(entries_[i].who, entries_[i].what); });
    }

    std::vector<Entry> entries_;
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
/// back (ADR-0419) and the attached recording.
inline void reportOwnDataDropped(const core::Song& song, Warnings& warnings) {
    // A reader adds the tracks one by one, each taking the next of these.
    const std::span<const core::Colour> colours = core::trackColours();
    bool icons = false;
    bool ownColours = false;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        icons = icons || !song.track(t).icon().empty();
        ownColours = ownColours || song.track(t).colour() != colours[t % colours.size()];
    }
    // Once for the song: nearly every Guitar Pro file colours all its tracks.
    if (icons) {
        warnings.add({}, "track icons dropped");
    }
    if (ownColours) {
        warnings.add({}, "track colours dropped");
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
            warnings.add({}, std::format("{} effects dropped", core::nameOf(bus)));
        }
    }
}

} // namespace ghostnote::io::detail

// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/ascii.hpp>
#include <ghostnote/core/chord_library.hpp>
#include <ghostnote/core/fret_shape.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

std::optional<Tuning> resolveTuningSpec(std::string_view text) {
    const std::string trimmed(trimAscii(text));
    if (trimmed.empty()) {
        return std::nullopt;
    }
    if (const std::optional<Tuning> preset = Tuning::preset(trimmed)) {
        return preset;
    }
    return Tuning::parse(trimmed);
}

std::vector<std::string> normalizeTags(std::span<const std::string> raw) {
    std::vector<std::string> out;
    out.reserve(raw.size());
    for (const std::string& tag : raw) {
        std::string cleaned = asciiLower(trimAscii(tag));
        if (cleaned.empty()) {
            continue;
        }
        if (std::ranges::find(out, cleaned) == out.end()) {
            out.push_back(std::move(cleaned));
        }
    }
    return out;
}

bool shapeMatchesSoundingHarmony(const Tuning& tuning, std::span<const int> relativeFrets, int capo,
                                 const HandLimits& limits, std::span<const int> reservedStrings,
                                 const ChordAnalysis& chord, bool enforceBass,
                                 FingeringValidation& outValidation) {
    outValidation =
        validateChordFingering(tuning, relativeFrets, capo, limits, reservedStrings, &chord);
    if (!outValidation.playable) {
        return false;
    }

    std::array<bool, 12> allowedPc{};
    for (const ChordTone& tone : chord.tones) {
        allowedPc[static_cast<std::size_t>(tone.pitchClass)] = true;
    }
    std::optional<int> lowestMidi;
    for (const StringFingering& sf : outValidation.strings) {
        if (sf.midi) {
            if (!allowedPc[static_cast<std::size_t>(*sf.midi % 12)]) {
                return false;
            }
            lowestMidi = lowestMidi ? std::min(*lowestMidi, *sf.midi) : sf.midi;
        }
    }
    if ((enforceBass || chord.description.bass) && lowestMidi) {
        const int bassPc =
            (Pitch(chord.bassPitch.step, chord.bassPitch.alter, 4).midiNumber() % 12 + 12) % 12;
        if ((*lowestMidi % 12 + 12) % 12 != bassPc) {
            return false;
        }
    }
    return true;
}

std::vector<ChordSearchCandidate>
searchTargetAlternatives(const Tuning& targetTuning, int capo, int maxPhysicalFret,
                         const ChordAnalysis& harmony, const ChordShapeFilters& filters,
                         std::span<const int> reservedStrings, std::size_t maxAlternatives,
                         ChordSearchCache* cache) {
    if (maxAlternatives == 0) {
        return {};
    }
    ChordShapeFilters adapted = filters;
    adapted.minSoundingStrings = std::min(adapted.minSoundingStrings, targetTuning.stringCount());
    adapted.maxFret = std::min(adapted.maxFret, maxPhysicalFret);
    if (adapted.maxSoundingStrings && *adapted.maxSoundingStrings > targetTuning.stringCount()) {
        adapted.maxSoundingStrings = targetTuning.stringCount();
    }

    ChordSearchRequest req{
        .chord = harmony,
        .tuning = targetTuning,
        .capo = capo,
        .maxPhysicalFret = maxPhysicalFret,
        .filters = std::move(adapted),
        .reservedStrings = std::vector<int>(reservedStrings.begin(), reservedStrings.end()),
        .spelling = SpellingPreference::Sharps,
        .bounds =
            ChordSearchBounds{
                .pageSize = maxAlternatives,
            },
    };
    ChordSearchPage page = searchChordShapes(req, 0, cache);
    return std::move(page.candidates);
}

ChordLibraryItem makeBuiltinItem(std::string id, std::string name, std::string symbol,
                                 std::string_view shapeText, const Tuning& tuning,
                                 std::initializer_list<const char*> tags) {
    ChordLibraryItem item;
    item.id = std::move(id);
    item.name = std::move(name);
    item.chordSymbol = std::move(symbol);
    item.relativeFrets = parseFretShape(shapeText, tuning.stringCount());
    item.tuning = tuning.toString();
    item.stringCount = tuning.stringCount();
    item.capo = 0;
    item.favourite = false;
    item.builtin = true;
    for (const char* tag : tags) {
        item.tags.emplace_back(tag);
    }
    return item;
}

} // namespace

std::optional<std::string> ChordLibraryTraits::validate(Entry& item) {
    item.name = std::string(trimAscii(item.name));
    if (item.name.empty()) {
        return "Chord name cannot be empty.";
    }
    item.chordSymbol = std::string(trimAscii(item.chordSymbol));
    if (item.chordSymbol.empty() || !describeChordName(item.chordSymbol).has_value()) {
        return std::format("Unrecognised chord symbol: '{}'.", item.chordSymbol);
    }
    if (item.capo < 0 || item.capo > 24) {
        return "Capo must be in 0..24.";
    }

    const std::string_view tuningTrimmed = trimAscii(item.tuning);
    if (!tuningTrimmed.empty()) {
        const std::optional<Tuning> parsed = resolveTuningSpec(tuningTrimmed);
        if (!parsed) {
            return std::format("Unrecognised tuning: '{}'.", tuningTrimmed);
        }
        item.tuning = parsed->toString();
        if (item.stringCount <= 0) {
            item.stringCount = parsed->stringCount();
        } else if (item.stringCount != parsed->stringCount()) {
            return "String count does not match tuning.";
        }
    } else {
        item.tuning.clear();
    }

    if (item.relativeFrets) {
        const std::optional<int> expectedStrings =
            item.stringCount > 0 ? std::optional<int>(item.stringCount) : std::nullopt;
        if (const auto err = validateDiagramFrets(*item.relativeFrets, expectedStrings)) {
            switch (err->issue) {
            case ChordDiagramIssue::EmptyOrTooManyStrings:
                return "Chord shape must have 1 to 12 strings.";
            case ChordDiagramIssue::StringCountMismatch:
                return "Saved fret shape string count does not match library item strings.";
            case ChordDiagramIssue::FretOutOfRange:
                return "Chord fret values must lie in -1..30.";
            case ChordDiagramIssue::AllMuted:
                return "Chord shape must sound at least one string.";
            case ChordDiagramIssue::BaseFretOutOfRange:
            case ChordDiagramIssue::StoppedFretBelowBaseFret:
                return "Invalid chord diagram.";
            }
        }
        if (item.stringCount <= 0) {
            item.stringCount = static_cast<int>(item.relativeFrets->size());
        }
    } else if (item.stringCount < 0 || item.stringCount > Tuning::kMaxStrings) {
        return "String count must be in 0..12.";
    }

    item.tags = normalizeTags(item.tags);
    item.builtin = false;
    return std::nullopt;
}

namespace {

std::vector<ChordLibraryItem> makeBuiltinChordLibraryItems() {
    const Tuning guitar = Tuning::standardGuitar();
    const Tuning ukulele = *Tuning::preset("ukulele");
    return {
        makeBuiltinItem("builtin:c-open", "C", "C", "x32010", guitar, {"open", "triad", "major"}),
        makeBuiltinItem("builtin:g-open", "G", "G", "320003", guitar, {"open", "triad", "major"}),
        makeBuiltinItem("builtin:d-open", "D", "D", "xx0232", guitar, {"open", "triad", "major"}),
        makeBuiltinItem("builtin:am-open", "Am", "Am", "x02210", guitar,
                        {"open", "triad", "minor"}),
        makeBuiltinItem("builtin:em-open", "Em", "Em", "022000", guitar,
                        {"open", "triad", "minor"}),
        makeBuiltinItem("builtin:f-barre", "F (Barre)", "F", "133211", guitar,
                        {"barre", "triad", "major"}),
        makeBuiltinItem("builtin:cmaj7-open", "Cmaj7", "Cmaj7", "x32000", guitar,
                        {"open", "seventh", "major7"}),
        makeBuiltinItem("builtin:ukulele-c", "Ukulele C", "C", "0003", ukulele,
                        {"open", "triad", "ukulele"}),
    };
}

} // namespace

std::span<const ChordLibraryItem> builtinChordLibraryItems() {
    static const std::vector<ChordLibraryItem> kItems = makeBuiltinChordLibraryItems();
    return kItems;
}

ChordLibrary::ChordLibrary(bool includeBuiltins) : includeBuiltins_(includeBuiltins) {
    if (includeBuiltins_) {
        const std::span<const ChordLibraryItem> items = builtinChordLibraryItems();
        builtins_.assign(items.begin(), items.end());
    }
}

const ChordLibraryItem* ChordLibrary::findRaw(std::string_view id) const noexcept {
    if (const ChordLibraryItem* item = library_.find(id)) {
        return item;
    }
    const auto it = std::ranges::find(builtins_, id, &ChordLibraryItem::id);
    return it == builtins_.end() ? nullptr : &*it;
}

std::vector<ChordLibraryItem> ChordLibrary::items() const {
    const std::span<const ChordLibraryItem> personal = library_.entries();
    std::vector<ChordLibraryItem> all;
    all.reserve(personal.size() + builtins_.size());
    all.insert(all.end(), personal.begin(), personal.end());
    all.insert(all.end(), builtins_.begin(), builtins_.end());
    return all;
}

std::vector<ChordLibraryItem> ChordLibrary::favourites() const {
    return filter(ChordLibraryFilter{.favouritesOnly = true});
}

std::optional<ChordLibraryItem> ChordLibrary::findById(std::string_view id) const {
    if (const ChordLibraryItem* item = findRaw(id)) {
        return *item;
    }
    return std::nullopt;
}

std::vector<ChordLibraryItem> ChordLibrary::filter(const ChordLibraryFilter& criteria) const {
    const std::string_view query = trimAscii(criteria.query);
    const std::string tagLower = asciiLower(trimAscii(criteria.tag));
    std::string normalizedTuningFilter;
    if (!trimAscii(criteria.tuning).empty()) {
        if (const std::optional<Tuning> parsed = resolveTuningSpec(criteria.tuning)) {
            normalizedTuningFilter = parsed->toString();
        } else {
            normalizedTuningFilter = trimAscii(criteria.tuning);
        }
    }

    std::vector<ChordLibraryItem> out;
    const auto consider = [&](const ChordLibraryItem& item) {
        if (criteria.favouritesOnly && !item.favourite) {
            return;
        }
        if (criteria.personalOnly && item.builtin) {
            return;
        }
        if (criteria.stringCount && item.stringCount != *criteria.stringCount) {
            return;
        }
        if (!normalizedTuningFilter.empty() &&
            !equalsIgnoringAsciiCase(item.tuning, normalizedTuningFilter)) {
            return;
        }
        if (!tagLower.empty() && std::ranges::find(item.tags, tagLower) == item.tags.end()) {
            return;
        }
        if (!query.empty()) {
            bool matched = containsIgnoringAsciiCase(item.name, query) ||
                           containsIgnoringAsciiCase(item.chordSymbol, query) ||
                           containsIgnoringAsciiCase(item.tuning, query);
            if (!matched) {
                for (const std::string& tag : item.tags) {
                    if (containsIgnoringAsciiCase(tag, query)) {
                        matched = true;
                        break;
                    }
                }
            }
            if (!matched) {
                return;
            }
        }
        out.push_back(item);
    };

    for (const ChordLibraryItem& item : library_.entries()) {
        consider(item);
    }
    for (const ChordLibraryItem& item : builtins_) {
        consider(item);
    }
    return out;
}

std::vector<std::string> ChordLibrary::allTags() const {
    std::vector<std::string> tags;
    const auto collect = [&](const ChordLibraryItem& item) {
        for (const std::string& tag : item.tags) {
            if (std::ranges::find(tags, tag) == tags.end()) {
                tags.push_back(tag);
            }
        }
    };
    for (const ChordLibraryItem& item : library_.entries()) {
        collect(item);
    }
    for (const ChordLibraryItem& item : builtins_) {
        collect(item);
    }
    std::ranges::sort(tags);
    return tags;
}

ChordLibraryMutation ChordLibrary::saveFavourite(ChordLibraryItem item) {
    item.favourite = true;
    if (const std::optional<std::string> invalid = ChordLibraryTraits::validate(item)) {
        return {.ok = false,
                .error = PersonalLibraryError::InvalidEntry,
                .message = *invalid,
                .entry = std::nullopt,
                .conflictingId = std::nullopt};
    }
    const std::span<const ChordLibraryItem> personal = library_.entries();
    const auto same = std::ranges::find_if(personal, [&item](const ChordLibraryItem& kept) {
        return kept.chordSymbol == item.chordSymbol && kept.relativeFrets == item.relativeFrets &&
               kept.tuning == item.tuning && kept.capo == item.capo;
    });
    if (same != personal.end()) {
        return setFavourite(same->id, true);
    }
    const std::string name = item.name;
    ChordLibraryMutation saved = library_.save(item);
    for (int n = 2; saved.error == PersonalLibraryError::ConfirmationRequired; ++n) {
        item.name = std::format("{} ({})", name, n);
        saved = library_.save(item);
    }
    return saved;
}

ChordLibraryMutation ChordLibrary::setFavourite(std::string_view id, bool favourite) {
    if (ChordLibraryItem* item = library_.find(id)) {
        item->favourite = favourite;
        return {.ok = true,
                .error = PersonalLibraryError::None,
                .message = {},
                .entry = *item,
                .conflictingId = std::nullopt};
    }
    const auto it = std::ranges::find(builtins_, id, &ChordLibraryItem::id);
    if (it == builtins_.end()) {
        return {.ok = false,
                .error = PersonalLibraryError::NotFound,
                .message = std::format("There is no chord with the id '{}'.", id),
                .entry = std::nullopt,
                .conflictingId = std::nullopt};
    }
    it->favourite = favourite;
    const auto favIt = std::ranges::find(builtinFavourites_, it->id);
    if (favourite && favIt == builtinFavourites_.end()) {
        builtinFavourites_.push_back(it->id);
    } else if (!favourite && favIt != builtinFavourites_.end()) {
        builtinFavourites_.erase(favIt);
    }
    return {.ok = true,
            .error = PersonalLibraryError::None,
            .message = {},
            .entry = *it,
            .conflictingId = std::nullopt};
}

ChordLibraryMutation ChordLibrary::toggleFavourite(std::string_view id) {
    const ChordLibraryItem* item = findRaw(id);
    return setFavourite(id, item == nullptr || !item->favourite);
}

void ChordLibrary::setBuiltinFavouriteIds(std::span<const std::string> ids) {
    builtinFavourites_.clear();
    for (const std::string& raw : ids) {
        std::string cleaned(trimAscii(raw));
        if (!cleaned.empty() &&
            std::ranges::find(builtinFavourites_, cleaned) == builtinFavourites_.end()) {
            builtinFavourites_.push_back(std::move(cleaned));
        }
    }
    for (ChordLibraryItem& b : builtins_) {
        b.favourite = std::ranges::find(builtinFavourites_, b.id) != builtinFavourites_.end();
    }
}

ChordLibraryRecall recallChordItem(const ChordLibraryItem& item, const ResolvedInstrument& target,
                                   ChordRecallMode mode, const ChordShapeFilters& filters,
                                   std::span<const int> reservedStrings,
                                   std::size_t maxAlternatives, ChordSearchCache* cache) {
    ChordLibraryRecall recall;
    recall.mode = mode;
    recall.targetHarmony = describeChordName(item.chordSymbol);

    if (!target.supportsHarmony) {
        recall.status = ChordRecallStatus::UnsupportedInstrument;
        recall.validForTarget = false;
        recall.explanation = target.limitation.empty()
                                 ? std::string("Target instrument does not support harmony.")
                                 : target.limitation;
        return recall;
    }

    if (!target.showFrettingControls || !target.tuning) {
        recall.status = ChordRecallStatus::HarmonyOnly;
        recall.validForTarget = recall.targetHarmony.has_value();
        recall.explanation =
            std::format("Target instrument uses written/keyboard harmony '{}' without fret shapes.",
                        item.chordSymbol);
        return recall;
    }

    return recallChordItem(item, *target.tuning, target.capo, target.maxPhysicalFret, mode, filters,
                           reservedStrings, maxAlternatives, cache);
}

ChordLibraryRecall recallChordItem(const ChordLibraryItem& item, const Tuning& targetTuning,
                                   int targetCapo, int targetMaxPhysicalFret, ChordRecallMode mode,
                                   const ChordShapeFilters& filters,
                                   std::span<const int> reservedStrings,
                                   std::size_t maxAlternatives, ChordSearchCache* cache) {
    ChordLibraryRecall recall;
    recall.mode = mode;
    recall.targetHarmony = describeChordName(item.chordSymbol);

    if (!recall.targetHarmony) {
        recall.status = ChordRecallStatus::NeedsAlternative;
        recall.validForTarget = false;
        recall.explanation =
            std::format("Saved chord symbol '{}' cannot be described.", item.chordSymbol);
        return recall;
    }

    const int cappedMaxFret = std::clamp(targetMaxPhysicalFret, 0, Tuning::kMaxFret);
    const HandLimits limits{
        .maxFingers = filters.maxFingers,
        .maxSpan = filters.maxSpan,
        .maxFret = cappedMaxFret,
        .allowBarres = filters.barres != TriStatePolicy::Forbid,
        .maxBarreSpan = filters.maxSpan,
    };

    const std::optional<Tuning> savedTuning = resolveTuningSpec(item.tuning);
    const bool tuningMatched = !savedTuning || (*savedTuning == targetTuning);
    const bool stringsMatched =
        item.stringCount == 0 || item.stringCount == targetTuning.stringCount();
    recall.contextMatched = tuningMatched && stringsMatched && (item.capo == targetCapo);

    if (!item.relativeFrets) {
        recall.alternatives =
            searchTargetAlternatives(targetTuning, targetCapo, cappedMaxFret, *recall.targetHarmony,
                                     filters, reservedStrings, maxAlternatives, cache);
        if (!recall.alternatives.empty()) {
            recall.status = ChordRecallStatus::HarmonyMatched;
            recall.validForTarget = true;
            recall.recalledFrets = recall.alternatives.front().relativeFrets;
            recall.validation = recall.alternatives.front().fingering;
            recall.explanation =
                std::format("Matched {} shape(s) for '{}' on {}.", recall.alternatives.size(),
                            item.chordSymbol, targetTuning.toString());
        } else {
            recall.status = ChordRecallStatus::NeedsAlternative;
            recall.validForTarget = false;
            recall.explanation = std::format("No playable voicing found for '{}' on {}.",
                                             item.chordSymbol, targetTuning.toString());
        }
        return recall;
    }

    const std::size_t targetStrings = static_cast<std::size_t>(targetTuning.stringCount());
    const bool shapeSameStrings = item.relativeFrets->size() == targetStrings;

    if (mode == ChordRecallMode::PhysicalShape) {
        if (!shapeSameStrings) {
            recall.status = ChordRecallStatus::NeedsAlternative;
            recall.validForTarget = false;
            recall.alternatives = searchTargetAlternatives(targetTuning, targetCapo, cappedMaxFret,
                                                           *recall.targetHarmony, filters,
                                                           reservedStrings, maxAlternatives, cache);
            recall.explanation =
                std::format("Saved {}-string physical shape does not fit {}-string tuning ({}); "
                            "{} harmony alternative(s) found.",
                            item.relativeFrets->size(), targetTuning.stringCount(),
                            targetTuning.toString(), recall.alternatives.size());
            return recall;
        }

        const FingeringValidation physValidation = validateChordFingering(
            targetTuning, *item.relativeFrets, targetCapo, limits, reservedStrings, nullptr);
        if (!physValidation.playable) {
            recall.status = ChordRecallStatus::NeedsAlternative;
            recall.validForTarget = false;
            recall.validation = physValidation;
            recall.alternatives = searchTargetAlternatives(targetTuning, targetCapo, cappedMaxFret,
                                                           *recall.targetHarmony, filters,
                                                           reservedStrings, maxAlternatives, cache);
            recall.explanation =
                std::format("Saved physical shape is not playable under target constraints; "
                            "{} harmony alternative(s) found.",
                            recall.alternatives.size());
            return recall;
        }

        FingeringValidation harmonyVal;
        const bool sameSoundingHarmony = shapeMatchesSoundingHarmony(
            targetTuning, *item.relativeFrets, targetCapo, limits, reservedStrings,
            *recall.targetHarmony, rootLowest(filters, targetTuning), harmonyVal);

        recall.validForTarget = true;
        recall.recalledFrets = item.relativeFrets;
        recall.validation = physValidation;
        if (sameSoundingHarmony) {
            recall.status = recall.contextMatched ? ChordRecallStatus::Valid
                                                  : ChordRecallStatus::RevalidatedPhysical;
            recall.explanation =
                recall.contextMatched
                    ? std::format("Saved shape matches '{}' and target tuning {}.",
                                  item.chordSymbol, targetTuning.toString())
                    : std::format("Physical shape revalidated for '{}' under {} (capo {}).",
                                  item.chordSymbol, targetTuning.toString(), targetCapo);
        } else {
            recall.status = ChordRecallStatus::RevalidatedPhysical;
            recall.alternatives = searchTargetAlternatives(targetTuning, targetCapo, cappedMaxFret,
                                                           *recall.targetHarmony, filters,
                                                           reservedStrings, maxAlternatives, cache);
            recall.explanation = std::format(
                "Physical shape is playable on {} (capo {}), but its sounding pitches differ "
                "from '{}'; {} harmony-matching alternative(s) available.",
                targetTuning.toString(), targetCapo, item.chordSymbol, recall.alternatives.size());
        }
        return recall;
    }

    // ChordRecallMode::SoundingHarmony
    if (shapeSameStrings) {
        FingeringValidation exactHarmonyVal;
        if (shapeMatchesSoundingHarmony(targetTuning, *item.relativeFrets, targetCapo, limits,
                                        reservedStrings, *recall.targetHarmony,
                                        rootLowest(filters, targetTuning), exactHarmonyVal)) {
            recall.status = ChordRecallStatus::HarmonyMatched;
            recall.validForTarget = true;
            recall.recalledFrets = item.relativeFrets;
            recall.validation = exactHarmonyVal;
            recall.alternatives = searchTargetAlternatives(targetTuning, targetCapo, cappedMaxFret,
                                                           *recall.targetHarmony, filters,
                                                           reservedStrings, maxAlternatives, cache);
            recall.explanation =
                std::format("Saved shape continues to sound '{}' under {} (capo {}).",
                            item.chordSymbol, targetTuning.toString(), targetCapo);
            return recall;
        }
    }

    recall.alternatives =
        searchTargetAlternatives(targetTuning, targetCapo, cappedMaxFret, *recall.targetHarmony,
                                 filters, reservedStrings, maxAlternatives, cache);
    if (!recall.alternatives.empty()) {
        recall.status = ChordRecallStatus::HarmonyMatched;
        recall.validForTarget = true;
        recall.recalledFrets = recall.alternatives.front().relativeFrets;
        recall.validation = recall.alternatives.front().fingering;
        recall.explanation = std::format(
            "Found {} voicing(s) matching '{}' harmony under {} (capo {}).",
            recall.alternatives.size(), item.chordSymbol, targetTuning.toString(), targetCapo);
    } else {
        recall.status = ChordRecallStatus::NeedsAlternative;
        recall.validForTarget = false;
        recall.explanation =
            std::format("No playable voicing found for '{}' harmony under {} (capo {}).",
                        item.chordSymbol, targetTuning.toString(), targetCapo);
    }
    return recall;
}

} // namespace ghostnote::core

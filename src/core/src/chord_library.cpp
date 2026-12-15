// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_library.hpp>

#include <algorithm>
#include <array>
#include <cctype>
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

std::string trimAscii(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

std::string toLowerAscii(std::string_view text) {
    std::string out(text);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

bool containsCaseInsensitive(std::string_view haystack, std::string_view needleLower) {
    if (needleLower.empty()) {
        return true;
    }
    return toLowerAscii(haystack).find(needleLower) != std::string::npos;
}

std::optional<Tuning> resolveTuningSpec(std::string_view text) {
    const std::string trimmed = trimAscii(text);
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
        std::string cleaned = toLowerAscii(trimAscii(tag));
        if (cleaned.empty()) {
            continue;
        }
        if (std::ranges::find(out, cleaned) == out.end()) {
            out.push_back(std::move(cleaned));
        }
    }
    return out;
}

ChordLibraryMutation validateAndNormalizeItem(ChordLibraryItem& item) {
    item.name = trimAscii(item.name);
    if (item.name.empty()) {
        return {.ok = false, .code = "empty-name", .message = "Chord name cannot be empty."};
    }

    item.chordSymbol = trimAscii(item.chordSymbol);
    if (item.chordSymbol.empty() || !describeChordName(item.chordSymbol).has_value()) {
        return {
            .ok = false,
            .code = "invalid-chord",
            .message = std::format("Unrecognised chord symbol: '{}'.", item.chordSymbol),
        };
    }

    if (item.capo < 0 || item.capo > 24) {
        return {.ok = false, .code = "invalid-capo", .message = "Capo must be in 0..24."};
    }

    std::string tuningTrimmed = trimAscii(item.tuning);
    if (!tuningTrimmed.empty()) {
        const std::optional<Tuning> parsed = resolveTuningSpec(tuningTrimmed);
        if (!parsed) {
            return {
                .ok = false,
                .code = "invalid-tuning",
                .message = std::format("Unrecognised tuning: '{}'.", tuningTrimmed),
            };
        }
        item.tuning = parsed->toString();
        if (item.stringCount <= 0) {
            item.stringCount = parsed->stringCount();
        } else if (item.stringCount != parsed->stringCount()) {
            return {
                .ok = false,
                .code = "tuning-string-mismatch",
                .message = "String count does not match tuning.",
            };
        }
    } else {
        item.tuning.clear();
    }

    if (item.relativeFrets) {
        if (item.relativeFrets->empty() ||
            item.relativeFrets->size() > static_cast<std::size_t>(Tuning::kMaxStrings)) {
            return {
                .ok = false,
                .code = "invalid-shape",
                .message = "Chord shape must have 1 to 12 strings.",
            };
        }
        const int shapeStrings = static_cast<int>(item.relativeFrets->size());
        if (item.stringCount <= 0) {
            item.stringCount = shapeStrings;
        } else if (item.stringCount != shapeStrings) {
            return {
                .ok = false,
                .code = "shape-string-mismatch",
                .message = "Saved fret shape string count does not match library item strings.",
            };
        }
        bool anySounding = false;
        for (const int fret : *item.relativeFrets) {
            if (fret < -1 || fret > Tuning::kMaxFret) {
                return {
                    .ok = false,
                    .code = "invalid-fret",
                    .message = "Chord fret values must lie in -1..30.",
                };
            }
            if (fret >= 0) {
                anySounding = true;
            }
        }
        if (!anySounding) {
            return {
                .ok = false,
                .code = "silent-shape",
                .message = "Chord shape must sound at least one string.",
            };
        }
    } else if (item.stringCount < 0 || item.stringCount > Tuning::kMaxStrings) {
        return {
            .ok = false,
            .code = "invalid-string-count",
            .message = "String count must be in 0..12.",
        };
    }

    item.tags = normalizeTags(item.tags);
    item.builtin = false;
    return {.ok = true};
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

std::vector<ChordLibraryItem> builtinChordLibraryItems() {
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

ChordLibrary::ChordLibrary(bool includeBuiltins) : includeBuiltins_(includeBuiltins) {
    if (includeBuiltins_) {
        builtins_ = builtinChordLibraryItems();
    }
}

const ChordLibraryItem* ChordLibrary::findRaw(std::string_view id) const noexcept {
    for (const ChordLibraryItem& item : personal_) {
        if (item.id == id) {
            return &item;
        }
    }
    for (const ChordLibraryItem& item : builtins_) {
        if (item.id == id) {
            return &item;
        }
    }
    return nullptr;
}

std::size_t ChordLibrary::findPersonalIndex(std::string_view id) const noexcept {
    for (std::size_t i = 0; i < personal_.size(); ++i) {
        if (personal_[i].id == id) {
            return i;
        }
    }
    return personal_.size();
}

std::string ChordLibrary::allocateUserId() {
    while (true) {
        std::string candidate = std::format("user:{}", nextUserIndex_++);
        if (findRaw(candidate) == nullptr) {
            return candidate;
        }
    }
}

std::vector<ChordLibraryItem> ChordLibrary::items() const {
    std::vector<ChordLibraryItem> all;
    all.reserve(personal_.size() + builtins_.size());
    for (const ChordLibraryItem& item : personal_) {
        all.push_back(item);
    }
    for (const ChordLibraryItem& item : builtins_) {
        all.push_back(item);
    }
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
    const std::string queryLower = toLowerAscii(trimAscii(criteria.query));
    const std::string tagLower = toLowerAscii(trimAscii(criteria.tag));
    std::string normalizedTuningFilter;
    if (!trimAscii(criteria.tuning).empty()) {
        if (const std::optional<Tuning> parsed = resolveTuningSpec(criteria.tuning)) {
            normalizedTuningFilter = parsed->toString();
        } else {
            normalizedTuningFilter = toLowerAscii(trimAscii(criteria.tuning));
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
            toLowerAscii(item.tuning) != toLowerAscii(normalizedTuningFilter)) {
            return;
        }
        if (!tagLower.empty() && std::ranges::find(item.tags, tagLower) == item.tags.end()) {
            return;
        }
        if (!queryLower.empty()) {
            bool matched = containsCaseInsensitive(item.name, queryLower) ||
                           containsCaseInsensitive(item.chordSymbol, queryLower) ||
                           containsCaseInsensitive(item.tuning, queryLower);
            if (!matched) {
                for (const std::string& tag : item.tags) {
                    if (containsCaseInsensitive(tag, queryLower)) {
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

    for (const ChordLibraryItem& item : personal_) {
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
    for (const ChordLibraryItem& item : personal_) {
        collect(item);
    }
    for (const ChordLibraryItem& item : builtins_) {
        collect(item);
    }
    std::ranges::sort(tags);
    return tags;
}

ChordLibraryMutation ChordLibrary::addItem(ChordLibraryItem item, bool replaceExisting) {
    const ChordLibraryMutation valid = validateAndNormalizeItem(item);
    if (!valid.ok) {
        return valid;
    }

    const std::string nameLower = toLowerAscii(item.name);
    for (const ChordLibraryItem& existingBuiltin : builtins_) {
        if (existingBuiltin.id == item.id) {
            return {
                .ok = false,
                .code = "builtin-readonly",
                .id = existingBuiltin.id,
                .message = "Built-in chord presets are read-only; duplicate into a personal copy.",
            };
        }
    }

    for (std::size_t i = 0; i < personal_.size(); ++i) {
        const bool sameId = !item.id.empty() && personal_[i].id == item.id;
        const bool sameName = toLowerAscii(personal_[i].name) == nameLower;
        if (sameId || sameName) {
            if (!replaceExisting) {
                return {
                    .ok = false,
                    .code = "duplicate-name",
                    .id = personal_[i].id,
                    .message = std::format("A personal chord named '{}' already exists.",
                                           personal_[i].name),
                };
            }
            item.id = personal_[i].id;
            personal_[i] = std::move(item);
            return {.ok = true, .id = personal_[i].id};
        }
    }

    item.id = trimAscii(item.id);
    if (item.id.empty()) {
        item.id = allocateUserId();
    }
    personal_.push_back(item);
    return {.ok = true, .id = personal_.back().id};
}

ChordLibraryMutation ChordLibrary::updateItem(std::string_view id,
                                              const ChordLibraryItem& updated) {
    for (const ChordLibraryItem& existingBuiltin : builtins_) {
        if (existingBuiltin.id == id) {
            return {
                .ok = false,
                .code = "builtin-readonly",
                .id = existingBuiltin.id,
                .message = "Built-in chord presets cannot be modified directly.",
            };
        }
    }

    const std::size_t idx = findPersonalIndex(id);
    if (idx >= personal_.size()) {
        return {.ok = false, .code = "not-found", .message = "Chord library item not found."};
    }

    ChordLibraryItem normalized = updated;
    normalized.id = personal_[idx].id;
    const ChordLibraryMutation valid = validateAndNormalizeItem(normalized);
    if (!valid.ok) {
        return valid;
    }

    const std::string nameLower = toLowerAscii(normalized.name);
    for (std::size_t i = 0; i < personal_.size(); ++i) {
        if (i != idx && toLowerAscii(personal_[i].name) == nameLower) {
            return {
                .ok = false,
                .code = "duplicate-name",
                .id = personal_[i].id,
                .message =
                    std::format("A personal chord named '{}' already exists.", personal_[i].name),
            };
        }
    }

    normalized.id = personal_[idx].id;
    personal_[idx] = std::move(normalized);
    return {.ok = true, .id = personal_[idx].id};
}

ChordLibraryMutation ChordLibrary::duplicateItem(std::string_view sourceId,
                                                 std::string_view newName) {
    const ChordLibraryItem* source = findRaw(sourceId);
    if (source == nullptr) {
        return {.ok = false, .code = "not-found", .message = "Chord library item not found."};
    }

    ChordLibraryItem copy = *source;
    copy.id.clear();
    copy.builtin = false;
    std::string chosenName = trimAscii(newName);
    if (chosenName.empty()) {
        chosenName = std::format("{} (copy)", source->name);
        int suffix = 2;
        while (true) {
            const std::string lower = toLowerAscii(chosenName);
            const bool clash = std::ranges::any_of(personal_, [&](const ChordLibraryItem& p) {
                return toLowerAscii(p.name) == lower;
            });
            if (!clash) {
                break;
            }
            chosenName = std::format("{} (copy {})", source->name, suffix++);
        }
    }
    copy.name = std::move(chosenName);
    return addItem(std::move(copy), false);
}

ChordLibraryMutation ChordLibrary::setFavourite(std::string_view id, bool favourite) {
    if (const std::size_t idx = findPersonalIndex(id); idx < personal_.size()) {
        personal_[idx].favourite = favourite;
        return {.ok = true, .id = personal_[idx].id};
    }
    for (ChordLibraryItem& b : builtins_) {
        if (b.id == id) {
            b.favourite = favourite;
            const auto favIt = std::ranges::find(builtinFavourites_, b.id);
            if (favourite && favIt == builtinFavourites_.end()) {
                builtinFavourites_.push_back(b.id);
            } else if (!favourite && favIt != builtinFavourites_.end()) {
                builtinFavourites_.erase(favIt);
            }
            return {.ok = true, .id = b.id};
        }
    }
    return {.ok = false, .code = "not-found", .message = "Chord library item not found."};
}

ChordLibraryMutation ChordLibrary::toggleFavourite(std::string_view id) {
    const ChordLibraryItem* item = findRaw(id);
    if (item == nullptr) {
        return {.ok = false, .code = "not-found", .message = "Chord library item not found."};
    }
    return setFavourite(id, !item->favourite);
}

ChordLibraryMutation ChordLibrary::removeItem(std::string_view id) {
    for (const ChordLibraryItem& b : builtins_) {
        if (b.id == id) {
            return {
                .ok = false,
                .code = "builtin-readonly",
                .id = b.id,
                .message = "Built-in chord presets cannot be removed.",
            };
        }
    }
    const std::size_t idx = findPersonalIndex(id);
    if (idx >= personal_.size()) {
        return {.ok = false, .code = "not-found", .message = "Chord library item not found."};
    }
    std::string removedId = personal_[idx].id;
    personal_.erase(personal_.begin() + static_cast<std::ptrdiff_t>(idx));
    return {.ok = true, .id = std::move(removedId)};
}

void ChordLibrary::setBuiltinFavouriteIds(std::span<const std::string> ids) {
    builtinFavourites_.clear();
    for (const std::string& raw : ids) {
        std::string cleaned = trimAscii(raw);
        if (!cleaned.empty() &&
            std::ranges::find(builtinFavourites_, cleaned) == builtinFavourites_.end()) {
            builtinFavourites_.push_back(std::move(cleaned));
        }
    }
    for (ChordLibraryItem& b : builtins_) {
        b.favourite = std::ranges::find(builtinFavourites_, b.id) != builtinFavourites_.end();
    }
}

void ChordLibrary::replacePersonalItems(std::vector<ChordLibraryItem> items) {
    personal_.clear();
    nextUserIndex_ = 1;
    for (ChordLibraryItem& item : items) {
        const ChordLibraryMutation valid = validateAndNormalizeItem(item);
        if (!valid.ok) {
            continue;
        }
        item.id = trimAscii(item.id);
        if (item.id.empty() || findRaw(item.id) != nullptr) {
            item.id = allocateUserId();
        }
        personal_.push_back(std::move(item));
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
            *recall.targetHarmony, filters.requireBass, harmonyVal);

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
                                        reservedStrings, *recall.targetHarmony, filters.requireBass,
                                        exactHarmonyVal)) {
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

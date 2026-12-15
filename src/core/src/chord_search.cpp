// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_search.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <bit>
#include <format>
#include <limits>
#include <set>
#include <unordered_map>
#include <utility>

namespace ghostnote::core {

class ChordSearchCacheAccess {
public:
    static const ChordSearchCache::StoredSearch* find(ChordSearchCache& cache,
                                                      const std::string& key);
    static void store(ChordSearchCache& cache, const std::string& key,
                      ChordSearchCache::StoredSearch search, std::size_t entryBytes);
};

struct ChordSearchCache::Impl {
    struct Node {
        std::string key;
        StoredSearch search;
        std::size_t bytes = 0;
    };

    std::list<Node> lru; // front = most recently used
    std::unordered_map<std::string, std::list<Node>::iterator> index;
};

ChordSearchCache::ChordSearchCache(std::size_t maxBytes, std::size_t maxEntries)
    : maxBytes_(maxBytes), maxEntries_(maxEntries), impl_(std::make_unique<Impl>()) {}

ChordSearchCache::~ChordSearchCache() = default;
ChordSearchCache::ChordSearchCache(ChordSearchCache&&) noexcept = default;
ChordSearchCache& ChordSearchCache::operator=(ChordSearchCache&&) noexcept = default;

void ChordSearchCache::clear() noexcept {
    if (impl_) {
        impl_->index.clear();
        impl_->lru.clear();
    }
    cachedBytes_ = 0;
}

std::size_t ChordSearchCache::entryCount() const noexcept {
    return impl_ ? impl_->lru.size() : 0;
}

const ChordSearchCache::StoredSearch* ChordSearchCacheAccess::find(ChordSearchCache& cache,
                                                                   const std::string& key) {
    if (!cache.impl_) {
        return nullptr;
    }
    const auto it = cache.impl_->index.find(key);
    if (it == cache.impl_->index.end()) {
        return nullptr;
    }
    cache.impl_->lru.splice(cache.impl_->lru.begin(), cache.impl_->lru, it->second);
    return &it->second->search;
}

void ChordSearchCacheAccess::store(ChordSearchCache& cache, const std::string& key,
                                   ChordSearchCache::StoredSearch search, std::size_t entryBytes) {
    if (!cache.impl_ || cache.maxBytes_ == 0 || cache.maxEntries_ == 0 ||
        entryBytes > cache.maxBytes_) {
        return;
    }

    if (const auto existing = cache.impl_->index.find(key); existing != cache.impl_->index.end()) {
        cache.cachedBytes_ -= existing->second->bytes;
        cache.impl_->lru.erase(existing->second);
        cache.impl_->index.erase(existing);
    }

    while (!cache.impl_->lru.empty() && (cache.impl_->lru.size() >= cache.maxEntries_ ||
                                         cache.cachedBytes_ + entryBytes > cache.maxBytes_)) {
        const auto& victim = cache.impl_->lru.back();
        cache.cachedBytes_ -= victim.bytes;
        cache.impl_->index.erase(victim.key);
        cache.impl_->lru.pop_back();
    }

    cache.impl_->lru.push_front(ChordSearchCache::Impl::Node{
        .key = key,
        .search = std::move(search),
        .bytes = entryBytes,
    });
    cache.impl_->index.emplace(key, cache.impl_->lru.begin());
    cache.cachedBytes_ += entryBytes;
}

std::string formatFretShape(std::span<const int> relativeFrets) {
    if (relativeFrets.empty()) {
        return {};
    }
    bool compact = true;
    for (const int fret : relativeFrets) {
        if (fret > 9 || fret < -1) {
            compact = false;
            break;
        }
    }
    std::string text;
    if (compact) {
        text.reserve(relativeFrets.size());
    }
    for (auto it = relativeFrets.rbegin(); it != relativeFrets.rend(); ++it) {
        if (!compact && !text.empty()) {
            text.push_back('-');
        }
        const int fret = *it;
        if (fret < 0) {
            text.push_back('x');
        } else if (compact) {
            text.push_back(static_cast<char>('0' + fret));
        } else {
            text += std::to_string(fret);
        }
    }
    return text;
}

namespace {

int positiveMod(int value, int mod) noexcept {
    const int rem = value % mod;
    return rem < 0 ? rem + mod : rem;
}

int chordPitchClass(const ChordPitch& pitch) noexcept {
    const Pitch p(pitch.step, pitch.alter, 4);
    return positiveMod(p.midiNumber(), kSemitonesPerOctave);
}

std::optional<int> inversionForDegree(int degree) noexcept {
    switch (degree) {
    case 1:
        return 0;
    case 2:
    case 3:
    case 4:
        return 1;
    case 5:
        return 2;
    case 6:
    case 7:
        return 3;
    default:
        return std::nullopt;
    }
}

bool containsInt(std::span<const int> values, int target) noexcept {
    return std::ranges::find(values, target) != values.end();
}

std::size_t estimateCandidateBytes(const ChordSearchCandidate& candidate) noexcept {
    std::size_t bytes = sizeof(ChordSearchCandidate);
    bytes += candidate.relativeFrets.capacity() * sizeof(int);
    bytes += candidate.shapeText.capacity();
    bytes += candidate.fingering.strings.capacity() * sizeof(StringFingering);
    bytes += candidate.fingering.barres.capacity() * sizeof(BarreSpan);
    bytes += candidate.fingering.rejections.capacity() * sizeof(FingeringRejection);
    return bytes;
}

std::size_t estimateStoredBytes(const ChordSearchCache::StoredSearch& stored) noexcept {
    std::size_t bytes = sizeof(ChordSearchCache::StoredSearch);
    bytes += stored.candidates.capacity() * sizeof(ChordSearchCandidate);
    for (const ChordSearchCandidate& cand : stored.candidates) {
        bytes += estimateCandidateBytes(cand) - sizeof(ChordSearchCandidate);
    }
    for (const FilterValidationIssue& issue : stored.filterIssues) {
        bytes += sizeof(FilterValidationIssue) + issue.code.capacity() + issue.message.capacity();
    }
    return bytes;
}

std::string buildCacheKey(const ChordSearchRequest& req, const ChordShapeFilters& clipped,
                          std::span<const int> sortedReserved) {
    std::string key;
    key.reserve(256);
    key += req.chord.canonicalName;
    key += '|';
    for (const ChordTone& t : req.chord.tones) {
        key += std::format("{}:{}:{}:{}:{},", t.pitchClass, t.interval.degree, t.interval.alter,
                           t.required ? 1 : 0, t.isBass ? 1 : 0);
    }
    key += std::format("|{}:{}|", chordPitchClass(req.chord.bassPitch),
                       req.chord.description.bass ? 1 : 0);
    key += req.tuning.toString();
    key += std::format("|{}:{}:{}|", req.capo, req.maxPhysicalFret, static_cast<int>(req.spelling));
    key +=
        std::format("{},{},{},{},{},{},{},{},{},{},{},{},{}|", clipped.minFret, clipped.maxFret,
                    clipped.maxSpan, clipped.maxFingers, static_cast<int>(clipped.barres),
                    static_cast<int>(clipped.openStrings), static_cast<int>(clipped.mutedStrings),
                    clipped.minSoundingStrings, clipped.maxSoundingStrings.value_or(-1),
                    clipped.requireBass ? 1 : 0, clipped.requiredInversion.value_or(-1),
                    clipped.requireEssentialTones ? 1 : 0, static_cast<int>(clipped.preset));
    for (const int s : clipped.forcedMutedStrings) {
        key += std::format("{},", s);
    }
    key += ';';
    for (const int s : clipped.requiredStrings) {
        key += std::format("{},", s);
    }
    key += ';';
    for (const int d : clipped.allowedOmissions) {
        key += std::format("{},", d);
    }
    key += ';';
    for (const int s : sortedReserved) {
        key += std::format("{},", s);
    }
    key += std::format("|{}:{}", req.bounds.maxVisitedNodes, req.bounds.maxRetainedCandidates);
    return key;
}

struct HarmonySpec {
    std::uint16_t allowedPcMask = 0;
    std::uint16_t requiredPcMask = 0;
    std::optional<int> requiredBassPc;
    bool impossible = false;
};

HarmonySpec buildHarmonySpec(const ChordAnalysis& chord, const ChordShapeFilters& clipped) {
    HarmonySpec spec;
    for (const ChordTone& tone : chord.tones) {
        spec.allowedPcMask |= static_cast<std::uint16_t>(1U << tone.pitchClass);
        const bool omissible = containsInt(clipped.allowedOmissions, tone.interval.degree) &&
                               (tone.interval.degree != 5 || tone.interval.alter == 0);
        const bool bassNeeded = tone.isBass && clipped.requireBass;
        const bool essential = clipped.requireEssentialTones &&
                               ((tone.required && !omissible) ||
                                (!tone.required && !omissible && tone.interval.degree == 5 &&
                                 tone.interval.alter == 0));
        if (bassNeeded || essential) {
            spec.requiredPcMask |= static_cast<std::uint16_t>(1U << tone.pitchClass);
        }
    }

    if (clipped.requiredInversion) {
        std::optional<int> invPc;
        for (const ChordTone& tone : chord.tones) {
            if (inversionForDegree(tone.interval.degree) == clipped.requiredInversion) {
                invPc = tone.pitchClass;
                break;
            }
        }
        if (!invPc) {
            spec.impossible = true;
            return spec;
        }
        if ((clipped.requireBass || chord.description.bass) && chord.description.bass &&
            chordPitchClass(chord.bassPitch) != *invPc) {
            spec.impossible = true;
            return spec;
        }
        spec.requiredBassPc = *invPc;
        spec.requiredPcMask |= static_cast<std::uint16_t>(1U << *invPc);
        spec.allowedPcMask |= static_cast<std::uint16_t>(1U << *invPc);
    } else if (clipped.requireBass || chord.description.bass) {
        const int bassPc = chordPitchClass(chord.bassPitch);
        spec.requiredBassPc = bassPc;
        spec.requiredPcMask |= static_cast<std::uint16_t>(1U << bassPc);
        spec.allowedPcMask |= static_cast<std::uint16_t>(1U << bassPc);
    }

    if (spec.allowedPcMask == 0) {
        spec.impossible = true;
    }
    return spec;
}

struct FretChoice {
    int fret = -1; // -1 = muted, 0 = open/capo, >0 = stopped
    int midi = -1;
    int pitchClass = -1;
};

constexpr int kNoMidi = std::numeric_limits<int>::max();

ChordSearchCache::StoredSearch runSearch(const ChordSearchRequest& req,
                                         const ChordShapeFilters& clipped,
                                         std::span<const int> sortedReserved) {
    ChordSearchCache::StoredSearch out;
    const int stringCount = req.tuning.stringCount();
    const HarmonySpec harmony = buildHarmonySpec(req.chord, clipped);
    if (harmony.impossible) {
        out.status = ChordSearchStatus::NoValidShape;
        return out;
    }

    if (req.bounds.maxVisitedNodes == 0 || req.bounds.maxRetainedCandidates == 0) {
        out.stats.workLimitHit = req.bounds.maxVisitedNodes == 0;
        out.stats.candidateLimitHit = req.bounds.maxRetainedCandidates == 0;
        out.status = ChordSearchStatus::SearchLimitReached;
        return out;
    }

    std::set<int> forcedMutedSet(clipped.forcedMutedStrings.begin(),
                                 clipped.forcedMutedStrings.end());
    std::set<int> requiredStringSet(clipped.requiredStrings.begin(), clipped.requiredStrings.end());
    for (const int rs : sortedReserved) {
        if (requiredStringSet.contains(rs)) {
            out.status = ChordSearchStatus::NoValidShape;
            return out;
        }
        forcedMutedSet.insert(rs);
    }

    if (clipped.mutedStrings == TriStatePolicy::Forbid && !forcedMutedSet.empty()) {
        out.status = ChordSearchStatus::NoValidShape;
        return out;
    }
    const int availableSounding = stringCount - static_cast<int>(forcedMutedSet.size());
    if (availableSounding < clipped.minSoundingStrings) {
        out.status = ChordSearchStatus::NoValidShape;
        return out;
    }

    // Build per-string candidate choices for string indices 0..N-1 (0 = string 1).
    const int minStoppedFret = std::max(1, clipped.minFret);
    const int neckMax = std::min(req.maxPhysicalFret, Tuning::kMaxFret);
    const int maxRelFret = std::min(clipped.maxFret, std::max(0, neckMax - req.capo));

    std::vector<std::vector<FretChoice>> choicesByString(static_cast<std::size_t>(stringCount));
    for (int idx = 0; idx < stringCount; ++idx) {
        const int oneBased = idx + 1;
        std::vector<FretChoice>& choices = choicesByString[static_cast<std::size_t>(idx)];
        const bool mustSound = requiredStringSet.contains(oneBased);
        const bool mustMute = forcedMutedSet.contains(oneBased);

        if (!mustMute) {
            const int openMidi = req.tuning.openString(oneBased).midiNumber() + req.capo;
            if (clipped.openStrings != TriStatePolicy::Forbid && clipped.minFret <= 0 &&
                req.capo <= neckMax && isMidi(openMidi)) {
                const int pc = openMidi % kSemitonesPerOctave;
                if ((harmony.allowedPcMask & (1U << pc)) != 0U) {
                    choices.push_back(FretChoice{.fret = 0, .midi = openMidi, .pitchClass = pc});
                }
            }
            for (int fret = minStoppedFret; fret <= maxRelFret; ++fret) {
                const int midi = openMidi + fret;
                if (!isMidi(midi)) {
                    break;
                }
                const int pc = midi % kSemitonesPerOctave;
                if ((harmony.allowedPcMask & (1U << pc)) != 0U) {
                    choices.push_back(FretChoice{.fret = fret, .midi = midi, .pitchClass = pc});
                }
            }
        }

        if (!mustSound && (mustMute || clipped.mutedStrings != TriStatePolicy::Forbid)) {
            choices.push_back(FretChoice{.fret = -1, .midi = -1, .pitchClass = -1});
        }

        if (choices.empty()) {
            out.status = ChordSearchStatus::NoValidShape;
            return out;
        }
    }

    // Search lowest-numbered MIDI string first (string N down to string 1) so
    // the bass pitch and lowest-midi bounds prune treble subtrees immediately.
    std::vector<int> order;
    order.reserve(static_cast<std::size_t>(stringCount));
    for (int idx = stringCount - 1; idx >= 0; --idx) {
        order.push_back(idx);
    }

    const std::size_t n = order.size();
    std::vector<std::uint16_t> suffixPcMask(n + 1, 0);
    std::vector<int> suffixMaxSounding(n + 1, 0);
    std::vector<int> suffixMinSounding(n + 1, 0);
    std::vector<bool> suffixHasOpen(n + 1, false);
    std::vector<bool> suffixHasMuted(n + 1, false);
    std::vector<int> suffixMinBassMidi(n + 1, kNoMidi);

    for (std::size_t d = n; d-- > 0;) {
        const std::vector<FretChoice>& ch = choicesByString[static_cast<std::size_t>(order[d])];
        std::uint16_t pcHere = 0;
        bool hasSound = false;
        bool allSound = true;
        bool hasOpen = false;
        bool hasMuted = false;
        int minBassHere = kNoMidi;
        for (const FretChoice& opt : ch) {
            if (opt.fret < 0) {
                hasMuted = true;
                allSound = false;
            } else {
                hasSound = true;
                if (opt.fret == 0) {
                    hasOpen = true;
                }
                pcHere |= static_cast<std::uint16_t>(1U << opt.pitchClass);
                if (harmony.requiredBassPc && opt.pitchClass == *harmony.requiredBassPc) {
                    minBassHere = std::min(minBassHere, opt.midi);
                }
            }
        }
        suffixPcMask[d] = suffixPcMask[d + 1] | pcHere;
        suffixMaxSounding[d] = suffixMaxSounding[d + 1] + (hasSound ? 1 : 0);
        suffixMinSounding[d] = suffixMinSounding[d + 1] + (allSound ? 1 : 0);
        suffixHasOpen[d] = suffixHasOpen[d + 1] || hasOpen;
        suffixHasMuted[d] = suffixHasMuted[d + 1] || hasMuted;
        suffixMinBassMidi[d] = std::min(suffixMinBassMidi[d + 1], minBassHere);
    }

    // Immediate root checks before starting recursion.
    if (suffixMaxSounding[0] < clipped.minSoundingStrings ||
        (clipped.maxSoundingStrings && suffixMinSounding[0] > *clipped.maxSoundingStrings)) {
        out.stats.prunedByStringCount = 1;
        out.status = ChordSearchStatus::NoValidShape;
        return out;
    }
    if ((harmony.requiredPcMask & suffixPcMask[0]) != harmony.requiredPcMask) {
        out.stats.prunedByMissingTones = 1;
        out.status = ChordSearchStatus::NoValidShape;
        return out;
    }
    if (harmony.requiredBassPc && suffixMinBassMidi[0] == kNoMidi) {
        out.stats.prunedByBass = 1;
        out.status = ChordSearchStatus::NoValidShape;
        return out;
    }

    const HandLimits handLimits{
        .maxFingers = clipped.maxFingers,
        .maxSpan = clipped.maxSpan,
        .maxFret = req.maxPhysicalFret,
        .allowBarres = clipped.barres != TriStatePolicy::Forbid,
        .maxBarreSpan = clipped.maxSpan,
    };

    std::vector<int> current(static_cast<std::size_t>(stringCount), -1);
    std::set<std::vector<int>> seenShapes;

    const auto dfs = [&](auto&& self, std::size_t depth, std::uint16_t pcMask, int soundingCount,
                         int openCount, int mutedCount, int stoppedCount, int minStopped,
                         int maxStopped, int lowestMidi, int lowestPc) -> void {
        if (out.stats.workLimitHit || out.stats.candidateLimitHit) {
            return;
        }
        if (out.candidates.size() >= req.bounds.maxRetainedCandidates) {
            out.stats.candidateLimitHit = true;
            return;
        }
        if (out.stats.visitedNodes >= req.bounds.maxVisitedNodes) {
            out.stats.workLimitHit = true;
            return;
        }
        ++out.stats.visitedNodes;

        if (soundingCount + suffixMaxSounding[depth] < clipped.minSoundingStrings ||
            (clipped.maxSoundingStrings &&
             soundingCount + suffixMinSounding[depth] > *clipped.maxSoundingStrings)) {
            ++out.stats.prunedByStringCount;
            return;
        }
        if (clipped.openStrings == TriStatePolicy::Require && openCount == 0 &&
            !suffixHasOpen[depth]) {
            ++out.stats.prunedByStringCount;
            return;
        }
        if (clipped.mutedStrings == TriStatePolicy::Require && mutedCount == 0 &&
            !suffixHasMuted[depth]) {
            ++out.stats.prunedByStringCount;
            return;
        }

        const std::uint16_t missing = harmony.requiredPcMask & static_cast<std::uint16_t>(~pcMask);
        if ((missing & suffixPcMask[depth]) != missing) {
            ++out.stats.prunedByMissingTones;
            return;
        }
        const int missingDistinct = std::popcount(missing);
        if (missingDistinct > suffixMaxSounding[depth] ||
            (clipped.maxSoundingStrings &&
             missingDistinct > *clipped.maxSoundingStrings - soundingCount)) {
            ++out.stats.prunedByMissingTones;
            return;
        }

        if (harmony.requiredBassPc) {
            if (soundingCount == 0) {
                if (suffixMinBassMidi[depth] == kNoMidi) {
                    ++out.stats.prunedByBass;
                    return;
                }
            } else if (lowestPc != *harmony.requiredBassPc &&
                       suffixMinBassMidi[depth] >= lowestMidi) {
                ++out.stats.prunedByBass;
                return;
            }
        }

        if (depth == n) {
            if (soundingCount < clipped.minSoundingStrings) {
                ++out.stats.prunedByStringCount;
                return;
            }
            if (clipped.maxSoundingStrings && soundingCount > *clipped.maxSoundingStrings) {
                ++out.stats.prunedByStringCount;
                return;
            }
            if (clipped.openStrings == TriStatePolicy::Require && openCount == 0) {
                ++out.stats.prunedByStringCount;
                return;
            }
            if (clipped.mutedStrings == TriStatePolicy::Require && mutedCount == 0) {
                ++out.stats.prunedByStringCount;
                return;
            }
            if (!seenShapes.insert(current).second) {
                ++out.stats.duplicatesSkipped;
                return;
            }
            FingeringValidation fingering = validateChordFingering(
                req.tuning, current, req.capo, handLimits, sortedReserved, nullptr, req.spelling);
            if (!fingering.playable ||
                (clipped.barres == TriStatePolicy::Require && fingering.barres.empty())) {
                ++out.stats.rejectedByFingering;
                return;
            }
            ChordSearchCandidate cand;
            cand.relativeFrets = current;
            cand.shapeText = formatFretShape(current);
            cand.fingering = std::move(fingering);
            cand.lowestFret = stoppedCount > 0 ? minStopped : 0;
            cand.highestFret = stoppedCount > 0 ? maxStopped : 0;
            cand.soundingStrings = soundingCount;
            cand.openStrings = openCount;
            cand.mutedStrings = mutedCount;
            cand.lowestSoundingMidi =
                lowestMidi == kNoMidi ? std::nullopt : std::optional<int>(lowestMidi);
            out.candidates.push_back(std::move(cand));
            return;
        }

        const int strIdx = order[depth];
        for (const FretChoice& opt : choicesByString[static_cast<std::size_t>(strIdx)]) {
            if (out.stats.workLimitHit || out.stats.candidateLimitHit) {
                return;
            }
            if (opt.fret > 0) {
                const int nextMin = stoppedCount == 0 ? opt.fret : std::min(minStopped, opt.fret);
                const int nextMax = stoppedCount == 0 ? opt.fret : std::max(maxStopped, opt.fret);
                if (nextMax - nextMin > clipped.maxSpan) {
                    ++out.stats.prunedBySpan;
                    continue;
                }
                if (!handLimits.allowBarres && stoppedCount + 1 > clipped.maxFingers) {
                    ++out.stats.rejectedByFingering;
                    continue;
                }
                current[static_cast<std::size_t>(strIdx)] = opt.fret;
                const int nextLowestMidi = opt.midi < lowestMidi ? opt.midi : lowestMidi;
                const int nextLowestPc = opt.midi < lowestMidi ? opt.pitchClass : lowestPc;
                self(self, depth + 1, static_cast<std::uint16_t>(pcMask | (1U << opt.pitchClass)),
                     soundingCount + 1, openCount, mutedCount, stoppedCount + 1, nextMin, nextMax,
                     nextLowestMidi, nextLowestPc);
            } else if (opt.fret == 0) {
                current[static_cast<std::size_t>(strIdx)] = 0;
                const int nextLowestMidi = opt.midi < lowestMidi ? opt.midi : lowestMidi;
                const int nextLowestPc = opt.midi < lowestMidi ? opt.pitchClass : lowestPc;
                self(self, depth + 1, static_cast<std::uint16_t>(pcMask | (1U << opt.pitchClass)),
                     soundingCount + 1, openCount + 1, mutedCount, stoppedCount, minStopped,
                     maxStopped, nextLowestMidi, nextLowestPc);
            } else {
                current[static_cast<std::size_t>(strIdx)] = -1;
                self(self, depth + 1, pcMask, soundingCount, openCount, mutedCount + 1,
                     stoppedCount, minStopped, maxStopped, lowestMidi, lowestPc);
            }
        }
    };

    dfs(dfs, 0, 0, 0, 0, 0, 0, Tuning::kMaxFret + 1, -1, kNoMidi, -1);

    out.stats.totalRetained = out.candidates.size();
    out.stats.estimatedBytes = estimateStoredBytes(out);
    if (out.stats.workLimitHit || out.stats.candidateLimitHit) {
        out.status = ChordSearchStatus::SearchLimitReached;
    } else if (out.candidates.empty()) {
        out.status = ChordSearchStatus::NoValidShape;
    } else {
        out.status = ChordSearchStatus::Complete;
    }
    return out;
}

ChordSearchPage paginate(const ChordSearchCache::StoredSearch& stored, std::size_t pageOffset,
                         std::size_t requestedPageSize) {
    ChordSearchPage page;
    page.status = stored.status;
    page.filterIssues = stored.filterIssues;
    page.stats = stored.stats;
    page.totalRetained = stored.candidates.size();
    page.pageSize = std::max<std::size_t>(1, requestedPageSize);

    if (pageOffset >= page.totalRetained) {
        page.pageOffset = pageOffset;
        page.nextPageOffset = page.totalRetained;
        page.hasMore = false;
        return page;
    }

    const std::size_t end = std::min(page.totalRetained, pageOffset + page.pageSize);
    page.pageOffset = pageOffset;
    page.candidates.assign(stored.candidates.begin() + static_cast<std::ptrdiff_t>(pageOffset),
                           stored.candidates.begin() + static_cast<std::ptrdiff_t>(end));
    page.nextPageOffset = end;
    page.hasMore = end < page.totalRetained;
    return page;
}

} // namespace

ChordSearchPage searchChordShapes(const ChordSearchRequest& request, std::size_t pageOffset,
                                  ChordSearchCache* cache) {
    const std::vector<FilterValidationIssue> issues = validateChordFilters(
        request.filters, request.tuning.stringCount(), request.capo, request.maxPhysicalFret);
    if (!issues.empty()) {
        ChordSearchPage page;
        page.status = ChordSearchStatus::InvalidFilters;
        page.pageOffset = pageOffset;
        page.pageSize = std::max<std::size_t>(1, request.bounds.pageSize);
        page.filterIssues = issues;
        return page;
    }

    const ChordShapeFilters clipped = clipFiltersToNeck(
        request.filters, request.tuning.stringCount(), request.capo, request.maxPhysicalFret);

    std::vector<int> sortedReserved;
    sortedReserved.reserve(request.reservedStrings.size());
    for (const int s : request.reservedStrings) {
        if (s >= 1 && s <= request.tuning.stringCount()) {
            sortedReserved.push_back(s);
        }
    }
    std::ranges::sort(sortedReserved);
    const auto dup = std::ranges::unique(sortedReserved);
    sortedReserved.erase(dup.begin(), dup.end());

    const std::string key = buildCacheKey(request, clipped, sortedReserved);
    if (cache != nullptr) {
        if (const auto* hit = ChordSearchCacheAccess::find(*cache, key)) {
            return paginate(*hit, pageOffset, request.bounds.pageSize);
        }
    }

    ChordSearchCache::StoredSearch computed = runSearch(request, clipped, sortedReserved);
    ChordSearchPage page = paginate(computed, pageOffset, request.bounds.pageSize);

    if (cache != nullptr && request.bounds.maxCacheBytes > 0 &&
        request.bounds.maxCacheEntries > 0) {
        const std::size_t bytes = computed.stats.estimatedBytes;
        if (bytes <= request.bounds.maxCacheBytes) {
            ChordSearchCacheAccess::store(*cache, key, std::move(computed), bytes);
        }
    }
    return page;
}

ChordSearchPage searchChordShapes(const ResolvedInstrument& instrument, const ChordAnalysis& chord,
                                  const ChordShapeFilters& filters,
                                  std::span<const int> reservedStrings,
                                  const ChordSearchBounds& bounds, std::size_t pageOffset,
                                  SpellingPreference spelling, ChordSearchCache* cache) {
    if (!instrument.supportsHarmony || !instrument.showFrettingControls || !instrument.tuning) {
        ChordSearchPage page;
        page.status = ChordSearchStatus::UnsupportedInstrument;
        page.pageOffset = pageOffset;
        page.pageSize = std::max<std::size_t>(1, bounds.pageSize);
        page.limitation = instrument.limitation.empty()
                              ? std::string("Instrument has no fretted chord shapes.")
                              : instrument.limitation;
        return page;
    }

    ChordSearchRequest request;
    request.chord = chord;
    request.tuning = *instrument.tuning;
    request.capo = instrument.capo;
    request.maxPhysicalFret = instrument.maxPhysicalFret;
    request.filters = filters;
    request.reservedStrings.assign(reservedStrings.begin(), reservedStrings.end());
    request.spelling = spelling;
    request.bounds = bounds;
    return searchChordShapes(request, pageOffset, cache);
}

} // namespace ghostnote::core

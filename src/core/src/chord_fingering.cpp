// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <format>
#include <set>
#include <stdexcept>
#include <vector>

namespace ghostnote::core {

namespace {

struct BarreCandidate {
    int fret = 0;
    int highString = 1;
    int lowString = 1;
    std::vector<int> coveredStrings;
};

struct FingerAssignment {
    std::vector<BarreSpan> barres;
    std::vector<int> stringFinger; // indexed by string - 1
    int fingersUsed = 0;
};

bool isSeparator(char ch) noexcept {
    return ch == '-' || ch == ' ' || ch == ',' || ch == '\t';
}

std::optional<int> parseSingleToken(std::string_view token) {
    if (token == "x" || token == "X") {
        return -1;
    }
    if (token.empty()) {
        return std::nullopt;
    }
    int value = 0;
    const auto* end = token.data() + token.size();
    const auto [ptr, err] = std::from_chars(token.data(), end, value);
    if (err != std::errc{} || ptr != end || value < 0 || value > Tuning::kMaxFret) {
        return std::nullopt;
    }
    return value;
}

bool validBarreRange(std::span<const int> frets, int fret, int highString, int lowString,
                     bool& blockedByOpen) {
    blockedByOpen = false;
    if (highString >= lowString || fret <= 0) {
        return false;
    }
    int countAtFret = 0;
    for (int s = highString; s <= lowString; ++s) {
        const int f = frets[static_cast<std::size_t>(s - 1)];
        if (f == 0) {
            blockedByOpen = true;
            return false;
        }
        if (f > 0 && f < fret) {
            return false;
        }
        if (f == fret) {
            ++countAtFret;
        }
    }
    return countAtFret >= 2;
}

std::vector<BarreCandidate> findBarreCandidates(std::span<const int> frets, int maxStopped,
                                                int maxBarreSpan, bool& anyBlockedByOpen) {
    std::vector<BarreCandidate> candidates;
    anyBlockedByOpen = false;
    const int n = static_cast<int>(frets.size());

    std::set<int> distinctFrets;
    for (int f : frets) {
        if (f > 0) {
            distinctFrets.insert(f);
        }
    }

    for (int f : distinctFrets) {
        if (maxStopped - f > maxBarreSpan) {
            continue;
        }
        std::vector<int> atFret;
        for (int s = 1; s <= n; ++s) {
            if (frets[static_cast<std::size_t>(s - 1)] == f) {
                atFret.push_back(s);
            }
        }
        if (atFret.size() < 2) {
            continue;
        }
        for (std::size_t i = 0; i < atFret.size(); ++i) {
            for (std::size_t j = atFret.size() - 1; j > i; --j) {
                bool blockedOpen = false;
                if (validBarreRange(frets, f, atFret[i], atFret[j], blockedOpen)) {
                    std::vector<int> covered;
                    for (std::size_t k = i; k <= j; ++k) {
                        covered.push_back(atFret[k]);
                    }
                    candidates.push_back(BarreCandidate{
                        .fret = f,
                        .highString = atFret[i],
                        .lowString = atFret[j],
                        .coveredStrings = std::move(covered),
                    });
                } else if (blockedOpen) {
                    anyBlockedByOpen = true;
                }
            }
        }
    }
    // Prefer lower fret, then covering more strings.
    std::ranges::sort(candidates, [](const BarreCandidate& a, const BarreCandidate& b) {
        if (a.fret != b.fret) {
            return a.fret < b.fret;
        }
        return a.coveredStrings.size() > b.coveredStrings.size();
    });
    return candidates;
}

std::optional<FingerAssignment> tryAssignWithBarres(std::span<const int> frets,
                                                    std::span<const BarreCandidate> chosen,
                                                    int maxFingers) {
    const int n = static_cast<int>(frets.size());
    std::array<bool, Tuning::kMaxStrings> covered{};
    for (const BarreCandidate& c : chosen) {
        for (int s : c.coveredStrings) {
            if (covered[static_cast<std::size_t>(s - 1)]) {
                return std::nullopt;
            }
            covered[static_cast<std::size_t>(s - 1)] = true;
        }
    }

    struct Group {
        int fret = 0;
        int sortString = 0;
        bool isBarre = false;
        std::size_t barreIndex = 0;
        std::vector<int> strings;
    };

    std::vector<Group> groups;
    for (std::size_t bi = 0; bi < chosen.size(); ++bi) {
        groups.push_back(Group{
            .fret = chosen[bi].fret,
            .sortString = chosen[bi].lowString,
            .isBarre = true,
            .barreIndex = bi,
            .strings = chosen[bi].coveredStrings,
        });
    }
    for (int s = 1; s <= n; ++s) {
        const int f = frets[static_cast<std::size_t>(s - 1)];
        if (f > 0 && !covered[static_cast<std::size_t>(s - 1)]) {
            groups.push_back(Group{
                .fret = f,
                .sortString = s,
                .isBarre = false,
                .barreIndex = 0,
                .strings = {s},
            });
        }
    }

    if (static_cast<int>(groups.size()) > maxFingers) {
        return std::nullopt;
    }

    std::ranges::sort(groups, [](const Group& a, const Group& b) {
        if (a.fret != b.fret) {
            return a.fret < b.fret;
        }
        return a.sortString > b.sortString;
    });

    FingerAssignment assignment;
    assignment.stringFinger.assign(static_cast<std::size_t>(n), 0);
    assignment.fingersUsed = static_cast<int>(groups.size());
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const int finger = static_cast<int>(i + 1);
        for (int s : groups[i].strings) {
            assignment.stringFinger[static_cast<std::size_t>(s - 1)] = finger;
        }
        if (groups[i].isBarre) {
            const BarreCandidate& b = chosen[groups[i].barreIndex];
            assignment.barres.push_back(BarreSpan{
                .finger = finger,
                .fret = b.fret,
                .highString = b.highString,
                .lowString = b.lowString,
            });
        }
    }
    return assignment;
}

} // namespace

std::optional<std::vector<int>> parseFretShape(std::string_view text, int stringCount) {
    if (stringCount < 1 || stringCount > Tuning::kMaxStrings || text.empty()) {
        return std::nullopt;
    }

    bool hasSeparators = false;
    for (char ch : text) {
        if (isSeparator(ch)) {
            hasSeparators = true;
            break;
        }
    }

    std::vector<int> lowToHigh;
    if (hasSeparators) {
        std::size_t i = 0;
        while (i < text.size()) {
            while (i < text.size() && isSeparator(text[i])) {
                ++i;
            }
            if (i >= text.size()) {
                break;
            }
            std::size_t j = i;
            while (j < text.size() && !isSeparator(text[j])) {
                ++j;
            }
            const auto parsed = parseSingleToken(text.substr(i, j - i));
            if (!parsed) {
                return std::nullopt;
            }
            lowToHigh.push_back(*parsed);
            i = j;
        }
    } else {
        if (static_cast<int>(text.size()) != stringCount) {
            return std::nullopt;
        }
        for (char ch : text) {
            if (ch == 'x' || ch == 'X') {
                lowToHigh.push_back(-1);
            } else if (ch >= '0' && ch <= '9') {
                lowToHigh.push_back(ch - '0');
            } else {
                return std::nullopt;
            }
        }
    }

    if (static_cast<int>(lowToHigh.size()) != stringCount) {
        return std::nullopt;
    }
    std::ranges::reverse(lowToHigh); // return string 1 (highest) first
    return lowToHigh;
}

std::vector<int> reservedStringsAt(const Song& song, std::size_t track, std::size_t staff,
                                   std::size_t measure, Fraction offset, std::size_t activeVoice) {
    const Track& targetTrack = song.track(track);
    const Staff& targetStaff = targetTrack.staff(staff);
    if (measure >= song.measureCount()) {
        throw std::out_of_range("reservedStringsAt: measure out of range");
    }
    if (activeVoice >= Measure::kMaxVoices) {
        throw std::out_of_range("reservedStringsAt: activeVoice out of range");
    }

    const Measure& m = targetStaff.measure(measure);
    std::set<int> reserved;

    for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
        const Voice& voice = m.voices[v];
        Fraction cursor(0);
        for (const Beat& beat : voice.beats) {
            const Fraction len = beat.duration.length();
            const Fraction beatEnd = cursor + len;
            if (cursor <= offset && offset < beatEnd) {
                for (const Note& note : beat.notes) {
                    if (!note.position) {
                        continue;
                    }
                    if (v != activeVoice || note.effects.tiedFromPrevious) {
                        reserved.insert(note.position->string);
                    }
                }
            }
            cursor = beatEnd;
        }
    }

    return std::vector<int>(reserved.begin(), reserved.end());
}

FingeringValidation validateChordFingering(const Tuning& tuning, std::span<const int> relativeFrets,
                                           int capo, const HandLimits& limits,
                                           std::span<const int> reservedStrings,
                                           const ChordAnalysis* chord,
                                           SpellingPreference spelling) {
    FingeringValidation result;
    result.assumedLimits = limits;

    const int stringCount = tuning.stringCount();
    if (static_cast<int>(relativeFrets.size()) != stringCount) {
        result.rejections.push_back(FingeringRejection{
            .code = "string-count-mismatch",
            .message = std::format("Expected {} strings for tuning, got {}.", stringCount,
                                   relativeFrets.size()),
        });
        return result;
    }

    if (limits.maxFingers < 1 || limits.maxFingers > 4 || limits.maxSpan < 0 || capo < 0) {
        result.rejections.push_back(FingeringRejection{
            .code = "invalid-limits",
            .message = "Hand limits or capo are out of valid range.",
        });
        return result;
    }

    const int neckMax = std::min(limits.maxFret, Tuning::kMaxFret);
    std::set<int> reservedSet(reservedStrings.begin(), reservedStrings.end());

    result.strings.reserve(static_cast<std::size_t>(stringCount));
    int minStopped = Tuning::kMaxFret + 1;
    int maxStopped = -1;
    int stoppedCount = 0;
    int soundingCount = 0;
    std::optional<int> lowestMidi;
    std::array<bool, kSemitonesPerOctave> soundingPitchClasses{};

    bool anyOutOfRange = false;
    bool anyReservedConflict = false;

    for (int s = 1; s <= stringCount; ++s) {
        const int fret = relativeFrets[static_cast<std::size_t>(s - 1)];
        StringFingering entry;
        entry.string = s;
        entry.fret = fret;

        if (fret >= 0) {
            ++soundingCount;
            if (reservedSet.contains(s)) {
                anyReservedConflict = true;
            }
            if (capo + fret > neckMax) {
                anyOutOfRange = true;
            } else {
                const int openMidi = tuning.openString(s).midiNumber();
                const int midi = openMidi + capo + fret;
                if (!isMidi(midi)) {
                    anyOutOfRange = true;
                } else {
                    entry.midi = midi;
                    entry.pitch = Pitch::fromMidi(midi, spelling);
                    soundingPitchClasses[static_cast<std::size_t>(midi % kSemitonesPerOctave)] =
                        true;
                    if (!lowestMidi || midi < *lowestMidi) {
                        lowestMidi = midi;
                    }
                }
            }
            if (fret > 0) {
                ++stoppedCount;
                minStopped = std::min(minStopped, fret);
                maxStopped = std::max(maxStopped, fret);
            }
        }
        result.strings.push_back(std::move(entry));
    }

    if (anyReservedConflict) {
        result.rejections.push_back(FingeringRejection{
            .code = "reserved-string-conflict",
            .message = "Shape uses a string already held by a tie or another voice.",
        });
    }
    if (anyOutOfRange) {
        result.rejections.push_back(FingeringRejection{
            .code = "fret-out-of-range",
            .message = std::format("Fret exceeds neck limit {} (capo {}).", neckMax, capo),
        });
    }
    if (soundingCount == 0) {
        result.rejections.push_back(FingeringRejection{
            .code = "no-sounding-notes",
            .message = "At least one string must sound.",
        });
    }

    if (stoppedCount > 0) {
        result.stoppedSpan = maxStopped - minStopped;
        if (result.stoppedSpan > limits.maxSpan) {
            result.rejections.push_back(FingeringRejection{
                .code = "impossible-stretch",
                .message = std::format("Stopped fret span {} exceeds limit {}.", result.stoppedSpan,
                                       limits.maxSpan),
            });
        }

        if (stoppedCount <= limits.maxFingers) {
            const auto assigned = tryAssignWithBarres(relativeFrets, {}, limits.maxFingers);
            if (assigned) {
                result.fingersUsed = assigned->fingersUsed;
                for (int s = 1; s <= stringCount; ++s) {
                    result.strings[static_cast<std::size_t>(s - 1)].finger =
                        assigned->stringFinger[static_cast<std::size_t>(s - 1)];
                }
            }
        } else if (!limits.allowBarres) {
            result.rejections.push_back(FingeringRejection{
                .code = "too-many-fingers",
                .message = std::format("{} stopped notes exceed {} fingers with barres disabled.",
                                       stoppedCount, limits.maxFingers),
            });
        } else {
            bool blockedByOpen = false;
            const auto candidates =
                findBarreCandidates(relativeFrets, maxStopped, limits.maxBarreSpan, blockedByOpen);
            std::optional<FingerAssignment> best;
            for (const BarreCandidate& b1 : candidates) {
                const std::array<BarreCandidate, 1> one{b1};
                if (auto found = tryAssignWithBarres(relativeFrets, one, limits.maxFingers)) {
                    if (!best || found->fingersUsed < best->fingersUsed) {
                        best = std::move(found);
                    }
                }
            }
            if (!best) {
                for (std::size_t i = 0; i < candidates.size(); ++i) {
                    for (std::size_t j = i + 1; j < candidates.size(); ++j) {
                        if (candidates[i].fret == candidates[j].fret) {
                            continue;
                        }
                        const std::array<BarreCandidate, 2> two{candidates[i], candidates[j]};
                        if (auto found =
                                tryAssignWithBarres(relativeFrets, two, limits.maxFingers)) {
                            if (!best || found->fingersUsed < best->fingersUsed) {
                                best = std::move(found);
                            }
                        }
                    }
                }
            }

            if (best) {
                result.fingersUsed = best->fingersUsed;
                result.barres = std::move(best->barres);
                for (int s = 1; s <= stringCount; ++s) {
                    result.strings[static_cast<std::size_t>(s - 1)].finger =
                        best->stringFinger[static_cast<std::size_t>(s - 1)];
                }
            } else if (blockedByOpen) {
                result.rejections.push_back(FingeringRejection{
                    .code = "barre-obstructs-open-string",
                    .message = "A barre needed for this shape would block an open string.",
                });
            } else {
                result.rejections.push_back(FingeringRejection{
                    .code = "too-many-fingers",
                    .message = std::format("{} stopped notes cannot be covered within {} fingers.",
                                           stoppedCount, limits.maxFingers),
                });
            }
        }
    }

    if (chord != nullptr && soundingCount > 0 && !anyOutOfRange) {
        for (const ChordTone& tone : chord->tones) {
            if (tone.required && !soundingPitchClasses[static_cast<std::size_t>(tone.pitchClass)]) {
                result.rejections.push_back(FingeringRejection{
                    .code = "missing-required-tone",
                    .message = std::format("Missing required chord tone {} ({}).",
                                           tone.pitch.toString(), tone.interval.toString()),
                });
                break;
            }
        }
        if (chord->description.bass && lowestMidi) {
            const int expectedBassPc =
                Pitch(chord->bassPitch.step, chord->bassPitch.alter, 4).midiNumber() %
                kSemitonesPerOctave;
            if ((*lowestMidi % kSemitonesPerOctave) != expectedBassPc) {
                result.rejections.push_back(FingeringRejection{
                    .code = "wrong-bass",
                    .message = std::format("Lowest sounding note does not match slash bass {}.",
                                           chord->bassPitch.toString()),
                });
            }
        }
    }

    result.playable = result.rejections.empty();
    return result;
}

} // namespace ghostnote::core

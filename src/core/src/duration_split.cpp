// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/duration_split.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

constexpr std::array kNoteValues{
    NoteValue::DoubleWhole,  NoteValue::Whole,       NoteValue::Half,
    NoteValue::Quarter,      NoteValue::Eighth,      NoteValue::Sixteenth,
    NoteValue::ThirtySecond, NoteValue::SixtyFourth, NoteValue::HundredTwentyEighth,
};

// All non-tuplet durations (36 entries), ordered strictly descending by length.
const std::vector<Duration>& binaryCandidates() {
    static const std::vector<Duration> kCandidates = [] {
        std::vector<Duration> out;
        out.reserve(kNoteValues.size() * (Duration::kMaxDots + 1));
        for (const NoteValue value : kNoteValues) {
            for (int dots = Duration::kMaxDots; dots >= 0; --dots) {
                out.emplace_back(value, dots);
            }
        }
        std::ranges::sort(
            out, [](const Duration& a, const Duration& b) { return a.length() > b.length(); });
        return out;
    }();
    return kCandidates;
}

bool isPowerOfTwo(std::int64_t value) noexcept {
    return value > 0 && (value & (value - 1)) == 0;
}

std::int64_t oddPart(std::int64_t value) noexcept {
    while (value > 0 && (value & 1) == 0) {
        value >>= 1;
    }
    return value;
}

int largestPowerOfTwoBelow(int value) noexcept {
    int p = 1;
    while (p * 2 < value) {
        p *= 2;
    }
    return p;
}

// Solves binary fractions whose denominator is in {256, 512, 1024} by clearing
// denominators above 128 one layer at a time (1024 -> 512 -> 256 -> <=128), then
// finishing greedily on the 1/128 grid.
bool solveBinaryLayer(Fraction rem, std::vector<Duration>& out) {
    if (rem.isZero()) {
        return true;
    }
    const std::int64_t den = rem.denominator();
    if (!isPowerOfTwo(den) || den > 1024) {
        return false;
    }
    if (den <= 128) {
        for (const Duration& cand : binaryCandidates()) {
            const Fraction len = cand.length();
            if (len.denominator() > 128) {
                continue;
            }
            while (len <= rem) {
                out.push_back(cand);
                rem -= len;
            }
            if (rem.isZero()) {
                return true;
            }
        }
        return rem.isZero();
    }
    for (const Duration& cand : binaryCandidates()) {
        const Fraction len = cand.length();
        if (len.denominator() != den || len > rem) {
            continue;
        }
        std::vector<Duration> branch;
        if (solveBinaryLayer(rem - len, branch)) {
            out.push_back(cand);
            out.insert(out.end(), branch.begin(), branch.end());
            return true;
        }
    }
    return false;
}

std::vector<Duration> splitBinary(Fraction length) {
    if (length <= Fraction(0)) {
        return {};
    }
    if (!isPowerOfTwo(length.denominator())) {
        return {};
    }
    std::vector<Duration> prefix;
    const Duration doubleWhole(NoteValue::DoubleWhole);
    while (length > Fraction(15, 4)) {
        prefix.push_back(doubleWhole);
        length -= doubleWhole.length();
    }
    std::vector<Duration> tail;
    if (!solveBinaryLayer(length, tail)) {
        return {};
    }
    prefix.insert(prefix.end(), tail.begin(), tail.end());
    std::ranges::sort(prefix,
                      [](const Duration& a, const Duration& b) { return a.length() > b.length(); });
    return prefix;
}

std::vector<Duration> applyTuplet(const std::vector<Duration>& base, Tuplet tuplet) {
    std::vector<Duration> out;
    out.reserve(base.size());
    for (const Duration& d : base) {
        out.emplace_back(d.value(), d.dots(), tuplet);
    }
    return out;
}

std::vector<Tuplet> candidateTupletsFor(std::int64_t odd,
                                        const std::optional<Duration>& preferred) {
    std::vector<Tuplet> tuplets;
    const auto add = [&](int actual, int normal) {
        if (actual >= 1 && normal >= 1 && actual <= Tuplet::kMaxCount &&
            normal <= Tuplet::kMaxCount) {
            const Tuplet t(actual, normal);
            if (!t.isNone() && !std::ranges::contains(tuplets, t)) {
                tuplets.push_back(t);
            }
        }
    };
    if (preferred && !preferred->tuplet().isNone()) {
        add(preferred->tuplet().actual(), preferred->tuplet().normal());
    }
    if (odd >= 3 && odd <= Tuplet::kMaxCount) {
        add(static_cast<int>(odd), largestPowerOfTwoBelow(static_cast<int>(odd)));
    }
    for (const auto& [actual, normal] :
         std::array<std::pair<int, int>, 5>{{{3, 2}, {5, 4}, {7, 4}, {9, 8}, {6, 4}}}) {
        add(actual, normal);
    }
    return tuplets;
}

// Single tuplet duration matching `length` (up to `maxDots` dots).
std::optional<Duration> singleTupletDuration(const Fraction& length,
                                             const std::vector<Tuplet>& tuplets, int maxDots) {
    for (const Tuplet& tuplet : tuplets) {
        const Fraction scaled = length / tuplet.ratio();
        if (!isPowerOfTwo(scaled.denominator()) || scaled.denominator() > 1024) {
            continue;
        }
        const std::vector<Duration> parts = splitBinary(scaled);
        if (parts.size() == 1 && parts.front().dots() <= maxDots) {
            return Duration(parts.front().value(), parts.front().dots(), tuplet);
        }
    }
    return std::nullopt;
}

// Decomposes an arbitrary fraction whose odd denominator factor may exceed 64
// by stripping one prime-power factor <= 64 at a time.
bool decomposeMixedTuplets(Fraction rem, const std::optional<Duration>& preferred,
                           std::vector<Duration>& out, int depth) {
    if (rem.isZero()) {
        return true;
    }
    if (depth <= 0) {
        return false;
    }
    if (const std::vector<Duration> binary = splitBinary(rem); !binary.empty()) {
        out.insert(out.end(), binary.begin(), binary.end());
        return true;
    }
    const std::int64_t odd = oddPart(rem.denominator());
    const std::vector<Tuplet> tuplets = candidateTupletsFor(odd, preferred);
    if (const std::optional<Duration> one =
            singleTupletDuration(rem, tuplets, Duration::kMaxDots)) {
        out.push_back(*one);
        return true;
    }
    // Extract a plain power-of-2 duration when that leaves a clean tuplet.
    for (const NoteValue value : kNoteValues) {
        const Duration plain(value);
        const Fraction plainLen = plain.length();
        if (plainLen >= rem) {
            continue;
        }
        const Fraction rest = rem - plainLen;
        const std::vector<Tuplet> restTuplets =
            candidateTupletsFor(oddPart(rest.denominator()), preferred);
        if (const std::optional<Duration> single = singleTupletDuration(rest, restTuplets, 1)) {
            out.push_back(plain);
            out.push_back(*single);
            return true;
        }
    }
    // Fall back to peeling a single tuplet unit that reduces `odd` or fits inside
    // a single candidate tuplet family.
    for (const Tuplet& tuplet : tuplets) {
        const Fraction scaled = rem / tuplet.ratio();
        if (const std::vector<Duration> base = splitBinary(scaled); !base.empty()) {
            const std::vector<Duration> mapped = applyTuplet(base, tuplet);
            out.insert(out.end(), mapped.begin(), mapped.end());
            return true;
        }
    }
    // Mixed tuplet sum (e.g. 1/12 + 1/20 + 1/28): find a factor p <= 64 of `odd`
    // and subtract a valid Duration whose odd denominator is p, cancelling p.
    for (int p = 3; p <= Tuplet::kMaxCount; ++p) {
        if (odd % p != 0) {
            continue;
        }
        const Tuplet tuplet(p, largestPowerOfTwoBelow(p));
        for (const NoteValue value : kNoteValues) {
            const Duration cand(value, 0, tuplet);
            const Fraction candLen = cand.length();
            if (candLen >= rem) {
                continue;
            }
            const Fraction next = rem - candLen;
            if (oddPart(next.denominator()) < odd) {
                std::vector<Duration> sub;
                if (decomposeMixedTuplets(next, preferred, sub, depth - 1)) {
                    out.push_back(cand);
                    out.insert(out.end(), sub.begin(), sub.end());
                    return true;
                }
            }
        }
    }
    // Last resort: peel largest plain durations down until tuplet remainder solves.
    for (const NoteValue value : kNoteValues) {
        const Duration plain(value);
        const Fraction plainLen = plain.length();
        if (plainLen < rem) {
            std::vector<Duration> sub;
            if (decomposeMixedTuplets(rem - plainLen, preferred, sub, depth - 1)) {
                out.push_back(plain);
                out.insert(out.end(), sub.begin(), sub.end());
                return true;
            }
        }
    }
    return false;
}

bool sumEquals(const std::vector<Duration>& durations, const Fraction& expected) {
    Fraction total;
    for (const Duration& d : durations) {
        total += d.length();
    }
    return total == expected;
}

} // namespace

std::vector<Duration> splitIntoPlainDurations(const Fraction& length) {
    return splitBinary(length);
}

std::vector<Duration> splitIntoDurations(const Fraction& length,
                                         std::optional<Duration> preferred) {
    if (length <= Fraction(0)) {
        return {};
    }
    if (preferred && preferred->length() == length) {
        return {*preferred};
    }
    if (std::vector<Duration> plain = splitBinary(length); !plain.empty()) {
        return plain;
    }
    std::vector<Duration> out;
    if (!decomposeMixedTuplets(length, preferred, out, 8) || !sumEquals(out, length)) {
        return {};
    }
    return out;
}

} // namespace ghostnote::core

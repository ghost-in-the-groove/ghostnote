// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <compare>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>

namespace ghostnote::core {

/// Exact rational number. Durations and time positions are Fractions of a whole
/// note, so tuplets never accumulate rounding error.
///
/// Always normalised: lowest terms and a positive denominator, so equal values
/// have equal representations. A 16-byte value type with no allocation; every
/// operation except toString() is constexpr.
class Fraction {
public:
    constexpr Fraction() noexcept = default;

    /// Implicit from integers so `Fraction x = 1;` reads naturally.
    /// Throws std::invalid_argument when `denominator` is zero and
    /// std::overflow_error when the reduced value overflows int64_t.
    constexpr Fraction(std::int64_t numerator,
                       std::int64_t denominator = 1) // NOLINT(google-explicit-constructor)
        : num_(numerator), den_(denominator) {
        if (den_ == 0) {
            throw std::invalid_argument("Fraction: zero denominator");
        }
        if (den_ == 1) {
            return;
        }
        normalise();
    }

    [[nodiscard]] constexpr std::int64_t numerator() const noexcept { return num_; }
    [[nodiscard]] constexpr std::int64_t denominator() const noexcept { return den_; }
    [[nodiscard]] constexpr bool isZero() const noexcept { return num_ == 0; }
    [[nodiscard]] constexpr double toDouble() const noexcept {
        return static_cast<double>(num_) / static_cast<double>(den_);
    }

    /// "3/8", "-1/4", or "2" for whole numbers.
    [[nodiscard]] std::string toString() const;

    [[nodiscard]] constexpr Fraction operator-() const {
        if (num_ == std::numeric_limits<std::int64_t>::min()) {
            throw std::overflow_error("Fraction: negation overflow");
        }
        return Fraction(NormalisedTag{}, -num_, den_);
    }

    friend constexpr Fraction operator+(const Fraction& a, const Fraction& b) {
        return addSub(a, b, false);
    }

    friend constexpr Fraction operator-(const Fraction& a, const Fraction& b) {
        return addSub(a, b, true);
    }

    friend constexpr Fraction operator*(const Fraction& a, const Fraction& b) {
        if (a.num_ == 0 || b.num_ == 0) {
            return {};
        }
        if (fitsCrossProduct(a) && fitsCrossProduct(b)) {
            const std::int64_t g1 = std::gcd(a.num_, b.den_);
            const std::int64_t g2 = std::gcd(b.num_, a.den_);
            return Fraction(NormalisedTag{}, (a.num_ / g1) * (b.num_ / g2),
                            (a.den_ / g2) * (b.den_ / g1));
        }
        return multiplyUnsigned((a.num_ < 0) != (b.num_ < 0), absU64(a.num_),
                                static_cast<std::uint64_t>(a.den_), absU64(b.num_),
                                static_cast<std::uint64_t>(b.den_));
    }

    /// Throws std::domain_error when `b` is zero.
    friend constexpr Fraction operator/(const Fraction& a, const Fraction& b) {
        if (b.num_ == 0) {
            throw std::domain_error("Fraction: division by zero");
        }
        if (a.num_ == 0) {
            return {};
        }
        if (fitsCrossProduct(a) && fitsCrossProduct(b)) {
            const std::int64_t bSign = b.num_ < 0 ? -1 : 1;
            const std::int64_t bAbs = bSign * b.num_;
            const std::int64_t g1 = std::gcd(a.num_, bAbs);
            const std::int64_t g2 = std::gcd(b.den_, a.den_);
            return Fraction(NormalisedTag{}, (a.num_ / g1) * bSign * (b.den_ / g2),
                            (a.den_ / g2) * (bAbs / g1));
        }
        return multiplyUnsigned((a.num_ < 0) != (b.num_ < 0), absU64(a.num_),
                                static_cast<std::uint64_t>(a.den_),
                                static_cast<std::uint64_t>(b.den_), absU64(b.num_));
    }

    constexpr Fraction& operator+=(const Fraction& other) { return *this = *this + other; }
    constexpr Fraction& operator-=(const Fraction& other) { return *this = *this - other; }
    constexpr Fraction& operator*=(const Fraction& other) { return *this = *this * other; }
    constexpr Fraction& operator/=(const Fraction& other) { return *this = *this / other; }

    friend constexpr bool operator==(const Fraction&, const Fraction&) noexcept = default;

    friend constexpr std::strong_ordering operator<=>(const Fraction& a,
                                                      const Fraction& b) noexcept {
        // Denominators are positive, so cross-multiplication keeps the order;
        // terms under 2^31, every musical value, give products that fit.
        if (fitsCrossProduct(a) && fitsCrossProduct(b)) {
            return a.num_ * b.den_ <=> b.num_ * a.den_;
        }
        return compareLarge(a.num_, a.den_, b.num_, b.den_);
    }

private:
    struct NormalisedTag {};

    struct Uint128 {
        std::uint64_t hi = 0;
        std::uint64_t lo = 0;
    };

    struct DivMod128 {
        Uint128 quot;
        std::uint64_t rem = 0;
    };

    constexpr Fraction(NormalisedTag, std::int64_t numerator, std::int64_t denominator) noexcept
        : num_(numerator), den_(denominator) {}

    [[nodiscard]] static constexpr bool fitsCrossProduct(const Fraction& f) noexcept {
        constexpr std::int64_t kLimit = std::int64_t{1} << 31;
        return f.num_ > -kLimit && f.num_ < kLimit && f.den_ < kLimit;
    }

    [[nodiscard]] static constexpr std::uint64_t absU64(std::int64_t value) noexcept {
        if (value < 0) {
            return std::uint64_t{0} - static_cast<std::uint64_t>(value);
        }
        return static_cast<std::uint64_t>(value);
    }

    [[nodiscard]] static constexpr std::int64_t signedFromMagnitude(bool negative,
                                                                    std::uint64_t mag) {
        constexpr auto kMaxI64 =
            static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
        if (!negative) {
            if (mag > kMaxI64) {
                throw std::overflow_error("Fraction: numerator overflow");
            }
            return static_cast<std::int64_t>(mag);
        }
        if (mag > kMaxI64 + 1) {
            throw std::overflow_error("Fraction: numerator overflow");
        }
        if (mag == kMaxI64 + 1) {
            return std::numeric_limits<std::int64_t>::min();
        }
        return -static_cast<std::int64_t>(mag);
    }

    [[nodiscard]] static constexpr Uint128 mulU64(std::uint64_t a, std::uint64_t b) noexcept {
        const std::uint64_t aLo = a & 0xFFFF'FFFFU;
        const std::uint64_t aHi = a >> 32U;
        const std::uint64_t bLo = b & 0xFFFF'FFFFU;
        const std::uint64_t bHi = b >> 32U;

        const std::uint64_t p0 = aLo * bLo;
        const std::uint64_t p1 = aLo * bHi;
        const std::uint64_t p2 = aHi * bLo;
        const std::uint64_t p3 = aHi * bHi;

        const std::uint64_t mid = (p0 >> 32U) + (p1 & 0xFFFF'FFFFU) + (p2 & 0xFFFF'FFFFU);
        const std::uint64_t lo = (p0 & 0xFFFF'FFFFU) | (mid << 32U);
        const std::uint64_t hi = p3 + (p1 >> 32U) + (p2 >> 32U) + (mid >> 32U);
        return {hi, lo};
    }

    [[nodiscard]] static constexpr bool lessU128(Uint128 a, Uint128 b) noexcept {
        return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo;
    }

    [[nodiscard]] static constexpr Uint128 addU128(Uint128 a, Uint128 b) noexcept {
        const std::uint64_t lo = a.lo + b.lo;
        const std::uint64_t carry = lo < a.lo ? std::uint64_t{1} : std::uint64_t{0};
        return {a.hi + b.hi + carry, lo};
    }

    [[nodiscard]] static constexpr Uint128 subU128(Uint128 a, Uint128 b) noexcept {
        const std::uint64_t borrow = a.lo < b.lo ? std::uint64_t{1} : std::uint64_t{0};
        return {a.hi - b.hi - borrow, a.lo - b.lo};
    }

    [[nodiscard]] static constexpr DivMod128 divModU128byU64(Uint128 n, std::uint64_t d) noexcept {
        // Callers pass 1 <= d <= INT64_MAX so `rem < d < 2^63` and `(rem << 1U)` never overflows.
        Uint128 q{};
        q.hi = n.hi / d;
        std::uint64_t rem = n.hi % d;
        for (int bit = 63; bit >= 0; --bit) {
            rem = (rem << 1U) | ((n.lo >> static_cast<unsigned>(bit)) & 1U);
            if (rem >= d) {
                rem -= d;
                q.lo |= std::uint64_t{1} << static_cast<unsigned>(bit);
            }
        }
        return {q, rem};
    }

    [[nodiscard]] static constexpr Fraction addSub(const Fraction& a, const Fraction& b,
                                                   bool subtract) {
        if (a.num_ == 0) {
            return subtract ? -b : b;
        }
        if (b.num_ == 0) {
            return a;
        }
        // When every term fits below 2^31, cross-products and their sum stay under 2^63.
        if (fitsCrossProduct(a) && fitsCrossProduct(b)) {
            const std::int64_t g = std::gcd(a.den_, b.den_);
            const std::int64_t da = a.den_ / g;
            const std::int64_t db = b.den_ / g;
            const std::int64_t bNum = subtract ? -b.num_ : b.num_;
            const std::int64_t num = a.num_ * db + bNum * da;
            if (num == 0) {
                return {};
            }
            if (g == 1) {
                return Fraction(NormalisedTag{}, num, da * b.den_);
            }
            const std::int64_t k = std::gcd(num, g);
            return Fraction(NormalisedTag{}, num / k, da * (b.den_ / k));
        }
        return addSubSlow(a, b, subtract);
    }

    [[nodiscard]] static constexpr Fraction addSubSlow(const Fraction& a, const Fraction& b,
                                                       bool subtract) {

        const std::uint64_t an = absU64(a.num_);
        const std::uint64_t bn = absU64(b.num_);
        const std::uint64_t ad = static_cast<std::uint64_t>(a.den_);
        const std::uint64_t bd = static_cast<std::uint64_t>(b.den_);
        const std::uint64_t g = std::gcd(ad, bd);
        const std::uint64_t da = ad / g;
        const std::uint64_t db = bd / g;

        const Uint128 termA = mulU64(an, db);
        const Uint128 termB = mulU64(bn, da);
        const bool aNeg = a.num_ < 0;
        const bool bNeg = subtract ? (b.num_ > 0) : (b.num_ < 0);

        bool resNeg = false;
        Uint128 mag{};
        if (aNeg == bNeg) {
            resNeg = aNeg;
            mag = addU128(termA, termB);
        } else if (lessU128(termA, termB)) {
            resNeg = bNeg;
            mag = subU128(termB, termA);
        } else {
            resNeg = aNeg;
            mag = subU128(termA, termB);
        }
        if (mag.hi == 0 && mag.lo == 0) {
            return {};
        }

        std::uint64_t denB = bd;
        if (g > 1) {
            const std::uint64_t rem = divModU128byU64(mag, g).rem;
            const std::uint64_t k = std::gcd(g, rem);
            if (k > 1) {
                mag = divModU128byU64(mag, k).quot;
                denB /= k;
            }
        }
        constexpr auto kMaxI64 =
            static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
        if (da > kMaxI64 / denB) {
            throw std::overflow_error("Fraction: denominator overflow");
        }
        if (mag.hi != 0) {
            throw std::overflow_error("Fraction: numerator overflow");
        }
        return Fraction(NormalisedTag{}, signedFromMagnitude(resNeg, mag.lo),
                        static_cast<std::int64_t>(da * denB));
    }

    [[nodiscard]] static constexpr Fraction multiplyUnsigned(bool negative, std::uint64_t an,
                                                             std::uint64_t ad, std::uint64_t bn,
                                                             std::uint64_t bd) {
        if (an == 0 || bn == 0) {
            return {};
        }
        const std::uint64_t g1 = std::gcd(an, bd);
        const std::uint64_t g2 = std::gcd(bn, ad);
        const std::uint64_t n1 = an / g1;
        const std::uint64_t d2 = bd / g1;
        const std::uint64_t n2 = bn / g2;
        const std::uint64_t d1 = ad / g2;

        constexpr auto kMaxI64 =
            static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
        if (d1 > kMaxI64 / d2) {
            throw std::overflow_error("Fraction: denominator overflow");
        }
        const std::uint64_t numMax = negative ? (kMaxI64 + 1) : kMaxI64;
        if (n1 > numMax / n2) {
            throw std::overflow_error("Fraction: numerator overflow");
        }
        return Fraction(NormalisedTag{}, signedFromMagnitude(negative, n1 * n2),
                        static_cast<std::int64_t>(d1 * d2));
    }

    // Orders a/b and c/d (positive denominators) without multiplying, so
    // terms near the 64-bit limit (a damaged file's) never overflow: compare
    // the whole parts, then the remainders, whose order flips once inverted.
    [[nodiscard]] static constexpr std::strong_ordering
    compareLarge(std::int64_t a, std::int64_t b, std::int64_t c, std::int64_t d) noexcept {
        bool flipped = false;
        for (;;) {
            // Floored division: a remainder in [0, b).
            std::int64_t wholeAb = a / b;
            std::int64_t restAb = a % b;
            if (restAb < 0) {
                --wholeAb;
                restAb += b;
            }
            std::int64_t wholeCd = c / d;
            std::int64_t restCd = c % d;
            if (restCd < 0) {
                --wholeCd;
                restCd += d;
            }
            std::strong_ordering order = wholeAb <=> wholeCd;
            if (order == 0 && (restAb == 0 || restCd == 0)) {
                order = restAb <=> restCd; // 0 is below any other remainder
            }
            if (order != 0 || restAb == 0) {
                return flipped ? 0 <=> order : order;
            }
            // restAb/b against restCd/d is d/restCd against b/restAb.
            const std::int64_t nextB = restAb;
            const std::int64_t nextD = restCd;
            a = b;
            b = nextB;
            c = d;
            d = nextD;
            flipped = !flipped;
        }
    }

    constexpr void normalise() {
        if (num_ == 0) {
            den_ = 1;
            return;
        }
        constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
        if (num_ != kMin && den_ != kMin) {
            if (den_ < 0) {
                num_ = -num_;
                den_ = -den_;
            }
            const std::int64_t g = std::gcd(num_, den_);
            num_ /= g;
            den_ /= g;
            return;
        }
        normaliseExtreme();
    }

    constexpr void normaliseExtreme() {
        const bool negative = (num_ < 0) != (den_ < 0);
        const std::uint64_t uNum = absU64(num_);
        const std::uint64_t uDen = absU64(den_);
        const std::uint64_t g = std::gcd(uNum, uDen);
        const std::uint64_t rn = uNum / g;
        const std::uint64_t rd = uDen / g;
        constexpr auto kMaxI64 =
            static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
        if (rd > kMaxI64) {
            throw std::overflow_error("Fraction: denominator overflow");
        }
        num_ = signedFromMagnitude(negative, rn);
        den_ = static_cast<std::int64_t>(rd);
    }

    std::int64_t num_ = 0;
    std::int64_t den_ = 1;
};

} // namespace ghostnote::core

// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/asset.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

// SHA-256 as FIPS 180-4 publishes it: the first 32 bits of the fractional
// parts of the cube roots of the first 64 primes, and of the square roots of
// the first 8.
constexpr std::array<std::uint32_t, 64> kRounds{
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
constexpr std::array<std::uint32_t, 8> kStart{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                              0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

// One 64-byte block into `state`.
void compress(std::array<std::uint32_t, 8>& state, const std::uint8_t* block) noexcept {
    std::array<std::uint32_t, 64> w{};
    for (std::size_t i = 0; i < 16; ++i) {
        w[i] = (std::uint32_t{block[4 * i]} << 24U) | (std::uint32_t{block[(4 * i) + 1]} << 16U) |
               (std::uint32_t{block[(4 * i) + 2]} << 8U) | std::uint32_t{block[(4 * i) + 3]};
    }
    for (std::size_t i = 16; i < 64; ++i) {
        const std::uint32_t s0 =
            std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3U);
        const std::uint32_t s1 =
            std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10U);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    std::uint32_t a = state[0];
    std::uint32_t b = state[1];
    std::uint32_t c = state[2];
    std::uint32_t d = state[3];
    std::uint32_t e = state[4];
    std::uint32_t f = state[5];
    std::uint32_t g = state[6];
    std::uint32_t h = state[7];
    for (std::size_t i = 0; i < 64; ++i) {
        const std::uint32_t s1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
        const std::uint32_t choice = (e & f) ^ (~e & g);
        const std::uint32_t t1 = h + s1 + choice + kRounds[i] + w[i];
        const std::uint32_t s0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
        const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t t2 = s0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

void checkSize(std::span<const std::uint8_t> bytes) {
    if (bytes.size() > kMaxAssetBytes) {
        throw std::invalid_argument(std::format("an asset is at most {} MiB, not {} bytes",
                                                kMaxAssetBytes >> 20U, bytes.size()));
    }
}

void checkAbout(const AssetAbout& about) {
    if (static_cast<std::size_t>(about.kind) >= kEnumCount<AssetKind>) {
        throw std::invalid_argument("not a kind of asset");
    }
    if (!isAssetExtension(about.extension)) {
        throw std::invalid_argument(
            std::format("an asset's extension is 1 to {} lowercase letters and digits, not '{}'",
                        kMaxAssetExtension, about.extension));
    }
    for (const std::string* text : {&about.name, &about.author, &about.licence}) {
        if (text->size() > kMaxAssetText) {
            throw std::invalid_argument(std::format(
                "an asset's name, author or licence is at most {} bytes", kMaxAssetText));
        }
    }
}

} // namespace

Sha256 sha256(std::span<const std::uint8_t> bytes) noexcept {
    std::array<std::uint32_t, 8> state = kStart;
    const std::size_t whole = bytes.size() / 64;
    for (std::size_t i = 0; i < whole; ++i) {
        compress(state, bytes.data() + (64 * i));
    }
    // The rest, a one bit, zeros and the length in bits: one block or two.
    std::array<std::uint8_t, 128> tail{};
    const std::size_t rest = bytes.size() - (64 * whole);
    std::copy_n(bytes.data() + (64 * whole), rest, tail.data());
    tail[rest] = 0x80;
    const std::size_t blocks = rest + 9 <= 64 ? 1 : 2;
    const std::uint64_t bits = std::uint64_t{bytes.size()} * 8U;
    for (std::size_t i = 0; i < 8; ++i) {
        tail[(64 * blocks) - 1 - i] = static_cast<std::uint8_t>(bits >> (8U * i));
    }
    for (std::size_t i = 0; i < blocks; ++i) {
        compress(state, tail.data() + (64 * i));
    }
    Sha256 digest{};
    for (std::size_t i = 0; i < 8; ++i) {
        for (std::size_t j = 0; j < 4; ++j) {
            digest[(4 * i) + j] = static_cast<std::uint8_t>(state[i] >> (24U - (8U * j)));
        }
    }
    return digest;
}

std::string hexOf(const Sha256& digest) {
    static constexpr std::string_view kDigits = "0123456789abcdef";
    std::string out(2 * digest.size(), '0');
    for (std::size_t i = 0; i < digest.size(); ++i) {
        out[2 * i] = kDigits[digest[i] >> 4U];
        out[(2 * i) + 1] = kDigits[digest[i] & 0xFU];
    }
    return out;
}

std::optional<Sha256> sha256OfHex(std::string_view hex) noexcept {
    if (hex.size() != 64) {
        return std::nullopt;
    }
    const auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
            return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F') {
            return c - 'A' + 10;
        }
        return -1;
    };
    Sha256 digest{};
    for (std::size_t i = 0; i < digest.size(); ++i) {
        const int high = digit(hex[2 * i]);
        const int low = digit(hex[(2 * i) + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        digest[i] = static_cast<std::uint8_t>((high << 4) | low);
    }
    return digest;
}

bool isAssetExtension(std::string_view text) noexcept {
    return !text.empty() && text.size() <= kMaxAssetExtension &&
           std::ranges::all_of(
               text, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); });
}

std::string_view assetText(std::string_view text) noexcept {
    if (text.size() <= kMaxAssetText) {
        return text;
    }
    std::size_t end = kMaxAssetText;
    // Back to the start of the character the limit falls in.
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U) {
        --end;
    }
    return text.substr(0, end);
}

std::shared_ptr<const Asset> Asset::make(std::vector<std::uint8_t> bytes, AssetAbout about) {
    checkSize(bytes);
    checkAbout(about);
    const Sha256 hash = sha256(bytes);
    auto shared = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
    return std::shared_ptr<const Asset>(new Asset(std::move(shared), hash, std::move(about)));
}

std::shared_ptr<const Asset> Asset::ofHash(const Sha256& hash, std::vector<std::uint8_t> bytes,
                                           AssetAbout about) {
    checkSize(bytes);
    checkAbout(about);
    if (sha256(bytes) != hash) {
        return nullptr;
    }
    auto shared = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
    return std::shared_ptr<const Asset>(new Asset(std::move(shared), hash, std::move(about)));
}

std::shared_ptr<const Asset> Asset::withoutBytes(const Sha256& hash, AssetAbout about) {
    checkAbout(about);
    return std::shared_ptr<const Asset>(new Asset(nullptr, hash, std::move(about)));
}

std::shared_ptr<const Asset> Asset::withAbout(AssetAbout about) const {
    checkAbout(about);
    return std::shared_ptr<const Asset>(new Asset(bytes_, hash_, std::move(about)));
}

std::string Asset::entryName() const {
    return std::format("assets/{}.{}", hexOf(hash_), about_.extension);
}

} // namespace ghostnote::core

// SPDX-License-Identifier: AGPL-3.0-or-later
// Files a rig carries (ADR-0410, ADR-0414): the bytes of a capture or an
// impulse response as the player gave them, immutable and shared, known by
// their SHA-256.
#pragma once

#include <ghostnote/core/names.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

/// A SHA-256 digest.
using Sha256 = std::array<std::uint8_t, 32>;

/// The SHA-256 of `bytes` (FIPS 180-4), computed here.
[[nodiscard]] Sha256 sha256(std::span<const std::uint8_t> bytes) noexcept;

/// `digest` as 64 lowercase hexadecimal digits.
[[nodiscard]] std::string hexOf(const Sha256& digest);

/// The digest 64 hexadecimal digits write (either case), or nothing.
[[nodiscard]] std::optional<Sha256> sha256OfHex(std::string_view hex) noexcept;

/// What an asset holds.
enum class AssetKind : std::uint8_t {
    /// An amp or a pedal captured by a neural network (ADR-0410, task 11).
    Capture,
    /// A cabinet's impulse response, as an audio file (ADR-0410, section 10).
    ImpulseResponse,
};
template <>
struct EnumNames<AssetKind> {
    static constexpr auto kNames = std::to_array<std::string_view>({"capture", "impulse-response"});
};
static_assert(namesEnd(AssetKind::ImpulseResponse));

/// The largest asset, in bytes.
inline constexpr std::size_t kMaxAssetBytes = std::size_t{8} << 20U;
/// The longest name, author or licence an asset carries, in bytes.
inline constexpr std::size_t kMaxAssetText = 1000;
/// The longest extension of an asset's file.
inline constexpr std::size_t kMaxAssetExtension = 8;

/// `text` as a name, an author or a licence of an asset holds it: at most its
/// first kMaxAssetText bytes, cut between characters.
[[nodiscard]] std::string_view assetText(std::string_view text) noexcept;

/// Whether `text` can be an asset's extension: 1 to kMaxAssetExtension
/// lowercase letters and digits.
[[nodiscard]] bool isAssetExtension(std::string_view text) noexcept;

/// What an asset says about itself, beside its bytes.
struct AssetAbout {
    AssetKind kind = AssetKind::ImpulseResponse;
    /// The type of its file, as its extension without the dot: lowercase
    /// letters and digits ("wav", "nam").
    std::string extension;
    std::string name;
    std::string author;
    std::string licence;

    friend bool operator==(const AssetAbout&, const AssetAbout&) = default;
};

/// A file a rig carries: its bytes as the player gave them, their SHA-256,
/// and what it says about itself. Immutable once made: a block holds it
/// through an AssetRef, so copies of the song share the bytes and an asset no
/// block uses goes away by itself. Core never reads inside the bytes.
///
/// A file whose bytes could not be read is an asset too, without them
/// (missing(), ADR-0447): what the song knows of it, so that saving keeps it
/// and the same file can be found again by its hash.
class Asset {
public:
    /// An asset of `bytes`, its digest computed here. Throws
    /// std::invalid_argument for more than kMaxAssetBytes, an extension not
    /// of 1 to kMaxAssetExtension lowercase letters and digits, a name,
    /// author or licence longer than kMaxAssetText, or a kind it does not know.
    [[nodiscard]] static std::shared_ptr<const Asset> make(std::vector<std::uint8_t> bytes,
                                                           AssetAbout about);

    /// The asset of `bytes` when they are the file `hash` names, null when
    /// they are not: make() for bytes to be checked, hashed once. Throws as
    /// make() does.
    [[nodiscard]] static std::shared_ptr<const Asset>
    ofHash(const Sha256& hash, std::vector<std::uint8_t> bytes, AssetAbout about);

    /// The file `hash` names, without its bytes: missing. Throws as make()
    /// does for what `about` says.
    [[nodiscard]] static std::shared_ptr<const Asset> withoutBytes(const Sha256& hash,
                                                                   AssetAbout about);

    /// The same bytes (or their lack) with what `about` says instead: shares
    /// them.
    [[nodiscard]] std::shared_ptr<const Asset> withAbout(AssetAbout about) const;

    /// Whether its bytes are not here: nothing can play it.
    [[nodiscard]] bool missing() const noexcept { return bytes_ == nullptr; }
    /// Its bytes; none for one that is missing (nor for an empty file, which
    /// is not).
    [[nodiscard]] std::span<const std::uint8_t> bytes() const noexcept {
        return bytes_ ? std::span<const std::uint8_t>(*bytes_) : std::span<const std::uint8_t>();
    }
    [[nodiscard]] const Sha256& hash() const noexcept { return hash_; }
    [[nodiscard]] const AssetAbout& about() const noexcept { return about_; }
    [[nodiscard]] AssetKind kind() const noexcept { return about_.kind; }
    /// Its entry in an archive: "assets/<hash>.<extension>".
    [[nodiscard]] std::string entryName() const;

    /// Equal when their hashes and what they say are, and both or neither are
    /// missing: a file found is a change of the song.
    friend bool operator==(const Asset& a, const Asset& b) noexcept {
        return a.hash_ == b.hash_ && a.missing() == b.missing() && a.about_ == b.about_;
    }

private:
    Asset(std::shared_ptr<const std::vector<std::uint8_t>> bytes, const Sha256& hash,
          AssetAbout about)
        : bytes_(std::move(bytes)), hash_(hash), about_(std::move(about)) {}

    std::shared_ptr<const std::vector<std::uint8_t>> bytes_; // null when missing
    Sha256 hash_{};
    AssetAbout about_;
};

/// A block's hold on an asset: shared, compared by what the asset holds.
class AssetRef {
public:
    AssetRef() = default;
    AssetRef(std::shared_ptr<const Asset> asset) noexcept : asset_(std::move(asset)) {} // NOLINT

    [[nodiscard]] const Asset* get() const noexcept { return asset_.get(); }
    [[nodiscard]] const std::shared_ptr<const Asset>& shared() const noexcept { return asset_; }
    [[nodiscard]] const Asset& operator*() const noexcept { return *asset_; }
    [[nodiscard]] const Asset* operator->() const noexcept { return asset_.get(); }
    [[nodiscard]] explicit operator bool() const noexcept { return asset_ != nullptr; }

    friend bool operator==(const AssetRef& a, const AssetRef& b) noexcept {
        if (a.asset_ == b.asset_) {
            return true;
        }
        return a.asset_ && b.asset_ && *a.asset_ == *b.asset_;
    }

private:
    std::shared_ptr<const Asset> asset_;
};

} // namespace ghostnote::core

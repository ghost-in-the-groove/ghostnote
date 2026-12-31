// SPDX-License-Identifier: AGPL-3.0-or-later
// The cabinets that come with Ghostnote (ADR-0436). Their bytes are in
// builtin_cabinet_data.cpp, which CMake writes from assets/cabinets/*.wav.
#include <ghostnote/core/builtin_cabinets.hpp>

#include <array>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace ghostnote::core {
namespace detail {

/// A file as CMake embeds it, named after its file.
struct EmbeddedCabinet {
    std::string_view name;
    const std::uint8_t* data;
    std::size_t size;
};
extern const EmbeddedCabinet kEmbeddedCabinets[];
extern const std::size_t kEmbeddedCabinetCount;

} // namespace detail

namespace {

struct Words {
    std::string_view name;
    std::string_view title;
    std::string_view description;
    std::string_view author = "Ghostnote contributors";
    std::string_view licence = "CC0-1.0";
};

constexpr std::string_view kJesterDyne = "Jester Dyne Productions";

// In the order they are listed: the designed ones, guitar cabinets by size,
// closed before open, then the bass one; then the measured ones. A file with no words here is a
// mistake the tests find.
constexpr std::array kWords = {
    Words{"1x12-closed", "1x12 closed",
          "One 12-inch speaker in a closed box: tight low end with a bump, lively top."},
    Words{"1x12-open", "1x12 open",
          "One 12-inch speaker in an open-backed combo: less bass, airy and bright."},
    Words{"2x12-closed", "2x12 closed",
          "Two 12-inch speakers in a closed box: fuller and wider than a single one."},
    Words{"2x12-open", "2x12 open",
          "Two 12-inch speakers in an open back: open and chimey, with some body."},
    Words{"4x12-closed", "4x12 closed",
          "Four 12-inch speakers in a closed stack: deep and dark with a firm midrange."},
    Words{"4x12-open", "4x12 open",
          "Four 12-inch speakers in an open-backed stack: big and airy, less boom."},
    Words{"bass-4x10", "Bass 4x10",
          "A bass cabinet of four 10-inch speakers: low end down to 45 Hz and a clear top."},
    Words{"studio-4x12-a", "Studio 4x12 A",
          "Four 12-inch speakers in a closed box, measured: even, with forward mids.", kJesterDyne},
    Words{"studio-4x12-b", "Studio 4x12 B",
          "Four 12-inch speakers in a closed box, measured: forward mids, a little softer than the "
          "first.",
          kJesterDyne},
    Words{"studio-4x12-c", "Studio 4x12 C",
          "Four 12-inch speakers in a closed box, measured: the most bite and the brightest top.",
          kJesterDyne},
    Words{"studio-4x12-d", "Studio 4x12 D",
          "Four 12-inch speakers in a closed box, measured: lean lows and a present top, through "
          "another microphone.",
          kJesterDyne},
    Words{"studio-4x12-e", "Studio 4x12 E",
          "Four 12-inch speakers in a closed box, measured: other speakers, dark and smooth.",
          kJesterDyne},
    Words{
        "studio-4x12-f", "Studio 4x12 F",
        "Four 12-inch speakers in a closed box, measured: two kinds of speaker mixed, soft on top.",
        kJesterDyne},
    Words{"british-4x12-a", "British 4x12 A",
          "The four 12-inch speakers of a British stack, measured: balanced, with a clear top.",
          kJesterDyne},
    Words{"british-4x12-b", "British 4x12 B",
          "The four 12-inch speakers of a British stack, measured: balanced, the top a little "
          "softer.",
          kJesterDyne},
    Words{"british-4x12-c", "British 4x12 C",
          "The four 12-inch speakers of a British stack, measured: even mids and a soft top.",
          kJesterDyne},
    Words{
        "british-4x12-d", "British 4x12 D",
        "The four 12-inch speakers of a British stack, measured: scooped mids under a bright top.",
        kJesterDyne},
    Words{"british-4x12-e", "British 4x12 E",
          "The four 12-inch speakers of a British stack, measured: full lows, even all the way up.",
          kJesterDyne},
    Words{"british-4x12-f", "British 4x12 F",
          "The four 12-inch speakers of a British stack, measured: the fullest lows, scooped and "
          "dark.",
          kJesterDyne},
    Words{"bass-cab", "Bass cabinet",
          "A bass cabinet, measured: very deep lows, scooped mids and a clear top.", "TONE3000",
          "MIT"},
};

const std::vector<BuiltinCabinet>& list() {
    static const std::vector<BuiltinCabinet> cabinets = [] {
        std::vector<BuiltinCabinet> made;
        for (const Words& words : kWords) {
            for (std::size_t i = 0; i < detail::kEmbeddedCabinetCount; ++i) {
                const detail::EmbeddedCabinet& file = detail::kEmbeddedCabinets[i];
                if (file.name == words.name) {
                    made.push_back({.name = words.name,
                                    .title = words.title,
                                    .description = words.description,
                                    .author = words.author,
                                    .licence = words.licence,
                                    .wav = std::span<const std::uint8_t>(file.data, file.size)});
                }
            }
        }
        return made;
    }();
    return cabinets;
}

AssetAbout aboutOf(const BuiltinCabinet& cabinet) {
    return {.kind = AssetKind::ImpulseResponse,
            .extension = "wav",
            .name = std::string(cabinet.title),
            .author = std::string(cabinet.author),
            .licence = std::string(cabinet.licence)};
}

} // namespace

std::span<const BuiltinCabinet> builtinCabinets() noexcept {
    return list();
}

std::optional<std::size_t> findBuiltinCabinet(std::string_view name) noexcept {
    const auto& cabinets = list();
    for (std::size_t i = 0; i < cabinets.size(); ++i) {
        if (cabinets[i].name == name) {
            return i;
        }
    }
    return std::nullopt;
}

std::shared_ptr<const Asset> builtinCabinetAsset(std::size_t index) {
    static std::mutex lock;
    static std::vector<std::shared_ptr<const Asset>> made;
    const std::scoped_lock guard(lock);
    const auto& cabinets = list();
    if (index >= cabinets.size()) {
        throw std::out_of_range("no such built-in cabinet");
    }
    made.resize(cabinets.size());
    if (!made[index]) {
        made[index] = Asset::make({cabinets[index].wav.begin(), cabinets[index].wav.end()},
                                  aboutOf(cabinets[index]));
    }
    return made[index];
}

std::shared_ptr<const Asset> builtinCabinetWithHash(const Sha256& hash) {
    for (std::size_t i = 0; i < list().size(); ++i) {
        std::shared_ptr<const Asset> asset = builtinCabinetAsset(i);
        if (asset->hash() == hash) {
            return asset;
        }
    }
    return nullptr;
}

std::optional<std::size_t> builtinCabinetOf(const Asset& asset) noexcept {
    const auto& cabinets = list();
    for (std::size_t i = 0; i < cabinets.size(); ++i) {
        if (asset.about() != aboutOf(cabinets[i])) {
            continue;
        }
        const std::span<const std::uint8_t> bytes = asset.bytes();
        if (bytes.size() == cabinets[i].wav.size() &&
            std::equal(bytes.begin(), bytes.end(), cabinets[i].wav.begin())) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace ghostnote::core

// SPDX-License-Identifier: AGPL-3.0-or-later
// An archive written twice is byte for byte the same: every entry carries one
// fixed date, never the clock's (ADR-0447).
#include "archive.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

using ghostnote::io::detail::writeZip;
using ghostnote::io::detail::ZipEntry;

namespace {

constexpr std::uint16_t kDosTime = 0;                       // 00:00:00
constexpr std::uint16_t kDosDate = (0 << 9) | (1 << 5) | 1; // 1980-01-01

std::uint16_t le16(const std::vector<std::uint8_t>& bytes, std::size_t at) {
    return static_cast<std::uint16_t>(bytes[at] | (bytes[at + 1] << 8));
}

std::uint32_t le32(const std::vector<std::uint8_t>& bytes, std::size_t at) {
    return static_cast<std::uint32_t>(le16(bytes, at)) |
           (static_cast<std::uint32_t>(le16(bytes, at + 2)) << 16);
}

} // namespace

TEST_CASE("archive: every entry carries the fixed 1980 date and two writes match",
          "[io][archive]") {
    const std::array<ZipEntry, 3> entries{{
        {.name = "a.txt", .content = "first entry"},
        {.name = "dir/b.json", .content = "{\"second\": true}", .pieces = {}, .level = 0},
        {.name = "c.xml", .content = "<third/>", .pieces = {}, .level = 6},
    }};
    const std::vector<std::uint8_t> bytes = writeZip(std::span<const ZipEntry>(entries));
    REQUIRE(bytes.size() > 22);

    // Local headers (signature 0x04034b50: time at 10, date at 12) and the
    // central directory (0x02014b50: time at 12, date at 14).
    std::size_t locals = 0;
    std::size_t centrals = 0;
    for (std::size_t at = 0; at + 16 < bytes.size(); ++at) {
        if (le32(bytes, at) == 0x04034b50U) {
            CHECK(le16(bytes, at + 10) == kDosTime);
            CHECK(le16(bytes, at + 12) == kDosDate);
            ++locals;
        } else if (le32(bytes, at) == 0x02014b50U) {
            CHECK(le16(bytes, at + 12) == kDosTime);
            CHECK(le16(bytes, at + 14) == kDosDate);
            ++centrals;
        }
    }
    CHECK(locals == entries.size());
    CHECK(centrals == entries.size());
    CHECK(writeZip(std::span<const ZipEntry>(entries)) == bytes);
}

// SPDX-License-Identifier: AGPL-3.0-or-later
// Shared in-memory reader entry points for the libFuzzer targets and corpus
// regression tests (SEC-14).
#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

namespace ghostnote::fuzz {

/// Wraps `(data, size)` in a span whose `data()` pointer is never null.
[[nodiscard]] std::span<const std::uint8_t> safeSpan(const std::uint8_t* data,
                                                     std::size_t size) noexcept;

/// In-memory SFZ `#include` resolver so fuzzing and corpus replay never touch the filesystem.
[[nodiscard]] std::expected<std::string, std::string> sfzInclude(std::string_view name);

int gp35(std::span<const std::uint8_t> bytes) noexcept;
int gpx(std::span<const std::uint8_t> bytes) noexcept;
int gp68(std::span<const std::uint8_t> bytes) noexcept;
int musicxml(std::span<const std::uint8_t> bytes) noexcept;
int midi(std::span<const std::uint8_t> bytes) noexcept;
int textTab(std::span<const std::uint8_t> bytes) noexcept;
int ghost(std::span<const std::uint8_t> bytes) noexcept;
int sfz(std::span<const std::uint8_t> bytes) noexcept;
int wav(std::span<const std::uint8_t> bytes) noexcept;
int flac(std::span<const std::uint8_t> bytes) noexcept;
int mcp(std::span<const std::uint8_t> bytes) noexcept;
int acp(std::span<const std::uint8_t> bytes) noexcept;
int nam(std::span<const std::uint8_t> bytes) noexcept;

} // namespace ghostnote::fuzz

// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <yyjson.h>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace ghostnote::chat::json {
inline constexpr std::size_t kMaxBytes = 1U << 20;
using Document = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;

/// One complete message. Reject duplicate keys, including escaped equivalents,
/// so a permission check and a subsequent reader see the same arguments.
[[nodiscard]] Document parse(std::string_view input);
[[nodiscard]] yyjson_val* member(yyjson_val* object, std::string_view key);
[[nodiscard]] std::string_view text(yyjson_val* value);
[[nodiscard]] std::string quote(std::string_view value);
[[nodiscard]] std::string write(yyjson_val* value);
} // namespace ghostnote::chat::json

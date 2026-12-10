// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/io/gp_recording.hpp>

namespace pugi {
class xml_node;
}

namespace ghostnote::io::detail {

class ZipReader;

/// Reads recording metadata from a score document that is already parsed.
[[nodiscard]] std::expected<std::optional<GpRecordingInfo>, FormatError>
readGpRecordingMetadata(pugi::xml_node root, ZipReader& zip);

} // namespace ghostnote::io::detail

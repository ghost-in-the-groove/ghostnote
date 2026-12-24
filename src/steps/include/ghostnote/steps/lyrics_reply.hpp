// SPDX-License-Identifier: AGPL-3.0-or-later
// The lyrics of a staff as the command line prints them: the rows of its lyric
// sheet (ADR-0480), numbered as the `lyric` step takes them.
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/core/syllables.hpp>
#include <ghostnote/steps/replies.hpp>
#include <ghostnote/steps/values.hpp>

#include <cstddef>
#include <expected>
#include <optional>
#include <string>

namespace ghostnote::steps {

struct LyricsOptions {
    std::size_t track = 0;
    std::size_t staff = 0;
    /// None: as the words of the staff were parted, the rules of Spanish when
    /// they do not tell.
    std::optional<core::SyllableRule> rule{};
    PageOptions page{};
};

/// The rows of the staff's lyric sheet in the order they are sung, a line or a
/// JSON object each: section, verse, measures, how many notes, the text and
/// the note each syllable is on.
[[nodiscard]] std::expected<std::string, Failure>
lyricsReply(const core::Song& song, const LyricsOptions& options, bool json);

} // namespace ghostnote::steps

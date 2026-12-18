// SPDX-License-Identifier: AGPL-3.0-or-later
// A reply cut into pages (ADR-0234): the items that fit in the bytes a reply
// may take, how many more there are and their bytes, and where the next page
// starts, so that read, find and edit --changes keep to the limits of
// docs/chat-study.md, section 5.
#pragma once

#include <cstddef>
#include <span>

namespace ghostnote::steps {

/// The bytes a reply takes at most when nothing asks for more, the most that
/// may be asked for and the least.
inline constexpr std::size_t kReplyBytes = 4096;
inline constexpr std::size_t kMostReplyBytes = 32768;
inline constexpr std::size_t kLeastReplyBytes = 512;
/// What a page keeps for the line, or the JSON field, that says how much more
/// there is.
inline constexpr std::size_t kMoreBytes = 96;

/// The items of a reply in a page: those from `from` up to, not including,
/// `end`; how many come after and the bytes they take.
struct ReplyPage {
    std::size_t from = 0;
    std::size_t end = 0;
    std::size_t more = 0;
    std::size_t moreBytes = 0;

    friend bool operator==(const ReplyPage&, const ReplyPage&) = default;
};

/// The page of the items whose bytes are `sizes`, in order, that starts at
/// `from` (at most sizes.size()), in a reply of at most `bytes` of which the
/// rest takes `fixed`: every item left when they all fit, else as many as fit
/// with kMoreBytes kept to say how many more. A page holds one item at least
/// while one is left, which a single item larger than the reply takes alone.
[[nodiscard]] ReplyPage replyPage(std::span<const std::size_t> sizes, std::size_t from,
                                  std::size_t bytes, std::size_t fixed);

} // namespace ghostnote::steps

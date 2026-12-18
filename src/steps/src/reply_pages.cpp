// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/steps/reply_pages.hpp>

#include <algorithm>
#include <numeric>

namespace ghostnote::steps {

ReplyPage replyPage(std::span<const std::size_t> sizes, std::size_t from, std::size_t bytes,
                    std::size_t fixed) {
    from = std::min(from, sizes.size());
    const std::span<const std::size_t> left = sizes.subspan(from);
    const std::size_t leftBytes = std::accumulate(left.begin(), left.end(), std::size_t{0});
    if (fixed + leftBytes <= bytes) {
        return ReplyPage{.from = from, .end = sizes.size()};
    }
    const std::size_t room = bytes > fixed + kMoreBytes ? bytes - fixed - kMoreBytes : 0;
    std::size_t end = from;
    std::size_t taken = 0;
    // The first item goes in whatever its size; the others while they fit.
    while (end < sizes.size() && (end == from || taken + sizes[end] <= room)) {
        taken += sizes[end];
        ++end;
    }
    return ReplyPage{
        .from = from, .end = end, .more = sizes.size() - end, .moreBytes = leftBytes - taken};
}

} // namespace ghostnote::steps

// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/personal_library_store.hpp>

#include <format>
#include <system_error>

namespace ghostnote::io {

std::expected<std::filesystem::path, std::string>
keepUnreadableAside(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return std::filesystem::path{};
    }
    constexpr int kMaxAttempts = 100;
    for (int n = 1; n <= kMaxAttempts; ++n) {
        std::filesystem::path aside = path;
        aside += n == 1 ? std::string(".unreadable") : std::format(".unreadable-{}", n);
        if (std::filesystem::exists(aside, ec) || ec) {
            continue;
        }
        std::filesystem::rename(path, aside, ec);
        if (ec) {
            return std::unexpected(
                std::format("Could not keep the unreadable file aside: {}", ec.message()));
        }
        return aside;
    }
    return std::unexpected(std::string("Could not keep the unreadable file aside: too many "
                                       "unreadable copies are already kept beside it."));
}

} // namespace ghostnote::io

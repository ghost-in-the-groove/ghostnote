// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::chat {
class Host;

/// The data accompanying a message. One instance per conversation. Scope 0
/// sends nothing (even with mentions), 1 the place plus explicit references,
/// 2 the track, 3 the song. Only a send advances the summary cache.
class MessageContext {
public:
    [[nodiscard]] std::string compose(const Host& host, std::string_view prompt, int scope);
    [[nodiscard]] std::string preview(const Host& host, std::string_view prompt, int scope) const;
    [[nodiscard]] std::vector<std::string> mentions(const Host& host,
                                                    std::string_view prompt) const;
    [[nodiscard]] std::vector<std::string> suggestions(const Host& host,
                                                       std::string_view prefix) const;
    void rollback();
    void reset();

private:
    std::string summary_;
    std::string previous_;
};
} // namespace ghostnote::chat

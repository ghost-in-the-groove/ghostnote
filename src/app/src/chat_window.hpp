// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "chat_host.hpp"
#include <QJsonObject>

namespace ghostnote::app {

/// Paint only the requested system without changing the displayed pages.
[[nodiscard]] chat::Reply renderPassage(const ScoreDocument& score, const QJsonObject& args);

/// Called after consent. The request names an action, never a path (ADR-0452).
[[nodiscard]] chat::Reply requestFile(ScoreDocument& score, const QJsonObject& args,
                                      const ChatHost::FileDialog& dialog);

} // namespace ghostnote::app

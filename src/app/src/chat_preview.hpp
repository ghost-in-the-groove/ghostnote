// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QVariantMap>

#include <span>
#include <string>

namespace ghostnote::app {
class ChatHost;

/// A short, isolated comparison for a pending note edit. Empty for other tools.
QVariantMap chatPreview(const ChatHost& host, std::span<const std::string> steps);
} // namespace ghostnote::app

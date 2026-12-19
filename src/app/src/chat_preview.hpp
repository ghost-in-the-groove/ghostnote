// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QString>
#include <QVariantMap>

namespace ghostnote::app {
class ChatHost;

/// A short, isolated comparison for a pending note edit. Empty for other tools.
QVariantMap chatPreview(const ChatHost& host, const QString& arguments);
} // namespace ghostnote::app

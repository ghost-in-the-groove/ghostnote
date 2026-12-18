// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QHash>

namespace ghostnote::app {

/// Use from a single worker. The session cache also remembers deletions when
/// the system store is locked. No fallback ever touches a file (ADR-0453).
class ChatKeys {
public:
    explicit ChatKeys(bool useSystem = true) : useSystem_(useSystem) {}
    [[nodiscard]] QByteArray load(const QByteArray& address);
    /// False means the new key is available in this session only.
    [[nodiscard]] bool store(const QByteArray& address, const QByteArray& key);
    /// False means a saved key might still be present on the next launch.
    [[nodiscard]] bool erase(const QByteArray& address);

private:
    bool useSystem_;
    QHash<QByteArray, QByteArray> keys_;
};
} // namespace ghostnote::app

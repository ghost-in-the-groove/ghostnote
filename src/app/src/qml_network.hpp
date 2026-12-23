// SPDX-License-Identifier: AGPL-3.0-or-later
// Restricts QML's network access to Ghostnote's compiled Qt resources (qrc:)
// so no file or markup in QML can reach another host or open a network share
// (SEC-1). The app's update check uses its own QNetworkAccessManager in C++.
#pragma once

#include <QQmlNetworkAccessManagerFactory>
#include <QString>

#include <atomic>
#include <cstdint>
#include <mutex>

class QNetworkAccessManager;
class QObject;

namespace ghostnote::app {

/// Creates QNetworkAccessManager instances for QQmlEngine that permit only
/// `qrc:` URLs and reject every other scheme with ContentAccessDenied.
class QmlNetworkAccessManagerFactory final : public QQmlNetworkAccessManagerFactory {
public:
    QNetworkAccessManager* create(QObject* parent) override;

    /// Total non-`qrc:` requests blocked across every manager this factory made.
    [[nodiscard]] std::uint64_t blockedCount() const noexcept {
        return blockedCount_.load(std::memory_order_relaxed);
    }

    /// The first non-`qrc:` URL blocked, if any.
    [[nodiscard]] QString firstBlockedUrl() const;

private:
    std::atomic<std::uint64_t> blockedCount_{0};
    mutable std::mutex blockedMutex_;
    QString firstBlockedUrl_;
};

} // namespace ghostnote::app

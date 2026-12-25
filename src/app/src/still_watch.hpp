// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QObject>
#include <QTimer>
#include <QtQmlIntegration/qqmlintegration.h>

class QEvent;

namespace ghostnote::app {

/// Tells when the person has been still for a moment, with nothing under way:
/// no key, click, movement of the pointer, wheel or touch in any window of the
/// app for `wait` milliseconds, no button held and `busy` false. It listens
/// only while `watching` (ADR-0494).
class StillWatch : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool watching MEMBER watching_ NOTIFY watchingChanged)
    /// Something else is under way, such as playback or a layout.
    Q_PROPERTY(bool busy MEMBER busy_ NOTIFY busyChanged)
    Q_PROPERTY(int wait MEMBER wait_ NOTIFY waitChanged)
    Q_PROPERTY(bool still READ isStill NOTIFY stillChanged)

public:
    explicit StillWatch(QObject* parent = nullptr);

    [[nodiscard]] bool isStill() const noexcept { return still_; }
    /// Whether anything of the interface is being made in slices between frames.
    Q_INVOKABLE [[nodiscard]] bool making() const;

    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void watchingChanged();
    void busyChanged();
    void waitChanged();
    void stillChanged();

private:
    void startAgain();
    void setStill(bool still);

    QTimer timer_;
    int wait_ = 500; // ms
    bool watching_ = false;
    bool busy_ = false;
    bool still_ = false;
};

} // namespace ghostnote::app

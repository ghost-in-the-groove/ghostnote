// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/notation/score_style.hpp>

#include <QObject>
#include <QWindow>

namespace ghostnote::app {

/// GUI-thread style for a window. Pages subscribe once when entering the
/// window. Worker jobs only receive a copy of the value (ADR-0455).
class ScoreStyleSettings : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    [[nodiscard]] static ScoreStyleSettings* forWindow(QWindow* window);
    /// Capture the style of a document's owning window before posting an export.
    [[nodiscard]] static notation::ScoreStyle styleOf(QObject* owner);
    [[nodiscard]] notation::ScoreStyle style() const noexcept { return style_; }
    void setStyle(notation::ScoreStyle style);
signals:
    void changed();

private:
    notation::ScoreStyle style_;
};

} // namespace ghostnote::app

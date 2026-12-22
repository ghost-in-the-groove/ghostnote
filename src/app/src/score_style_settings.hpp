// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/notation/score_style.hpp>
#include <ghostnote/notation/symbol_colours.hpp>

#include <QObject>
#include <QWindow>

namespace ghostnote::app {

/// GUI-thread style for a window: its engraving and the colours of its
/// symbols (ADR-0476), neither of which moves the music. Pages subscribe once when entering the
/// window. Worker jobs only receive a copy of the value (ADR-0455).
class ScoreStyleSettings : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    [[nodiscard]] static ScoreStyleSettings* forWindow(QWindow* window);
    /// Capture the style of a document's owning window before posting an export.
    [[nodiscard]] static notation::ScoreStyle styleOf(QObject* owner);
    [[nodiscard]] static notation::SymbolColours symbolsOf(QObject* owner);
    [[nodiscard]] notation::ScoreStyle style() const noexcept { return style_; }
    void setStyle(notation::ScoreStyle style);
    [[nodiscard]] const notation::SymbolColours& symbols() const noexcept { return symbols_; }
    void setSymbols(const notation::SymbolColours& symbols);
signals:
    void changed();

private:
    /// The settings of the window `owner` is in; null out of any.
    [[nodiscard]] static ScoreStyleSettings* of(QObject* owner);

    notation::ScoreStyle style_;
    notation::SymbolColours symbols_;
};

} // namespace ghostnote::app

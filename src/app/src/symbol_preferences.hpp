// SPDX-License-Identifier: AGPL-3.0-or-later
// How the reader wants a guitar's symbols drawn and coloured, one by one and in
// palettes (ADR-0476): what the page "Symbols" of Settings and the menu of a
// symbol on the score read and change. The window's state keeps it.
#pragma once

#include <ghostnote/notation/symbol_colours.hpp>
#include <ghostnote/notation/symbol_drawings.hpp>

#include "window_state.hpp"
#include <QColor>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <optional>
#include <vector>

namespace ghostnote::app {

/// The choices of `state`, in words. Changing one writes it there, which
/// repaints the pages (a colour) or lays the score out again (a drawing).
class SymbolPreferences : public QObject {
    Q_OBJECT
    Q_PROPERTY(ghostnote::app::WindowState* state READ state WRITE setState NOTIFY stateChanged)
    /// Every symbol, in order: `id`, `title` ("Palm mute"), `all` ("All palm
    /// mutes"), `drawing`, `drawings` (each an `id` and a `name`; empty for a
    /// symbol drawn one way), `colour` ("blue", "#1d5a96") and `isDefault`.
    Q_PROPERTY(QVariantList symbols READ symbols NOTIFY changed)
    /// The palettes, the reader's own last: `id`, `name`, `about`, `own` and
    /// `colours` (the one each of a few symbols has).
    Q_PROPERTY(QVariantList palettes READ palettes NOTIFY changed)
    /// The palette whose colours the symbols have; empty when they are none's.
    Q_PROPERTY(QString palette READ palette NOTIFY changed)
    /// The colours to choose from: `id` and `name`.
    Q_PROPERTY(QVariantList tones READ tones CONSTANT)
    Q_PROPERTY(bool isDefault READ isDefault NOTIFY changed)

public:
    /// The longest name of a palette, and the most the reader may keep.
    static constexpr int kLongestName = 24;
    static constexpr int kMostPalettes = 24;

    using QObject::QObject;

    [[nodiscard]] WindowState* state() const;
    void setState(WindowState* state);

    [[nodiscard]] QVariantList symbols() const;
    [[nodiscard]] QVariantList palettes() const;
    [[nodiscard]] QString palette() const;
    [[nodiscard]] QVariantList tones() const;
    [[nodiscard]] bool isDefault() const;

    /// The entry of `symbols` with this id; an empty map when there is none.
    Q_INVOKABLE [[nodiscard]] QVariantMap symbol(const QString& id) const;
    /// Draws or colours a symbol; what is not known changes nothing.
    Q_INVOKABLE void setDrawing(const QString& symbol, const QString& drawing);
    Q_INVOKABLE void setColour(const QString& symbol, const QString& colour);
    /// Draws the symbol, or every one, as at first, in the ink of the notes.
    Q_INVOKABLE void reset(const QString& symbol);
    Q_INVOKABLE void resetAll();

    /// The colours of a palette as a score takes them (DrawnScore's
    /// `symbolColours`), for a preview of it; empty for one there is not.
    Q_INVOKABLE [[nodiscard]] QString colouring(const QString& palette) const;
    /// Gives every symbol the colour it has in the palette.
    Q_INVOKABLE void usePalette(const QString& id);
    /// Keeps the colours as a palette of the reader's own called `name`,
    /// in place of the one of that name; false for no name or no room.
    Q_INVOKABLE bool keepPalette(const QString& name);
    Q_INVOKABLE void removePalette(const QString& id);

    /// What the colour called `colour` is on `paper`, `ink` for the notes'.
    Q_INVOKABLE [[nodiscard]] static QColor shown(const QString& colour, const QColor& paper,
                                                  const QColor& ink);

signals:
    void stateChanged();
    void changed();

private:
    struct Own {
        QString name;
        notation::SymbolColours colours;
    };
    [[nodiscard]] notation::SymbolDrawings drawings() const;
    [[nodiscard]] notation::SymbolColours colours() const;
    [[nodiscard]] std::vector<Own> ownPalettes() const;
    void writePalettes(const std::vector<Own>& palettes);
    void write(const notation::SymbolDrawings& drawings);
    void write(const notation::SymbolColours& colours);
    [[nodiscard]] std::optional<notation::SymbolColours> coloursOf(const QString& palette) const;

    QPointer<WindowState> state_;
};

} // namespace ghostnote::app

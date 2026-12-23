// SPDX-License-Identifier: AGPL-3.0-or-later
// A symbol of the side panel as the score writes it, on a few beats of its own
// (ADR-0477).
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>

#include "phrase.hpp"
#include "symbol_catalogue.hpp"
#include "symbol_panel.hpp"
#include <QColor>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QString>
#include <QtQmlIntegration>

#include <optional>
#include <string_view>

class QPainter;

namespace ghostnote::app {

/// Whether `symbol` is drawn on a few beats: not what opens something, nor the
/// breaks, whose sign says more than an empty staff.
[[nodiscard]] bool hasSample(Symbol symbol) noexcept;

/// Three measures for `player` with `form` of `symbol` in the second, put on
/// by the catalogue itself: what is drawn is what a click does.
[[nodiscard]] core::Song panelSong(Symbol symbol, std::string_view form, int amount,
                                   SymbolPlayer player);

/// `form` of `symbol` heard on the notes of its drawing (ADR-0478), as
/// `instrument`, the caret's track's, plays them.
[[nodiscard]] Phrase panelPhrase(Symbol symbol, std::string_view form, int amount,
                                 SymbolPlayer player, const core::Instrument& instrument);

/// The beat at `caret` on its own, as the song has it and at its tempo. When it
/// is `counted`, from the click before it, so that what sounds before the beat
/// is told from what sounds on it. None without notes there.
[[nodiscard]] std::optional<Phrase> beatPhrase(const core::Song& song, const core::Caret& caret,
                                               bool counted);

/// The second measure of panelSong() laid out, in three layers that take
/// colours of their own: the lines of the staff, the notes and the symbol.
struct PanelSample {
    notation::DisplayList notes;
    notation::DisplayList marks;
    double lineGap = 1.0;       ///< between two lines of the staff
    double lineThickness = 0.1; ///< of each
    std::size_t lines = 0;
    double lineLeft = 0.0;  ///< where the lines start and end; past the window
    double lineRight = 0.0; ///< on both sides unless a repeat ends them
    /// The window on it, in staff spaces.
    double left = 0.0;
    double top = 0.0;
    double width = 0.0;
    double height = 0.0;
};
[[nodiscard]] PanelSample panelSample(Symbol symbol, std::string_view form, int amount,
                                      SymbolPlayer player, const notation::EngravingFont& font);

/// panelSample() painted as large as the item lets it. Laid out when it is
/// painted and let go: only the picture is kept.
class PanelSampleItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(PanelSample)
    /// The symbol; its player is the one it is described for.
    Q_PROPERTY(
        ghostnote::app::PanelSymbolState* symbol READ symbol WRITE setSymbol NOTIFY sampleChanged)
    Q_PROPERTY(QString form READ form WRITE setForm NOTIFY sampleChanged)
    Q_PROPERTY(int amount READ amount WRITE setAmount NOTIFY sampleChanged)
    /// What it lies on, the lines, the notes and the symbol itself.
    Q_PROPERTY(QColor paper READ paper WRITE setPaper NOTIFY coloursChanged)
    Q_PROPERTY(QColor staff READ staff WRITE setStaff NOTIFY coloursChanged)
    Q_PROPERTY(QColor notes READ notes WRITE setNotes NOTIFY coloursChanged)
    Q_PROPERTY(QColor mark READ mark WRITE setMark NOTIFY coloursChanged)

public:
    explicit PanelSampleItem(QQuickItem* parent = nullptr);

    [[nodiscard]] PanelSymbolState* symbol() const { return symbol_; }
    void setSymbol(PanelSymbolState* symbol);
    [[nodiscard]] QString form() const { return form_; }
    void setForm(const QString& form);
    [[nodiscard]] int amount() const { return amount_; }
    void setAmount(int amount);
    [[nodiscard]] QColor paper() const { return paper_; }
    void setPaper(const QColor& paper) { set(paper_, paper); }
    [[nodiscard]] QColor staff() const { return staff_; }
    void setStaff(const QColor& staff) { set(staff_, staff); }
    [[nodiscard]] QColor notes() const { return notes_; }
    void setNotes(const QColor& notes) { set(notes_, notes); }
    [[nodiscard]] QColor mark() const { return mark_; }
    void setMark(const QColor& mark) { set(mark_, mark); }

    void paint(QPainter* painter) override;

    /// Whether `symbol` has a drawing; its sign is shown otherwise.
    Q_INVOKABLE [[nodiscard]] static bool draws(ghostnote::app::PanelSymbolState* symbol);

signals:
    void sampleChanged();
    void coloursChanged();

private:
    void set(QColor& member, const QColor& value);
    void redraw();

    QPointer<PanelSymbolState> symbol_;
    QString form_;
    int amount_ = 0;
    QColor paper_{Qt::white};
    QColor staff_{Qt::gray};
    QColor notes_{Qt::darkGray};
    QColor mark_{Qt::black};
};

} // namespace ghostnote::app

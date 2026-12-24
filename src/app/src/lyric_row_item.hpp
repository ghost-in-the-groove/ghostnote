// SPDX-License-Identifier: AGPL-3.0-or-later
// A row of the lyric sheet (ADR-0480), painted: its notes over its words, each
// syllable under the note that sings it, and the dragging of one to another.
#pragma once

#include "lyric_row_geometry.hpp"
#include "lyric_sheet_model.hpp"
#include <QColor>
#include <QFont>
#include <QPointF>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QRectF>
#include <QtQmlIntegration>

#include <cstddef>
#include <optional>
#include <vector>

class QHoverEvent;
class QMouseEvent;
class QPainter;

namespace ghostnote::app {

class LyricRowItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::LyricSheetModel* sheet READ sheet WRITE setSheet NOTIFY sheetChanged)
    Q_PROPERTY(int row READ row WRITE setRow NOTIFY rowChanged)
    Q_PROPERTY(Music music READ music WRITE setMusic NOTIFY styleChanged)
    /// Of the words; the other text is smaller in proportion.
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY styleChanged)
    Q_PROPERTY(QColor ink MEMBER ink_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor inkSoft MEMBER inkSoft_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor staffLine MEMBER staffLine_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor surface MEMBER surface_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor accent MEMBER accent_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor accentText MEMBER accentText_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor selection MEMBER selection_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor warning MEMBER warning_ NOTIFY coloursChanged)
    /// Where the text is being written, or -1, and where that stands: after a
    /// space, on the note the next syllable goes to.
    Q_PROPERTY(int cursor READ cursor WRITE setCursorAt NOTIFY cursorChanged)
    Q_PROPERTY(QRectF cursorRectangle READ cursorRectangle NOTIFY cursorChanged)
    /// The text selected, from one position to the other.
    Q_PROPERTY(int selectionStart READ selectionStart WRITE setSelectionStart NOTIFY cursorChanged)
    Q_PROPERTY(int selectionEnd READ selectionEnd WRITE setSelectionEnd NOTIFY cursorChanged)
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)

public:
    /// What is shown over the words.
    enum Music : int { Melody, Tablature, Chords };
    Q_ENUM(Music)

    explicit LyricRowItem(QQuickItem* parent = nullptr);

    [[nodiscard]] LyricSheetModel* sheet() const { return sheet_; }
    void setSheet(LyricSheetModel* sheet);
    [[nodiscard]] int row() const noexcept { return row_; }
    void setRow(int row);
    [[nodiscard]] Music music() const noexcept { return music_; }
    void setMusic(Music music);
    [[nodiscard]] QFont font() const { return font_; }
    void setFont(const QFont& font);
    [[nodiscard]] int cursor() const noexcept { return cursor_; }
    void setCursorAt(int cursor);
    [[nodiscard]] QRectF cursorRectangle() const { return cursorRect(cursor_); }
    [[nodiscard]] int selectionStart() const noexcept { return selectionStart_; }
    void setSelectionStart(int position);
    [[nodiscard]] int selectionEnd() const noexcept { return selectionEnd_; }
    void setSelectionEnd(int position);
    [[nodiscard]] bool dragging() const noexcept { return drag_ && drag_->moved; }

    /// Where the cursor stands at `position` of the text.
    [[nodiscard]] QRectF cursorRect(int position) const;
    /// The position of the text nearest to a point.
    Q_INVOKABLE int positionAt(double x, double y) const;
    /// Where the words of the last line of the row are, down from its top.
    Q_INVOKABLE double lastLine() const;
    /// The middle of a syllable, for tests and for the pointer.
    Q_INVOKABLE QPointF syllableCentre(int syllable) const;
    /// The middle of a note.
    Q_INVOKABLE QPointF noteCentre(int note) const;

    void paint(QPainter* painter) override;

signals:
    void sheetChanged();
    void rowChanged();
    void styleChanged();
    void coloursChanged();
    void cursorChanged();
    void draggingChanged();
    /// A click at a position of the text, or two of them, which take a word.
    void pressed(int position, bool word);
    /// A click on a note.
    void notePressed(int note);
    /// A syllable let go on a note.
    void dropped(int syllable, int note);

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;

private:
    struct Drag {
        std::optional<std::size_t> syllable{};
        QPointF from{};
        double grabbed = 0.0; ///< of the pointer from the syllable's left edge
        double x = 0.0;
        double y = 0.0;
        int note = -1;
        std::vector<std::size_t> notes{}; ///< where the syllables would be
        bool moved = false;
    };
    // The height of each part of a line of the row, in pixels.
    struct Heights {
        double chords = 0.0;
        double music = 0.0;
        double words = 0.0;
        double step = 0.0; ///< from a line of the row to the next
    };

    void read();
    void layOut();
    [[nodiscard]] LyricRowStyle style() const;
    [[nodiscard]] Heights heights() const;
    [[nodiscard]] QFont wordFont() const;
    [[nodiscard]] QFont smallFont(bool strong) const;
    [[nodiscard]] double noteTop(std::size_t note) const;
    [[nodiscard]] std::optional<std::size_t> syllableUnder(QPointF point) const;
    [[nodiscard]] std::optional<std::size_t> noteUnder(QPointF point) const;
    void drawMusic(QPainter& painter, const std::vector<std::size_t>& notes) const;
    void drawWords(QPainter& painter, const std::vector<std::size_t>& notes,
                   const std::vector<LyricRowGeometry::Spot>& spots) const;

    QPointer<LyricSheetModel> sheet_;
    int row_ = -1;
    Music music_ = Melody;
    QFont font_;
    QColor ink_{Qt::black};
    QColor inkSoft_{Qt::darkGray};
    QColor staffLine_{Qt::lightGray};
    QColor surface_{Qt::white};
    QColor accent_{Qt::blue};
    QColor accentText_{Qt::white};
    QColor selection_{Qt::lightGray};
    QColor warning_{Qt::red};
    int cursor_ = -1;
    int selectionStart_ = 0;
    int selectionEnd_ = 0;
    LyricRowMusic notes_{};
    LyricRowWords words_{};
    LyricRowContent content_{};
    LyricRowGeometry geometry_{};
    int lowest_ = 0; ///< of the row's pitches, and how far apart they are
    int range_ = 0;
    bool lit_ = false; ///< it is the row being played
    std::optional<Drag> drag_;
};

} // namespace ghostnote::app

// SPDX-License-Identifier: AGPL-3.0-or-later
// A drawing of a symbol shown as the score would (ADR-0476).
#pragma once

#include "score_painter.hpp"
#include "symbol_sample.hpp"
#include <QColor>
#include <QQuickPaintedItem>
#include <QString>
#include <QtQmlIntegration>

#include <optional>

class QPainter;

namespace ghostnote::app {

/// symbolSample() painted as large as the item lets it, the staff running from
/// side to side.
class SymbolSampleItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(SymbolSample)
    /// The symbol, by name; "" shows every one, in a row.
    Q_PROPERTY(QString symbol READ symbol WRITE setSymbol NOTIFY sampleChanged)
    /// The drawing of that symbol; "" as `drawings` says.
    Q_PROPERTY(QString drawing READ drawing WRITE setDrawing NOTIFY sampleChanged)
    /// How the symbols are drawn and coloured, as WindowState keeps them.
    Q_PROPERTY(QString drawings READ drawings WRITE setDrawings NOTIFY sampleChanged)
    Q_PROPERTY(QString colours READ colours WRITE setColours NOTIFY coloursChanged)
    Q_PROPERTY(QColor paper READ paper WRITE setPaper NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor staff READ staff WRITE setStaff NOTIFY coloursChanged)

public:
    explicit SymbolSampleItem(QQuickItem* parent = nullptr);

    [[nodiscard]] QString symbol() const { return symbol_; }
    void setSymbol(const QString& symbol);
    [[nodiscard]] QString drawing() const { return drawing_; }
    void setDrawing(const QString& drawing);
    [[nodiscard]] QString drawings() const { return drawings_; }
    void setDrawings(const QString& drawings);
    [[nodiscard]] QString colours() const { return colours_; }
    void setColours(const QString& colours);
    [[nodiscard]] QColor paper() const { return inks_.paper; }
    void setPaper(const QColor& paper);
    [[nodiscard]] QColor ink() const { return inks_.ink; }
    void setInk(const QColor& ink);
    [[nodiscard]] QColor staff() const { return inks_.staff; }
    void setStaff(const QColor& staff);

    void paint(QPainter* painter) override;

signals:
    void sampleChanged();
    void coloursChanged();

private:
    void set(QString& member, const QString& value);
    void set(QColor& member, const QColor& value);

    QString symbol_;
    QString drawing_;
    QString drawings_;
    QString colours_;
    ScoreColours inks_;
    /// Laid out when first painted and again when the sample changes.
    std::optional<SymbolSample> sample_;
};

} // namespace ghostnote::app

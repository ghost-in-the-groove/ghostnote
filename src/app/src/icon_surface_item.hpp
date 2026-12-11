// SPDX-License-Identifier: AGPL-3.0-or-later
// The surface of an IconButton (ADR-0413): the rounded fill that shows hover,
// press and check, the focus ring and the icon, drawn by one item that reads
// its button, so that a view of many buttons makes few objects.
#pragma once

#include <QColor>
#include <QPainterPath>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QSizeF>
#include <QString>
#include <QtQml/qqmlregistration.h>

class QPainter;

namespace ghostnote::app {

class Themes;

/// The icon an SVG path describes on a 24 x 24 grid (what Icons.qml holds):
/// M, L, H, V, C, S, Q, T, A and Z, absolute or relative. A path that does
/// not parse draws what came before the fault.
[[nodiscard]] QPainterPath iconPathOf(const QString& svg);

/// What decides how a button looks.
struct IconSurfaceState {
    QString path;
    bool enabled = true;
    bool hovered = false;
    bool down = false;
    bool checked = false;
    bool visualFocus = false;
    /// On the command bar, which is dark in every theme.
    bool nightBar = false;
    /// Tints the icon with dangerInk on hover.
    bool danger = false;
    /// The corner of the fill.
    double radius = 6;
    /// The room the icon has inside the button.
    double leftPadding = 0;
    double topPadding = 0;
    double rightPadding = 0;
    double bottomPadding = 0;
};

/// The theme's colours the surface wears.
struct IconSurfaceColours {
    QColor ink;
    QColor pearl;
    QColor accentInk;
    QColor lilac;
    QColor dangerInk;
};

/// Draws a button of `size`: its fill and ring, then the icon in its
/// padding, scaled to the smaller side of what the padding leaves.
void paintIconSurface(QPainter& painter, QSizeF size, const IconSurfaceState& state,
                      const IconSurfaceColours& colours);

/// The surface of an IconButton, set as its `background`. It reads the state
/// of the button it is in (`iconPath`, `hovered`, `down`, `checked`,
/// `visualFocus`, `enabled`, `nightBar`, `danger` and the four paddings) and
/// the colours of Themes, and draws again when one of them changes: nothing
/// is bound, which is what makes a button cheap to make.
class IconSurfaceItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(IconSurface)
    /// The corner of the fill (Theme.radiusSmall).
    Q_PROPERTY(double radius READ radius WRITE setRadius NOTIFY radiusChanged)
    /// How many times it was drawn (smoke tests).
    Q_PROPERTY(int paints READ paints)

public:
    explicit IconSurfaceItem(QQuickItem* parent = nullptr);

    [[nodiscard]] double radius() const noexcept { return radius_; }
    void setRadius(double radius);
    [[nodiscard]] int paints() const noexcept { return paints_; }

    /// The themes the colours come from, for a test with no engine.
    void setThemes(Themes* themes);

    void paint(QPainter* painter) override;

signals:
    void radiusChanged();

protected:
    void componentComplete() override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;

private slots:
    void repaint();

private:
    void follow(QObject* button);
    void followThemes();
    [[nodiscard]] IconSurfaceState stateOfButton() const;

    double radius_ = 6;
    int paints_ = 0;
    QPointer<QObject> button_;
    QPointer<Themes> themes_;
};

} // namespace ghostnote::app

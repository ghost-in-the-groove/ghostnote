// SPDX-License-Identifier: AGPL-3.0-or-later
#include "icon_surface_item.hpp"

#include "themes.hpp"
#include <QHash>
#include <QMetaMethod>
#include <QMetaObject>
#include <QMetaProperty>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QQmlEngine>
#include <QRectF>
#include <QTransform>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace ghostnote::app {

namespace {

// The grid the icons are drawn on, and the width of their line on it.
constexpr double kGrid = 24.0;
constexpr double kLineWidth = 1.8;
// A disabled button's icon.
constexpr double kDimmed = 0.38;

// Reads the numbers and arc flags of an SVG path.
class Reader {
public:
    explicit Reader(const QString& text) : text_(text) {}

    // Skips what separates numbers; true while something is left.
    bool more() {
        while (at_ < text_.size() && (text_[at_].isSpace() || text_[at_] == QLatin1Char(','))) {
            ++at_;
        }
        return at_ < text_.size();
    }

    [[nodiscard]] QChar peek() const { return text_[at_]; }
    void skip() { ++at_; }

    bool number(double& value) {
        if (!more()) {
            return false;
        }
        const qsizetype start = at_;
        if (text_[at_] == QLatin1Char('-') || text_[at_] == QLatin1Char('+')) {
            ++at_;
        }
        bool dot = false;
        while (at_ < text_.size() &&
               (text_[at_].isDigit() || (text_[at_] == QLatin1Char('.') && !dot))) {
            dot = dot || text_[at_] == QLatin1Char('.');
            ++at_;
        }
        if (at_ < text_.size() &&
            (text_[at_] == QLatin1Char('e') || text_[at_] == QLatin1Char('E'))) {
            ++at_;
            if (at_ < text_.size() &&
                (text_[at_] == QLatin1Char('-') || text_[at_] == QLatin1Char('+'))) {
                ++at_;
            }
            while (at_ < text_.size() && text_[at_].isDigit()) {
                ++at_;
            }
        }
        bool ok = false;
        value = QStringView(text_).mid(start, at_ - start).toDouble(&ok);
        return ok;
    }

    // An arc's flag: one digit, which may touch the number after it.
    bool flag(bool& value) {
        if (!more() || (text_[at_] != QLatin1Char('0') && text_[at_] != QLatin1Char('1'))) {
            return false;
        }
        value = text_[at_] == QLatin1Char('1');
        ++at_;
        return true;
    }

private:
    const QString& text_;
    qsizetype at_ = 0;
};

// An SVG arc from `from` to `to` as the path's own arcs, after the SVG
// specification's endpoint to centre conversion (appendix F.6).
void arcTo(QPainterPath& path, QPointF from, double rx, double ry, double degrees, bool large,
           bool sweep, QPointF to) {
    if (from == to) {
        return;
    }
    rx = std::abs(rx);
    ry = std::abs(ry);
    if (rx == 0 || ry == 0) {
        path.lineTo(to);
        return;
    }
    const double phi = degrees * std::numbers::pi / 180.0;
    const double cosPhi = std::cos(phi);
    const double sinPhi = std::sin(phi);
    const double dx = (from.x() - to.x()) / 2;
    const double dy = (from.y() - to.y()) / 2;
    const double x1 = cosPhi * dx + sinPhi * dy;
    const double y1 = -sinPhi * dx + cosPhi * dy;
    const double grow = x1 * x1 / (rx * rx) + y1 * y1 / (ry * ry);
    if (grow > 1) {
        rx *= std::sqrt(grow);
        ry *= std::sqrt(grow);
    }
    const double numerator = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;
    const double denominator = rx * rx * y1 * y1 + ry * ry * x1 * x1;
    double factor = denominator == 0 ? 0 : std::sqrt(std::max(0.0, numerator / denominator));
    if (large == sweep) {
        factor = -factor;
    }
    const double cx1 = factor * rx * y1 / ry;
    const double cy1 = -factor * ry * x1 / rx;
    const double cx = cosPhi * cx1 - sinPhi * cy1 + (from.x() + to.x()) / 2;
    const double cy = sinPhi * cx1 + cosPhi * cy1 + (from.y() + to.y()) / 2;
    const auto angle = [](double ux, double uy, double vx, double vy) {
        return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    };
    const double start = angle(1, 0, (x1 - cx1) / rx, (y1 - cy1) / ry);
    double sweepAngle = angle((x1 - cx1) / rx, (y1 - cy1) / ry, (-x1 - cx1) / rx, (-y1 - cy1) / ry);
    if (!sweep && sweepAngle > 0) {
        sweepAngle -= 2 * std::numbers::pi;
    } else if (sweep && sweepAngle < 0) {
        sweepAngle += 2 * std::numbers::pi;
    }
    // Pieces of at most a quarter turn, each a cubic.
    const int pieces = std::max(
        1, static_cast<int>(std::ceil(std::abs(sweepAngle) / (std::numbers::pi / 2) - 1e-9)));
    const double step = sweepAngle / pieces;
    const double alpha = 4.0 / 3.0 * std::tan(step / 4);
    // The point and the tangent at angle `t` of the ellipse, turned by phi.
    const auto point = [&](double t) {
        return QPointF(cosPhi * rx * std::cos(t) - sinPhi * ry * std::sin(t),
                       sinPhi * rx * std::cos(t) + cosPhi * ry * std::sin(t));
    };
    const auto tangent = [&](double t) {
        return QPointF(-cosPhi * rx * std::sin(t) - sinPhi * ry * std::cos(t),
                       -sinPhi * rx * std::sin(t) + cosPhi * ry * std::cos(t));
    };
    const QPointF centre(cx, cy);
    double t = start;
    for (int i = 0; i < pieces; ++i) {
        const double next = t + step;
        const QPointF p0 = centre + point(t);
        const QPointF p3 = i + 1 == pieces ? to : centre + point(next);
        const QPointF c1 = p0 + alpha * tangent(t);
        const QPointF c2 = p3 - alpha * tangent(next);
        path.cubicTo(c1, c2, p3);
        t = next;
    }
}

QColor withAlpha(QColor colour, double alpha) {
    colour.setAlphaF(colour.alphaF() * static_cast<float>(alpha));
    return colour;
}

} // namespace

QPainterPath iconPathOf(const QString& svg) {
    QPainterPath path;
    Reader in(svg);
    QPointF current;
    QPointF start;
    // The control point a smooth curve reflects, and what made it.
    QPointF lastControl;
    QChar lastCommand;
    QChar command;
    while (in.more()) {
        if (in.peek().isLetter()) {
            command = in.peek();
            in.skip();
            if (command == QLatin1Char('Z') || command == QLatin1Char('z')) {
                path.closeSubpath();
                current = start;
                lastCommand = QLatin1Char('Z');
                continue;
            }
        } else if (command.isNull() || command == QLatin1Char('Z') || command == QLatin1Char('z')) {
            break;
        }
        const bool relative = command.isLower();
        const QPointF origin = relative ? current : QPointF();
        const QChar kind = command.toUpper();
        std::array<double, 7> v{};
        const int count = kind == QLatin1Char('A')                                 ? 7
                          : kind == QLatin1Char('C')                               ? 6
                          : (kind == QLatin1Char('S') || kind == QLatin1Char('Q')) ? 4
                          : (kind == QLatin1Char('H') || kind == QLatin1Char('V')) ? 1
                                                                                   : 2;
        bool ok = true;
        bool large = false;
        bool sweep = false;
        for (int i = 0; i < count && ok; ++i) {
            if (kind == QLatin1Char('A') && (i == 3 || i == 4)) {
                ok = in.flag(i == 3 ? large : sweep);
            } else {
                ok = in.number(v[static_cast<std::size_t>(i)]);
            }
        }
        if (!ok) {
            break;
        }
        const auto at = [&](int i) {
            return QPointF(v[static_cast<std::size_t>(i)] + origin.x(),
                           v[static_cast<std::size_t>(i) + 1] + origin.y());
        };
        QPointF control;
        const bool smooth = lastCommand == QLatin1Char('C') || lastCommand == QLatin1Char('S');
        const bool smoothQuad = lastCommand == QLatin1Char('Q') || lastCommand == QLatin1Char('T');
        switch (kind.unicode()) {
        case 'M':
            current = at(0);
            start = current;
            path.moveTo(current);
            // More pairs after a move are lines.
            command = relative ? QLatin1Char('l') : QLatin1Char('L');
            lastCommand = QLatin1Char('M');
            continue;
        case 'L':
            current = at(0);
            path.lineTo(current);
            break;
        case 'H':
            current = QPointF(v[0] + (relative ? current.x() : 0), current.y());
            path.lineTo(current);
            break;
        case 'V':
            current = QPointF(current.x(), v[0] + (relative ? current.y() : 0));
            path.lineTo(current);
            break;
        case 'C':
            control = at(2);
            path.cubicTo(at(0), control, at(4));
            current = at(4);
            break;
        case 'S': {
            const QPointF first = smooth ? 2 * current - lastControl : current;
            control = at(0);
            path.cubicTo(first, control, at(2));
            current = at(2);
            break;
        }
        case 'Q':
            control = at(0);
            path.quadTo(control, at(2));
            current = at(2);
            break;
        case 'T': {
            control = smoothQuad ? 2 * current - lastControl : current;
            path.quadTo(control, at(0));
            current = at(0);
            break;
        }
        case 'A': {
            const QPointF to = at(5);
            arcTo(path, current, v[0], v[1], v[2], large, sweep, to);
            current = to;
            break;
        }
        default:
            return path;
        }
        lastControl = control;
        lastCommand = kind;
    }
    return path;
}

void paintIconSurface(QPainter& painter, QSizeF size, const IconSurfaceState& state,
                      const IconSurfaceColours& colours) {
    const QColor& ink = state.nightBar ? colours.pearl : colours.ink;
    const QColor& lit = state.nightBar ? colours.lilac : colours.accentInk;
    painter.setRenderHint(QPainter::Antialiasing, true);

    // The fill: pressed, chosen, or hovered, as the button is.
    QColor fill = Qt::transparent;
    if (state.enabled) {
        if (state.down) {
            fill = state.nightBar ? withAlpha(colours.pearl, 0.18) : withAlpha(colours.ink, 0.14);
        } else if (state.checked) {
            fill = withAlpha(lit, state.nightBar ? 0.22 : 0.15);
        } else if (state.hovered) {
            fill = state.nightBar ? withAlpha(colours.pearl, 0.1) : withAlpha(colours.ink, 0.07);
        }
    }
    const double edge = state.visualFocus ? 2.0 : state.checked ? 1.0 : 0.0;
    const QRectF whole(QPointF(), size);
    if (fill.alpha() > 0) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(whole, state.radius, state.radius);
    }
    if (edge > 0) {
        QPen pen(state.visualFocus ? lit : withAlpha(lit, 0.55));
        pen.setWidthF(edge);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        // The border lies inside the rectangle.
        const double half = edge / 2;
        painter.drawRoundedRect(whole.adjusted(half, half, -half, -half),
                                std::max(0.0, state.radius - half),
                                std::max(0.0, state.radius - half));
    }

    // The icon, in the room the padding leaves.
    if (state.path.isEmpty()) {
        return;
    }
    static QHash<QString, QPainterPath> parsed;
    auto found = parsed.find(state.path);
    if (found == parsed.end()) {
        found = parsed.insert(state.path, iconPathOf(state.path));
    }
    const QRectF room(state.leftPadding, state.topPadding,
                      size.width() - state.leftPadding - state.rightPadding,
                      size.height() - state.topPadding - state.bottomPadding);
    const double scale = std::min(room.width(), room.height()) / kGrid;
    if (scale <= 0) {
        return;
    }
    QColor stroke = state.danger && state.hovered && state.enabled ? colours.dangerInk
                    : state.checked                                ? lit
                                                                   : ink;
    if (!state.enabled) {
        stroke = withAlpha(stroke, kDimmed);
    }
    QPen pen(stroke);
    pen.setWidthF(kLineWidth);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.save();
    painter.translate(room.center());
    painter.scale(scale, scale);
    painter.translate(-kGrid / 2, -kGrid / 2);
    painter.drawPath(*found);
    painter.restore();
}

IconSurfaceItem::IconSurfaceItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
}

void IconSurfaceItem::setRadius(double radius) {
    if (radius_ != radius) {
        radius_ = radius;
        update();
        emit radiusChanged();
    }
}

void IconSurfaceItem::setThemes(Themes* themes) {
    if (themes_ == themes) {
        return;
    }
    if (themes_ != nullptr) {
        disconnect(themes_, nullptr, this, nullptr);
    }
    themes_ = themes;
    followThemes();
    update();
}

void IconSurfaceItem::repaint() {
    update();
}

void IconSurfaceItem::followThemes() {
    if (themes_ != nullptr) {
        connect(themes_, &Themes::changed, this, &IconSurfaceItem::repaint, Qt::UniqueConnection);
    }
}

void IconSurfaceItem::componentComplete() {
    QQuickPaintedItem::componentComplete();
    if (themes_ == nullptr) {
        if (QQmlEngine* engine = qmlEngine(this)) {
            themes_ = engine->singletonInstance<Themes*>(QStringLiteral("Ghostnote.App"),
                                                         QStringLiteral("Themes"));
            followThemes();
        }
    }
    follow(parentItem());
}

void IconSurfaceItem::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemParentHasChanged && isComponentComplete()) {
        follow(value.item);
    }
}

// Draws again when the button changes in a way that shows.
void IconSurfaceItem::follow(QObject* button) {
    if (button_ == button) {
        return;
    }
    if (button_ != nullptr) {
        disconnect(button_, nullptr, this, nullptr);
    }
    button_ = button;
    if (button == nullptr) {
        return;
    }
    static const int repaintSlot = staticMetaObject.indexOfSlot("repaint()");
    const QMetaObject* meta = button->metaObject();
    for (const char* name :
         {"iconPath", "hovered", "down", "checked", "visualFocus", "enabled", "nightBar", "danger",
          "leftPadding", "topPadding", "rightPadding", "bottomPadding"}) {
        const QMetaProperty property = meta->property(meta->indexOfProperty(name));
        if (property.isValid() && property.hasNotifySignal()) {
            QMetaObject::connect(button, property.notifySignalIndex(), this, repaintSlot);
        }
    }
    update();
}

IconSurfaceState IconSurfaceItem::stateOfButton() const {
    IconSurfaceState state;
    state.radius = radius_;
    if (button_ == nullptr) {
        return state;
    }
    const auto flag = [this](const char* name, bool otherwise) {
        const QVariant value = button_->property(name);
        return value.isValid() ? value.toBool() : otherwise;
    };
    state.path = button_->property("iconPath").toString();
    state.enabled = flag("enabled", true);
    state.hovered = flag("hovered", false);
    state.down = flag("down", false);
    state.checked = flag("checked", false);
    state.visualFocus = flag("visualFocus", false);
    state.nightBar = flag("nightBar", false);
    state.danger = flag("danger", false);
    state.leftPadding = button_->property("leftPadding").toDouble();
    state.topPadding = button_->property("topPadding").toDouble();
    state.rightPadding = button_->property("rightPadding").toDouble();
    state.bottomPadding = button_->property("bottomPadding").toDouble();
    return state;
}

void IconSurfaceItem::paint(QPainter* painter) {
    ++paints_;
    IconSurfaceColours colours;
    if (themes_ != nullptr) {
        const ThemeColours theme = themes_->colours();
        colours = {theme.ink, theme.pearl, theme.accentInk, theme.lilac, theme.dangerInk};
    }
    paintIconSurface(*painter, size(), stateOfButton(), colours);
}

} // namespace ghostnote::app

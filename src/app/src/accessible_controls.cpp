// SPDX-License-Identifier: AGPL-3.0-or-later
#include "accessible_controls.hpp"

#include <QAccessible>
#include <QElapsedTimer>
#include <QLatin1StringView>
#include <QMetaObject>
#include <QMetaProperty>
#include <QMetaType>
#include <QObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQuickWindow>
#include <QUrl>
#include <QVariant>

#include <algorithm>
#include <cstring>

namespace ghostnote::app {

namespace {

bool named(const QMetaObject* meta, const char* name) {
    return std::strcmp(meta->className(), name) == 0;
}

QVariant read(const QObject* object, int property) {
    return property >= 0 ? object->metaObject()->property(property).read(object) : QVariant();
}

// The name of a QML type or of the C++ type behind it, without what the
// engine adds ("IconButton_QMLTYPE_12") or Qt's prefix ("QQuickMouseArea").
QString typeName(const QObject* object) {
    QString name = QString::fromLatin1(object->metaObject()->className());
    for (const QLatin1StringView mark :
         {QLatin1StringView("_QMLTYPE_"), QLatin1StringView("_QML_")}) {
        if (const qsizetype cut = name.indexOf(mark); cut >= 0) {
            name.truncate(cut);
        }
    }
    if (name.startsWith(QLatin1StringView("QQuick"))) {
        name.remove(0, 6);
    }
    return name;
}

// An item's objectName, or its id in the file that made it.
QString idOf(const QQuickItem* item) {
    if (!item->objectName().isEmpty()) {
        return item->objectName();
    }
    const QQmlContext* context = qmlContext(item);
    return context != nullptr ? context->nameForObject(item) : QString();
}

} // namespace

QString describeControl(const QQuickItem* item) {
    QString text = typeName(item);
    if (const QString id = idOf(item); !id.isEmpty()) {
        text += QLatin1Char(' ') + id;
    }
    for (const char* property : {"text", "tip", "title"}) {
        const QVariant words = item->property(property);
        if (words.metaType() == QMetaType::fromType<QString>() && !words.toString().isEmpty()) {
            text += QStringLiteral(" \"%1\"").arg(words.toString());
            break;
        }
    }
    for (const QQuickItem* above = item->parentItem(); above != nullptr;
         above = above->parentItem()) {
        if (const QString id = idOf(above); !id.isEmpty()) {
            text += QStringLiteral(" in %1").arg(id);
            break;
        }
    }
    if (const QQmlContext* context = qmlContext(item)) {
        text += QStringLiteral(" (%1)").arg(context->baseUrl().fileName());
    }
    return text;
}

namespace {

// Whether the Tab key stops at `item` and it hands the keyboard on to what it
// holds: a spin box to its number, whose stop it is.
bool handsOn(const QQuickItem* item) {
    return item->activeFocusOnTab() && item->isFocusScope();
}

} // namespace

QQuickItem* tabStop(QQuickItem* item) {
    QQuickItem* stop = item;
    for (QQuickItem* above = item; above != nullptr; above = above->parentItem()) {
        if (above->activeFocusOnTab()) {
            stop = above;
            break;
        }
    }
    for (QQuickItem* above = stop->parentItem(); above != nullptr; above = above->parentItem()) {
        if (handsOn(above)) {
            return above;
        }
    }
    return stop;
}

namespace {

// Whether the Tab key stops at one of the row of choices `radio` is in: the
// arrows go from it to the others.
bool inReachedRow(const QQuickItem* radio) {
    const QQuickItem* row = radio->parentItem();
    return row != nullptr &&
           std::ranges::any_of(row->childItems(), [radio](const QQuickItem* other) {
               return other->metaObject() == radio->metaObject() && other->activeFocusOnTab();
           });
}

void addTabStops(QQuickItem* item, QList<QQuickItem*>& stops) {
    // A popup's controls are reached in the popup, while it shows.
    if (!item->isVisible() || !item->isEnabled() || item->inherits("QQuickOverlay")) {
        return;
    }
    if (item->activeFocusOnTab()) {
        stops.append(item);
        if (handsOn(item)) {
            return;
        }
    }
    for (QQuickItem* child : item->childItems()) {
        addTabStops(child, stops);
    }
}

} // namespace

QList<QQuickItem*> tabStops(QQuickItem* root) {
    QList<QQuickItem*> stops;
    if (root != nullptr) {
        addTabStops(root, stops);
    }
    return stops;
}

bool inPopup(const QQuickItem* item) {
    for (const QQuickItem* above = item; above != nullptr; above = above->parentItem()) {
        if (above->inherits("QQuickOverlay")) {
            return true;
        }
    }
    return false;
}

const QQuickItem* viewHiding(const QQuickItem* item) {
    // What half a pixel of rounding leaves over the edge is in view.
    constexpr double kSlack = 0.5;
    const auto shows = [](double from, double to, double size) {
        return (from >= -kSlack && to <= size + kSlack) || (from <= kSlack && to >= size - kSlack);
    };
    for (const QQuickItem* view = item->parentItem(); view != nullptr; view = view->parentItem()) {
        if (!view->inherits("QQuickFlickable")) {
            continue;
        }
        const QRectF box = item->mapRectToItem(view, QRectF(0, 0, item->width(), item->height()));
        if (!shows(box.left(), box.right(), view->width()) ||
            !shows(box.top(), box.bottom(), view->height())) {
            return view;
        }
    }
    return nullptr;
}

AccessibleControls::Type AccessibleControls::typeOf(const QMetaObject* meta) {
    // The types met last, before the table: a walk meets a few types again
    // and again.
    Recent& recent = recent_[(reinterpret_cast<quintptr>(meta) >> 4) % recent_.size()];
    if (recent.meta == meta) {
        return recent.type;
    }
    if (const auto known = types_.constFind(meta); known != types_.cend()) {
        recent.meta = meta;
        recent.type = *known;
        return *known;
    }
    Type type;
    for (const QMetaObject* base = meta; base != nullptr; base = base->superClass()) {
        if (named(base, "QQuickAbstractButton")) {
            type.kind = Kind::Button;
        } else if (named(base, "QQuickTextInput") || named(base, "QQuickTextEdit") ||
                   named(base, "QQuickSlider") || named(base, "QQuickRangeSlider") ||
                   named(base, "QQuickDial") || named(base, "QQuickSpinBox") ||
                   named(base, "QQuickComboBox") || named(base, "QQuickTumbler")) {
            type.kind = Kind::Value;
        } else if (named(base, "QQuickMouseArea")) {
            type.kind = Kind::MouseArea;
        } else if (named(base, "QQuickAccessibleAttached")) {
            type.part = Part::Accessible;
        } else if (named(base, "QQuickTapHandler") || named(base, "QQuickDragHandler")) {
            type.part = Part::Handler;
        } else {
            continue;
        }
        break;
    }
    type.text = meta->indexOfProperty("text");
    type.readOnly = meta->indexOfProperty("readOnly");
    type.acceptedButtons = meta->indexOfProperty("acceptedButtons");
    type.enabled = meta->indexOfProperty("enabled");
    type.name = meta->indexOfProperty("name");
    type.role = meta->indexOfProperty("role");
    type.ignored = meta->indexOfProperty("ignored");
    types_.insert(meta, type);
    recent.meta = meta;
    recent.type = type;
    return type;
}

const QObject* AccessibleControls::attachedTo(const QQuickItem* item, bool& tapped) {
    const QObject* accessible = nullptr;
    tapped = false;
    for (const QObject* child : item->children()) {
        // Most are the items it holds, which the walk visits by themselves.
        if (child->isQuickItemType()) {
            continue;
        }
        const Type part = typeOf(child->metaObject());
        if (part.part == Part::Accessible) {
            accessible = child;
        } else if (part.part == Part::Handler && read(child, part.enabled).toBool()) {
            tapped = true;
        }
    }
    return accessible;
}

QVariant AccessibleControls::accessible(const QObject* attached, int Type::* property) {
    return attached != nullptr ? read(attached, typeOf(attached->metaObject()).*property)
                               : QVariant();
}

namespace {

// The engine that made `root` or what it shows, if any did.
QQmlEngine* engineOf(QQuickItem* root) {
    if (QQmlEngine* engine = qmlEngine(root)) {
        return engine;
    }
    if (QQmlEngine* engine = root->window() != nullptr ? qmlEngine(root->window()) : nullptr) {
        return engine;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQmlEngine* engine = engineOf(child)) {
            return engine;
        }
    }
    return nullptr;
}

} // namespace

void AccessibleControls::walk(QQuickItem* root) {
    // A view makes the rows it holds in reserve a little at a time between
    // frames, and puts each in place before its bindings run: one judged
    // then would have no words yet. They are finished first, as the next
    // frames would.
    if (root != nullptr) {
        if (const QQmlEngine* engine = engineOf(root)) {
            if (QQmlIncubationController* incubation = engine->incubationController()) {
                QElapsedTimer waited;
                waited.start();
                while (incubation->incubatingObjectCount() > 0 && waited.elapsed() < 5000) {
                    incubation->incubateFor(5);
                }
            }
        }
    }
    QElapsedTimer clock;
    clock.start();
    if (root != nullptr) {
        visit(root);
    }
    ++walks_;
    nanoseconds_ += clock.nsecsElapsed();
}

void AccessibleControls::visit(QQuickItem* item) {
    if (!item->isVisible()) {
        return;
    }
    ++items_;
    bool tapped = false;
    const QObject* attached = attachedTo(item, tapped);
    const Type type = typeOf(item->metaObject());
    if (!accessible(attached, &Type::ignored).toBool()) {
        switch (type.kind) {
        case Kind::MouseArea:
            // An area clicks for the item it lies in, unless it says what it
            // is itself.
            if (item->isEnabled() && read(item, type.acceptedButtons).toInt() != 0) {
                if (QQuickItem* parent = item->parentItem();
                    parent != nullptr && accessible(attached, &Type::role).toInt() == 0) {
                    bool parentTapped = false;
                    check(parent, attachedTo(parent, parentTapped));
                } else {
                    check(item, attached);
                }
            }
            break;
        case Kind::Value:
            // Text that only shows is no control.
            if (!read(item, type.readOnly).toBool() || item->activeFocusOnTab()) {
                check(item, attached);
            }
            break;
        case Kind::Button:
            check(item, attached);
            break;
        case Kind::None:
            if (tapped || item->activeFocusOnTab()) {
                check(item, attached);
            }
            break;
        }
    }
    // What a field or a slider holds is part of it.
    if (type.kind == Kind::Value) {
        return;
    }
    for (QQuickItem* child : item->childItems()) {
        visit(child);
    }
}

void AccessibleControls::check(QQuickItem* control, const QObject* attached) {
    // A view can abandon a delegate before taking its items out of the
    // window. Its invalid context will never finish binding those controls.
    if (const auto* context = qmlContext(control); context != nullptr && !context->isValid()) {
        return;
    }
    ++controls_;
    if (accessible(attached, &Type::ignored).toBool()) {
        return;
    }
    const Type type = typeOf(control->metaObject());
    const bool hasName =
        !accessible(attached, &Type::name).toString().isEmpty() ||
        (type.kind == Kind::Button && !read(control, type.text).toString().isEmpty());
    const bool hasRole = type.kind == Kind::Button || type.kind == Kind::Value ||
                         accessible(attached, &Type::role).toInt() != 0;
    const bool reached = control->activeFocusOnTab() ||
                         (accessible(attached, &Type::role).toInt() == QAccessible::RadioButton &&
                          inReachedRow(control));
    if (hasName && hasRole && reached) {
        return;
    }
    if (const auto known = reported_.constFind(control);
        known != reported_.cend() && !known->isNull()) {
        return;
    }
    reported_.insert(control, QPointer<QQuickItem>(control));
    QStringList lacks;
    if (!hasName) {
        lacks.append(QStringLiteral("a name"));
    }
    if (!hasRole) {
        lacks.append(QStringLiteral("a role"));
    }
    if (!reached) {
        lacks.append(QStringLiteral("the Tab key"));
    }
    const QString problem = QStringLiteral("%1 lacks %2")
                                .arg(describeControl(control), lacks.join(QStringLiteral(", ")));
    if (!problems_.contains(problem)) {
        problems_.append(problem);
    }
}

} // namespace ghostnote::app

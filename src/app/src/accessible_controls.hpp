// SPDX-License-Identifier: AGPL-3.0-or-later
// The controls a window shows that a person could not name or reach from the
// keyboard: what the smoke test holds every panel to (ADR-0235).
#pragma once

#include <QHash>
#include <QList>
#include <QPointer>
#include <QQuickItem>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <array>

struct QMetaObject;

namespace ghostnote::app {

/// Walks the items a window shows and looks at each control among them,
/// whatever a person clicks, drags or types into: it must have an accessible
/// name and a role, and the Tab key must reach it (ADR-0235), or for a radio
/// button one of those beside it, from which the arrows go to the others.
///
/// A control is a Qt Quick Controls button, a value control (a field, a
/// slider, a spin box, a combo box), an item a `TapHandler` or a
/// `DragHandler` makes clickable, the item a `MouseArea` that takes a button
/// lies in (or the area itself, when it has a role of its own), and any item
/// the Tab key reaches. A button is named by its text when it has no
/// `Accessible.name`, and Qt gives the controls of its own a role; every other
/// control declares both. An item with `Accessible.ignored: true` is no
/// control, though what it holds may be; what a value control holds is its
/// own. Only the smoke test walks: the app pays nothing for it.
class AccessibleControls {
public:
    /// Looks at every control `root` shows, itself included, and keeps those
    /// lacking a name, a role or the Tab key. The rows a view is still making
    /// (put in place before their bindings run) are made first.
    void walk(QQuickItem* root);

    /// The controls found lacking, each once, in the order found: what and
    /// where each is, and what it lacks.
    [[nodiscard]] const QStringList& problems() const { return problems_; }
    /// How many walks ran, the items and the controls they looked at in all,
    /// and how long they took.
    [[nodiscard]] int walks() const { return walks_; }
    [[nodiscard]] qint64 items() const { return items_; }
    [[nodiscard]] qint64 controls() const { return controls_; }
    [[nodiscard]] qint64 nanoseconds() const { return nanoseconds_; }

private:
    enum class Kind : unsigned char {
        None,      ///< no control by its type
        Button,    ///< named by its text, its role from Qt
        Value,     ///< a field, a slider, a box: its role from Qt, a name given
        MouseArea, ///< clicks for the item it lies in, or for itself
    };
    enum class Part : unsigned char {
        None,
        Accessible, ///< `Accessible` attached to its item
        Handler,    ///< a TapHandler or DragHandler of its item
    };
    /// What a type is to the walk, and where its properties are: worked out
    /// once for each type, so that a walk reads no property by its name.
    struct Type {
        Kind kind = Kind::None;
        Part part = Part::None;
        int text = -1;            ///< a button's
        int readOnly = -1;        ///< a field's
        int acceptedButtons = -1; ///< a MouseArea's
        int enabled = -1;         ///< a pointer handler's
        int name = -1;            ///< Accessible's
        int role = -1;
        int ignored = -1;
    };

    void visit(QQuickItem* item);
    void check(QQuickItem* control, const QObject* accessible);
    [[nodiscard]] Type typeOf(const QMetaObject* meta);
    /// The `Accessible` attached to `item`, if it has one; `tapped` says
    /// whether a pointer handler makes it clickable.
    [[nodiscard]] const QObject* attachedTo(const QQuickItem* item, bool& tapped);
    [[nodiscard]] QVariant accessible(const QObject* attached, int Type::* property);

    QHash<const QMetaObject*, Type> types_;
    /// A type met lately, kept where its address points to.
    struct Recent {
        const QMetaObject* meta = nullptr;
        Type type;
    };
    std::array<Recent, 64> recent_;
    /// The controls found lacking, not described again while they live.
    QHash<const QQuickItem*, QPointer<QQuickItem>> reported_;
    QStringList problems_;
    int walks_ = 0;
    qint64 items_ = 0;
    qint64 controls_ = 0;
    qint64 nanoseconds_ = 0;
};

/// The control the Tab key stopped at while `item` has the keyboard: itself,
/// or the one above it that hands the keyboard on (a spin box to its number).
[[nodiscard]] QQuickItem* tabStop(QQuickItem* item);

/// The controls under `root` the Tab key should stop at, in the order of the
/// items: shown, enabled and taking the Tab key, outside the popups.
[[nodiscard]] QList<QQuickItem*> tabStops(QQuickItem* root);

/// Whether `item` lies in a popup.
[[nodiscard]] bool inPopup(const QQuickItem* item);

/// The first view (a `Flickable`) around `item` that does not show it whole,
/// or is not filled by it where it is longer than the view; null when all do.
[[nodiscard]] const QQuickItem* viewHiding(const QQuickItem* item);

/// What and where a control is, as the problems name it: its type, its id,
/// its words, the nearest item above it with an id, and its file.
[[nodiscard]] QString describeControl(const QQuickItem* item);

} // namespace ghostnote::app

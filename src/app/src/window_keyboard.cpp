// SPDX-License-Identifier: AGPL-3.0-or-later
#include "window_keyboard.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QList>
#include <QMetaObject>
#include <QVariant>
#include <QWindow>

#include <algorithm>
#include <iterator>
#include <utility>

namespace ghostnote::app {

namespace {

// Whether `popup` takes the keyboard as it opens: a tooltip does not.
bool takesKeyboard(const QObject* popup) {
    return popup->property("focus").toBool();
}

// A menu's items are clicked by their menu.
bool isButton(const QQuickItem* item) {
    return item != nullptr && item->inherits("QQuickAbstractButton") &&
           !item->inherits("QQuickMenuItem") && !item->inherits("QQuickMenuBarItem");
}

// Of several lines, or of one that wraps.
bool isField(const QQuickItem* item) {
    return item != nullptr && item->inherits("QQuickTextEdit");
}

bool isPlain(const QKeyEvent& key) {
    return (key.modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier;
}

bool isEnter(const QKeyEvent& key) {
    return key.key() == Qt::Key_Return || key.key() == Qt::Key_Enter;
}

} // namespace

WindowKeyboard::WindowKeyboard(QObject* parent) : QObject(parent) {}

void WindowKeyboard::setOverlay(QQuickItem* overlay) {
    if (overlay_ == overlay) {
        return;
    }
    if (overlay_ != nullptr) {
        disconnect(overlay_.data(), nullptr, this, nullptr);
    }
    if (window_ != nullptr) {
        disconnect(window_.data(), nullptr, this, nullptr);
    }
    overlay_ = overlay;
    window_ = overlay != nullptr ? overlay->window() : nullptr;
    if (window_ != nullptr) {
        connect(overlay, &QQuickItem::childrenChanged, this, &WindowKeyboard::popupsChanged);
        connect(window_, &QQuickWindow::activeFocusItemChanged, this, &WindowKeyboard::focusMoved);
    }
    popupsChanged();
    focusMoved();
    emit overlayChanged();
}

void WindowKeyboard::setHome(QQuickItem* home) {
    if (home_ == home) {
        return;
    }
    home_ = home;
    settleSoon();
    emit homeChanged();
}

void WindowKeyboard::focusMoved() {
    QQuickItem* now = window_ != nullptr ? window_->activeFocusItem() : nullptr;
    if (now_ != now) {
        if (now_ != nullptr) {
            disconnect(now_.data(), &QQuickItem::visibleChanged, this, nullptr);
        }
        now_ = now;
        if (now != nullptr) {
            // Hidden, it would go on taking what is typed.
            connect(now, &QQuickItem::visibleChanged, this, &WindowKeyboard::settleSoon);
        }
        watchKeys(now);
    }
    const bool inPopup = popupOf(now) != nullptr;
    // At once, as a card opens in the same move that gives the score the
    // keyboard before it.
    if (!inPopup && canHave(now)) {
        last_ = now;
    }
    if (!inPopup && now != nullptr && !isWindows(now)) {
        rest_ = restAround(now);
    }
    if (inPopup_ != inPopup) {
        inPopup_ = inPopup;
        emit inPopupChanged();
    }
    settleSoon();
}

void WindowKeyboard::watchKeys(QQuickItem* item) {
    for (const QPointer<QQuickItem>& watched : {button_, field_}) {
        if (watched != nullptr) {
            watched->removeEventFilter(this);
        }
    }
    button_ = isButton(item) ? item : nullptr;
    field_ = isField(item) ? item : nullptr;
    if (button_ != nullptr || field_ != nullptr) {
        item->installEventFilter(this);
    }
}

bool WindowKeyboard::eventFilter(QObject* watched, QEvent* event) {
    const bool press = event->type() == QEvent::KeyPress;
    if (asking_ || (!press && event->type() != QEvent::ShortcutOverride)) {
        return QObject::eventFilter(watched, event);
    }
    auto* key = static_cast<QKeyEvent*>(event);
    if (watched == field_.data()) {
        const bool tab = key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab;
        if (!press || !tab || (key->modifiers() & ~Qt::ShiftModifier) != Qt::NoModifier) {
            return false;
        }
        const bool on = key->key() == Qt::Key_Tab && key->modifiers() == Qt::NoModifier;
        key->accept();
        if (QQuickItem* next = field_->nextItemInFocusChain(on); next != nullptr) {
            next->forceActiveFocus(on ? Qt::TabFocusReason : Qt::BacktabFocusReason);
        }
        return true;
    }
    if (watched != button_.data() || !isPlain(*key)) {
        return false;
    }
    if (press) {
        if (!isEnter(*key)) {
            return false;
        }
        key->accept(); // for no one else: not the default button of its dialog
        if (!key->isAutoRepeat()) {
            enterOnButton(*key);
        }
        return true;
    }
    if ((key->key() != Qt::Key_Space && !isEnter(*key)) ||
        !button_->property("visualFocus").toBool()) {
        return false;
    }
    key->accept();
    return true;
}

void WindowKeyboard::enterOnButton(const QKeyEvent& key) {
    const QPointer<QQuickItem> button = button_;
    // Some have a use of their own for it, and some platforms click with it.
    QKeyEvent own(QEvent::KeyPress, key.key(), key.modifiers(), key.text());
    asking_ = true;
    QCoreApplication::sendEvent(button, &own);
    asking_ = false;
    if (own.isAccepted()) {
        return;
    }
    // What Space does, so that it is a click in every way.
    for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        if (button != nullptr) {
            QKeyEvent space(type, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
            QCoreApplication::sendEvent(button, &space);
        }
    }
}

// A popup is put in the overlay before it says that it opens, and taken out of
// it as it finishes closing, just before Qt gives the keyboard back to the item
// that had it when the popup opened, whatever has it by then.
void WindowKeyboard::popupsChanged() {
    const QList<QQuickItem*> shown =
        overlay_ != nullptr ? overlay_->childItems() : QList<QQuickItem*>();
    bool moves = false;
    std::erase_if(popups_, [&shown, &moves](const Popup& popup) {
        const bool gone = !shown.contains(popup.item);
        moves = moves || (gone && popup.takes);
        return gone;
    });
    if (moves && before_ == nullptr) {
        before_ = now_;
        settleSoon();
    }
    for (QQuickItem* item : shown) {
        const QObject* popup = item->parent();
        // What darkens the window behind a modal popup is there too.
        if (popup == nullptr || popup->metaObject()->indexOfSignal("aboutToHide()") < 0 ||
            std::ranges::any_of(popups_,
                                [item](const Popup& known) { return known.item == item; })) {
            continue;
        }
        popups_.push_back({.item = item, .takes = takesKeyboard(popup), .leaving = false});
        connect(popup, SIGNAL(aboutToShow()), this, SLOT(popupOpens()), Qt::UniqueConnection);
        connect(popup, SIGNAL(aboutToHide()), this, SLOT(popupLeaves()), Qt::UniqueConnection);
    }
}

void WindowKeyboard::popupOpens() {
    const QObject* popup = sender();
    const auto at = std::ranges::find_if(
        popups_, [popup](const Popup& open) { return open.item->parent() == popup; });
    if (at == popups_.end()) {
        return;
    }
    at->takes = takesKeyboard(popup);
    at->leaving = false;
    opened_ = opened_ || at->takes;
    std::rotate(at, std::next(at), popups_.end());
    settleSoon();
}

void WindowKeyboard::popupLeaves() {
    const QObject* popup = sender();
    const auto at = std::ranges::find_if(
        popups_, [popup](const Popup& open) { return open.item->parent() == popup; });
    if (at != popups_.end()) {
        at->leaving = true;
        settleSoon();
    }
}

// After what is going on has ended: a popup that closes and the item pressed
// then, or the dialog its command opens, are one move of the keyboard.
void WindowKeyboard::settleSoon() {
    if (queued_) {
        return;
    }
    queued_ = true;
    QMetaObject::invokeMethod(this, &WindowKeyboard::settle, Qt::QueuedConnection);
}

void WindowKeyboard::settle() {
    queued_ = false;
    const bool opened = std::exchange(opened_, false);
    const QPointer<QQuickItem> before = std::exchange(before_, nullptr);
    if (window_ == nullptr) {
        return;
    }
    if (now_ == nullptr) {
        // A command run from a panel's own window opened something here.
        if (opened && panelHasKeyboard()) {
            window_->requestActivate();
        }
        return;
    }
    const int popup = openAt(popupOf(now_));
    const int popupBefore = canHave(before) ? openAt(popupOf(before)) : -1;
    const auto modal =
        std::ranges::find_if(popups_.rbegin(), popups_.rend(), [](const Popup& open) {
            return open.takes && !open.leaving && open.item->parent()->property("modal").toBool();
        });
    const int least = modal != popups_.rend() ? openAt(modal->item) : -1;
    if (popup < least) {
        QQuickItem* item = popupBefore >= least ? before.data() : modal->item;
        item->forceActiveFocus(Qt::PopupFocusReason);
        return;
    }
    // What was gone to while the popup faded keeps it, in a popup or not.
    if (popup < 0 && now_ != before && canHave(before) &&
        (popupBefore >= 0 || popupOf(before) == nullptr)) {
        before->forceActiveFocus(Qt::PopupFocusReason);
        return;
    }
    if (canHave(now_)) {
        return;
    }
    if (popup >= 0) {
        passOnIn(popup);
        return;
    }
    for (QQuickItem* item : {last_.data(), rest_.data(), home_.data()}) {
        if (canHave(item)) {
            item->forceActiveFocus(Qt::OtherFocusReason);
            return;
        }
    }
}

void WindowKeyboard::passOnIn(int least) {
    const QPointer<QQuickItem> gone = now_;
    // With its ring, when what went showed one.
    const Qt::FocusReason reason =
        gone->property("visualFocus").toBool() ? Qt::TabFocusReason : Qt::OtherFocusReason;
    // The one before first: the one after may be another row's.
    for (const bool forward : {false, true}) {
        QQuickItem* next = gone->nextItemInFocusChain(forward);
        if (next != gone && canHave(next) && openAt(popupOf(next)) >= least) {
            next->forceActiveFocus(reason);
            return;
        }
    }
    // No other there takes keys: the popup itself, for its Escape. It would
    // give them back to the one that went while that one is its focus.
    QQuickItem* popup = popupOf(gone);
    gone->setFocus(false);
    popup->forceActiveFocus(Qt::PopupFocusReason);
}

bool WindowKeyboard::canHave(const QQuickItem* item) const {
    if (item == nullptr || item->window() != window_ || !item->isVisible() || !item->isEnabled()) {
        return false;
    }
    // Nobody's: the window's own items, and a Loader or a list left with the
    // keyboard that what was in it had.
    const bool loader = item->inherits("QQuickLoader");
    if (isWindows(item) || (loader && !item->property("active").toBool())) {
        return false;
    }
    return !(loader || (item->inherits("QQuickItemView") && !item->activeFocusOnTab())) ||
           restAround(item) == nullptr;
}

bool WindowKeyboard::isWindows(const QQuickItem* item) const {
    return item == window_->contentItem() ||
           item == window_->property("contentItem").value<QQuickItem*>();
}

QQuickItem* WindowKeyboard::restAround(const QQuickItem* item) {
    for (; item != nullptr; item = item->parentItem()) {
        // No such property, or none given: an invalid or null value.
        if (auto* rest = item->property("keyboardRest").value<QQuickItem*>(); rest != nullptr) {
            return rest;
        }
    }
    return nullptr;
}

QQuickItem* WindowKeyboard::popupOf(QQuickItem* item) const {
    if (overlay_ == nullptr) {
        return nullptr;
    }
    while (item != nullptr && item->parentItem() != overlay_) {
        item = item->parentItem();
    }
    return item;
}

int WindowKeyboard::openAt(const QQuickItem* popup) const {
    const auto at =
        std::ranges::find_if(popups_, [popup](const Popup& open) { return open.item == popup; });
    return at != popups_.end() && !at->leaving
               ? static_cast<int>(std::ranges::distance(popups_.begin(), at))
               : -1;
}

bool WindowKeyboard::panelHasKeyboard() const {
    const QWindow* window = QGuiApplication::focusWindow();
    while (window != nullptr && window != window_.data()) {
        window = window->transientParent();
    }
    return window != nullptr && QGuiApplication::focusWindow() != window_.data();
}

} // namespace ghostnote::app

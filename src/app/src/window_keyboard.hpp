// SPDX-License-Identifier: AGPL-3.0-or-later
// Who has the keyboard in a window as its popups open and close and its items
// come and go (ADR-0482).
#pragma once

#include <QEvent>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtQml/qqmlregistration.h>

#include <vector>

class QKeyEvent;

namespace ghostnote::app {

/// Keeps the keyboard of one window where it can be used, one of these in each
/// window. In order, it is that of:
///   1. the modal popup opened last, or a popup over it;
///   2. the item that has it, when it can: shown, enabled and in the window. A
///      popup that ends its fade takes it from nothing that got it meanwhile.
///      One that goes in an open popup, modal or not, passes it on to the one
///      before it there, or else the one after;
///   3. the last item outside the popups that had it and still can;
///   4. the `keyboardRest` of the panel that had it (an item of the panel, in
///      a property of that name of the panel's root), so that a view that
///      changes or a card that goes leaves the panel's keys at hand;
///   5. `home`.
/// So a popup never says who has the keyboard next: only what a person goes to
/// takes it. It is looked at once, after what moved it, and never per frame.
///
/// On a button Space and Enter do what a click does (ADR-0235), for every
/// button of the window. Space goes before the window's own shortcut only while
/// the button shows that it has the keyboard (visualFocus): a click leaves no
/// ring, and the key is then the song's. In a field of several lines Tab and
/// Shift+Tab go to the next control and the one before, as in every other one:
/// Qt writes a tab there, and the keyboard could not leave it.
class WindowKeyboard : public QObject {
    Q_OBJECT
    QML_ELEMENT
    /// Where the window's popups show (`window.Overlay.overlay`), which also
    /// says which window it is.
    Q_PROPERTY(QQuickItem* overlay READ overlay WRITE setOverlay NOTIFY overlayChanged)
    /// What has the keyboard when nothing else can.
    Q_PROPERTY(QQuickItem* home READ home WRITE setHome NOTIFY homeChanged)
    /// Whether a popup of the window has it.
    Q_PROPERTY(bool inPopup READ inPopup NOTIFY inPopupChanged)

public:
    explicit WindowKeyboard(QObject* parent = nullptr);

    [[nodiscard]] QQuickItem* overlay() const { return overlay_; }
    void setOverlay(QQuickItem* overlay);
    [[nodiscard]] QQuickItem* home() const { return home_; }
    void setHome(QQuickItem* home);
    [[nodiscard]] bool inPopup() const noexcept { return inPopup_; }

    /// The keys of the button or field that has the keyboard, the only item
    /// watched.
    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void overlayChanged();
    void homeChanged();
    void inPopupChanged();

private slots:
    // Named, as the popups' type is not public: theirs are connected by name.
    void popupOpens();
    void popupLeaves();

private:
    struct Popup {
        QQuickItem* item;
        /// Whether it takes the keyboard as it opens: a tooltip does not.
        bool takes;
        /// Whether it is closing, still shown while it fades.
        bool leaving;
    };

    void focusMoved();
    void popupsChanged();
    /// Watches the keys of `item` when it is a button or a field of several
    /// lines, and no other's.
    void watchKeys(QQuickItem* item);
    /// What an Enter does on the button.
    void enterOnButton(const QKeyEvent& key);
    void settleSoon();
    void settle();
    /// Gives the keyboard of `now_`, which cannot have it, to another item of
    /// the popups from `least` on.
    void passOnIn(int least);
    [[nodiscard]] bool canHave(const QQuickItem* item) const;
    /// Whether it is one of the window's own, which hold all the others.
    [[nodiscard]] bool isWindows(const QQuickItem* item) const;
    /// The `keyboardRest` of the nearest panel around `item`, or null.
    [[nodiscard]] static QQuickItem* restAround(const QQuickItem* item);
    /// The popup `item` is in, or null.
    [[nodiscard]] QQuickItem* popupOf(QQuickItem* item) const;
    /// Where `popup` is among the ones open, from the first opened; -1 when it
    /// is null or closing.
    [[nodiscard]] int openAt(const QQuickItem* popup) const;
    [[nodiscard]] bool panelHasKeyboard() const;

    QPointer<QQuickItem> overlay_;
    QPointer<QQuickItem> home_;
    QPointer<QQuickWindow> window_;
    std::vector<Popup> popups_;
    /// The item that has the keyboard; null while another window has it.
    QPointer<QQuickItem> now_;
    /// The last one outside the popups that could have it.
    QPointer<QQuickItem> last_;
    /// Where the panel that had it last, outside the popups, keeps it.
    QPointer<QQuickItem> rest_;
    /// The one that had it as a popup finished closing, before Qt moved it.
    QPointer<QQuickItem> before_;
    /// The one of the two whose keys are watched, which has the keyboard; the
    /// other is null.
    QPointer<QQuickItem> button_;
    QPointer<QQuickItem> field_;
    /// Whether an Enter is being given to the button, to see if it has a use
    /// of its own for it.
    bool asking_ = false;
    /// Whether a popup that takes the keyboard has just opened.
    bool opened_ = false;
    bool inPopup_ = false;
    bool queued_ = false;
};

} // namespace ghostnote::app

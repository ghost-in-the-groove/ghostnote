// SPDX-License-Identifier: AGPL-3.0-or-later
// Who has the keyboard in a window as its popups open and close and its items
// come and go (ADR-0482).
#pragma once

#include <QEvent>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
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
/// Qt writes a tab there, and the keyboard could not leave it. In any field Undo
/// and Redo are the field's while something typed in it is not written, and the
/// song's otherwise: with nothing typed, or since it was written, by an Enter
/// (which in a field of several lines is only one line more), by writeField() or
/// by leaving the field, when it says that it writes then (a `writesOnLeaving`
/// of its own that is true). Redo goes where the last Undo went. Such a field
/// also writes as the pointer presses anything but itself, before that is
/// pressed: most controls leave the keyboard where it is, and one that changes
/// what the field shows would lose what was typed.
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
    /// Whether the field that has it holds something typed that goes into the
    /// song as the field is left, or with writeField().
    Q_PROPERTY(bool typed READ typed NOTIFY typedChanged)

public:
    explicit WindowKeyboard(QObject* parent = nullptr);

    [[nodiscard]] QQuickItem* overlay() const { return overlay_; }
    void setOverlay(QQuickItem* overlay);
    [[nodiscard]] QQuickItem* home() const { return home_; }
    void setHome(QQuickItem* home);
    [[nodiscard]] bool inPopup() const noexcept { return inPopup_; }
    [[nodiscard]] bool typed() const noexcept { return toWrite_; }

    /// Has the field with the keyboard write what is typed in it, as leaving it
    /// does, for a command that takes the song as it is: saving it, closing it.
    Q_INVOKABLE void writeField();

    /// The keys of the button or field that has the keyboard, the only item
    /// watched, and the presses on the window.
    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void overlayChanged();
    void homeChanged();
    void inPopupChanged();
    void typedChanged();

private slots:
    // Named, as the popups' type is not public: theirs are connected by name.
    void popupOpens();
    void popupLeaves();
    void popupGone();
    void fieldChanged();
    void readTyped();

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
    /// Watches the keys of `item` when it is a button or a field, and no
    /// other's.
    void watchKeys(QQuickItem* item);
    /// Whether what the field says is one of the values it takes.
    [[nodiscard]] bool fieldAcceptable() const;
    /// Takes what the field says as written, if it can be.
    void fieldWritten();
    /// Whether `at`, in the window, is on the field, or on the box it is the
    /// number of.
    [[nodiscard]] bool onField(const QPointF& at) const;
    /// Whether something typed in the field is not written.
    [[nodiscard]] bool fieldUnwritten() const;
    /// Whether `key` undoes or redoes, and the field has nothing typed that is
    /// not written, nor anything of its own to do again before the song.
    [[nodiscard]] bool undoIsSongs(const QKeyEvent& key) const;
    /// What an Enter does on the button.
    void enterOnButton(const QKeyEvent& key);
    void settleSoon();
    void settle();
    /// Shows again that `now_` has the keyboard, when it did as the popup that
    /// gave it back opened.
    void giveRingBack();
    /// Gives the keyboard of `now_`, which cannot have it, to another item of
    /// the popups from `least` on.
    void passOnIn(int least);
    [[nodiscard]] bool canHave(const QQuickItem* item) const;
    /// Whether it is one of the window's own, which hold all the others.
    [[nodiscard]] bool isWindows(const QQuickItem* item) const;
    /// The `keyboardRest` of the nearest panel around `item`, or of the one a
    /// Loader shows; null when there is none.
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
    /// Those that showed that they had it as a popup took it from them: Qt gives
    /// it back without the ring, and Space goes by the ring.
    std::vector<QPointer<QQuickItem>> ringed_;
    /// The one of the two whose keys are watched, which has the keyboard; the
    /// other is null.
    QPointer<QQuickItem> button_;
    QPointer<QQuickItem> field_;
    /// The last field written, what it said, and whether something was typed in
    /// it since: the field's own Undo goes back past that.
    QPointer<QQuickItem> written_;
    QString writtenText_;
    bool typed_ = false;
    /// What typed() answers.
    bool toWrite_ = false;
    /// Whether the field is being given an Undo or a Redo.
    bool stepping_ = false;
    /// Whether the last Undo given in the field was the song's.
    bool songUndone_ = false;
    /// Whether an Enter is being given to the button, to see if it has a use
    /// of its own for it.
    bool asking_ = false;
    /// Whether a popup that takes the keyboard has just opened.
    bool opened_ = false;
    bool inPopup_ = false;
    bool queued_ = false;
};

} // namespace ghostnote::app

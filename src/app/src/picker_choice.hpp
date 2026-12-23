// SPDX-License-Identifier: AGPL-3.0-or-later
// Which choice of a picker's list is the chosen one, across new lists.
#pragma once

#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// Keeps the chosen index of a `ComboBox` when it gets a new list. Qt goes to
/// the first choice then, and a binding of `currentIndex` whose value is still
/// the same is not read again: the picker would name another choice than the
/// one its owner has. The index is put back as Qt itself sets it, so that the
/// owner's binding stays.
class PickerChoice : public QObject {
    Q_OBJECT
    QML_ELEMENT
    /// The `ComboBox`.
    Q_PROPERTY(QQuickItem* picker READ picker WRITE setPicker NOTIFY pickerChanged)
    /// Off for a list that starts again at its first choice each time.
    Q_PROPERTY(bool kept READ kept WRITE setKept NOTIFY keptChanged)

public:
    explicit PickerChoice(QObject* parent = nullptr);

    [[nodiscard]] QQuickItem* picker() const { return picker_; }
    void setPicker(QQuickItem* picker);
    [[nodiscard]] bool kept() const noexcept { return kept_; }
    void setKept(bool kept);

signals:
    void pickerChanged();
    void keptChanged();

private slots:
    // Named, as the picker's type is not public: its signals are connected by
    // name. A new list changes the delegate model, then the index, then says
    // that the model has changed.
    void listGoes();
    void indexChanged();
    void listCame();

private:
    [[nodiscard]] int index() const;

    QPointer<QQuickItem> picker_;
    /// The index last set by the owner or the player, kept while the list has
    /// fewer choices than that.
    int chosen_ = -1;
    bool kept_ = true;
    /// Whether a new list is being taken.
    bool changing_ = false;
};

} // namespace ghostnote::app

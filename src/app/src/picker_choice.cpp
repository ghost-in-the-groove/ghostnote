// SPDX-License-Identifier: AGPL-3.0-or-later
#include "picker_choice.hpp"

#include <QVariant>

namespace ghostnote::app {

PickerChoice::PickerChoice(QObject* parent) : QObject(parent) {}

void PickerChoice::setPicker(QQuickItem* picker) {
    if (picker_ == picker) {
        return;
    }
    if (picker_ != nullptr) {
        disconnect(picker_.data(), nullptr, this, nullptr);
    }
    picker_ = picker;
    changing_ = false;
    if (picker != nullptr) {
        chosen_ = index();
        connect(picker, SIGNAL(delegateModelChanged()), this, SLOT(listGoes()));
        connect(picker, SIGNAL(currentIndexChanged()), this, SLOT(indexChanged()));
        connect(picker, SIGNAL(modelChanged()), this, SLOT(listCame()));
    }
    emit pickerChanged();
}

void PickerChoice::setKept(bool kept) {
    if (kept_ == kept) {
        return;
    }
    kept_ = kept;
    emit keptChanged();
}

void PickerChoice::listGoes() {
    changing_ = true;
}

void PickerChoice::indexChanged() {
    if (!changing_) {
        chosen_ = index();
    }
}

void PickerChoice::listCame() {
    changing_ = false;
    if (picker_ == nullptr) {
        return;
    }
    if (!kept_) {
        chosen_ = index();
    } else if (chosen_ >= 0 && chosen_ != index() && chosen_ < picker_->property("count").toInt()) {
        picker_->setProperty("currentIndex", chosen_);
    }
}

int PickerChoice::index() const {
    return picker_ != nullptr ? picker_->property("currentIndex").toInt() : -1;
}

} // namespace ghostnote::app

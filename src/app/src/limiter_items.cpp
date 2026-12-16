// SPDX-License-Identifier: AGPL-3.0-or-later
#include "limiter_items.hpp"

namespace ghostnote::app {

MeterNumbersItem::MeterNumbersItem(QQuickItem* parent) : MeterItem(parent) {
    setFlag(ItemHasContents, false);
}

void MeterNumbersItem::take(const MeterLevels* levels, bool numbers) {
    if (levels == nullptr || !levels->live) {
        // Paused: what it read last stays, until the song plays again.
        setLive(false);
        return;
    }
    setLive(true);
    if (numbers) {
        const audio::MeterReading& reading = levels->reading;
        momentary_ = reading.momentary;
        integrated_ = reading.integrated;
        truePeak_ = reading.truePeakHeld;
        peak_ = reading.peakHeld;
        emit numbersChanged();
    }
}

MeterShapes MeterNumbersItem::shapes(double /*ratio*/) const {
    return {};
}

QSGNode* MeterNumbersItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    delete old;
    return nullptr;
}

} // namespace ghostnote::app

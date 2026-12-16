// SPDX-License-Identifier: AGPL-3.0-or-later
// The limiter view's numbers (ADR-0449): the loudness and the peaks of the
// point after the limiter, as the hub reads them. It paints nothing; the
// output level and the gain reduction scroll in a CompressorHistory.
#pragma once

#include "meter_bars_item.hpp"
#include <QtQml/qqmlregistration.h>

#include <limits>

namespace ghostnote::app {

/// A point's loudness and peaks in words (QML `MeterNumbers`): the momentary
/// loudness as it falls, and a few times a second the integrated loudness, the
/// true peak held since the meter began and the sample peak held. All are
/// -inf for nothing yet. The numbers are the meters' own (ADR-0386); it asks
/// the hub for `point` while it shows and paints nothing.
class MeterNumbersItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(MeterNumbers)
    Q_PROPERTY(double momentary READ momentary NOTIFY numbersChanged)
    Q_PROPERTY(double integrated READ integrated NOTIFY numbersChanged)
    Q_PROPERTY(double truePeak READ truePeak NOTIFY numbersChanged)
    Q_PROPERTY(double peak READ peak NOTIFY numbersChanged)

public:
    explicit MeterNumbersItem(QQuickItem* parent = nullptr);

    /// A number with nothing in it.
    static constexpr double kNothing = -std::numeric_limits<double>::infinity();

    [[nodiscard]] double momentary() const noexcept { return momentary_; }
    [[nodiscard]] double integrated() const noexcept { return integrated_; }
    [[nodiscard]] double truePeak() const noexcept { return truePeak_; }
    [[nodiscard]] double peak() const noexcept { return peak_; }

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;

private:
    double momentary_ = kNothing;
    double integrated_ = kNothing;
    double truePeak_ = kNothing;
    double peak_ = kNothing;
};

} // namespace ghostnote::app

// SPDX-License-Identifier: AGPL-3.0-or-later
// The saturation view's band splits as the window edits them (ADR-0413,
// ADR-0465): the low and the high split are vertical lines dragged across the
// spectrum, as the multiband's crossovers are (ADR-0450), one drag one undo
// step, heard while dragged. Which band's curve the view shows is the view's
// own (`selected`), kept here only so the display can mark the column.
#pragma once

#include "handle_editor.hpp"
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <span>

namespace ghostnote::app {

/// The open saturation of an EffectEditor, for its splits (QML
/// `SaturationSplitEditor`). With one band there is nothing to split; with two
/// only the low split is heard (the rest runs above it).
class SaturationSplitEditor : public BandSplitEditor {
    Q_OBJECT
    QML_ELEMENT
    /// The splits as shown, in Hz. With fewer bands the ones not heard still
    /// hold their value.
    Q_PROPERTY(double lowSplit READ lowSplit NOTIFY curveChanged)
    Q_PROPERTY(double highSplit READ highSplit NOTIFY curveChanged)

public:
    enum Handle : int {
        LowSplit = kLowHandle,
        HighSplit = kHighHandle,
    };
    Q_ENUM(Handle)

    explicit SaturationSplitEditor(QObject* parent = nullptr);

    [[nodiscard]] double lowSplit() const noexcept { return lowFrequency(); }
    [[nodiscard]] double highSplit() const noexcept { return highFrequency(); }

signals:
    void curveChanged();

protected:
    [[nodiscard]] std::size_t bandCount(std::span<const double> values) const noexcept override;
    void emitSplitChanged() override { emit curveChanged(); }
};

} // namespace ghostnote::app

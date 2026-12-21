// SPDX-License-Identifier: AGPL-3.0-or-later
#include "saturation_split_editor.hpp"

#include <cstddef>
#include <span>

namespace ghostnote::app {

SaturationSplitEditor::SaturationSplitEditor(QObject* parent)
    : BandSplitEditor(core::EffectKind::Saturation, core::SaturationParameter::kLowSplit,
                      core::SaturationParameter::kHighSplit, 1, false, parent) {}

std::size_t SaturationSplitEditor::bandCount(std::span<const double> values) const noexcept {
    return core::saturationBands(values);
}

} // namespace ghostnote::app

// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_style_settings.hpp"

namespace ghostnote::app {

ScoreStyleSettings* ScoreStyleSettings::forWindow(QWindow* window) {
    if (!window) {
        return nullptr;
    }
    auto* settings = window->findChild<ScoreStyleSettings*>(Qt::FindDirectChildrenOnly);
    return settings ? settings : new ScoreStyleSettings(window);
}

void ScoreStyleSettings::setStyle(notation::ScoreStyle style) {
    if (style_ != style) {
        style_ = style;
        emit changed();
    }
}

} // namespace ghostnote::app

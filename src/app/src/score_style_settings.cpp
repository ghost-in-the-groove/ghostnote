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

notation::ScoreStyle ScoreStyleSettings::styleOf(QObject* owner) {
    for (auto* object = owner; object; object = object->parent()) {
        if (auto* window = qobject_cast<QWindow*>(object)) {
            return forWindow(window)->style();
        }
    }
    return {};
}

void ScoreStyleSettings::setStyle(notation::ScoreStyle style) {
    if (style_ != style) {
        style_ = style;
        emit changed();
    }
}

} // namespace ghostnote::app

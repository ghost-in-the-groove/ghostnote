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

ScoreStyleSettings* ScoreStyleSettings::of(QObject* owner) {
    for (auto* object = owner; object; object = object->parent()) {
        if (auto* window = qobject_cast<QWindow*>(object)) {
            return forWindow(window);
        }
    }
    return nullptr;
}

notation::ScoreStyle ScoreStyleSettings::styleOf(QObject* owner) {
    const auto* settings = of(owner);
    return settings ? settings->style() : notation::ScoreStyle{};
}

notation::SymbolColours ScoreStyleSettings::symbolsOf(QObject* owner) {
    const auto* settings = of(owner);
    return settings ? settings->symbols() : notation::SymbolColours{};
}

void ScoreStyleSettings::setStyle(notation::ScoreStyle style) {
    if (style_ != style) {
        style_ = style;
        emit changed();
    }
}

void ScoreStyleSettings::setSymbols(const notation::SymbolColours& symbols) {
    if (symbols_ != symbols) {
        symbols_ = symbols;
        emit changed();
    }
}

} // namespace ghostnote::app

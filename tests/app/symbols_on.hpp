// SPDX-License-Identifier: AGPL-3.0-or-later
// The marks a test needs on a note, put there as the window does: through the
// catalogue of symbols (ADR-0477).
#pragma once

#include "score_document.hpp"
#include "symbol_panel.hpp"
#include <QString>

namespace ghostnote::app::testing {

/// Puts `form` of the symbol `id` on the caret's note, `amount` cents far (0:
/// as far as it goes when nobody says).
inline void putSymbol(ScoreDocument& score, const char* id, const char* form = "on",
                      int amount = 0) {
    SymbolPanel panel;
    panel.setDocument(&score);
    panel.apply(QString::fromUtf8(id), QString::fromUtf8(form), amount, true);
}

/// Takes the symbol `id` off the caret's note, whatever its form.
inline void takeSymbol(ScoreDocument& score, const char* id) {
    SymbolPanel panel;
    panel.setDocument(&score);
    panel.remove(QString::fromUtf8(id));
}

} // namespace ghostnote::app::testing

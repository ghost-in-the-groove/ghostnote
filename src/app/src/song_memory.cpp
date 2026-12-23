// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_memory.hpp"

#include "score_document.hpp"

namespace ghostnote::app {

SongMemory& SongMemory::of(ScoreDocument& document) {
    auto* memory = document.findChild<SongMemory*>(Qt::FindDirectChildrenOnly);
    if (memory == nullptr) {
        memory = new SongMemory(&document); // the document's child, gone with it
        memory->song_ = document.documentNumber();
    } else if (memory->song_ != document.documentNumber()) {
        memory->song_ = document.documentNumber();
        memory->effects.clear();
        memory->offInserts.clear();
        memory->copiedEffect.reset();
        memory->recalledSolos.clear();
        memory->recalledTracks = 0;
    }
    return *memory;
}

} // namespace ghostnote::app

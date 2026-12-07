// SPDX-License-Identifier: AGPL-3.0-or-later
// A separate executable so its allocation hook cannot affect other tests.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>

#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <new>
#include <utility>
#include <vector>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

namespace {

int allocationsLeft = -1;

} // namespace

void* operator new(std::size_t bytes) {
    // Fail model allocations, leaving the debug library's small iterator
    // bookkeeping allocations alone.
    if (bytes >= 128 && allocationsLeft >= 0 && allocationsLeft-- == 0) {
        throw std::bad_alloc();
    }
#if defined(_MSC_VER) && defined(_DEBUG)
    void* memory = _malloc_dbg(bytes == 0 ? 1 : bytes, _NORMAL_BLOCK, nullptr, 0);
#else
    void* memory = std::malloc(bytes == 0 ? 1 : bytes);
#endif
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    return memory;
}

void operator delete(void* memory) noexcept {
#if defined(_MSC_VER) && defined(_DEBUG)
    _free_dbg(memory, _NORMAL_BLOCK);
#else
    std::free(memory);
#endif
}

void operator delete(void* memory, std::size_t) noexcept {
    ::operator delete(memory);
}

namespace {

using namespace ghostnote::core;

enum class Edit { Insert, Remove, Undo, Redo };

bool check(const Song& song, Edit edit) {
    constexpr std::size_t kFirst = 2;
    constexpr std::size_t kCount = 23;
    for (int failAt = 0; failAt < 64; ++failAt) {
        Document doc(song);
        std::unique_ptr<Command> command;
        if (edit == Edit::Insert) {
            command = std::make_unique<InsertMeasures>(kFirst, kCount);
        } else {
            command = std::make_unique<RemoveMeasures>(kFirst, kCount);
        }
        if (edit == Edit::Undo || edit == Edit::Redo) {
            doc.execute(std::move(command));
        }
        if (edit == Edit::Redo) {
            doc.undo();
        }
        doc.markSaved();
        const Song before = doc.song();
        const auto revision = doc.revision();
        const auto undoCount = doc.undoCount();
        const auto redoCount = doc.redoCount();
        try {
            allocationsLeft = failAt;
            if (edit == Edit::Undo) {
                doc.undo();
            } else if (edit == Edit::Redo) {
                doc.redo();
            } else {
                doc.execute(std::move(command));
            }
            allocationsLeft = -1;
            return failAt > 0;
        } catch (const std::bad_alloc&) {
            allocationsLeft = -1;
            if (doc.song() != before || doc.revision() != revision || doc.isModified() ||
                doc.undoCount() != undoCount || doc.redoCount() != redoCount) {
                return false;
            }
            if (edit == Edit::Undo) {
                doc.undo();
                if (doc.song() != song) {
                    return false;
                }
            } else if (edit == Edit::Redo) {
                doc.redo();
                doc.undo();
                if (doc.song() != song) {
                    return false;
                }
            }
        }
    }
    return false;
}

bool checkAutomationUndo(Song song) {
    std::vector<MixChange> changes;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        changes.push_back({.measure = m,
                           .offset = Fraction(3, 4),
                           .parameter = MixParameter::Volume,
                           .value = 0.25});
    }
    song.setMixChanges(0, std::move(changes));
    Document doc(song);
    doc.execute(changeTimeSignature(doc.song(), 0, TimeSignature(2, 4)));
    doc.markSaved();
    const Song before = doc.song();
    const auto revision = doc.revision();
    try {
        allocationsLeft = 0;
        doc.undo();
    } catch (const std::bad_alloc&) {
        allocationsLeft = -1;
        if (doc.song() != before || doc.revision() != revision || doc.isModified() ||
            doc.undoCount() != 1 || doc.canRedo()) {
            return false;
        }
        doc.undo();
    }
    allocationsLeft = -1;
    if (doc.song() != song || doc.canUndo() || doc.redoCount() != 1) {
        return false;
    }
    doc.redo();
    return doc.song() == before && doc.revision() == revision && !doc.isModified();
}

} // namespace

int main() {
    Song song;
    song.addTrack(Track("Guitar", {}, {Staff(Clef::Treble, Tuning::standardGuitar()), Staff{}}));
    song.appendMeasures(51);
    auto& staff = song.track(0).staff(0);
    staff.measure(10).tuning = SharedOptional<Tuning>(*Tuning::preset("guitar-drop-d"));
    song.measureHeader(3).section = "The section removed by the test";
    song.setLoops({{.name = "Whole song", .first = 0, .last = 50}});
    std::vector<MeasureLayout> layouts(51);
    layouts[0].spacing = 120;
    layouts[30].spacing = 130;
    song.setMeasureLayouts(LayoutScope::song(), MeasureLayouts(layouts));
    song.setMeasureLayouts(LayoutScope::ofTrack(0), MeasureLayouts(std::move(layouts)));

    for (const Edit edit : {Edit::Insert, Edit::Remove, Edit::Undo, Edit::Redo}) {
        if (!check(song, edit)) {
            std::cerr << "Allocation failures did not leave the document intact for edit "
                      << static_cast<int>(edit) << '\n';
            return 1;
        }
    }
    if (!checkAutomationUndo(song)) {
        std::cerr << "Allocation failure left the meter and automation out of sync\n";
        return 1;
    }
    return 0;
}

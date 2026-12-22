// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/effects.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/symbol_handles.hpp>
#include <ghostnote/notation/symbol_note.hpp>

#include "symbol_pieces.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

namespace ghostnote::notation {

namespace {

using detail::Piece;

// How far before its note a symbol may start, in staff spaces: a head or a
// number is centred on its column and a label over it reaches further left.
constexpr double kBefore = 1.5;

// The part of a page a staff has for itself: its lines and the room over them,
// between the staves above and below it in its system.
struct Room {
    std::size_t firstMeasure = 0; ///< of the system
    bool tablature = false;
    double left = 0.0;
    double top = 0.0;
    double bottom = 0.0;
};

std::optional<Room> roomOf(const DisplayList& list, const core::Caret& caret) {
    const auto system = std::ranges::find_if(list.systems, [&caret](const SystemBox& box) {
        return caret.measure >= box.firstMeasure &&
               caret.measure - box.firstMeasure < box.measureCount;
    });
    if (system == list.systems.end()) {
        return std::nullopt;
    }
    const auto inside = [&system](const StaffBox& staff) {
        return staff.y >= system->top && staff.y <= system->bottom;
    };
    const StaffBox* own = nullptr;
    for (const StaffBox& staff : list.staves) {
        if (inside(staff) && staff.track == caret.track && staff.staff == caret.staff &&
            (own == nullptr || staff.view == StaffView::Tablature)) {
            own = &staff;
        }
    }
    if (own == nullptr) {
        return std::nullopt;
    }
    Room room{.firstMeasure = system->firstMeasure,
              .tablature = own->view == StaffView::Tablature,
              .left = system->x,
              .top = system->top,
              .bottom = system->bottom};
    for (const StaffBox& staff : list.staves) {
        if (inside(staff) && staff.y < own->y) {
            room.top = std::max(room.top, staff.y + staff.height);
        } else if (inside(staff) && staff.y > own->y) {
            room.bottom = std::min(room.bottom, staff.y);
        }
    }
    return room;
}

// Where the beat `beat` of `caret`'s voice in `measure` stands, and the notes
// after it.
struct Span {
    double at = 0.0;
    double next = 0.0;
};

std::optional<Span> spanOf(const DisplayList& list, const core::Song& song,
                           const core::Caret& caret, std::size_t measure, std::size_t beat) {
    const auto& beats =
        song.track(caret.track).staff(caret.staff).measure(measure).voices.at(caret.voice).beats;
    core::Fraction start;
    for (std::size_t b = 0; b < beat && b < beats.size(); ++b) {
        start += beats[b].duration.length();
    }
    const auto box = std::ranges::find(list.measures, measure, &MeasureBox::index);
    if (box == list.measures.end()) {
        return std::nullopt;
    }
    std::optional<Span> found;
    for (const ColumnBox& column : list.columns) {
        if (column.measure != measure || column.start < start) {
            continue;
        }
        if (!found && column.start == start) {
            found = Span{.at = column.x, .next = box->x + box->width};
        } else if (found) {
            found->next = column.x;
            break;
        }
    }
    return found;
}

Point middle(const Rect& box) {
    return {box.x + (box.width / 2.0), box.y + (box.height / 2.0)};
}

} // namespace

std::vector<SymbolHandle> symbolHandles(const DisplayList& list, const core::Song& song,
                                        const core::Caret& caret, const EngravingFont& font) {
    std::vector<SymbolHandle> handles;
    const std::optional<Room> room = roomOf(list, caret);
    const std::optional<Rect> place = caretBox(list, song, caret, font);
    if (!room || !place) {
        return handles;
    }
    const std::optional<Span> own = spanOf(list, song, caret, caret.measure, caret.beat);
    if (!own) {
        return handles;
    }
    // The pieces of `role` in the staff's room that start between `from` and `to`.
    const auto pieces = [&](Role role, double from, double to) {
        std::vector<Piece> found = detail::piecesOf(list, std::array{role}, font);
        std::erase_if(found, [&](const Piece& piece) {
            const double y = middle(piece.box).y;
            return piece.box.x < from || piece.box.x >= to || y < room->top || y > room->bottom;
        });
        return found;
    };
    for (const SymbolKind kind : symbolsAt(song, caret)) {
        if (kind == SymbolKind::Bend) {
            const core::BendForm form = core::bendForm(core::noteEffectsAt(song, caret).bend);
            auto drawn = pieces(Role::Bend, own->at - 0.5, own->next);
            if (!std::ranges::all_of(drawn, &Piece::words)) {
                // Not by its amount, beside the head.
                std::erase_if(drawn, [](const Piece& piece) { return piece.words; });
            }
            // An arrow is held by its head, and on a staff the note the bend
            // reaches, which its arc and its accidental lead to.
            const auto top = std::ranges::min_element(drawn, {}, [&room](const Piece& piece) {
                return room->tablature ? piece.box.y : -(piece.box.x + piece.box.width);
            });
            if (top != drawn.end() && form != core::BendForm::Custom) {
                handles.push_back({kind, {middle(top->box).x, top->box.y}});
            }
        } else if (kind == SymbolKind::Vibrato) {
            // A chord may have a wave on each string: the one of the caret's.
            const auto drawn = pieces(Role::Vibrato, own->at - 0.5, own->next);
            const double string = middle(*place).y;
            const auto near = std::ranges::min_element(drawn, {}, [string](const Piece& piece) {
                return std::abs(middle(piece.box).y - string);
            });
            if (near != drawn.end()) {
                Point end = middle(near->box);
                for (const Piece& piece : drawn) {
                    if (std::abs(middle(piece.box).y - middle(near->box).y) < 1.0) {
                        end.x = std::max(end.x, piece.box.x + piece.box.width);
                    }
                }
                handles.push_back({kind, end});
            }
        } else if (kind == SymbolKind::PalmMute) {
            // The passage as far as this line shows it.
            const core::EffectRun run = core::effectRun(song, caret, core::NoteEffect::PalmMute);
            const std::optional<Span> first = run.measure >= room->firstMeasure
                                                  ? spanOf(list, song, caret, run.measure, run.beat)
                                                  : std::nullopt;
            Span last = *own;
            const auto& staff = song.track(caret.track).staff(caret.staff);
            std::size_t measure = run.measure;
            std::size_t beat = run.beat;
            for (std::size_t n = 0; n < run.beats; ++n, ++beat) {
                while (beat >= staff.measure(measure).voices.at(caret.voice).beats.size()) {
                    ++measure;
                    beat = 0;
                }
                const bool onward =
                    measure > caret.measure || (measure == caret.measure && beat > caret.beat);
                const auto span = onward ? spanOf(list, song, caret, measure, beat) : std::nullopt;
                if (span && span->at > last.at) {
                    last = *span;
                } else if (span) {
                    break; // the next line
                }
            }
            // On an earlier line it starts at the left of this one.
            const auto drawn =
                pieces(Role::PalmMute, first ? first->at - kBefore : room->left, last.next);
            if (!drawn.empty()) {
                const auto end = std::ranges::max_element(
                    drawn, {}, [](const Piece& piece) { return piece.box.x + piece.box.width; });
                handles.push_back({kind, {end->box.x + end->box.width, middle(end->box).y}});
            }
        }
    }
    return handles;
}

} // namespace ghostnote::notation

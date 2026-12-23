// SPDX-License-Identifier: AGPL-3.0-or-later
#include "note_handles.hpp"

#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/symbol_colours.hpp>

#include "failure_text.hpp"
#include "score_common.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <functional>
#include <utility>

namespace ghostnote::app {

namespace {

using core::Caret;
using core::Song;
using notation::SymbolKind;

// The bends a drag stops at, in cents, and how far up a semitone is, in staff
// spaces: about as much as its arrow grows.
constexpr std::array kBends{50, 100, 150, 200, 250, 300, 400};
constexpr double kSemitone = 0.8;
// How far up the next width of a vibrato is.
constexpr double kWidth = 1.3;

// Whether a note stands at the caret, on its string where there are strings.
bool onNote(const Song& song, const Caret& at) {
    if (!core::hasCaret(song) || core::clampCaret(song, at) != at) {
        return false;
    }
    const auto& beats =
        song.track(at.track).staff(at.staff).measure(at.measure).voices.at(at.voice).beats;
    return at.beat < beats.size() && std::ranges::any_of(
                                         beats[at.beat].notes,
                                         [&at](const core::Note& note) {
                                             return !note.position ||
                                                    note.position->string == at.string;
                                         });
}

// How many beats of the caret's voice go from `first` to `last`, both counted.
int beatsBetween(const Song& song, const Caret& caret, const core::EffectRun& first,
                 const Caret& last) {
    const core::Staff& staff = song.track(caret.track).staff(caret.staff);
    if (std::pair(last.measure, last.beat) <= std::pair(first.measure, first.beat)) {
        return 1;
    }
    std::size_t count = 0;
    for (std::size_t m = first.measure; m <= last.measure && m < staff.measureCount(); ++m) {
        const std::size_t beats = staff.measure(m).voices.at(caret.voice).beats.size();
        const std::size_t from = m == first.measure ? first.beat : 0;
        const std::size_t to = m == last.measure ? std::min(last.beat + 1, beats) : beats;
        count += to > from ? to - from : 0;
    }
    return static_cast<int>(count);
}

QString steps(int cents) {
    static const std::array<QString, 4> kQuarters{QString(), QStringLiteral("¼"),
                                                  QStringLiteral("½"), QStringLiteral("¾")};
    const QString& part = kQuarters.at(static_cast<std::size_t>(cents % 200 / 50));
    return cents < 200 ? part : QString::number(cents / 200) + part;
}

} // namespace

void NoteHandles::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_) {
        document_->disconnect(this);
    }
    document_ = document;
    held_.reset();
    if (document_) {
        connect(document_, &ScoreDocument::caretChanged, this, &NoteHandles::look);
        connect(document_, &ScoreDocument::layoutChanged, this, &NoteHandles::look);
        // The pages may be ready before what is played, and look() waits for both.
        connect(document_, &ScoreDocument::busyChanged, this, &NoteHandles::look);
    }
    look();
    emit documentChanged();
}

void NoteHandles::hold() {
    if (document_ && document_->editedSong()) {
        held_ = document_->caret();
        look();
    }
}

void NoteHandles::release() {
    held_.reset();
    look();
}

void NoteHandles::look() {
    if (held_ && (!document_ || !document_->editedSong() || document_->caret() != *held_ ||
                  !onNote(*document_->editedSong(), *held_))) {
        held_.reset();
    }
    // Between an edit and its layout the handles stay where they were.
    if (!held_) {
        handles_.clear();
    } else if (!document_->busy()) {
        handles_ = document_->caretHandles();
    }
    emit changed();
}

QVariantList NoteHandles::handles() const {
    QVariantList list;
    list.reserve(static_cast<qsizetype>(handles_.size()));
    for (const notation::SymbolHandle& handle : handles_) {
        list.append(
            QVariantMap{{QStringLiteral("kind"), qstring(notation::symbolName(handle.kind))},
                        {QStringLiteral("x"), handle.at.x},
                        {QStringLiteral("y"), handle.at.y}});
    }
    return list;
}

QVariantMap NoteHandles::drag(int handle, QPointF to, bool apply) {
    if (!held_ || !document_->editedSong() || document_->busy() || handle < 0 ||
        handle >= static_cast<int>(handles_.size())) {
        return {};
    }
    const Song& song = *document_->editedSong();
    const notation::SymbolHandle at = handles_[static_cast<std::size_t>(handle)];
    const double up = at.at.y - to.y();
    const core::NoteEffects note = core::noteEffectsAt(song, *held_);
    QString label;
    std::function<core::Entry()> make;
    switch (at.kind) {
    case SymbolKind::Bend: {
        const double wanted = note.bend.maxCents() + (up / kSemitone * 100.0);
        const int cents = *std::ranges::min_element(
            kBends, {}, [wanted](int each) { return std::abs(each - wanted); });
        label = tr("Bend %1").arg(steps(cents));
        make = [&song, &note, cents, this] {
            return core::setBend(song, *held_, core::bendCurve(core::bendForm(note.bend), cents));
        };
        break;
    }
    case SymbolKind::Vibrato: {
        const double wanted = static_cast<double>(note.vibrato) + (up / kWidth);
        const auto width = static_cast<core::Vibrato>(std::clamp(std::lround(wanted), 0L, 2L));
        label = width == core::Vibrato::None     ? tr("No vibrato")
                : width == core::Vibrato::Slight ? tr("Vibrato")
                                                 : tr("Wide vibrato");
        make = [&song, width, this] {
            return core::changeEffectsAt(song, *held_, core::edit_names::kChangeEffect,
                                         [width](core::NoteEffects& effects, core::BeatEffects&) {
                                             effects.vibrato = width;
                                         });
        };
        break;
    }
    case SymbolKind::PalmMute: {
        const auto last = document_->beatUnder(document_->caretPage(), to.x(), at.at.y);
        const core::EffectRun run = core::effectRun(song, *held_, core::NoteEffect::PalmMute);
        if (!last || run.beats == 0) {
            return {};
        }
        label = tr("Palm mute, %n beat(s)", nullptr, beatsBetween(song, *held_, run, *last));
        make = [&song, last, this] {
            return core::stretchEffectRun(song, *held_, core::NoteEffect::PalmMute, *last);
        };
        break;
    }
    default:
        return {};
    }
    if (apply) {
        document_->endTyping();
        try {
            document_->enter(make());
        } catch (const std::exception& error) {
            document_->refuse(failureText(error));
        }
    }
    return {{QStringLiteral("label"), label}};
}

} // namespace ghostnote::app

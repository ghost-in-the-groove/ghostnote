// SPDX-License-Identifier: AGPL-3.0-or-later
#include "instrument_view_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "caret_editor.hpp"
#include "general_midi.hpp"
#include "instrument_catalogue.hpp"
#include "lower_panel.hpp"
#include "notes_lane.hpp"
#include "score_common.hpp"
#include "score_document.hpp"
#include <QCursor>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QQuickWindow>
#include <QStringList>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

std::atomic<int> instrumentViewPaints{0};

} // namespace

InstrumentView::InstrumentView(QQuickItem* parent) : PaintedItem(parent) {
    setAntialiasing(true);
    setClip(true);
    setAcceptHoverEvents(true);
    setAcceptedMouseButtons(Qt::LeftButton);
    strike_.setSingleShot(true);
    strike_.setInterval(std::chrono::milliseconds(330));
    connect(&strike_, &QTimer::timeout, this, [this] {
        struck_.reset();
        update();
    });
}

void InstrumentView::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::songChanged, this, [this] { refreshSnapshot(); });
        connect(document_, &ScoreDocument::songReplaced, this, [this] { refreshSnapshot(); });
        connect(document_, &ScoreDocument::caretChanged, this, [this] { refreshSnapshot(); });
        connect(document_, &ScoreDocument::sequenceChanged, this, [this] { refreshSnapshot(); });
    }
    refreshSnapshot();
    emit documentChanged();
}

void InstrumentView::setEditor(CaretEditor* editor) {
    if (editor == editor_) {
        return;
    }
    editor_ = editor;
    emit editorChanged();
}

void InstrumentView::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_ != nullptr) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_ != nullptr) {
        connect(axis_, &TimeAxis::timeChanged, this, [this] { refreshSnapshot(); });
        connect(axis_, &TimeAxis::cursorChanged, this, [this] {
            if (playing_) {
                refreshSnapshot();
            }
        });
    }
    refreshSnapshot();
    emit axisChanged();
}

void InstrumentView::setPlaying(bool playing) {
    if (playing == playing_) {
        return;
    }
    playing_ = playing;
    refreshSnapshot();
    emit playingChanged();
}

void InstrumentView::setOptionsState(const QString& state) {
    if (state == optionsState_) {
        return;
    }
    optionsState_ = state;
    optionsBody_ = InstrumentBody::None; // read again
    refreshSnapshot();
    emit optionsStateChanged();
}

void InstrumentView::setEditing(bool editing) {
    if (editing != editing_) {
        editing_ = editing;
        emit editingChanged();
    }
}

void InstrumentView::setStringHues(const QVariantList& stringHues) {
    if (stringHues_ == stringHues) {
        return;
    }
    stringHues_ = stringHues;
    palette_.strings.clear();
    for (const QVariant& hue : stringHues_) {
        palette_.strings.push_back(hue.value<QColor>());
    }
    update();
    emit coloursChanged();
}

void InstrumentView::setColour(QColor& colour, const QColor& wanted) {
    if (colour != wanted) {
        colour = wanted;
        update();
        emit coloursChanged();
    }
}

void InstrumentView::setSurface(const QColor& colour) {
    setColour(palette_.surface, colour);
}

void InstrumentView::setBar(const QColor& colour) {
    setColour(palette_.bar, colour);
}

void InstrumentView::setLineColour(const QColor& colour) {
    setColour(palette_.line, colour);
}

void InstrumentView::setInk(const QColor& colour) {
    setColour(palette_.ink, colour);
}

void InstrumentView::setInkSoft(const QColor& colour) {
    setColour(palette_.inkSoft, colour);
}

void InstrumentView::setFont(const QFont& font) {
    if (font != palette_.font) {
        palette_.font = font;
        update();
        emit coloursChanged();
    }
}

QString InstrumentView::kind() const {
    switch (snapshot_.kind) {
    case InstrumentViewKind::Fretboard:
        return QStringLiteral("fretboard");
    case InstrumentViewKind::Keyboard:
        return QStringLiteral("keyboard");
    case InstrumentViewKind::Bars:
        return QStringLiteral("bars");
    case InstrumentViewKind::Wind:
        return QStringLiteral("wind");
    case InstrumentViewKind::Voice:
        return QStringLiteral("voice");
    case InstrumentViewKind::None:
        break;
    }
    return QStringLiteral("none");
}

QString InstrumentView::notes() const {
    const InstrumentLabelMode mode = instrumentNames(options_.labelMode);
    // From the lowest string or key.
    std::vector<int> pitches;
    for (const InstrumentNote& note : snapshot_.active) {
        pitches.push_back(note.midi);
    }
    std::ranges::sort(pitches);
    QStringList names;
    for (const int midi : pitches) {
        if (const QString name = instrumentPitchClassLabel(midi, snapshot_.key, mode);
            !names.contains(name)) {
            names.append(name);
        }
    }
    return names.isEmpty() ? tr("Rest") : names.join(QStringLiteral(" · "));
}

int InstrumentView::keysShown() const {
    return instrumentKeyRange(options_.keys, snapshot_.lowest, snapshot_.highest).second;
}

QString InstrumentView::about() const {
    switch (snapshot_.kind) {
    case InstrumentViewKind::Fretboard: {
        QStringList open;
        const InstrumentLabelMode mode = instrumentNames(options_.labelMode);
        std::vector<core::Pitch> strings;
        for (const int midi : snapshot_.openStringMidis) {
            strings.push_back(core::Pitch::fromMidi(midi));
        }
        const QString preset = tuningId(core::Tuning(std::span<const core::Pitch>(strings)));
        for (const int midi : snapshot_.openStringMidis) {
            open.prepend(instrumentPitchClassLabel(midi, snapshot_.key, mode));
        }
        return tr("%n strings", nullptr, static_cast<int>(snapshot_.openStringMidis.size())) +
               QStringLiteral(" · ") +
               (preset.isEmpty() ? open.join(QStringLiteral(" · "))
                                 : tuningName(preset.toStdString()));
    }
    case InstrumentViewKind::Keyboard:
        return tr("%n keys", nullptr, keysShown());
    case InstrumentViewKind::Bars:
        return tr("%n bars", nullptr, keysShown());
    case InstrumentViewKind::Wind:
        return tr("Guide fingering");
    case InstrumentViewKind::Voice:
        return tr("Vocal range");
    case InstrumentViewKind::None:
        break;
    }
    return {};
}

QVariantList InstrumentView::sounds() const {
    constexpr std::array<int, 3> kGuitars{27, 25, 24};
    constexpr std::array<int, 4> kPianos{0, 4, 16, 81};
    std::span<const int> programs;
    if (snapshot_.body == InstrumentBody::Guitar) {
        programs = kGuitars;
    } else if (snapshot_.body == InstrumentBody::Piano) {
        programs = kPianos;
    }
    QVariantList sounds;
    const auto add = [&sounds](int program) {
        sounds.append(QVariantMap{{QStringLiteral("program"), program},
                                  {QStringLiteral("name"), soundName(program)}});
    };
    std::ranges::for_each(programs, add);
    if (!programs.empty() && !std::ranges::contains(programs, snapshot_.program)) {
        add(snapshot_.program); // a distorted guitar's own
    }
    return sounds;
}

QString InstrumentView::pointed() const {
    if (!under_) {
        return {};
    }
    const core::Pitch pitch = snapshot_.key.spell(under_->midi);
    const QString octave = QString::number(pitch.octave());
    QString text = pitchText(pitch);
    if (options_.labelMode == InstrumentLabelMode::Solfege) {
        text = instrumentPitchClassLabel(under_->midi, snapshot_.key, options_.labelMode) + octave +
               QStringLiteral("  ·  ") + text;
    }
    return text + QStringLiteral("  ·  ") +
           (under_->string > 0 ? tr("String %1  ·  Fret %2").arg(under_->string).arg(under_->fret)
                               : QStringLiteral("MIDI %1").arg(under_->midi));
}

QVariantMap InstrumentView::options() const {
    constexpr std::array<const char*, 5> kLabels{"none", "letters", "degrees", "solfege", "midi"};
    constexpr std::array<const char*, 3> kOverlays{"none", "scale", "chord"};
    constexpr std::array<const char*, 3> kNamed{"all", "c", "played"};
    const auto word = [](const auto& names, auto value) {
        return QString::fromLatin1(names[static_cast<std::size_t>(value)]);
    };
    const bool neck = snapshot_.kind == InstrumentViewKind::Fretboard;
    int style = options_.style;
    if (style < 0) {
        const bool plain = snapshot_.body == InstrumentBody::Fretless || !neck;
        style = snapshot_.body == InstrumentBody::Vibraphone &&
                        snapshot_.kind == InstrumentViewKind::Bars
                    ? 1
                : plain                                      ? 0
                : neckLook(snapshot_, options_).numbersBelow ? 2
                                                             : 1;
    }
    return {{QStringLiteral("next"), options_.showNextNotes},
            {QStringLiteral("others"), options_.showOtherTracks},
            {QStringLiteral("hand"), options_.showHand},
            {QStringLiteral("sound"), options_.keySound},
            {QStringLiteral("pedals"), options_.pedals},
            {QStringLiteral("left"), options_.leftHanded},
            {QStringLiteral("labels"), word(kLabels, options_.labelMode)},
            {QStringLiteral("overlay"), word(kOverlays, options_.overlayMode)},
            {QStringLiteral("view"),
             options_.keyboard ? QStringLiteral("keyboard") : QStringLiteral("own")},
            {QStringLiteral("style"), QString::number(style)},
            {QStringLiteral("material"), QString::number(neckLook(snapshot_, options_).material)},
            {QStringLiteral("frets"), QString::number(options_.frets)},
            {QStringLiteral("keys"), QString::number(options_.keys)},
            {QStringLiteral("named"), word(kNamed, options_.named)}};
}

QString InstrumentView::withOption(const QString& key, const QString& value) const {
    return withInstrumentOption(optionsState_, snapshot_.body, key, value);
}

QString InstrumentView::withoutOptions() const {
    const QString own = instrumentBodyName(snapshot_.body) + u'.';
    QStringList kept;
    for (const QString& option : optionsState_.split(u';', Qt::SkipEmptyParts)) {
        // The other instruments keep theirs, and a left-handed player their hand.
        if ((option.contains(u'.') && !option.startsWith(own)) ||
            option.startsWith(QLatin1StringView("left="))) {
            kept.append(option);
        }
    }
    return kept.join(u';');
}

int InstrumentView::paints() {
    return instrumentViewPaints.load();
}

void InstrumentView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    PaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        rebuildGeometry();
        if (width() > 0.0 && height() > 0.0) {
            update();
        }
    }
}

void InstrumentView::hoverMoveEvent(QHoverEvent* event) {
    setUnder(placeAt(event->position()));
}

void InstrumentView::hoverLeaveEvent(QHoverEvent* /*event*/) {
    setUnder(std::nullopt);
}

void InstrumentView::setUnder(std::optional<InstrumentPlace> under) {
    if (under == under_) {
        return;
    }
    under_ = under;
    if (under_) {
        setCursor(Qt::PointingHandCursor);
    } else {
        unsetCursor();
    }
    update();
    emit pointedChanged();
}

std::optional<InstrumentPlace> InstrumentView::placeAt(QPointF position) const {
    const QPointF at = position / scale_ - origin_;
    if (snapshot_.kind == InstrumentViewKind::Fretboard) {
        const std::optional<FretboardHit> hit = hitFretboard(fretboardGeometry_, at.x(), at.y());
        return hit ? std::optional(InstrumentPlace{
                         .midi = hit->midi, .string = hit->string, .fret = hit->fret})
                   : std::nullopt;
    }
    const std::optional<int> midi = hitKeyboard(keyboardGeometry_, at.x(), at.y());
    return midi ? std::optional(InstrumentPlace{.midi = *midi}) : std::nullopt;
}

void InstrumentView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        PaintedItem::mousePressEvent(event);
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
    const std::optional<InstrumentPlace> hit = placeAt(event->position());
    if (!hit) {
        event->ignore();
        return;
    }
    struck_ = hit;
    strike_.start();
    update();
    if (editing_ && editor_ != nullptr) {
        editor_->toggleInstrumentNote(hit->string, hit->fret, hit->midi);
    }
    if (options_.keySound) {
        emit noteAuditionRequested(hit->midi, hit->string, hit->fret);
    }
    event->accept();
}

void InstrumentView::wheelEvent(QWheelEvent* event) {
    const double wide = std::max(fretboardGeometry_.width, keyboardGeometry_.width) * scale_;
    if (wide <= width()) {
        event->ignore();
        return;
    }
    const QPoint turned = event->angleDelta();
    pan_ -= (turned.x() != 0 ? turned.x() : turned.y()) / scale_;
    place();
    setUnder(placeAt(event->position()));
    update();
    event->accept();
}

void InstrumentView::itemChange(ItemChange change, const ItemChangeData& value) {
    PaintedItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged && value.boolValue && stale_) {
        refreshSnapshot();
    }
}

void InstrumentView::refreshSnapshot() {
    // Out of sight it follows neither the caret nor what plays, and keeps no
    // sequence that is not the song's any more.
    stale_ = !isVisible();
    if (stale_) {
        cachedSequence_.reset();
        return;
    }
    InstrumentSnapshot next;
    if (document_ != nullptr) {
        // Playing, the notes the axis's sequence plays at its cursor, in its
        // own seconds, each read in the song that sequence was built from
        // (ADR-0284): never in a newer song while the sequence of an edit is
        // made, nor at another speed's seconds. Stopped, the caret's notes in
        // the song now.
        const double cursor =
            playing_ && axis_ != nullptr && axis_->song() ? axis_->cursorSeconds() : -1.0;
        const std::shared_ptr<const core::Song> song =
            cursor >= 0.0 ? axis_->song() : document_->song();
        if (song) {
            const std::shared_ptr<const audio::Sequence> seq =
                axis_ != nullptr ? axis_->sequence() : document_->sequence();
            if (seq != cachedSequence_) {
                cachedSequence_ = seq;
                maxNoteDur_ = cachedSequence_ ? maxNoteDuration(*cachedSequence_) : -1.0;
            }
            const core::Caret caret = document_->caret();
            const CaretPlace place{.track = caret.track,
                                   .staff = caret.staff,
                                   .measure = caret.measure,
                                   .voice = caret.voice,
                                   .beat = caret.beat};
            const std::optional<double> playSecOpt =
                cursor >= 0.0 ? std::optional<double>(cursor) : std::nullopt;
            if (const InstrumentBody body = instrumentBodyAt(*song, place);
                body != optionsBody_ || body == InstrumentBody::None) {
                optionsBody_ = body;
                options_ = InstrumentViewOptions::decode(optionsState_, body);
            }
            next = instrumentSnapshot(*song, cachedSequence_.get(), place, playSecOpt, options_,
                                      maxNoteDur_);
        }
    }

    // An option may change the drawing and not what is on it.
    const bool chosen = std::exchange(shownOptions_, options_) != options_;
    if (next == snapshot_ && !chosen) {
        return;
    }
    const bool chordChanged = next.chordName != snapshot_.chordName;
    const bool instrumentChanged = next.kind != snapshot_.kind || next.body != snapshot_.body;
    // The place under the pointer is another one, or none, on other strings.
    const bool stringsChanged =
        next.openStringMidis != snapshot_.openStringMidis || next.capo != snapshot_.capo;
    const bool moved = next.active != snapshot_.active;
    snapshot_ = std::move(next);
    rebuildGeometry();
    if (moved || instrumentChanged) {
        followNotes();
    }
    if (instrumentChanged || stringsChanged) {
        struck_.reset();
        setUnder(std::nullopt);
    }
    if (chordChanged) {
        emit chordNameChanged();
    }
    if (instrumentChanged) {
        emit kindChanged();
        emit optionsStateChanged(); // each instrument has its own
    }
    emit shownChanged();
    if (width() > 0.0 && height() > 0.0) {
        update();
    }
}

void InstrumentView::rebuildGeometry() {
    fretboardGeometry_ = {};
    keyboardGeometry_ = {};
    if (!(width() > 0.0) || !(height() > 0.0) || snapshot_.kind == InstrumentViewKind::None) {
        return;
    }
    scale_ = std::min(1.0, height() / instrumentLeastHeight(snapshot_));
    if (snapshot_.kind == InstrumentViewKind::Fretboard) {
        const NeckLook look = neckLook(snapshot_, options_);
        fretboardGeometry_ = fretboardGeometry(snapshot_, width() / scale_, height() / scale_,
                                               options_.leftHanded, look.even, look.numbersBelow);
    } else {
        keyboardGeometry_ =
            keyboardGeometry(snapshot_, options_.keys, width() / scale_, height() / scale_);
    }
    place();
}

void InstrumentView::place() {
    const double wide = std::max(fretboardGeometry_.width, keyboardGeometry_.width);
    const double high = std::max(fretboardGeometry_.height, keyboardGeometry_.height);
    const double spare = width() / scale_ - wide;
    pan_ = std::clamp(pan_, 0.0, std::max(0.0, -spare));
    origin_ = QPointF(spare >= 0.0 ? 0.5 * spare : -pan_, 0.5 * (height() / scale_ - high));
}

void InstrumentView::followNotes() {
    const double room = width() / scale_;
    if (std::max(fretboardGeometry_.width, keyboardGeometry_.width) <= room) {
        return;
    }
    double from = 1e9;
    double to = -1e9;
    const auto take = [&](double left, double right) {
        from = std::min(from, left);
        to = std::max(to, right);
    };
    for (const InstrumentNote& note : snapshot_.active) {
        if (note.fret >= 0 &&
            static_cast<std::size_t>(note.fret) < fretboardGeometry_.fretSlots.size()) {
            const FretSlot& slot =
                fretboardGeometry_.fretSlots[static_cast<std::size_t>(note.fret)];
            take(slot.left, slot.right);
        }
        const auto key = std::ranges::find(keyboardGeometry_.keys, note.midi, &InstrumentKey::midi);
        if (key != keyboardGeometry_.keys.end()) {
            take(key->rect.left(), key->rect.right());
        }
    }
    if (from <= to && (from < pan_ + 5.0 || to > pan_ + room - 5.0)) {
        pan_ = 0.5 * (from + to - room);
        place();
    }
}

void InstrumentView::paint(QPainter* painter) {
    instrumentViewPaints.fetch_add(1);
    const QSizeF view(width(), height());
    if (view.isEmpty()) {
        emit painted();
        return;
    }
    if (snapshot_.kind == InstrumentViewKind::None) {
        painter->fillRect(QRectF(QPointF(), view), palette_.bar);
        drawEmptyCaption(painter);
    } else {
        art_.paint(*painter, {.shown = snapshot_,
                              .options = options_,
                              .neck = fretboardGeometry_,
                              .keys = keyboardGeometry_,
                              .palette = palette_,
                              .view = view,
                              .origin = origin_,
                              .scale = scale_,
                              .ratio = painter->device()->devicePixelRatioF() *
                                       painter->worldTransform().m11(),
                              .struck = struck_,
                              .under = under_});
    }
    emit painted();
}

void InstrumentView::drawEmptyCaption(QPainter* painter) const {
    const QString message = (document_ == nullptr || !document_->song())
                                ? tr("Open a score to view instrument")
                                : tr("Not available for percussion tracks");
    painter->setFont(palette_.font);
    painter->setPen(palette_.inkSoft);
    painter->drawText(QRectF(12.0, 0.0, std::max(0.0, width() - 24.0), height()),
                      Qt::AlignCenter | Qt::TextWordWrap, message);
}

} // namespace ghostnote::app

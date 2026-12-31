// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_document.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/measure_batch.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/mix_parameter_facts.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/core/performer.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/playing_style.hpp>
#include <ghostnote/core/retune.hpp>
#include <ghostnote/core/section_passage.hpp>
#include <ghostnote/core/song_extend.hpp>
#include <ghostnote/core/tempo_edit.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/core/voice_gap_fill.hpp>
#include <ghostnote/core/well_formed.hpp>
#include <ghostnote/io/compression.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/open.hpp>
#include <ghostnote/io/text_tab.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/cursor.hpp>
#include <ghostnote/notation/font_outlines.hpp>
#include <ghostnote/notation/layout_marks.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/pdf.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/staff_size.hpp>
#include <ghostnote/notation/symbol.hpp>
#include <ghostnote/notation/symbol_note.hpp>
#include <ghostnote/notation/tried_marks.hpp>

#include "audio_controller.hpp"
#include "dynamics_lane.hpp"
#include "failure_text.hpp"
#include "general_midi.hpp"
#include "instrument_catalogue.hpp"
#include "lower_panel.hpp"
#include "mix_changes.hpp"
#include "mix_lane.hpp"
#include "played_as.hpp"
#include "score_common.hpp"
#include "score_style.hpp"
#include "score_style_settings.hpp"
#include "tempo_map_model.hpp"
#include "track_draft.hpp"
#include "track_icons.hpp"
#include "translations.hpp"
#include "when_done.hpp"
#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFuture>
#include <QLocale>
#include <QSaveFile>
#include <QStandardPaths>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <expected>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace ghostnote::app {

/// What a worker hands back: the laid-out pages of a song, or an error.
struct ScoreLayout {
    QUrl source;
    std::shared_ptr<const core::Song> song;
    /// The step whose state `song` is (SongStates::State::step); 0 for a song
    /// just opened and for a preview's.
    std::uint64_t step = 0;
    /// Built on the worker for a song just opened.
    std::shared_ptr<const audio::Sequence> sequence;
    std::shared_ptr<const notation::SharedPages> pages;
    std::vector<PageIssues> issues; ///< of each page (ADR-0150)
    int issueCount = 0;
    /// The voices of the tracks shown that do not fill their measure.
    std::shared_ptr<const std::vector<core::Issue>> measureIssues;
    int track = 0;
    bool continuous = false; ///< the pages are strips of one endless page
    /// How the symbols were drawn (ADR-0476).
    notation::SymbolDrawings drawings;
    int measureWidth = 0; ///< the reader's when they were laid out (ADR-0505)
    bool hasTablature = false;
    double staffSpace = 1.75; ///< mm the staves were laid out with (ADR-0171)
    QString error;
    bool kept = false;    ///< the pages are those this view laid out before (ADR-0175)
    bool opened = false;  ///< a song just read from `source`, to edit from now on
    QStringList warnings; ///< what reading `source` approximated or dropped
    /// The text tablature the song was read from, kept to read it again.
    std::shared_ptr<const std::string> text;
};

/// A song read again from text tablature (ADR-0256), or why it could not be.
struct TextReading {
    std::shared_ptr<core::Song> song{};
    io::TextTabOptions options{};
    QStringList warnings{};
    QString error{};
};

namespace {

// An edit with what moves beside the song as it is done and undone
// (ScoreDocument::followNextEdit()).
class FollowedEdit final : public core::Command {
public:
    FollowedEdit(std::unique_ptr<core::Command> edit, std::function<void(bool)> follow)
        : edit_(std::move(edit)), follow_(std::move(follow)) {}

    void apply(core::Song& song) override {
        edit_->apply(song);
        follow_(true);
    }
    void revert(core::Song& song) override {
        edit_->revert(song);
        follow_(false);
    }
    [[nodiscard]] std::string_view name() const noexcept override { return edit_->name(); }
    [[nodiscard]] core::Changes changes() const noexcept override { return edit_->changes(); }
    [[nodiscard]] std::size_t heldBytes() const noexcept override { return edit_->heldBytes(); }

private:
    std::unique_ptr<core::Command> edit_;
    std::function<void(bool)> follow_;
};

// The score's pages are laid out with the song's layout settings (ADR-0153):
// on its paper, at its staff space made smaller as more staves are shown at
// once (ADR-0171) and when a measure is wider than the page there (ADR-0176).
// Its page options with staff spaces `staffSpace` mm apart.
notation::PageLayoutOptions pageOptions(core::LayoutSettings settings, double staffSpace) {
    settings.staffSpace = staffSpace;
    return notation::pageOptions(settings);
}

// The layout settings by the names the document gives them, all but the
// density, a whole percentage.
constexpr std::array<std::pair<const char*, double core::LayoutSettings::*>, 9> kLayoutSettings{{
    {"paperWidth", &core::LayoutSettings::paperWidth},
    {"paperHeight", &core::LayoutSettings::paperHeight},
    {"staffSpace", &core::LayoutSettings::staffSpace},
    {"margin", &core::LayoutSettings::margin},
    {"staffDistance", &core::LayoutSettings::staffDistance},
    {"staffInkGap", &core::LayoutSettings::staffInkGap},
    {"systemDistance", &core::LayoutSettings::systemDistance},
    {"systemInkGap", &core::LayoutSettings::systemInkGap},
    {"lastSystemFill", &core::LayoutSettings::lastSystemFill},
}};

// The music font's metrics, read once from the app's resources.
const notation::EngravingFont* musicMetrics() {
    static const std::optional<notation::EngravingFont> font =
        []() -> std::optional<notation::EngravingFont> {
        QFile file(QStringLiteral(":/fonts/Bravura.json"));
        if (!file.open(QIODevice::ReadOnly)) {
            return std::nullopt;
        }
        const QByteArray json = file.readAll();
        auto loaded = notation::EngravingFont::fromMetadata(
            std::string_view(json.constData(), static_cast<std::size_t>(json.size())));
        if (!loaded) {
            return std::nullopt;
        }
        return *std::move(loaded);
    }();
    return font ? &*font : nullptr;
}

// The music font's glyph outlines, for PDF documents (ADR-0074): read from the
// app's resources the first time a score is exported.
const notation::FontOutlines* musicOutlines() {
    static const std::optional<notation::FontOutlines> outlines =
        []() -> std::optional<notation::FontOutlines> {
        QFile file(QStringLiteral(":/fonts/Bravura.otf"));
        if (!file.open(QIODevice::ReadOnly)) {
            return std::nullopt;
        }
        const QByteArray otf = file.readAll();
        auto loaded = notation::FontOutlines::fromBytes(
            std::span(reinterpret_cast<const std::uint8_t*>(otf.constData()),
                      static_cast<std::size_t>(otf.size())));
        if (!loaded) {
            return std::nullopt;
        }
        return *std::move(loaded);
    }();
    return outlines ? &*outlines : nullptr;
}

notation::TrackView notationView(ScoreDocument::View view) {
    switch (view) {
    case ScoreDocument::View::Standard:
        return notation::TrackView::Standard;
    case ScoreDocument::View::Tablature:
        return notation::TrackView::Tablature;
    case ScoreDocument::View::Both:
        break;
    }
    return notation::TrackView::Both;
}

ScoreDocument::View documentView(notation::TrackView view) {
    switch (view) {
    case notation::TrackView::Standard:
        return ScoreDocument::View::Standard;
    case notation::TrackView::Tablature:
        return ScoreDocument::View::Tablature;
    case notation::TrackView::Both:
        break;
    }
    return ScoreDocument::View::Both;
}

notation::TabRhythm notationTabRhythm(ScoreDocument::TabRhythm rhythm) {
    switch (rhythm) {
    case ScoreDocument::TabRhythm::TabRhythmAuto:
        return notation::TabRhythm::Auto;
    case ScoreDocument::TabRhythm::TabRhythmShow:
        return notation::TabRhythm::Show;
    case ScoreDocument::TabRhythm::TabRhythmHide:
        return notation::TabRhythm::Hide;
    }
    return notation::TabRhythm::Auto;
}

ScoreDocument::TabRhythm documentTabRhythm(notation::TabRhythm rhythm) {
    switch (rhythm) {
    case notation::TabRhythm::Auto:
        return ScoreDocument::TabRhythm::TabRhythmAuto;
    case notation::TabRhythm::Show:
        return ScoreDocument::TabRhythm::TabRhythmShow;
    case notation::TabRhythm::Hide:
        return ScoreDocument::TabRhythm::TabRhythmHide;
    }
    return ScoreDocument::TabRhythm::TabRhythmAuto;
}

std::vector<notation::TabRhythm> openingTabRhythms(const core::Song& song) {
    return std::vector<notation::TabRhythm>(song.trackCount(), notation::TabRhythm::Auto);
}

// Whether track `t` of `song` has a staff with a tuning, to show as tablature.
bool hasTablatureTrack(const core::Song& song, std::size_t t) {
    const std::array<std::size_t, 1> track{t};
    return notation::hasTablature(song, track);
}

// How track `t` of `song` shows when it opens (ADR-0418): notation above
// tablature for a track with a tuning, notation for the others.
notation::TrackView openingView(const core::Song& song, std::size_t t) {
    return hasTablatureTrack(song, t) ? notation::TrackView::Both : notation::TrackView::Standard;
}

std::vector<notation::TrackView> openingViews(const core::Song& song) {
    std::vector<notation::TrackView> views(song.trackCount(), notation::TrackView::Standard);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        views[t] = openingView(song, t);
    }
    return views;
}

// The sequence playback plays for `song`: `heard` when the song sounds the
// same with it (the mix or the song's info changed), so playback carries on
// (ADR-0039); a new one otherwise. Runs on a worker thread.
std::shared_ptr<const audio::Sequence> sequenceFor(const core::Song& song,
                                                   std::shared_ptr<const audio::Sequence> heard,
                                                   audio::SequenceOptions practice) {
    auto sequence = std::make_shared<const audio::Sequence>(song, practice);
    if (heard && *sequence == *heard) {
        return heard;
    }
    return sequence;
}

static_assert(LayoutMemories::kAllTracks == ScoreDocument::kAllTracks);

// Lays out `track` (or every track) of `song`, each track as `views` has it
// (ADR-0418), on A4 pages or, when
// `continuous`, on one endless page cut into strips as high as A4 pages
// (ADR-0057), and finds their layout issues. Goes through the memory of that
// view so that only what changed since its last layout is laid out and checked
// again, and gives the pages back as they are when nothing did. Runs on a
// worker thread and never throws.
ScoreLayout layOut(std::shared_ptr<const core::Song> song, int track,
                   std::vector<notation::TrackView> views,
                   std::vector<notation::TabRhythm> tabRhythms, bool continuous,
                   const notation::SymbolDrawings& drawings, int measureWidth,
                   LayoutMemories& memories, std::vector<std::size_t> hiddenTracks = {}) {
    ScoreLayout result;
    result.song = song;
    result.track = track;
    result.continuous = continuous;
    result.drawings = drawings;
    result.measureWidth = measureWidth;
    const notation::EngravingFont* font = musicMetrics();
    if (font == nullptr) {
        result.error = QObject::tr("The music font is missing.");
        return result;
    }
    auto laidOut = memories.layOut(std::move(song),
                                   {.track = track,
                                    .views = std::move(views),
                                    .tabRhythms = std::move(tabRhythms),
                                    .continuous = continuous,
                                    .hiddenTracks = std::move(hiddenTracks),
                                    .drawings = drawings,
                                    .measureWidth = measureWidth},
                                   *font);
    if (!laidOut) {
        result.error =
            QObject::tr("The score could not be laid out: %1").arg(qstring(laidOut.error()));
        return result;
    }
    result.pages = std::move(laidOut->pages);
    result.issues = std::move(laidOut->issues);
    result.issueCount = laidOut->issueCount;
    result.measureIssues = std::move(laidOut->measureIssues);
    result.staffSpace = laidOut->staffSpace;
    result.hasTablature = laidOut->hasTablature;
    result.kept = laidOut->kept;
    return result;
}

// Lays out the first track of a song just read from `source` (empty for text
// pasted): as notation and tablature when it is fretted. Runs on a worker
// thread and never throws.
ScoreLayout layOutRead(std::expected<io::ImportResult, io::FormatError> opened, const QUrl& source,
                       audio::SequenceOptions practice, bool continuous,
                       const notation::SymbolDrawings& drawings, int measureWidth,
                       LayoutMemories& memories) {
    ScoreLayout result;
    result.source = source;
    try {
        if (!opened) {
            result.error = failureText(opened.error());
            return result;
        }
        auto song = std::make_shared<const core::Song>(std::move(opened->song));
        if (song->trackCount() == 0 || song->measureCount() == 0) {
            result.error = QObject::tr("The file has no music.");
            return result;
        }
        auto views = openingViews(*song);
        auto tabRhythms = openingTabRhythms(*song);
        auto sequence = std::make_shared<const audio::Sequence>(*song, practice);
        memories.clear(); // the views of the song shown before
        result = layOut(std::move(song), 0, std::move(views), std::move(tabRhythms), continuous,
                        drawings, measureWidth, memories);
        result.source = source;
        result.opened = true;
        result.sequence = std::move(sequence);
        result.warnings = lossTexts(opened->warnings);
    } catch (const std::exception& error) {
        result.error = failureText(error);
    }
    return result;
}

// Opens `file` and lays out its first track (layOutRead()).
ScoreLayout openAndLayOut(const QUrl& file, audio::SequenceOptions practice, bool continuous,
                          const notation::SymbolDrawings& drawings, int measureWidth,
                          LayoutMemories& memories) {
    try {
        const QString local = file.isLocalFile() ? file.toLocalFile() : file.toString();
        // Text tablature is read from its text, kept to read it again with
        // other reading options (ADR-0256).
        if (QFileInfo(local).suffix().compare(QStringLiteral("txt"), Qt::CaseInsensitive) == 0) {
            if (QFile in(local); in.open(QIODevice::ReadOnly)) {
                const QByteArray bytes = in.readAll();
                auto text = std::make_shared<const std::string>(
                    bytes.constData(), static_cast<std::size_t>(bytes.size()));
                ScoreLayout result = layOutRead(io::importTextTab(*text), file, practice,
                                                continuous, drawings, measureWidth, memories);
                result.text = std::move(text);
                return result;
            }
        }
        return layOutRead(io::openFile(std::filesystem::path(local.toStdU16String())), file,
                          practice, continuous, drawings, measureWidth, memories);
    } catch (const std::exception& error) {
        ScoreLayout result;
        result.source = file;
        result.error = failureText(error);
        return result;
    }
}

QString tuningFamily(const core::Track& track) {
    const auto& instrument = track.instrument();
    if (instrument.name == "Ukulele") {
        return QStringLiteral("ukulele");
    }
    if (instrument.name == "Mandolin") {
        return QStringLiteral("mandolin");
    }
    const int program = instrument.midiProgram;
    if (program == 105) {
        return QStringLiteral("banjo");
    }
    if (program >= 32 && program <= 39) {
        return QStringLiteral("bass");
    }
    if (program >= 24 && program <= 31) {
        return QStringLiteral("guitar");
    }
    return {};
}

// The effects of a track's chain, by name and in order.
QString effectNames(const core::Track& track) {
    QStringList names;
    for (const core::Effect& effect : track.effects()) {
        names << formatEffectName(effect.kind);
    }
    return names.join(QStringLiteral(", "));
}

// "6 strings · E A D G B E", "Percussion", "2 staves".
QString trackDetail(const core::Track& track) {
    const core::Staff& staff = track.staff(0);
    if (staff.tuning()) {
        QString detail = QCoreApplication::translate("ghostnote::app::ScoreDocument", "%n strings",
                                                     "", staff.tuning()->stringCount()) +
                         QStringLiteral(" · ") + openStrings(*staff.tuning());
        if (staff.capo() > 0) {
            detail += QStringLiteral(" · ") +
                      QCoreApplication::translate("ghostnote::app::ScoreDocument", "capo %1")
                          .arg(staff.capo());
        }
        return detail;
    }
    if (track.instrument().kind == core::InstrumentKind::Percussion) {
        return QCoreApplication::translate("ghostnote::app::ScoreDocument", "Percussion");
    }
    return QCoreApplication::translate("ghostnote::app::ScoreDocument", "%n staves", "",
                                       static_cast<int>(track.staffCount()));
}

// The note of `midiKey` at `caret`, on its string where the note has one.
std::optional<core::RollNoteRef> noteAtCaret(const core::Song& song, const core::Caret& caret,
                                             int midiKey) {
    core::RollNoteRef ref{.track = caret.track,
                          .staff = caret.staff,
                          .measure = caret.measure,
                          .voice = caret.voice,
                          .beat = caret.beat};
    for (; const core::Note* note = core::noteAt(song, ref); ++ref.note) {
        if (note->pitch.midiNumber() == midiKey &&
            (!note->position || note->position->string == caret.string)) {
            return ref;
        }
    }
    return std::nullopt;
}

// The place `measure` and the rest name in the song, in the measure whose
// music it sounds when it is a measure repeat (ADR-0102); none for a track,
// staff, measure or voice the song has not. There may be no note there.
std::optional<core::RollNoteRef> writtenPlace(const core::Song& song, int track, int staff,
                                              int measure, int voice, int beat, int note) {
    if (track < 0 || staff < 0 || measure < 0 || voice < 0 || beat < 0 || note < 0) {
        return std::nullopt;
    }
    core::RollNoteRef ref{.track = static_cast<std::size_t>(track),
                          .staff = static_cast<std::size_t>(staff),
                          .measure = static_cast<std::size_t>(measure),
                          .voice = static_cast<std::size_t>(voice),
                          .beat = static_cast<std::size_t>(beat),
                          .note = static_cast<std::size_t>(note)};
    if (ref.track >= song.trackCount() || ref.voice >= core::Measure::kMaxVoices ||
        ref.staff >= song.track(ref.track).staffCount() || ref.measure >= song.measureCount()) {
        return std::nullopt;
    }
    ref.measure = core::repeatSource(song, song.track(ref.track).staff(ref.staff), ref.measure);
    return ref;
}

// How long the note at `ref` and the notes tied on to it are written
// (core::TieChains, ADR-0394); 0 when there is no note there.
core::Fraction rollNoteChainLength(const core::Song& song, const core::RollNoteRef& ref) {
    if (core::noteAt(song, ref) == nullptr) {
        return {};
    }
    return core::TieChains(song, song.track(ref.track).staff(ref.staff), ref.voice)
        .lengthFrom({.measure = ref.measure, .beat = ref.beat, .note = ref.note});
}

// The notes from `anchor` to `ref` as the roll orders those of a voice; the two
// alone when they are not of one.
std::vector<core::RollNoteRef> notesBetween(const core::Song& song, const core::RollNoteRef& anchor,
                                            const core::RollNoteRef& ref) {
    const std::vector<core::RollNoteRef> ordered =
        notesLaneOrderedNotes(song, ref.track, ref.staff, ref.voice);
    const auto from = std::ranges::find(ordered, anchor);
    const auto to = std::ranges::find(ordered, ref);
    if (from == ordered.end() || to == ordered.end()) {
        return {anchor, ref};
    }
    return std::vector<core::RollNoteRef>(std::min(from, to), std::max(from, to) + 1);
}

// The written duration of the beat of `ref`, a note of the song.
core::Duration durationAt(const core::Song& song, const core::RollNoteRef& ref) {
    return song.track(ref.track)
        .staff(ref.staff)
        .measure(ref.measure)
        .voices[ref.voice]
        .beats[ref.beat]
        .duration;
}

// Whether `is` holds for the effects of a note of `measure`, grace notes too.
template <typename Is>
bool anyEffects(const core::Measure& measure, const Is& is) {
    const auto any = [&is](const std::vector<core::Note>& notes) {
        return std::ranges::any_of(notes, is, &core::Note::effects);
    };
    for (const core::Voice& voice : measure.voices) {
        for (const core::Beat& beat : voice.beats) {
            if (any(beat.notes) || std::ranges::any_of(beat.graces, any, &core::Grace::notes)) {
                return true;
            }
        }
    }
    return false;
}

// `change` made to the effects of every note of `measure`, grace notes too.
template <typename Change>
void changeEffects(core::Measure& measure, const Change& change) {
    for (core::Voice& voice : measure.voices) {
        for (core::Beat& beat : voice.beats) {
            std::ranges::for_each(beat.notes, change, &core::Note::effects);
            for (core::Grace& grace : beat.graces) {
                std::ranges::for_each(grace.notes, change, &core::Note::effects);
            }
        }
    }
}

std::vector<int> resolveEffectiveVelocities(const core::Song& song, const audio::Sequence* seq,
                                            bool seqCurrent,
                                            std::span<const core::RollNoteRef> refs) {
    std::vector<int> out;
    out.reserve(refs.size());
    for (const PlayedAs& note : playedAs(song, seqCurrent ? seq : nullptr, refs)) {
        out.push_back(note.velocity);
    }
    return out;
}

bool noteHasCustomTiming(const core::Song& song, const core::RollNoteRef& ref) noexcept {
    const core::RollNoteRef attack = findRollAttackRef(song, ref);
    const core::Note* note = core::noteAt(song, attack);
    return note != nullptr && note->effects.timing.isCustom();
}

} // namespace

ScoreDocument::ScoreDocument(QObject* parent)
    : QObject(parent), layoutMemories_(std::make_shared<LayoutMemories>()),
      layouts_(std::make_unique<JobLane<ScoreLayout>>(this, [this] { updateBusy(); })),
      sequences_(std::make_unique<JobLane<std::shared_ptr<const audio::Sequence>>>(
          this, [this] { updateBusy(); })),
      rereads_(std::make_unique<JobLane<TextReading>>(this, [this] { updateBusy(); })) {
    // Connected first, so that the list is up to date for whoever else hears it.
    connect(this, &ScoreDocument::songChanged, this, [this] { trackList_.setTracks(tracks()); });
    connect(this, &ScoreDocument::trackChanged, this, [this] { trackList_.setTracks(tracks()); });
    connect(this, &ScoreDocument::trackVisibilityChanged, this,
            [this] { trackList_.setTracks(tracks()); });
    connect(this, &ScoreDocument::caretChanged, this, &ScoreDocument::caretPlaced);
    // Tried where the caret was, not where it is.
    connect(this, &ScoreDocument::caretChanged, this, [this] {
        if (tryingOut() && session_.caret() != triedAt_) {
            endTryOut();
        }
        if (preview_ && !preview_->spacing && session_.caret().measure != preview_->measure) {
            cancelPreview();
        }
    });
    connect(this, &ScoreDocument::songChanged, this, &ScoreDocument::customVelocityChanged);
    connect(this, &ScoreDocument::editPlaceChanged, this, &ScoreDocument::customVelocityChanged);
    connect(this, &ScoreDocument::songChanged, this, &ScoreDocument::customTimingChanged);
    connect(this, &ScoreDocument::editPlaceChanged, this, &ScoreDocument::customTimingChanged);
    // The measures played and their times change far less often than the
    // notes do: whoever draws them hears of it only then.
    connect(this, &ScoreDocument::sequenceChanged, this, [this] {
        std::span<const audio::PlayedMeasure> measures;
        if (sequence_) {
            measures = sequence_->measures();
        }
        if (playedMeasures_.holds(measures)) {
            return;
        }
        playedMeasures_ = PlayedMeasures({measures.begin(), measures.end()});
        emit playedMeasuresChanged();
    });
    // A section renamed changes the song alone, a repeat the sequence.
    const auto takeSections = [this] {
        const std::shared_ptr<const core::Song> song = sequenceSong();
        QVariantList marks =
            sequence_ && song ? sectionsAsPlayed(*song, sequence_->measures()) : QVariantList();
        if (marks != playedSectionMarks_) {
            playedSectionMarks_ = std::move(marks);
            emit playedSectionMarksChanged();
        }
    };
    connect(this, &ScoreDocument::sequenceChanged, this, takeSections);
    connect(this, &ScoreDocument::songChanged, this, takeSections);
    recoveryTimer_.setSingleShot(true);
    recoveryTimer_.setInterval(kRecoveryMilliseconds);
    connect(&recoveryTimer_, &QTimer::timeout, this, &ScoreDocument::writeRecovery);
    connect(this, &ScoreDocument::historyChanged, this, &ScoreDocument::keepRecovery);
    saveQueue_.setMaxThreadCount(1);
    exportQueue_.setMaxThreadCount(1);
    // Five times a second: enough for a bar to move smoothly, and nothing
    // while no audio export runs.
    audioExportTimer_.setInterval(200);
    connect(&audioExportTimer_, &QTimer::timeout, this, [this] {
        const double progress = audioExportProgress();
        const bool canStop = audioExportCanStop();
        if (progress != audioExportShown_ || canStop != audioExportStopShown_) {
            audioExportShown_ = progress;
            audioExportStopShown_ = canStop;
            emit audioExportChanged();
        }
    });
}

ScoreDocument::~ScoreDocument() {
    // The export queue waits for its jobs as it is destroyed: an audio export
    // stops after the second it is on instead of rendering to the end.
    if (audioExport_ && audioExport_->requestStop()) {
        audioExportStop_->store(true);
    }
    if (recovery_) {
        recovery_->remove();
        if (!recoveredFrom_.isEmpty()) {
            recovery_->discard(recoveredFrom_);
        }
    }
}

QString ScoreDocument::title() const {
    if (!states_.song()) {
        return {};
    }
    const std::string& title = states_.song()->info().title;
    if (!title.empty()) {
        return qstring(title);
    }
    return source_.isEmpty() ? tr("Untitled") : QFileInfo(source_.toLocalFile()).completeBaseName();
}

QString ScoreDocument::artist() const {
    return states_.song() ? qstring(states_.song()->info().artist) : QString();
}

QStringList ScoreDocument::credits() const {
    constexpr int kLines = static_cast<int>(core::kEnumCount<core::Credit>);
    QStringList lines;
    lines.reserve(kLines);
    for (int line = 0; line < kLines; ++line) {
        lines.append(states_.song() ? qstring(core::creditOf(states_.song()->info(),
                                                             static_cast<core::Credit>(line)))
                                    : QString());
    }
    return lines;
}

QStringList ScoreDocument::trackNames() const {
    QStringList names;
    if (!states_.song()) {
        return names;
    }
    for (std::size_t t = 0; t < states_.song()->trackCount(); ++t) {
        const std::string& name = states_.song()->track(t).name();
        names.append(name.empty() ? tr("Track %1").arg(t + 1) : qstring(name));
    }
    return names;
}

int ScoreDocument::measureCount() const {
    return states_.song() ? static_cast<int>(states_.song()->measureCount()) : 0;
}

double ScoreDocument::duration() const {
    return sequence_ ? sequence_->duration() : 0.0;
}

QVariantMap ScoreDocument::cursorAt(double seconds) const {
    if (!sequence_ || !pages_) {
        return {};
    }
    const std::size_t played = sequence_->playedMeasureAt(seconds);
    if (played >= sequence_->measures().size()) {
        return {};
    }
    const auto cursor = notation::cursorAt(*pages_, sequence_->measures()[played].measure,
                                           sequence_->shareAt(played, seconds));
    if (!cursor) {
        return {};
    }
    return {{QStringLiteral("page"), static_cast<int>(cursor->page)},
            {QStringLiteral("x"), cursor->x},
            {QStringLiteral("y"), cursor->y},
            {QStringLiteral("height"), cursor->height}};
}

int ScoreDocument::measureAt(double seconds) const {
    if (!sequence_) {
        return -1;
    }
    const std::size_t played = sequence_->playedMeasureAt(seconds);
    return played < sequence_->measures().size()
               ? static_cast<int>(sequence_->measures()[played].measure)
               : -1;
}

int ScoreDocument::jumpAt(double seconds) const {
    if (!sequence_) {
        return -1;
    }
    const std::optional<std::size_t> jump =
        sequence_->jumpAfter(sequence_->playedMeasureAt(seconds));
    return jump ? static_cast<int>(*jump) : -1;
}

double ScoreDocument::measureStart(int measure) const {
    if (!sequence_ || measure < 0) {
        return -1.0;
    }
    return sequence_->secondsAt(static_cast<std::size_t>(measure), 0.0).value_or(-1.0);
}

double ScoreDocument::caretPlaysAt() const {
    const std::shared_ptr<const core::Song> song = sequenceSong();
    if (!sequence_ || !song || !core::hasCaret(*song)) {
        return 0.0;
    }
    // The sequence's song may be an edit behind the caret.
    const core::Caret caret = core::clampCaret(*song, session_.caret());
    const core::Staff& staff = song->track(caret.track).staff(caret.staff);
    const core::Voice& voice =
        staff.measure(core::repeatSource(*song, staff, caret.measure)).voices.at(caret.voice);
    const core::Fraction offset =
        caret.beat < voice.beats.size() ? voice.startOf(caret.beat) : voice.length();
    const core::Fraction length = song->measureHeader(caret.measure).timeSignature.measureLength();
    return sequence_->secondsAt(caret.measure, (offset / length).toDouble()).value_or(0.0);
}

QVariantList ScoreDocument::sectionMarks() const {
    QVariantList marks;
    const std::shared_ptr<const core::Song> song = sequenceSong();
    if (!sequence_ || !song) {
        return marks;
    }
    for (std::size_t measure = 0; measure < song->measureCount(); ++measure) {
        const std::string& name = song->measureHeader(measure).section;
        if (name.empty()) {
            continue;
        }
        if (const auto seconds = sequence_->secondsAt(measure, 0.0)) {
            marks.append(QVariantMap{{QStringLiteral("name"), QString::fromStdString(name)},
                                     {QStringLiteral("seconds"), *seconds}});
        }
    }
    return marks;
}

double ScoreDocument::secondsAt(int page, double x, double y) const {
    if (!sequence_ || !pages_ || page < 0 || static_cast<std::size_t>(page) >= pages_->size()) {
        return -1.0;
    }
    const auto position =
        notation::measurePositionAt(*(*pages_)[static_cast<std::size_t>(page)], x, y);
    if (!position) {
        return -1.0;
    }
    return sequence_->secondsAt(position->measure, position->fraction).value_or(-1.0);
}

void ScoreDocument::setTrack(int track) {
    if (track == track_ || !states_.song() || track < kAllTracks ||
        track >= static_cast<int>(states_.song()->trackCount())) {
        return;
    }
    const core::Caret before = session_.caret();
    if (track >= 0) {
        lastSingleTrack_ = track;
    } else if (track_ >= 0) {
        lastSingleTrack_ = track_;
    }
    track_ = track;
    tracksOf_.reset();
    clampCaret();
    const bool clearedRoll = session_.clearNotes();
    emit trackChanged();
    emit trackVisibilityChanged();
    // The pages first: whoever hears that the caret moved sees that those of
    // the track it is on now are still to come.
    relayout();
    if (session_.caret() != before) {
        caretMoved();
    }
    if (clearedRoll) {
        selectionMoved();
    }
}

void ScoreDocument::setMultiTrack(bool on) {
    if (!states_.song()) {
        return;
    }
    if (on) {
        // The track shown alone is one of those seen beside the others.
        if (track_ >= 0 && std::erase(hiddenTracks_, static_cast<std::size_t>(track_)) > 0) {
            keepHidden();
        }
        setTrack(kAllTracks);
        return;
    }
    if (track_ != kAllTracks) {
        return;
    }
    const int count = static_cast<int>(states_.song()->trackCount());
    int target = caretTrack();
    if (target < 0 || target >= count) {
        target = std::clamp(lastSingleTrack_, 0, std::max(0, count - 1));
    }
    setTrack(target);
}

int ScoreDocument::visibleTrackCount() const {
    if (!states_.song() || states_.song()->trackCount() == 0) {
        return 0;
    }
    if (track_ != kAllTracks) {
        return 1;
    }
    return static_cast<int>(visibleTrackIndices(*states_.song()).size());
}

bool ScoreDocument::trackVisible(int track) const {
    if (!states_.song() || track < 0 || track >= static_cast<int>(states_.song()->trackCount())) {
        return false;
    }
    if (track_ != kAllTracks) {
        return track == track_;
    }
    return std::ranges::find(hiddenTracks_, static_cast<std::size_t>(track)) == hiddenTracks_.end();
}

void ScoreDocument::showTracks(const std::vector<std::size_t>& shown) {
    const std::size_t count = states_.song()->trackCount();
    const core::Caret before = session_.caret();
    const bool alone = track_ != kAllTracks;
    if (alone) {
        lastSingleTrack_ = track_;
        track_ = kAllTracks;
    }
    hiddenTracks_.clear();
    for (std::size_t t = 0; t < count; ++t) {
        if (std::ranges::find(shown, t) == shown.end()) {
            hiddenTracks_.push_back(t);
        }
    }
    keepHidden();
    tracksOf_.reset();
    clampCaret();
    if (alone) {
        emit trackChanged();
    }
    emit trackVisibilityChanged();
    if (session_.caret() != before) {
        caretMoved();
    }
    relayout();
}

void ScoreDocument::setTrackVisible(int track, bool visible) {
    if (!states_.song() || track < 0 || track >= static_cast<int>(states_.song()->trackCount()) ||
        trackVisible(track) == visible) {
        return;
    }
    // Beside a track shown alone, one of those chosen to be in view brings them all back.
    if (visible && !hiddenTracks_.empty() &&
        !std::ranges::binary_search(hiddenTracks_, static_cast<std::size_t>(track))) {
        setMultiTrack(true);
        return;
    }
    // With none chosen, or one that is not, only the two of them show.
    std::vector<std::size_t> shown = visibleTrackIndices(*states_.song());
    if (visible) {
        shown.push_back(static_cast<std::size_t>(track));
    } else if (shown.size() > 1) {
        std::erase(shown, static_cast<std::size_t>(track));
    } else {
        return;
    }
    showTracks(shown);
}

void ScoreDocument::toggleTrackVisible(int track) {
    setTrackVisible(track, !trackVisible(track));
}

void ScoreDocument::showAllTracks() {
    if (!states_.song()) {
        return;
    }
    std::vector<std::size_t> every(states_.song()->trackCount());
    std::iota(every.begin(), every.end(), std::size_t{0});
    if (track_ != kAllTracks || !hiddenTracks_.empty()) {
        showTracks(every);
    }
}

void ScoreDocument::keepShown(const std::vector<std::size_t>& shown) {
    shownBefore_.clear();
    for (const std::size_t track : shown) {
        shownBefore_.push_back(numbers_.of(track));
    }
}

std::vector<std::size_t> ScoreDocument::takeShownBefore() {
    std::vector<std::size_t> shown;
    for (const std::uint64_t number : std::exchange(shownBefore_, {})) {
        if (const auto track = numbers_.at(number)) {
            shown.push_back(*track);
        }
    }
    return shown;
}

void ScoreDocument::showOnlyTrack(int track) {
    if (!states_.song() || track < 0 || track >= static_cast<int>(states_.song()->trackCount())) {
        return;
    }
    const std::vector<std::size_t> shown = visibleTrackIndices(*states_.song());
    const std::vector<std::size_t> only{static_cast<std::size_t>(track)};
    if (track_ != kAllTracks || shown != only) {
        keepShown(shown);
        showTracks(only);
    } else if (const auto before = takeShownBefore(); !before.empty()) {
        showTracks(before);
    }
}

void ScoreDocument::toggleAllTracks() {
    if (!states_.song() || states_.song()->trackCount() < 2) {
        return;
    }
    const std::size_t count = states_.song()->trackCount();
    if (visibleTrackIndices(*states_.song()).size() < count) {
        keepShown(shownTracks(*states_.song(), kAllTracks, hiddenTracks_));
        showAllTracks();
        return;
    }
    std::vector<std::size_t> before = takeShownBefore();
    if (before.empty() || before.size() >= count) {
        before = {session_.caret().track};
    }
    showTracks(before);
}

void ScoreDocument::focusTrack(int track) {
    if (!states_.song() || track < 0 || track >= static_cast<int>(states_.song()->trackCount())) {
        return;
    }
    if (track_ != kAllTracks) {
        setTrack(track);
        return;
    }
    if (!trackVisible(track)) {
        setTrackVisible(track, true);
    }
    setCaretTrack(track);
}

std::vector<std::size_t> ScoreDocument::visibleTrackIndices(const core::Song& song) const {
    return shownTracks(song, track_, hiddenTracks_);
}

bool ScoreDocument::followMoves(const core::Changes& changes) {
    const core::IndexMove& tracks = changes.tracks;
    const std::size_t count = states_.song()->trackCount();
    numbers_.follow(tracks, count, document_->revision(), document_->oldestRevision());
    const auto follow = [&tracks](int track, bool& landed) {
        return track < 0
                   ? track
                   : static_cast<int>(tracks.followOrNext(static_cast<std::size_t>(track), landed));
    };
    const int shown = follow(track_, trackLanded_);
    bool moved = shown != track_ || tracks.moves();
    track_ = shown;
    lastSingleTrack_ = follow(lastSingleTrack_, lastSingleLanded_);
    if (tracks.moves()) {
        showMovedTracks(tracks);
    }
    const int last = std::max(0, static_cast<int>(count) - 1);
    if (track_ > last) {
        track_ = last;
        moved = true;
    }
    lastSingleTrack_ = std::clamp(lastSingleTrack_, 0, last);

    return moved;
}

void ScoreDocument::showMovedTracks(const core::IndexMove& tracks) {
    const core::Song& song = *states_.song();
    const std::size_t count = song.trackCount();
    // A track new to the song shows as in a song just opened, or as chosen when
    // it was added; after a move not known, as the one in its place did.
    bool added = false;
    bool stayed = false;
    bool stayedHidden = true; // every track that was there before is hidden
    for (std::size_t t = 0; t < count; ++t) {
        const auto [entry, fresh] = shown_.try_emplace(numbers_.of(t));
        TrackShown& shown = entry->second;
        if (!fresh) {
            stayed = true;
            stayedHidden = stayedHidden && shown.hidden;
            continue;
        }
        added = true;
        if (tracks.kind == core::IndexMove::Kind::Unknown && t < trackViews_.size()) {
            shown = {.view = trackViews_[t],
                     .rhythm = trackTabRhythms_[t],
                     .hidden = std::ranges::binary_search(hiddenTracks_, t)};
        } else {
            shown.view = pendingAddedView_ ? *pendingAddedView_ : openingView(song, t);
        }
    }
    pendingAddedView_.reset();
    // Tracks all hidden are shown for want of another: a new one beside them
    // leaves them shown.
    const bool unhide = added && stayed && stayedHidden;

    std::vector<std::size_t> hidden;
    std::vector<notation::TrackView> views;
    std::vector<notation::TabRhythm> rhythms;
    views.reserve(count);
    rhythms.reserve(count);
    for (std::size_t t = 0; t < count; ++t) {
        TrackShown& shown = shownOf(t);
        shown.hidden = shown.hidden && !unhide;
        if (shown.hidden) {
            hidden.push_back(t);
        }
        views.push_back(shown.view);
        rhythms.push_back(shown.rhythm);
    }
    if (hidden.size() >= count) {
        hidden.clear(); // one track at least is shown
    }
    hiddenTracks_ = std::move(hidden);
    trackViews_ = std::move(views);
    trackTabRhythms_ = std::move(rhythms);
}

void ScoreDocument::openShown() {
    const core::Song& song = *states_.song();
    numbers_.open(song.trackCount(), document_->revision());
    hiddenTracks_.clear();
    shownBefore_.clear();
    trackViews_ = openingViews(song);
    trackTabRhythms_ = openingTabRhythms(song);
    shown_.clear();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        shownOf(t).view = trackViews_[t];
    }
}

void ScoreDocument::keepHidden() {
    for (std::size_t t = 0; t < states_.song()->trackCount(); ++t) {
        shownOf(t).hidden = std::ranges::binary_search(hiddenTracks_, t);
    }
}

ScoreDocument::View ScoreDocument::view() const {
    // The view the tracks with tablature share, or the first one's.
    const core::Song* song = states_.song().get();
    if (song == nullptr || trackViews_.empty()) {
        return View::Both;
    }
    for (std::size_t t = 0; t < trackViews_.size() && t < song->trackCount(); ++t) {
        if (hasTablatureTrack(*song, t)) {
            return documentView(trackViews_[t]);
        }
    }
    return documentView(trackViews_.front());
}

void ScoreDocument::setView(View view) {
    const notation::TrackView each = notationView(view);
    if (std::ranges::all_of(trackViews_, [each](notation::TrackView v) { return v == each; })) {
        return;
    }
    std::ranges::fill(trackViews_, each);
    for (std::size_t t = 0; t < trackViews_.size(); ++t) {
        shownOf(t).view = each;
    }
    emit viewChanged();
    relayout();
}

bool ScoreDocument::mixedViews() const {
    const core::Song* song = states_.song().get();
    if (song == nullptr) {
        return false;
    }
    std::optional<notation::TrackView> shared;
    for (std::size_t t = 0; t < trackViews_.size() && t < song->trackCount(); ++t) {
        if (!hasTablatureTrack(*song, t)) {
            continue; // shows notation whatever its view
        }
        if (shared && *shared != trackViews_[t]) {
            return true;
        }
        shared = trackViews_[t];
    }
    return false;
}

ScoreDocument::View ScoreDocument::trackView(int track) const {
    if (track < 0 || static_cast<std::size_t>(track) >= trackViews_.size()) {
        return View::Both;
    }
    return documentView(trackViews_[static_cast<std::size_t>(track)]);
}

void ScoreDocument::setTrackView(int track, View view) {
    if (track < 0 || static_cast<std::size_t>(track) >= trackViews_.size()) {
        return;
    }
    notation::TrackView& shown = trackViews_[static_cast<std::size_t>(track)];
    if (shown == notationView(view)) {
        return;
    }
    shown = notationView(view);
    shownOf(static_cast<std::size_t>(track)).view = shown;
    emit viewChanged();
    relayout();
}

ScoreDocument::TabRhythm ScoreDocument::tabRhythm() const {
    const core::Song* song = states_.song().get();
    if (song == nullptr || trackTabRhythms_.empty()) {
        return TabRhythm::TabRhythmAuto;
    }
    for (std::size_t t = 0; t < trackTabRhythms_.size() && t < song->trackCount(); ++t) {
        if (hasTablatureTrack(*song, t)) {
            return documentTabRhythm(trackTabRhythms_[t]);
        }
    }
    return documentTabRhythm(trackTabRhythms_.front());
}

void ScoreDocument::setTabRhythm(TabRhythm rhythm) {
    const notation::TabRhythm each = notationTabRhythm(rhythm);
    if (std::ranges::all_of(trackTabRhythms_,
                            [each](notation::TabRhythm r) { return r == each; })) {
        return;
    }
    std::ranges::fill(trackTabRhythms_, each);
    for (std::size_t t = 0; t < trackTabRhythms_.size(); ++t) {
        shownOf(t).rhythm = each;
    }
    emit tabRhythmChanged();
    relayout();
}

bool ScoreDocument::mixedTabRhythms() const {
    const core::Song* song = states_.song().get();
    if (song == nullptr) {
        return false;
    }
    std::optional<notation::TabRhythm> shared;
    for (std::size_t t = 0; t < trackTabRhythms_.size() && t < song->trackCount(); ++t) {
        if (!hasTablatureTrack(*song, t)) {
            continue; // no tablature
        }
        if (shared && *shared != trackTabRhythms_[t]) {
            return true;
        }
        shared = trackTabRhythms_[t];
    }
    return false;
}

ScoreDocument::TabRhythm ScoreDocument::trackTabRhythm(int track) const {
    if (track < 0 || static_cast<std::size_t>(track) >= trackTabRhythms_.size()) {
        return TabRhythm::TabRhythmAuto;
    }
    return documentTabRhythm(trackTabRhythms_[static_cast<std::size_t>(track)]);
}

void ScoreDocument::setTrackTabRhythm(int track, TabRhythm rhythm) {
    if (track < 0 || static_cast<std::size_t>(track) >= trackTabRhythms_.size()) {
        return;
    }
    notation::TabRhythm& chosen = trackTabRhythms_[static_cast<std::size_t>(track)];
    if (chosen == notationTabRhythm(rhythm)) {
        return;
    }
    chosen = notationTabRhythm(rhythm);
    shownOf(static_cast<std::size_t>(track)).rhythm = chosen;
    emit tabRhythmChanged();
    relayout();
}

int ScoreDocument::pageCount() const {
    return pages_ ? static_cast<int>(pages_->size()) : 0;
}

QSizeF ScoreDocument::pageSize() const {
    // The paper of the song the pages show.
    const notation::PageLayoutOptions options = pageOptions(
        pagesSong() ? pagesSong()->layoutSettings() : core::LayoutSettings{}, staffSpace_);
    return {options.width, options.height};
}

void ScoreDocument::setContinuous(bool continuous) {
    if (continuous == continuous_) {
        return;
    }
    continuous_ = continuous;
    emit continuousChanged();
    relayout();
}

QString ScoreDocument::symbolDrawings() const {
    return QString::fromStdString(drawings_.toString());
}

void ScoreDocument::setSymbolDrawings(const QString& drawings) {
    auto chosen = notation::SymbolDrawings::parse(drawings.toStdString())
                      .value_or(notation::SymbolDrawings{});
    chosen.playedStrokes = drawings_.playedStrokes;
    if (chosen == drawings_) {
        return;
    }
    drawings_ = chosen;
    emit symbolDrawingsChanged();
    relayout();
}

void ScoreDocument::setPlayedStrokes(bool shown) {
    if (shown == playedStrokes()) {
        return;
    }
    drawings_.playedStrokes = shown;
    emit playedStrokesChanged();
    relayout();
}

void ScoreDocument::setMeasureWidth(int percent) {
    const int width =
        std::clamp(percent, core::LayoutSettings::kMinDensity, core::LayoutSettings::kMaxDensity);
    if (width == measureWidth_) {
        return;
    }
    measureWidth_ = width;
    emit measureWidthChanged();
    relayout();
}

void ScoreDocument::setInsertMode(bool insert) {
    if (insert == insertMode()) {
        return;
    }
    session_.setTyping(insert ? core::TypingMode::Insert : core::TypingMode::Overwrite);
    emit insertModeChanged();
}

void ScoreDocument::setSecondDigitTime(int milliseconds) {
    const int time = std::max(milliseconds, 0);
    if (time == secondDigitTime()) {
        return;
    }
    session_.setTwoDigitWindow(std::chrono::milliseconds(time));
    emit secondDigitTimeChanged();
}

double ScoreDocument::staffSpace() const {
    return staffSpace_;
}

QStringList ScoreDocument::nameFilters() {
    const auto globs = [](std::span<const std::string_view> extensions) {
        QString out;
        for (const std::string_view extension : extensions) {
            out +=
                (out.isEmpty() ? QStringLiteral("*") : QStringLiteral(" *")) + qstring(extension);
        }
        return out;
    };
    const auto patternsFor = [&globs](io::SongFormat target) {
        for (const io::SongFormatInfo& info : io::songFormats()) {
            if (info.format == target) {
                return globs(info.extensions);
            }
        }
        return QString();
    };
    return {tr("Scores (%1)").arg(globs(io::openExtensions())),
            tr("Guitar Pro (%1)").arg(patternsFor(io::SongFormat::GuitarPro)),
            tr("MusicXML (%1)").arg(patternsFor(io::SongFormat::MusicXml)),
            tr("MIDI (%1)").arg(patternsFor(io::SongFormat::Midi)),
            tr("Ghostnote (%1)").arg(patternsFor(io::SongFormat::Native)),
            tr("Text tablature (%1)").arg(patternsFor(io::SongFormat::TextTab)),
            tr("All files (*)")};
}

void ScoreDocument::open(const QUrl& file) {
    load(file, std::nullopt);
}

void ScoreDocument::openText(const QString& text) {
    status_ = Status::Loading;
    errorMessage_.clear();
    emit statusChanged();
    layouts_->request(
        [text = std::make_shared<const std::string>(text.toStdString()), practice = practice_,
         continuous = continuous_, drawings = drawings_, measureWidth = measureWidth_,
         memories = layoutMemories_] {
            ScoreLayout result = layOutRead(io::importTextTab(*text), QUrl(), practice, continuous,
                                            drawings, measureWidth, *memories);
            result.text = text;
            return result;
        },
        [this](const ScoreLayout& result) {
            if (!result.error.isEmpty()) {
                fail(result.error);
                return;
            }
            apply(result, false);
            // No file holds the song: it is unsaved until it is saved as one.
            document_->markUnsaved();
            emit historyChanged();
            writeRecovery();
        },
        [this](std::exception_ptr error) { fail(workerError(error)); });
}

void ScoreDocument::load(const QUrl& file, std::optional<RecoveryStore::Copy> recovered) {
    const QString recoveryFile = recovered ? recovered->file : QString();
    status_ = Status::Loading;
    errorMessage_.clear();
    emit statusChanged();
    layouts_->request(
        [file, practice = practice_, continuous = continuous_, drawings = drawings_,
         measureWidth = measureWidth_, memories = layoutMemories_] {
            return openAndLayOut(file, practice, continuous, drawings, measureWidth, *memories);
        },
        [this, recovered = std::move(recovered)](const ScoreLayout& result) {
            if (!result.error.isEmpty()) {
                fail(result.error);
                if (recovered) {
                    emit recoveryFinished(recovered->file, false);
                }
                return;
            }
            if (!recovered) {
                apply(result, false);
                return;
            }
            // The song the copy holds, with the file it came from and
            // changes no file holds.
            ScoreLayout layout = result;
            layout.source = recovered->source;
            apply(layout, false);
            if (source_ != recovered->source) {
                source_ = recovered->source;
                emit sourceChanged();
                emit songChanged();
            }
            document_->markUnsaved();
            recoveredFrom_ = recovered->file;
            emit historyChanged();
            writeRecovery();
            emit recoveryFinished(recovered->file, true);
        },
        [this, recoveryFile](std::exception_ptr error) {
            fail(workerError(error));
            if (!recoveryFile.isEmpty()) {
                emit recoveryFinished(recoveryFile, false);
            }
        });
}

QString ScoreDocument::recoveryFolder() const {
    return recovery_ ? recovery_->folder() : QString();
}

std::chrono::milliseconds ScoreDocument::recoveryDelay() const {
    return recoveryTimer_.intervalAsDuration();
}

void ScoreDocument::setRecoveryDelay(std::chrono::milliseconds delay) {
    recoveryTimer_.setInterval(delay);
}

void ScoreDocument::setRecoveryFolder(const QString& folder) {
    if (folder == recoveryFolder()) {
        return;
    }
    if (recovery_) {
        recovery_->remove();
    }
    recovery_ = folder.isEmpty() ? nullptr : std::make_shared<RecoveryStore>(folder);
    states_.copyRemoved();
    recoverySource_.clear();
    recoveredFrom_.clear();
    emit recoveryFolderChanged();
    keepRecovery();
}

void ScoreDocument::keepRecovery() {
    if (!recovery_) {
        return;
    }
    if (!modified()) {
        recoveryTimer_.stop();
        // A write still running is dropped by the removal.
        if (states_.copyMayExist()) {
            states_.copyRemoved();
            recovery_->remove();
        }
        if (!recoveredFrom_.isEmpty()) {
            recovery_->discard(recoveredFrom_); // the recovered song is saved
            recoveredFrom_.clear();
        }
        return;
    }
    // Started by the first change after a write and not again by the next
    // ones, so that a song edited without a pause is still copied.
    if ((!states_.copyHoldsNow() || recoverySource_ != source_) && !recoveryTimer_.isActive()) {
        recoveryTimer_.start();
    }
}

void ScoreDocument::writeRecovery() {
    if (!recovery_ || !states_.song() || !modified() ||
        (states_.copyHoldsNow() && recoverySource_ == source_)) {
        return;
    }
    if (recoveryWriting_) {
        recoveryTimer_.start(); // once the write running is done
        return;
    }
    recoveryWriting_ = true;
    const bool metadataOnly = states_.copyHoldsNow();
    const QUrl source = source_;
    const SongStates::State copied = states_.startCopy();
    whenDone(
        QtConcurrent::run([store = recovery_, song = copied.song, source, title = title(),
                           removals = recovery_->removals(), metadataOnly] {
            return metadataOnly ? store->updateSource(source, title, removals)
                                : store->write(*song, source, title, removals);
        }),
        this,
        [this, store = recovery_, copied, source](bool written) {
            recoveryCopyEnded(store, copied, source, written);
        },
        // A write that threw is one that failed: tried again.
        [this, store = recovery_, copied, source](const std::exception_ptr&) {
            recoveryCopyEnded(store, copied, source, false);
        });
}

void ScoreDocument::recoveryCopyEnded(const std::shared_ptr<RecoveryStore>& store,
                                      const SongStates::State& copied, const QUrl& source,
                                      bool written) {
    recoveryWriting_ = false;
    if (store != recovery_) {
        return; // written to a folder no longer used
    }
    // A write that failed, not one dropped by a removal, is tried
    // again; one removed since was of a song saved.
    if (states_.copyEnded(copied, written)) {
        recoverySource_ = source;
        if (!recoveredFrom_.isEmpty() && source_ == source) {
            recovery_->discard(recoveredFrom_); // this run's copy holds it now
            recoveredFrom_.clear();
        }
        emit recoveryWritten();
    }
    // Changes made while it was written.
    keepRecovery();
}

QVariantList ScoreDocument::recoverable() {
    return listRecovery(recovery_.get());
}

QVariantList ScoreDocument::listRecovery(RecoveryStore* store) {
    QVariantList copies;
    if (!store) {
        return copies;
    }
    for (const RecoveryStore::Copy& copy : store->left()) {
        QString title = copy.title;
        if (title.isEmpty()) {
            title = copy.source.isLocalFile()
                        ? QFileInfo(copy.source.toLocalFile()).completeBaseName()
                        : tr("Untitled");
        }
        copies.append(QVariantMap{{QStringLiteral("file"), copy.file},
                                  {QStringLiteral("title"), title},
                                  {QStringLiteral("source"), copy.source},
                                  {QStringLiteral("written"), copy.written}});
    }
    return copies;
}

bool ScoreDocument::recover(const QString& file) {
    if (recovery_) {
        for (RecoveryStore::Copy& copy : recovery_->left()) {
            if (copy.file == file) {
                load(QUrl::fromLocalFile(file), std::move(copy));
                return true;
            }
        }
    }
    return false;
}

void ScoreDocument::discardRecovery(const QString& file) {
    if (recovery_) {
        recovery_->discard(file);
    }
}

void ScoreDocument::relayout() {
    requestLayout(false);
}

void ScoreDocument::requestLayout(bool edit) {
    if (!states_.song()) {
        return;
    }
    if (!edit) {
        reshaped_ = true;
    }
    triedOver_.reset();
    layouts_->request(
        [state = states_.ask(SongStates::Follower::Pages), track = track_, views = trackViews_,
         tabRhythms = trackTabRhythms_, continuous = continuous_, drawings = drawings_,
         measureWidth = measureWidth_, memories = layoutMemories_, hidden = hiddenTracks_] {
            ScoreLayout result = layOut(state.song, track, views, tabRhythms, continuous, drawings,
                                        measureWidth, *memories, std::move(hidden));
            result.step = state.step;
            return result;
        },
        [this, edit](const ScoreLayout& result) {
            if (!result.error.isEmpty()) {
                states_.drop(SongStates::Follower::Pages);
                fail(result.error);
                return;
            }
            apply(result, edit);
        },
        [this](std::exception_ptr error) {
            states_.drop(SongStates::Follower::Pages);
            fail(workerError(error));
        });
}

// Builds the edited song's sequence off the interface thread: copying the song
// is all an edit costs it. Until it arrives, playback plays the previous one
// with the new mix (ADR-0031).
void ScoreDocument::resequence() {
    const SongStates::State state = states_.ask(SongStates::Follower::Sequence);
    sequences_->request([song = state.song, heard = sequence_,
                         practice = practice_] { return sequenceFor(*song, heard, practice); },
                        [this, state](const std::shared_ptr<const audio::Sequence>& sequence) {
                            // The song and its sequence change together, so whoever hears
                            // sequenceChanged sees them as a pair: sequenceSong() is the song
                            // now while the edits made since changed no sound.
                            const std::shared_ptr<const core::Song> heard = sequenceSong();
                            states_.made(SongStates::Follower::Sequence, state);
                            if (sequence != sequence_) {
                                sequence_ = sequence;
                                emit sequenceChanged();
                            } else if (sequenceSong() != heard) {
                                // The edit sounds different beside the sequence (a
                                // chain added to): playback loads the song again
                                // when its chains no longer fit (ADR-0413).
                                emit sequenceSongChanged();
                            }
                        },
                        [this](std::exception_ptr error) {
                            states_.drop(SongStates::Follower::Sequence);
                            fail(workerError(error));
                        });
}

std::shared_ptr<const notation::DisplayList> ScoreDocument::page(int index) const {
    if (!pages_ || index < 0 || index >= static_cast<int>(pages_->size())) {
        return nullptr;
    }
    // Shares ownership of the page, so a relayout cannot free it mid-paint.
    return (*pages_)[static_cast<std::size_t>(index)];
}

std::shared_ptr<const PageBands> ScoreDocument::bands(int index) const {
    auto page = this->page(index);
    if (!page) {
        return nullptr;
    }
    bands_.resize(pages_->size());
    std::shared_ptr<const PageBands>& cut = bands_[static_cast<std::size_t>(index)];
    if (!cut || cut->page != page) {
        // The cuts no band shown holds go, those of the pages scrolled away.
        letBandsGo();
        PageBands made;
        if (const notation::EngravingFont* font = musicMetrics()) {
            made.bands = pageBands(*page, *font);
            // ScoreView adds and removes slots at the end. Keep the systems
            // in their slots when the first credit appears or the last one
            // goes away, so their textures stay visible as the heading paints.
            if (index == 0 && !page->systems.empty() && made.bands.size() > 1 &&
                made.bands.front().bottom <= page->systems.front().top) {
                std::rotate(made.bands.begin(), made.bands.begin() + 1, made.bands.end());
            }
        } else {
            // Without the glyphs' extents the page is one band.
            made.bands.push_back(PageBand{.top = page->top, .bottom = page->bottom, .list = page});
        }
        made.page = std::move(page);
        cut = std::make_shared<const PageBands>(std::move(made));
    }
    return cut;
}

void ScoreDocument::letBandsGo() const {
    if (bandsLetGo_) {
        return;
    }
    bandsLetGo_ = true;
    QTimer::singleShot(0, this, [this] {
        bandsLetGo_ = false;
        for (std::shared_ptr<const PageBands>& cut : bands_) {
            if (cut.use_count() == 1) {
                cut.reset();
            }
        }
    });
}

QList<qreal> ScoreDocument::bandEdges(int index) const {
    QList<qreal> edges;
    const auto cut = bands(index);
    if (!cut) {
        return edges;
    }
    edges.reserve(static_cast<qsizetype>(2 * cut->bands.size()));
    for (const PageBand& band : cut->bands) {
        edges.append(band.top - cut->page->top);
        edges.append(band.bottom - cut->page->top);
    }
    return edges;
}

const ScorePainter& ScoreDocument::painter() {
    static const ScorePainter painter(ScoreFonts::fromDirectory(QStringLiteral(":/fonts")));
    return painter;
}

void ScoreDocument::apply(const ScoreLayout& layout, bool edit, bool preview) {
    // An edit's layout keeps the caret's staff where it was on screen: the
    // page that showed it is kept until the new place is known
    // (placeCaretBox()).
    anchor_.reset();
    if (edit && !reshaped_ && !layout.opened && layout.continuous == showsStrips_ &&
        caretPage_ >= 0 && caretPage_ + 1 < pageTops_.size() && pages_ &&
        static_cast<std::size_t>(caretPage_) < pages_->size()) {
        anchor_ = CaretAnchor{.shown = (*pages_)[static_cast<std::size_t>(caretPage_)],
                              .top = pageTops_[caretPage_],
                              .page = caretPage_,
                              .caret = caretBoxCaret_,
                              .tracks = caretBoxTracks_};
    }
    reshaped_ = false;
    bool practiceMoved = false;
    bool trackMoved = false;
    bool viewMoved = false;
    bool tabRhythmMoved = false;
    if (!preview) {
        // Only a song just opened replaces the song: the layout of an edit
        // can come after edits that laid nothing out, and the song stays as
        // the last of them left it (ADR-0284).
        const bool newSong = layout.opened;
        if (newSong) {
            // An edit's sequence still being built belongs to the song before.
            sequences_->drop();
            document_.emplace(*layout.song);
            notesNext_.reset();
            states_.replace(layout.song, document_->revision());
            ++documentsMade_;
            recordingLocation_.reset();
            const std::vector<notation::TrackView> viewsBefore = trackViews_;
            const std::vector<notation::TabRhythm> rhythmsBefore = trackTabRhythms_;
            openShown();
            viewMoved = trackViews_ != viewsBefore;
            tabRhythmMoved = trackTabRhythms_ != rhythmsBefore;
            startSession(static_cast<std::size_t>(std::max(0, layout.track)));
            emit historyChanged();
        }
        // The song and its sequence change together, so whoever hears songChanged
        // sees them as a pair.
        bool newSequence = false;
        if (layout.sequence) {
            states_.made(SongStates::Follower::Sequence, states_.now());
            newSequence = layout.sequence != sequence_;
            sequence_ = layout.sequence;
        }
        // The speed or the metronome changed while the song was opening.
        practiceMoved = sequence_ && (sequence_->speed() != practice_.speed ||
                                      sequence_->metronome() != practice_.metronome);
        if (newSong) {
            preview_.reset();
            triedOver_.reset();
            lastSingleTrack_ = std::max(0, layout.track);
            trackLanded_ = lastSingleLanded_ = false;
            tracksOf_.reset();
            const bool sourceMoved = !layout.source.isEmpty() && layout.source != source_;
            if (sourceMoved) {
                source_ = layout.source;
            }
            emit songReplaced();
            if (sourceMoved) {
                emit sourceChanged();
            }
            emit songChanged();
            emit trackVisibilityChanged();
            syncRecordingState();
        }
        if (newSequence) {
            emit sequenceChanged();
        }
        if (layout.track != track_) {
            track_ = layout.track;
            trackMoved = true;
        }
    }
    // The pages shown until now are still held, so no new page has the address
    // of one of them. Counted over every document, since a view may be given
    // another one.
    static int revisionsMade = 0;
    QList<int> revisions;
    revisions.reserve(static_cast<qsizetype>(layout.pages->size()));
    for (std::size_t p = 0; p < layout.pages->size(); ++p) {
        const bool kept = pages_ && p < pages_->size() && (*pages_)[p] == (*layout.pages)[p];
        revisions.append(kept ? pageRevisions_.at(static_cast<qsizetype>(p)) : ++revisionsMade);
    }
    pageRevisions_ = std::move(revisions);
    pages_ = layout.pages;
    // A preview's song is no state of the song edited (step 0): its pages
    // follow none.
    states_.made(SongStates::Follower::Pages,
                 layout.opened ? states_.now()
                               : SongStates::State{.song = layout.song, .step = layout.step});
    // The bands of a page left as it was stay cut while shown; those of a
    // changed page go now, and those not shown once the events turn.
    bands_.resize(pages_->size());
    for (std::size_t p = 0; p < bands_.size(); ++p) {
        if (bands_[p] && bands_[p]->page != (*pages_)[p]) {
            bands_[p].reset();
        }
    }
    letBandsGo();
    showsStrips_ = layout.continuous;
    pageTops_.clear();
    pageTops_.reserve(static_cast<qsizetype>(pages_->size()) + 1);
    double top = 0.0;
    pageTops_.append(top);
    for (const auto& page : *pages_) {
        top += page->bottom - page->top;
        pageTops_.append(top);
    }
    hasTablature_ = layout.hasTablature;
    staffSpace_ = layout.staffSpace;
    if (layout.kept) {
        ++layoutsKept_;
    }
    // The same lists, page for page, when the layout found nothing new.
    const bool issuesMoved = layout.issues != pageIssues_;
    pageIssues_ = layout.issues;
    layoutIssueCount_ = layout.issueCount;
    const bool measuresMoved = layout.measureIssues != measureIssues_;
    measureIssues_ = layout.measureIssues;
    clampCaret();
    if (trackMoved) {
        emit trackChanged();
    }
    if (viewMoved) {
        emit viewChanged();
    }
    if (tabRhythmMoved) {
        emit tabRhythmChanged();
    }
    emit layoutChanged();
    if (issuesMoved) {
        emit layoutIssuesChanged();
    }
    if (measuresMoved) {
        emit measureIssuesChanged();
    }
    placeCaretBox(preview);
    if (status_ != Status::Ready) {
        status_ = Status::Ready;
        errorMessage_.clear();
        emit statusChanged();
    }
    const std::optional<SongStates::State>& sequencing =
        states_.asked(SongStates::Follower::Sequence);
    if (practiceMoved && (!sequencing || sequencing->song != states_.song())) {
        resequence();
    }
    // What the file opened lost goes with it: the status bar tells it for as
    // long as the song is open.
    if (layout.opened) {
        setImportWarnings(layout.warnings);
        startReading(layout.text);
        // Chosen while it was read.
        if (layout.drawings != drawings_ || layout.measureWidth != measureWidth_) {
            relayout();
        }
    }
}

void ScoreDocument::setImportWarnings(const QStringList& warnings) {
    if (warnings != importWarnings_) {
        importWarnings_ = warnings;
        emit importWarningsChanged();
    }
}

// ---- Layout issues (ADR-0150) -------------------------------------------------

QStringList ScoreDocument::layoutIssueList() const {
    const auto ink = [](notation::Role role) {
        switch (role) {
        case notation::Role::Notehead:
            return tr("notehead");
        case notation::Role::Accidental:
            return tr("accidental");
        case notation::Role::FretNumber:
            return tr("fret number");
        case notation::Role::Lyric:
            return tr("syllable");
        case notation::Role::Chord:
            return tr("chord name");
        case notation::Role::Dynamic:
            return tr("dynamic");
        case notation::Role::BeatText:
            return tr("text");
        case notation::Role::Fingering:
            return tr("fingering");
        case notation::Role::Navigation:
            return tr("repeat sign");
        default:
            return tr("symbol");
        }
    };
    QStringList lines;
    lines.reserve(layoutIssueCount_);
    for (const PageIssues& page : pageIssues_) {
        for (const notation::LayoutIssue& issue : *page) {
            const auto measure = static_cast<qulonglong>(issue.measure + 1);
            lines.append(issue.kind == notation::LayoutIssueKind::MeasureTooWide
                             ? tr("Measure %1 is wider than the page").arg(measure)
                             : tr("Measure %1: %2 and %3 overlap")
                                   .arg(measure)
                                   .arg(ink(issue.first), ink(issue.second)));
        }
    }
    return lines;
}

void ScoreDocument::showLayoutIssue(int index) {
    if (!document_ || !pages_ || index < 0) {
        return;
    }
    auto left = static_cast<std::size_t>(index);
    for (std::size_t p = 0; p < pageIssues_.size() && p < pages_->size(); ++p) {
        const std::vector<notation::LayoutIssue>& issues = *pageIssues_[p];
        if (left >= issues.size()) {
            left -= issues.size();
            continue;
        }
        const notation::LayoutIssue& issue = issues[left];
        core::Caret caret = session_.caret();
        caret.measure = issue.measure;
        caret.beat = 0;
        // An overlap is on the staff nearest its ink; a measure too wide
        // keeps the caret on its staff.
        if (issue.kind == notation::LayoutIssueKind::Overlap) {
            const double middle = issue.box.y + (issue.box.height / 2.0);
            const notation::StaffBox* nearest = nullptr;
            double distance = 0.0;
            for (const notation::StaffBox& staff : (*pages_)[p]->staves) {
                const double off =
                    std::max({0.0, staff.y - middle, middle - staff.y - staff.height});
                if (nearest == nullptr || off < distance) {
                    nearest = &staff;
                    distance = off;
                }
            }
            if (nearest != nullptr) {
                caret.track = nearest->track;
                caret.staff = nearest->staff;
            }
        }
        placeCaretAt(caret);
        return;
    }
}

QStringList ScoreDocument::measureIssueList() const {
    QStringList lines;
    if (!measureIssues_ || !pagesSong()) {
        return lines;
    }
    const core::Song& song = *pagesSong();
    lines.reserve(static_cast<qsizetype>(measureIssues_->size()));
    for (const core::Issue& issue : *measureIssues_) {
        const core::Track& track = song.track(issue.track);
        QString where = qstring(track.name());
        if (track.staffCount() > 1) {
            where = tr("%1, staff %2").arg(where).arg(issue.staff + 1);
        }
        if (issue.voice > 0) {
            where = tr("%1, voice %2").arg(where).arg(issue.voice + 1);
        }
        const core::Fraction gap =
            core::voiceGap(track.staff(issue.staff).measure(issue.measure).voices[issue.voice],
                           song.measureHeader(issue.measure).timeSignature);
        lines.append(gap > core::Fraction(0)
                         ? tr("Measure %1, %2: %3 short")
                               .arg(issue.measure + 1)
                               .arg(where, qstring(gap.toString()))
                         : tr("Measure %1, %2: %3 long")
                               .arg(issue.measure + 1)
                               .arg(where, qstring((core::Fraction(0) - gap).toString())));
    }
    return lines;
}

void ScoreDocument::showMeasureIssue(int index) {
    if (!document_ || !measureIssues_ || index < 0 ||
        static_cast<std::size_t>(index) >= measureIssues_->size()) {
        return;
    }
    const core::Issue& issue = (*measureIssues_)[static_cast<std::size_t>(index)];
    const core::Song& song = document_->song();
    if (issue.track >= song.trackCount() || issue.measure >= song.measureCount() ||
        issue.staff >= song.track(issue.track).staffCount()) {
        return;
    }
    core::Caret caret = session_.caret();
    caret.track = issue.track;
    caret.staff = issue.staff;
    caret.measure = issue.measure;
    caret.voice = issue.voice;
    caret.beat = issue.kind == core::IssueKind::VoiceIncomplete
                     ? song.track(issue.track)
                           .staff(issue.staff)
                           .measure(issue.measure)
                           .voices[issue.voice]
                           .beats.size() // the free slot after its last beat
                     : 0;
    placeCaretAt(caret);
}

// ---- Practice -----------------------------------------------------------------

int ScoreDocument::speed() const noexcept {
    return static_cast<int>(std::lround(practice_.speed * 100.0));
}

void ScoreDocument::setSpeed(int percent) {
    const double clamped = std::clamp(percent, static_cast<int>(audio::kMinSpeed * 100),
                                      static_cast<int>(audio::kMaxSpeed * 100)) /
                           100.0;
    if (clamped == practice_.speed) {
        return;
    }
    practice_.speed = clamped;
    emit practiceChanged();
    if (states_.song()) {
        resequence();
    }
}

void ScoreDocument::takeSequence(const std::shared_ptr<const core::Song>& song,
                                 std::shared_ptr<const audio::Sequence> sequence) {
    if (!sequence) {
        return;
    }
    if (song != states_.song() || song != sequenceSong() ||
        states_.asked(SongStates::Follower::Sequence) ||
        sequence->metronome() != practice_.metronome) {
        setSpeed(static_cast<int>(std::lround(sequence->speed() * 100.0)));
        return;
    }
    const bool otherSpeed = sequence->speed() != practice_.speed;
    practice_.speed = sequence->speed();
    if (otherSpeed) {
        emit practiceChanged();
    }
    if (sequence != sequence_) {
        sequence_ = std::move(sequence);
        emit sequenceChanged();
    }
}

void ScoreDocument::setMetronome(bool on) {
    if (on == practice_.metronome) {
        return;
    }
    practice_.metronome = on;
    emit practiceChanged();
    if (states_.song()) {
        resequence();
    }
}

// ---- Editing ----------------------------------------------------------------

QString ScoreDocument::songTitle() const {
    return states_.song() ? qstring(states_.song()->info().title) : QString();
}

double ScoreDocument::tempo() const {
    return states_.song() ? states_.song()->tempoAt(0).bpm() : 120.0;
}

int ScoreDocument::timeNumerator() const {
    return states_.song() && states_.song()->measureCount() > 0
               ? states_.song()->measureHeader(0).timeSignature.numerator()
               : 4;
}

int ScoreDocument::timeDenominator() const {
    return states_.song() && states_.song()->measureCount() > 0
               ? states_.song()->measureHeader(0).timeSignature.denominator()
               : 4;
}

int ScoreDocument::keyFifths() const {
    return states_.song() && states_.song()->measureCount() > 0
               ? states_.song()->measureHeader(0).keySignature.fifths()
               : 0;
}

bool ScoreDocument::keyMinor() const {
    return states_.song() && states_.song()->measureCount() > 0 &&
           states_.song()->measureHeader(0).keySignature.mode() == core::KeyMode::Minor;
}

QVariantList ScoreDocument::tracks() const {
    if (!states_.song()) {
        return {};
    }
    // Built once for each state of the song, which every edit makes anew,
    // however many read it: the track list model, each row of the song panel,
    // the sound menus and every property bound to it.
    if (tracksOf_.lock() == states_.song() && tracksOfTrack_ == track_ &&
        tracksOfHidden_ == hiddenTracks_) {
        return tracks_;
    }
    ++trackListBuilds_;
    QVariantList list;
    list.reserve(static_cast<qsizetype>(states_.song()->trackCount()));
    const QStringList names = trackNames();
    const int visibleCount = visibleTrackCount();
    for (std::size_t t = 0; t < states_.song()->trackCount(); ++t) {
        const core::Track& track = states_.song()->track(t);
        const core::TrackMix& mix = track.mix();
        const QVariantMap tuning = trackTuning(static_cast<int>(t));
        // A drum track plays the kit whatever its program (ADR-0206).
        const bool kit = track.instrument().kind == core::InstrumentKind::Percussion;
        const int program = kit ? -1 : track.instrument().midiProgram;
        const bool visible = trackVisible(static_cast<int>(t));
        const auto automatic = automaticIcon(track);
        QVariantMap row{
            {QStringLiteral("name"), names[static_cast<qsizetype>(t)]},
            {QStringLiteral("shortName"), qstring(track.shortName())},
            {QStringLiteral("kind"), qstring(core::nameOf(track.instrument().kind))},
            {QStringLiteral("program"), program},
            {QStringLiteral("sound"), soundName(program)},
            {QStringLiteral("detail"), trackDetail(track)},
            {QStringLiteral("icon"), trackIcon(track, automatic)},
            {QStringLiteral("automaticIcon"), automatic},
            {QStringLiteral("volume"), mix.volume},
            {QStringLiteral("pan"), mix.pan},
            {QStringLiteral("mute"), mix.mute},
            {QStringLiteral("solo"), mix.solo},
            {QStringLiteral("mono"), mix.mono},
            {QStringLiteral("audible"), states_.song()->audible(t)},
            {QStringLiteral("visible"), visible},
            {QStringLiteral("canHide"), visible && visibleCount > 1},
            {QStringLiteral("marked"), visible || !std::ranges::binary_search(hiddenTracks_, t)},
            {QStringLiteral("effects"), effectNames(track)},
            {QStringLiteral("variedTakes"), track.variedTakes()},
            {QStringLiteral("doubled"), track.doubled()},
            {QStringLiteral("hasPlayer"), core::hasPlayer(track.instrument())},
            {QStringLiteral("humanTouch"), track.humanTouch()},
            {QStringLiteral("smartArticulations"), track.smartArticulations()},
            {QStringLiteral("choosesArticulations"),
             core::choosesArticulations(track.instrument())},
            {QStringLiteral("fretted"), tuning.value(QStringLiteral("fretted"))},
            {QStringLiteral("tuning"), tuning.value(QStringLiteral("notes"))},
            {QStringLiteral("tuningFamily"), tuning.value(QStringLiteral("family"))},
            {QStringLiteral("tuningPreset"), tuning.value(QStringLiteral("preset"))},
            {QStringLiteral("capo"), tuning.value(QStringLiteral("capo"))}};
        if (const auto styles = core::playingStyles(track); !styles.empty()) {
            QStringList offered;
            for (const core::PlayingStyle style : styles) {
                offered.append(qstring(core::nameOf(style)));
            }
            row.insert(QStringLiteral("playingStyles"), offered);
            row.insert(QStringLiteral("playingStyle"),
                       qstring(core::nameOf(core::playingStyleOf(track))));
        }
        if (core::hasLevelChanges(track)) {
            row.insert(QStringLiteral("mixLane"), mixLanes(*states_.song(), t));
        }
        list.append(row);
    }
    tracks_ = list;
    tracksOf_ = states_.song();
    tracksOfTrack_ = track_;
    tracksOfHidden_ = hiddenTracks_;
    return list;
}

QVariantList ScoreDocument::generalMidiSounds() {
    return ghostnote::app::generalMidiSounds();
}

QVariantList ScoreDocument::tuningPresets() {
    QVariantList list;
    for (const std::string_view id : core::Tuning::presetNames()) {
        const std::optional<core::Tuning> tuning = core::Tuning::preset(id);
        list.append(QVariantMap{
            {QStringLiteral("id"), qstring(id)},
            {QStringLiteral("name"), translateTuningPreset(id)},
            {QStringLiteral("notes"), tuning ? qstring(tuning->toString()) : QString()}});
    }
    return list;
}

namespace {

// A preset id or open strings from the lowest.
std::optional<core::Tuning> readTuning(const QString& text) {
    const std::string simplified = text.simplified().toStdString();
    std::optional<core::Tuning> chosen = core::Tuning::preset(simplified);
    return chosen ? chosen : core::Tuning::parse(simplified);
}

std::optional<core::Fraction> mixOffset(const core::Song& song, int measure, int num, int den) {
    if (measure < 0 || static_cast<std::size_t>(measure) >= song.measureCount() || num < 0 ||
        den <= 0) {
        return std::nullopt;
    }
    const core::Fraction offset(num, den);
    if (offset >=
        song.measureHeader(static_cast<std::size_t>(measure)).timeSignature.measureLength()) {
        return std::nullopt;
    }
    return offset;
}

} // namespace

// ---- Reading options (ADR-0256) -----------------------------------------------

void ScoreDocument::startReading(std::shared_ptr<const std::string> text) {
    rereads_->drop(); // a reading of the song before
    readings_.start(std::move(text), *states_.song(), document_->revision(), importWarnings_);
    emit readingChanged();
}

QVariantMap ScoreDocument::readingOptions() const {
    QVariantList tunings;
    const io::TextTabOptions& asked = readings_.asked();
    for (const int strings : readings_.strings()) {
        QString tuning;
        const auto given = std::ranges::find_if(
            asked.tunings, [strings](const auto& t) { return t.stringCount() == strings; });
        if (given != asked.tunings.end()) {
            tuning = tuningId(*given);
            if (tuning.isEmpty()) {
                tuning = qstring(given->toString());
            }
        }
        tunings.append(
            QVariantMap{{QStringLiteral("strings"), strings}, {QStringLiteral("tuning"), tuning}});
    }
    return {{QStringLiteral("tunings"), tunings},
            {QStringLiteral("numerator"), asked.time ? asked.time->numerator() : 0},
            {QStringLiteral("denominator"), asked.time ? asked.time->denominator() : 0},
            {QStringLiteral("beatColumns"), asked.beatColumns}};
}

QVariantList ScoreDocument::beatColumnChoices() {
    QVariantList choices{0};
    for (const int columns : io::TextTabOptions::kBeatColumns) {
        choices.append(columns);
    }
    return choices;
}

void ScoreDocument::readAgain(const QVariantMap& chosen) {
    if (!readings_.readable() || !document_) {
        return;
    }
    io::TextTabOptions options;
    for (const QVariant& item : chosen.value(QStringLiteral("tunings")).toList()) {
        const QString text = item.toMap().value(QStringLiteral("tuning")).toString();
        if (text.trimmed().isEmpty()) {
            continue;
        }
        const std::optional<core::Tuning> tuning = readTuning(text);
        if (!tuning) {
            refuse(tr("Not a tuning: %1").arg(text));
            return;
        }
        options.tunings.push_back(*tuning);
    }
    const int numerator = chosen.value(QStringLiteral("numerator")).toInt();
    const int denominator = chosen.value(QStringLiteral("denominator")).toInt();
    if (numerator > 0 || denominator > 0) {
        try {
            options.time = core::TimeSignature(numerator, denominator);
        } catch (const std::exception&) {
            refuse(tr("Not a time signature: %1/%2").arg(numerator).arg(denominator));
            return;
        }
    }
    options.beatColumns = chosen.value(QStringLiteral("beatColumns")).toInt();
    switch (readings_.ask(options)) {
    case TextReadings::Ask::Nothing:
        return;
    case TextReadings::Ask::Drop: // the song shown was read with them
        rereads_->drop();
        emit readingChanged();
        return;
    case TextReadings::Ask::Read:
        break;
    }
    emit readingChanged();
    rereads_->request(
        [text = readings_.text(), options] {
            TextReading reading{.options = options};
            auto read = io::importTextTab(*text, options);
            if (!read) {
                reading.error = failureText(read.error());
                return reading;
            }
            reading.song = std::make_shared<core::Song>(std::move(read->song));
            reading.warnings = lossTexts(read->warnings);
            return reading;
        },
        [this](const TextReading& reading) { readAgainDone(reading); },
        [this](std::exception_ptr error) { readAgainDone({.error = workerError(error)}); });
}

void ScoreDocument::readAgainDone(const TextReading& reading) {
    // The state before keeps what it was read with, for undo to give back.
    const std::uint64_t before = document_->revision();
    const QStringList warningsBefore = importWarnings_;
    if (!reading.song || !execute(std::make_unique<core::ReplaceSong>(std::move(*reading.song),
                                                                      "Reading options"))) {
        readings_.failed();
        emit readingChanged();
        if (!reading.song) {
            refuse(reading.error);
        }
        return;
    }
    readings_.replaced(reading.options, reading.warnings, before, warningsBefore,
                       document_->revision());
    setImportWarnings(reading.warnings);
    emit readingChanged();
}

void ScoreDocument::restoreReading() {
    if (const auto warnings = readings_.returnTo(document_->revision())) {
        setImportWarnings(*warnings);
        emit readingChanged();
    }
}

QVariantMap ScoreDocument::trackTuning(int track) const {
    if (!states_.song() || track < 0 ||
        static_cast<std::size_t>(track) >= states_.song()->trackCount()) {
        return {{QStringLiteral("fretted"), false}};
    }
    const core::Staff& staff = states_.song()->track(static_cast<std::size_t>(track)).staff(0);
    if (!staff.tuning()) {
        return {{QStringLiteral("fretted"), false}};
    }
    return {{QStringLiteral("fretted"), true},
            {QStringLiteral("family"),
             tuningFamily(states_.song()->track(static_cast<std::size_t>(track)))},
            {QStringLiteral("notes"), qstring(staff.tuning()->toString())},
            {QStringLiteral("preset"), tuningId(*staff.tuning())},
            {QStringLiteral("capo"), staff.capo()}};
}

QVariantMap ScoreDocument::tuningAt(int track, int staff, int measure) const {
    const QVariantMap none{{QStringLiteral("fretted"), false}};
    if (!states_.song() || track < 0 || staff < 0 || measure < 0 ||
        std::cmp_greater_equal(track, states_.song()->trackCount()) ||
        std::cmp_greater_equal(measure, states_.song()->measureCount()) ||
        std::cmp_greater_equal(
            staff, states_.song()->track(static_cast<std::size_t>(track)).staffCount())) {
        return none;
    }
    const core::Staff& on = states_.song()
                                ->track(static_cast<std::size_t>(track))
                                .staff(static_cast<std::size_t>(staff));
    const auto m = static_cast<std::size_t>(measure);
    const core::Tuning* tuning = on.tuningAt(m);
    if (tuning == nullptr) {
        return none;
    }
    return {{QStringLiteral("fretted"), true},
            {QStringLiteral("family"),
             tuningFamily(states_.song()->track(static_cast<std::size_t>(track)))},
            {QStringLiteral("notes"), qstring(tuning->toString())},
            {QStringLiteral("preset"), tuningId(*tuning)},
            {QStringLiteral("strings"), tuning->stringCount()},
            {QStringLiteral("own"), m > 0 && static_cast<bool>(on.measure(m).tuning)},
            {QStringLiteral("first"), m == 0}};
}

QVariantMap ScoreDocument::caretTuning() const {
    const core::Caret caret = session_.caret();
    return tuningAt(static_cast<int>(caret.track), static_cast<int>(caret.staff),
                    static_cast<int>(caret.measure));
}

QString ScoreDocument::undoName() const {
    return canUndo() ? translateEditName(document_->undoName()) : QString();
}

QString ScoreDocument::redoName() const {
    return canRedo() ? translateEditName(document_->redoName()) : QString();
}

bool ScoreDocument::savesInPlace() const {
    return source_.isLocalFile() &&
           source_.toLocalFile().endsWith(QStringLiteral(".ghost"), Qt::CaseInsensitive);
}

void ScoreDocument::newSong(const QString& presetId) {
    const auto* preset = core::findInstrumentPreset(presetId.toStdString());
    if (preset == nullptr) {
        emit editFailed(tr("Unknown instrument: %1").arg(presetId));
        return;
    }
    core::Song song;
    core::Track track = core::Track::fromPreset(*preset);
    track.setName(instrumentPresetName(preset->id).toStdString());
    song.addTrack(std::move(track));
    song.appendMeasures(8);
    startSong(std::move(song));
}

void ScoreDocument::startSong(core::Song song) {
    if (song.trackCount() == 0) {
        // A template saved without its ensemble: a song needs a track to type in.
        core::Track track = core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar"));
        track.setName(instrumentPresetName("electric-guitar").toStdString());
        song.addTrack(std::move(track));
    }
    layouts_->drop();   // a file still opening must not replace the new song
    sequences_->drop(); // nor an edit's sequence still being built
    // The views of the song shown before are of no use to this one; a layout
    // still running keeps the memories it was given.
    layoutMemories_ = std::make_shared<LayoutMemories>();
    document_.emplace(std::move(song));
    notesNext_.reset();
    ++documentsMade_;
    recordingLocation_.reset();
    states_.replace(std::make_shared<const core::Song>(document_->song()), document_->revision());
    sequence_ = std::make_shared<const audio::Sequence>(*states_.song(), practice_);
    states_.made(SongStates::Follower::Sequence, states_.now());
    source_.clear();
    setImportWarnings({});
    startReading(nullptr); // nothing to read again, nor a reading of the song before
    track_ = 0;
    lastSingleTrack_ = 0;
    trackLanded_ = lastSingleLanded_ = false;
    openShown();
    tracksOf_.reset();
    startSession(0);
    clampCaret(); // the session hears which track is shown
    pendingAddedView_.reset();
    preview_.reset();
    triedOver_.reset();
    emit songReplaced();
    emit sourceChanged();
    emit songChanged();
    emit sequenceChanged();
    emit trackChanged();
    emit trackVisibilityChanged();
    emit viewChanged();
    emit tabRhythmChanged();
    emit historyChanged();
    syncRecordingState();
    relayout();
}

void ScoreDocument::setSongTitle(const QString& title) {
    if (!document_ || title == songTitle()) {
        return;
    }
    if (auto change =
            core::changeCredit(document_->song(), core::Credit::Title, title.toStdString())) {
        execute(std::move(change));
    }
}

void ScoreDocument::setArtist(const QString& artist) {
    if (!document_ || artist == this->artist()) {
        return;
    }
    if (auto change =
            core::changeCredit(document_->song(), core::Credit::Artist, artist.toStdString())) {
        execute(std::move(change));
    }
}

void ScoreDocument::setCredit(int line, const QString& text) {
    const std::optional<core::Credit> credit = core::enumFromIndex<core::Credit>(line);
    if (!document_ || !credit) {
        return;
    }
    if (auto change = core::changeCredit(document_->song(), *credit, text.toStdString())) {
        execute(std::move(change));
    }
}

void ScoreDocument::setTempo(double bpm) {
    if (!document_) {
        return;
    }
    // What the first measure plays (ADR-0042); the recipe refuses a tempo out
    // of range and makes no edit of the one that plays already.
    if (auto change = core::planAddTempoPoint(document_->song(), {.bpm = bpm}, true).command) {
        execute(std::move(change));
    }
}

QVariantMap ScoreDocument::layoutSettings() const {
    const core::LayoutSettings settings =
        states_.song() ? states_.song()->layoutSettings() : core::LayoutSettings{};
    QVariantMap values{{QStringLiteral("density"), static_cast<int>(settings.density.value_or(0))}};
    for (const auto& [name, member] : kLayoutSettings) {
        values.insert(QLatin1StringView(name), settings.*member);
    }
    return values;
}

bool ScoreDocument::setLayoutSettings(const QVariantMap& values) {
    if (!document_) {
        return false;
    }
    core::LayoutSettings settings = document_->song().layoutSettings();
    for (auto value = values.begin(); value != values.end(); ++value) {
        bool number = false;
        const double given = value.value().toDouble(&number);
        if (!number) {
            return false;
        }
        if (value.key() == QLatin1StringView("density")) {
            if (given == 0.0) { // left to the reader
                settings.density.reset();
                continue;
            }
            if (given != std::round(given) || given < core::LayoutSettings::kMinDensity ||
                given > core::LayoutSettings::kMaxDensity) {
                return false;
            }
            settings.density = static_cast<std::uint8_t>(given);
            continue;
        }
        const auto setting = std::ranges::find_if(kLayoutSettings, [&value](const auto& entry) {
            return value.key() == QLatin1StringView(entry.first);
        });
        if (setting == kLayoutSettings.end()) {
            return false;
        }
        settings.*setting->second = given;
    }
    try {
        core::checkLayoutSettings(settings);
    } catch (const std::invalid_argument&) {
        return false;
    }
    // Nothing to do when the song has them already.
    execute(core::changeLayoutSettings(document_->song(), settings));
    return true;
}

static_assert(static_cast<int>(ScoreDocument::Break::Keep) == static_cast<int>(core::Break::Keep));

core::LayoutScope ScoreDocument::shownScope() const {
    const std::vector<std::size_t> tracks = visibleTrackIndices(*states_.song());
    return notation::layoutScope(notation::selectTracks(*states_.song(), tracks,
                                                        viewsOf(tracks, trackViews_),
                                                        tabRhythmsOf(tracks, trackTabRhythms_)));
}

int ScoreDocument::caretRoom() const {
    if (!states_.song() || !core::hasCaret(*states_.song())) {
        return 0;
    }
    return core::columnRoomAt(*states_.song(), session_.caret(),
                              visibleTrackIndices(*states_.song()));
}

int ScoreDocument::caretSpacing() const {
    if (!states_.song() || !core::hasCaret(*states_.song())) {
        return core::MeasureLayout::kDefaultSpacing;
    }
    return states_.song()->measureLayout(shownScope(), session_.caret().measure).spacing;
}

int ScoreDocument::caretBreak() const {
    if (!states_.song() || !core::hasCaret(*states_.song()) || session_.caret().measure == 0) {
        return static_cast<int>(Break::Auto);
    }
    return static_cast<int>(
        states_.song()->measureLayout(shownScope(), session_.caret().measure).breakBefore);
}

void ScoreDocument::changeRoom(int quarters) {
    if (!document_ || !core::hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    const std::vector<std::size_t> tracks = visibleTrackIndices(song);
    const int room = std::clamp(core::columnRoomAt(song, session_.caret(), tracks) + quarters,
                                int{core::Beat::kMinRoom}, int{core::Beat::kMaxRoom});
    execute(core::setColumnRoom(song, session_.caret(), tracks, room).command);
}

void ScoreDocument::removeRoom() {
    if (!document_ || !core::hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    execute(core::setColumnRoom(song, session_.caret(), visibleTrackIndices(song), 0).command);
}

void ScoreDocument::changeMeasureSpacing(int percent) {
    if (!document_ || !core::hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    const core::LayoutScope scope = shownScope();
    const core::EditSession::Measures measures = session_.selection();
    std::vector<std::pair<std::size_t, std::uint8_t>> spacings;
    spacings.reserve(measures.count);
    for (std::size_t m = measures.first; m < measures.first + measures.count; ++m) {
        const int spacing = std::clamp(song.measureLayout(scope, m).spacing + percent,
                                       int{core::MeasureLayout::kMinSpacing},
                                       int{core::MeasureLayout::kMaxSpacing});
        spacings.emplace_back(m, static_cast<std::uint8_t>(spacing));
    }
    execute(core::changeMeasureSpacing(song, scope, spacings));
}

void ScoreDocument::resetMeasureSpacing() {
    if (!document_ || !core::hasCaret(document_->song())) {
        return;
    }
    const core::EditSession::Measures measures = session_.selection();
    std::vector<std::pair<std::size_t, std::uint8_t>> spacings;
    spacings.reserve(measures.count);
    for (std::size_t m = measures.first; m < measures.first + measures.count; ++m) {
        spacings.emplace_back(m, core::MeasureLayout::kDefaultSpacing);
    }
    execute(core::changeMeasureSpacing(document_->song(), shownScope(), spacings));
}

QVariantList ScoreDocument::caretGrips() const {
    QVariantList grips;
    if (!pages_ || !pagesSong() || caretPage_ < 0 ||
        caretPage_ >= static_cast<int>(pages_->size()) || !core::hasCaret(*pagesSong())) {
        return grips;
    }
    const notation::DisplayList& page = *(*pages_)[static_cast<std::size_t>(caretPage_)];
    const std::size_t measure = session_.caret().measure;
    const auto box = std::ranges::find(page.measures, measure, &notation::MeasureBox::index);
    const auto system = std::ranges::find_if(page.systems, [&](const notation::SystemBox& s) {
        return measure >= s.firstMeasure && measure < s.firstMeasure + s.measureCount;
    });
    if (box == page.measures.end() || system == page.systems.end() ||
        measure >= pagesSong()->measureCount()) {
        return grips;
    }
    const std::vector<std::size_t> tracks = visibleTrackIndices(*pagesSong());
    int column = 0;
    for (const notation::ColumnBox& at : page.columns) {
        if (at.measure != measure) {
            continue;
        }
        grips.append(
            QVariantMap{{QStringLiteral("kind"), QStringLiteral("room")},
                        {QStringLiteral("column"), column++},
                        {QStringLiteral("x"), at.x},
                        {QStringLiteral("top"), system->top},
                        {QStringLiteral("bandY"), system->y},
                        {QStringLiteral("bandHeight"), system->height},
                        {QStringLiteral("value"),
                         core::columnRoomAt(*pagesSong(), session_.caret(), at.start, tracks)}});
    }
    grips.append(
        QVariantMap{{QStringLiteral("kind"), QStringLiteral("spacing")},
                    {QStringLiteral("x"), box->x + box->width},
                    {QStringLiteral("left"), box->x},
                    {QStringLiteral("top"), system->top},
                    {QStringLiteral("bandY"), system->y},
                    {QStringLiteral("bandHeight"), system->height},
                    {QStringLiteral("value"),
                     static_cast<int>(
                         pagesSong()
                             ->measureLayout(notation::layoutScope(notation::selectTracks(
                                                 *pagesSong(), tracks, viewsOf(tracks, trackViews_),
                                                 tabRhythmsOf(tracks, trackTabRhythms_))),
                                             measure)
                             .spacing)}});
    return grips;
}

std::optional<core::Fraction> ScoreDocument::gripStart(int column) const {
    if (!pages_ || caretPage_ < 0 || caretPage_ >= static_cast<int>(pages_->size()) || column < 0) {
        return std::nullopt;
    }
    const std::size_t measure = session_.caret().measure;
    int found = 0;
    for (const notation::ColumnBox& at : (*pages_)[static_cast<std::size_t>(caretPage_)]->columns) {
        if (at.measure == measure && found++ == column) {
            return at.start;
        }
    }
    return std::nullopt;
}

void ScoreDocument::setColumnRoom(int column, int quarters) {
    const std::optional<core::Fraction> start = gripStart(column);
    if (!document_ || !core::hasCaret(document_->song()) || !start) {
        return;
    }
    const core::Song& song = document_->song();
    execute(core::setColumnRoom(
                song, session_.caret(), *start, visibleTrackIndices(song),
                std::clamp(quarters, int{core::Beat::kMinRoom}, int{core::Beat::kMaxRoom}))
                .command);
}

int ScoreDocument::spacingAt(int measure) const {
    if (!document_ || measure < 0 || measure >= measureCount()) {
        return core::MeasureLayout::kDefaultSpacing;
    }
    return document_->song().measureLayout(shownScope(), static_cast<std::size_t>(measure)).spacing;
}

void ScoreDocument::setMeasureSpacing(int percent) {
    setSpacingAt(caretMeasure(), percent);
}
void ScoreDocument::setSpacingAt(int measure, int percent) {
    if (!document_ || !core::hasCaret(document_->song()) || measure < 0 ||
        measure >= measureCount()) {
        return;
    }
    const auto spacing = static_cast<std::uint8_t>(std::clamp(
        percent, int{core::MeasureLayout::kMinSpacing}, int{core::MeasureLayout::kMaxSpacing}));
    const std::array spacings{std::pair{static_cast<std::size_t>(measure), spacing}};
    execute(core::changeMeasureSpacing(document_->song(), shownScope(), spacings));
}

std::unique_ptr<core::Command> ScoreDocument::previewCommand() const {
    if (!preview_ || !document_ || !core::hasCaret(document_->song())) {
        return nullptr;
    }
    const core::Song& song = document_->song();
    if (preview_->spacing) {
        const std::array spacings{
            std::pair{preview_->measure, static_cast<std::uint8_t>(preview_->value)}};
        return core::changeMeasureSpacing(song, shownScope(), spacings);
    }
    return core::setColumnRoom(song, session_.caret(), preview_->start, visibleTrackIndices(song),
                               preview_->value)
        .command;
}

void ScoreDocument::previewRoom(int column, int quarters) {
    const std::optional<core::Fraction> start = gripStart(column);
    if (!document_ || !core::hasCaret(document_->song()) || !start) {
        return;
    }
    const LayoutPreview wanted{
        .spacing = false,
        .measure = session_.caret().measure,
        .start = *start,
        .value = std::clamp(quarters, int{core::Beat::kMinRoom}, int{core::Beat::kMaxRoom})};
    if (preview_ && !preview_->spacing && preview_->start == wanted.start &&
        preview_->value == wanted.value) {
        return;
    }
    preview_ = wanted;
    preview(previewCommand());
}

void ScoreDocument::previewSpacing(int percent) {
    previewSpacingAt(caretMeasure(), percent);
}
void ScoreDocument::previewSpacingAt(int measure, int percent) {
    if (!document_ || !core::hasCaret(document_->song()) || measure < 0 ||
        measure >= measureCount()) {
        return;
    }
    const LayoutPreview wanted{.spacing = true,
                               .measure = static_cast<std::size_t>(measure),
                               .value = std::clamp(percent, int{core::MeasureLayout::kMinSpacing},
                                                   int{core::MeasureLayout::kMaxSpacing})};
    if (preview_ && preview_->spacing && preview_->measure == wanted.measure &&
        preview_->value == wanted.value) {
        return;
    }
    if (!preview_) {
        previewBreaks_ = breaksOfLine(wanted.measure);
        previewShown_ = spacingAt(measure);
    }
    preview_ = wanted;
    preview(previewCommand());
}

std::vector<std::pair<std::size_t, core::Break>>
ScoreDocument::breaksOfLine(std::size_t measure) const {
    if (!pages_ || continuous_ || !states_.follows(SongStates::Follower::Pages)) {
        return {};
    }
    for (const auto& page : *pages_) {
        for (const notation::SystemBox& system : page->systems) {
            if (measure >= system.firstMeasure &&
                measure < system.firstMeasure + system.measureCount) {
                const core::Song& song = document_->song();
                const core::MeasureLayouts& current = song.measureLayouts(shownScope());
                return notation::lockedBreaks(
                    *pages_, system.firstMeasure,
                    std::min(system.firstMeasure + system.measureCount + 1, song.measureCount()),
                    current ? std::span(*current) : std::span<const core::MeasureLayout>{});
            }
        }
    }
    return {};
}

void ScoreDocument::preview(std::unique_ptr<core::Command> command) {
    if (!command) {
        requestPreview(states_.song()); // the song as it is
        return;
    }
    // A copy shares every measure (ADR-0051): the command replaces one.
    auto copy = std::make_shared<core::Song>(*states_.song());
    command->apply(*copy);
    if (preview_ && preview_->spacing) {
        if (const auto held = core::changeBreaks(*copy, shownScope(), previewBreaks_)) {
            held->apply(*copy);
        }
    }
    requestPreview(std::move(copy));
}

void ScoreDocument::tryOut(std::unique_ptr<core::Command> command) {
    // Beside pages that wait for an edit, all it did would show as tried.
    if (!command || preview_ || (!tryingOut() && !states_.follows(SongStates::Follower::Pages))) {
        endTryOut();
        return;
    }
    if (!tryingOut()) {
        triedOver_ = pages_;
    }
    triedAt_ = session_.caret();
    // It may go to the notes or the measures selected, not the caret alone.
    const core::EditSession::Measures given = session_.selection();
    const std::size_t first = std::min(triedAt_.measure, given.first);
    const std::size_t last = std::max(triedAt_.measure, given.last());
    auto copy = std::make_shared<core::Song>(*states_.song());
    command->apply(*copy);
    requestPreview(std::move(copy), triedOver_, first, last);
}

void ScoreDocument::endTryOut() {
    if (tryingOut()) {
        requestLayout(true);
    }
}

void ScoreDocument::requestPreview(std::shared_ptr<const core::Song> song,
                                   std::shared_ptr<const notation::SharedPages> over,
                                   std::size_t first, std::size_t last) {
    if (!song) {
        return;
    }
    triedOver_ = over;
    layouts_->request(
        [song = std::move(song), track = track_, views = trackViews_, tabRhythms = trackTabRhythms_,
         continuous = continuous_, drawings = drawings_, measureWidth = measureWidth_,
         memories = layoutMemories_, hidden = hiddenTracks_, over = std::move(over), first, last] {
            ScoreLayout result = layOut(song, track, views, tabRhythms, continuous, drawings,
                                        measureWidth, *memories, hidden);
            if (over && result.pages) {
                // An arc or a line may start a measure before, or end one after.
                result.pages = std::make_shared<const notation::SharedPages>(
                    notation::markTried(*over, *result.pages, first > 0 ? first - 1 : 0, last + 1));
            }
            return result;
        },
        [this, spacing = preview_ && preview_->spacing ? preview_->value
                                                       : previewShown_](const ScoreLayout& result) {
            if (!result.error.isEmpty()) {
                fail(result.error);
                return;
            }
            previewShown_ = spacing;
            apply(result, true, true);
        },
        [this](std::exception_ptr error) { fail(workerError(error)); }, preview_.has_value());
}

void ScoreDocument::commitPreview() {
    if (!preview_) {
        return;
    }
    std::unique_ptr<core::Command> command = previewCommand();
    preview_.reset();
    if (command) {
        execute(std::move(command));
    } else {
        requestLayout(true); // the value the song has: shown as it is
    }
}

void ScoreDocument::cancelPreview() {
    if (!preview_) {
        return;
    }
    preview_.reset();
    requestLayout(true);
}

void ScoreDocument::setCaretBreak(int kind) {
    if (!document_ || !core::hasCaret(document_->song()) || session_.caret().measure == 0 ||
        kind < static_cast<int>(Break::Auto) || kind > static_cast<int>(Break::Keep)) {
        return;
    }
    const std::pair<std::size_t, core::Break> change{session_.caret().measure,
                                                     static_cast<core::Break>(kind)};
    execute(core::changeBreaks(document_->song(), shownScope(), std::span(&change, 1)));
}

std::pair<std::size_t, std::size_t> ScoreDocument::adjustedMeasures(bool selected) const {
    if (!selected) {
        return {0, document_->song().measureCount()};
    }
    const core::EditSession::Measures measures = session_.selection();
    return {measures.first, measures.first + measures.count};
}

void ScoreDocument::lockBreaks() {
    // The systems the pages show are those of the song as it is.
    if (!document_ || !core::hasCaret(document_->song()) || !pages_ ||
        !states_.follows(SongStates::Follower::Pages)) {
        return;
    }
    const core::Song& song = document_->song();
    const core::LayoutScope scope = shownScope();
    const auto [first, last] = adjustedMeasures(session_.hasSelection());
    const core::MeasureLayouts& current = song.measureLayouts(scope);
    const auto breaks = notation::lockedBreaks(*pages_, first, last,
                                               current ? std::span(*current)
                                                       : std::span<const core::MeasureLayout>{});
    execute(core::changeBreaks(song, scope, breaks, core::edit_names::kLockSystemBreaks));
}

void ScoreDocument::unlockBreaks() {
    if (!document_ || !core::hasCaret(document_->song())) {
        return;
    }
    const auto [first, last] = adjustedMeasures(session_.hasSelection());
    execute(core::unlockBreaks(document_->song(), shownScope(), first, last));
}

QVariantMap ScoreDocument::layoutAdjustmentCount(bool selected) const {
    core::LayoutAdjustmentCount found;
    if (document_ && core::hasCaret(document_->song())) {
        const auto [first, last] = adjustedMeasures(selected);
        found = core::layoutAdjustmentCount(document_->song(), shownScope(), first, last,
                                            core::LayoutParts::all());
    }
    return {{QStringLiteral("room"), static_cast<int>(found.room)},
            {QStringLiteral("spacing"), static_cast<int>(found.spacing)},
            {QStringLiteral("breaks"), static_cast<int>(found.breaks)},
            {QStringLiteral("total"), static_cast<int>(found.total())}};
}

void ScoreDocument::clearLayoutAdjustments(bool selected) {
    if (!document_ || !core::hasCaret(document_->song())) {
        return;
    }
    const auto [first, last] = adjustedMeasures(selected);
    execute(
        core::resetLayout(document_->song(), shownScope(), first, last, core::LayoutParts::all()));
}

void ScoreDocument::fillWithRests() {
    if (!document_ || !core::hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    const std::size_t at = session_.caret().measure;
    const auto [first, last] =
        session_.hasSelection() ? adjustedMeasures(true) : std::pair{at, at + 1};
    std::vector<std::unique_ptr<core::Command>> commands;
    std::size_t left = 0;
    for (const std::size_t t : visibleTrackIndices(song)) {
        core::RestFill fill = core::fillRests(song, t, first, last);
        left += fill.left;
        if (fill.command) {
            commands.push_back(std::move(fill.command));
        }
    }
    if (commands.size() == 1) {
        execute(std::move(commands.front()));
    } else if (!commands.empty()) {
        execute(std::make_unique<core::CommandGroup>("Fill with rests", std::move(commands)));
    }
    if (left > 0) {
        emit notice(tr("%n voice(s) could not be filled: no rests add up to what they lack.", "",
                       static_cast<int>(left)));
    }
}

void ScoreDocument::chooseFrets() {
    if (!document_ || !core::hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    std::vector<std::size_t> tracks = visibleTrackIndices(song);
    const core::EditSession::Measures measures = session_.selection();
    if (hasRollSelection()) {
        const int active = caretTrack();
        if (active >= 0 && static_cast<std::size_t>(active) < song.trackCount()) {
            tracks = {static_cast<std::size_t>(active)};
        }
    }
    const bool strings = std::ranges::any_of(tracks, [&song](std::size_t t) {
        const core::Track& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            if (track.staff(s).tuning()) {
                return true;
            }
        }
        return false;
    });
    if (!strings) {
        emit editFailed(refusalText(core::Refusal::NeedsStrings));
        return;
    }
    core::FrettingResult result = core::chooseFrets(
        song, core::Fretting{.first = measures.first, .count = measures.count, .tracks = tracks});
    if (!result.command) {
        emit notice(tr("These strings and frets already keep the hand from jumping."));
        return;
    }
    execute(std::move(result.command));
    emit notice(tr("%n note(s) moved: the hand's shifts go from %1 to %2.", "",
                   static_cast<int>(result.moves.size()))
                    .arg(result.before.shifts)
                    .arg(result.after.shifts));
}

void ScoreDocument::setTimeSignature(int numerator, int denominator) {
    setTimeSignatureFrom(0, numerator, denominator);
}

void ScoreDocument::setKeySignature(int fifths, bool minor) {
    setKeySignatureFrom(0, fifths, minor);
}

void ScoreDocument::setTimeSignatureFrom(int measure, int numerator, int denominator) {
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount())) {
        return;
    }
    try {
        execute(core::changeTimeSignature(document_->song(), static_cast<std::size_t>(measure),
                                          core::TimeSignature(numerator, denominator)));
    } catch (const std::invalid_argument&) {
        emit editFailed(tr("%1/%2 is not a time signature.").arg(numerator).arg(denominator));
    }
}

void ScoreDocument::setKeySignatureFrom(int measure, int fifths, bool minor) {
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount()) ||
        std::abs(fifths) > core::KeySignature::kMaxFifths) {
        return;
    }
    execute(core::changeKeySignature(
        document_->song(), static_cast<std::size_t>(measure),
        core::KeySignature(fifths, minor ? core::KeyMode::Minor : core::KeyMode::Major)));
}

QVariantMap ScoreDocument::navigationAt(int measure) const {
    QVariantMap marks;
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount())) {
        return marks;
    }
    const core::NavigationMarks now =
        core::navigationOf(document_->song().measureHeader(static_cast<std::size_t>(measure)));
    for (const core::NavigationSign sign : core::enumValues<core::NavigationSign>()) {
        marks.insert(qstring(core::signField(sign)), now.has(sign));
    }
    marks.insert(QStringLiteral("jump"), static_cast<int>(now.jump));
    marks.insert(QStringLiteral("jumpThen"), static_cast<int>(now.jumpThen));
    return marks;
}

void ScoreDocument::setNavigation(int measure, const QVariantMap& marks) {
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount())) {
        return;
    }
    const auto m = static_cast<std::size_t>(measure);
    core::NavigationMarks wanted = core::navigationOf(document_->song().measureHeader(m));
    for (const core::NavigationSign sign : core::enumValues<core::NavigationSign>()) {
        if (const auto found = marks.constFind(qstring(core::signField(sign)));
            found != marks.cend()) {
            wanted.set(sign, found->toBool());
        }
    }
    const auto choice = [&marks]<typename Enum>(const QString& key, Enum current) {
        const int value = marks.value(key, static_cast<int>(current)).toInt();
        return core::enumFromIndex<Enum>(value).value_or(current);
    };
    wanted.jump = choice(QStringLiteral("jump"), wanted.jump);
    wanted.jumpThen = choice(QStringLiteral("jumpThen"), wanted.jumpThen);
    execute(core::changeNavigation(document_->song(), m, wanted));
}

QVariantMap ScoreDocument::repeatsAt(int measure) const {
    QVariantMap repeats;
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount())) {
        return repeats;
    }
    const core::MeasureHeader& header =
        document_->song().measureHeader(static_cast<std::size_t>(measure));
    const core::RepeatMarks now = core::repeatsOf(header);
    QVariantList endings;
    for (int time = 1; time <= core::MeasureHeader::kMaxEnding; ++time) {
        if ((now.endings & core::endingBit(time)) != 0) {
            endings.append(time);
        }
    }
    repeats.insert(QStringLiteral("start"), now.start);
    repeats.insert(QStringLiteral("times"), now.times);
    repeats.insert(QStringLiteral("endings"), endings);
    repeats.insert(QStringLiteral("doubleBar"), header.doubleBar);
    return repeats;
}

void ScoreDocument::setRepeats(int measure, const QVariantMap& repeats) {
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount())) {
        return;
    }
    const auto m = static_cast<std::size_t>(measure);
    core::RepeatMarks wanted = core::repeatsOf(document_->song().measureHeader(m));
    const auto start = repeats.constFind(QStringLiteral("start"));
    const auto times = repeats.constFind(QStringLiteral("times"));
    const auto endings = repeats.constFind(QStringLiteral("endings"));
    if (start != repeats.cend()) {
        wanted.start = start->toBool();
    }
    if (times != repeats.cend()) {
        wanted.times = times->toInt();
    }
    if (endings != repeats.cend()) {
        wanted.endings = 0;
        try {
            for (const QVariant& time : endings->toList()) {
                wanted.endings =
                    static_cast<std::uint8_t>(wanted.endings | core::endingBit(time.toInt()));
            }
        } catch (const std::invalid_argument&) {
            emit editFailed(tr("Endings are the times through a repeat, 1 to %1.")
                                .arg(core::MeasureHeader::kMaxEnding));
            return;
        }
    }
    if (start != repeats.cend() || times != repeats.cend() || endings != repeats.cend()) {
        try {
            execute(core::changeRepeats(document_->song(), m, wanted));
        } catch (const std::invalid_argument&) {
            emit editFailed(
                tr("A repeated section plays 2 to 255 times, not %1.").arg(wanted.times));
            return;
        }
    }
    if (const auto found = repeats.constFind(QStringLiteral("doubleBar"));
        found != repeats.cend()) {
        execute(core::changeBarline(document_->song(), m, found->toBool()));
    }
}

QVariantMap ScoreDocument::signatureAt(int measure) const {
    QVariantMap signature;
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount())) {
        return signature;
    }
    const core::MeasureHeader& header =
        document_->song().measureHeader(static_cast<std::size_t>(measure));
    signature.insert(QStringLiteral("numerator"), header.timeSignature.numerator());
    signature.insert(QStringLiteral("denominator"), header.timeSignature.denominator());
    signature.insert(QStringLiteral("fifths"), header.keySignature.fifths());
    signature.insert(QStringLiteral("minor"), header.keySignature.mode() == core::KeyMode::Minor);
    return signature;
}

QVariantMap ScoreDocument::symbolAt(int index, double x, double y) const {
    const notation::EngravingFont* font = musicMetrics();
    if (!pages_ || !pagesSong() || font == nullptr || index < 0 ||
        index >= static_cast<int>(pages_->size())) {
        return {};
    }
    const notation::DisplayList& page = *(*pages_)[static_cast<std::size_t>(index)];
    const std::optional<notation::Symbol> symbol =
        notation::symbolAt(page, {x, y}, notation::kEditedRoles, *font);
    if (!document_ || !symbol || !symbol->staff) {
        return {};
    }
    // The pages show this song, which an edit still being laid out is ahead
    // of: what is found has to be in the song being edited as well.
    const core::Song& song = *pagesSong();
    const notation::StaffBox& on = page.staves[*symbol->staff];
    const auto has = [&symbol, &on](const core::Song& in) {
        return symbol->measure < in.measureCount() && on.track < in.trackCount() &&
               on.staff < in.track(on.track).staffCount();
    };
    if (!has(song) || !has(document_->song())) {
        return {};
    }
    // What is drawn may be written again where a system starts: the measure
    // to change is the one its value starts at.
    std::size_t from = symbol->measure;
    const auto startOfRun = [&song, &from](auto&& same) {
        while (from > 0 && same(song.measureHeader(from - 1), song.measureHeader(from))) {
            --from;
        }
    };
    QString kind;
    switch (symbol->role) {
    case notation::Role::TimeSignature:
        kind = QStringLiteral("time");
        startOfRun([](const core::MeasureHeader& a, const core::MeasureHeader& b) {
            return a.timeSignature == b.timeSignature;
        });
        break;
    case notation::Role::KeySignature:
        kind = QStringLiteral("key");
        startOfRun([](const core::MeasureHeader& a, const core::MeasureHeader& b) {
            return a.keySignature == b.keySignature;
        });
        break;
    case notation::Role::Clef: {
        // The "TAB" of a tablature and the clef of the drums are not chosen.
        const core::Staff& staff = song.track(on.track).staff(on.staff);
        if (on.view == notation::StaffView::Tablature ||
            staff.clefAt(from) == core::Clef::Percussion) {
            return {};
        }
        kind = QStringLiteral("clef");
        while (from > 0 && !staff.measure(from).clef) {
            --from;
        }
        break;
    }
    case notation::Role::Tempo:
        // A swing mark is drawn as a tempo is; only the tempo is edited here.
        if (from != 0 && std::ranges::none_of(song.measureHeader(from).tempoChanges,
                                              [](const core::TempoChange& change) {
                                                  return change.offset == core::Fraction{};
                                              })) {
            return {};
        }
        kind = QStringLiteral("tempo");
        break;
    case notation::Role::Section:
        kind = QStringLiteral("section");
        break;
    case notation::Role::Chord:
        kind = QStringLiteral("chord");
        break;
    case notation::Role::BeatText:
        kind = QStringLiteral("text");
        break;
    default:
        return {};
    }
    return {{QStringLiteral("kind"), kind},
            {QStringLiteral("measure"), static_cast<int>(from)},
            {QStringLiteral("shown"), static_cast<int>(symbol->measure)},
            {QStringLiteral("rect"),
             QRectF(symbol->box.x, symbol->box.y, symbol->box.width, symbol->box.height)},
            {QStringLiteral("track"), static_cast<int>(on.track)},
            {QStringLiteral("staff"), static_cast<int>(on.staff)}};
}

QVariantMap ScoreDocument::pickGuitarSymbol(int index, double x, double y) {
    const notation::EngravingFont* font = musicMetrics();
    if (!document_ || !hasCaret(document_->song()) || !pages_ || !pagesSong() || font == nullptr ||
        index < 0 || index >= static_cast<int>(pages_->size())) {
        return {};
    }
    const notation::DisplayList& page = *(*pages_)[static_cast<std::size_t>(index)];
    const auto symbol = notation::symbolAt(page, {x, y}, notation::kGuitarRoles, *font);
    const auto near =
        symbol ? notation::caretUnder(page, *pagesSong(), *symbol, {x, y}, session_.caret(), *font)
               : std::nullopt;
    if (!near) {
        return {};
    }
    const std::optional<notation::SymbolKind> kind = notation::symbolKind(symbol->role);
    // The song being edited, which may be ahead of the pages: the note has to
    // carry the symbol there.
    const auto note = kind ? notation::symbolNote(document_->song(),
                                                  core::clampCaret(document_->song(), *near), *kind)
                           : std::nullopt;
    if (!note) {
        return {};
    }
    placeCaretAt(*note);
    return {{QStringLiteral("kind"), qstring(notation::symbolName(*kind))},
            {QStringLiteral("rect"),
             QRectF(symbol->box.x, symbol->box.y, symbol->box.width, symbol->box.height)}};
}

std::vector<notation::SymbolHandle> ScoreDocument::caretHandles() const {
    const notation::EngravingFont* font = musicMetrics();
    if (busy() || tryingOut() || !document_ || !hasCaret(document_->song()) || !pages_ ||
        !pagesSong() || font == nullptr || caretPage() < 0 ||
        caretPage() >= static_cast<int>(pages_->size())) {
        return {};
    }
    return notation::symbolHandles(*(*pages_)[static_cast<std::size_t>(caretPage())], *pagesSong(),
                                   core::clampCaret(*pagesSong(), session_.caret()), *font);
}

std::optional<core::Caret> ScoreDocument::beatUnder(int index, double x, double y) const {
    const notation::EngravingFont* font = musicMetrics();
    if (!pages_ || !pagesSong() || font == nullptr || index < 0 ||
        index >= static_cast<int>(pages_->size())) {
        return std::nullopt;
    }
    return notation::caretAt(*(*pages_)[static_cast<std::size_t>(index)], *pagesSong(), {x, y},
                             session_.caret(), *font);
}

QVariantMap ScoreDocument::tempoAt(int measure) const {
    QVariantMap tempo;
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount())) {
        return tempo;
    }
    const core::Song& song = document_->song();
    const auto m = static_cast<std::size_t>(measure);
    const core::Tempo inForce = song.tempoAt(m);
    tempo.insert(QStringLiteral("bpm"), inForce.bpm());
    tempo.insert(QStringLiteral("beat"), denominatorOf(inForce.beatUnit().value()));
    tempo.insert(QStringLiteral("dotted"), inForce.beatUnit().dots() > 0);
    tempo.insert(QStringLiteral("symbol"), beatUnitSymbol(denominatorOf(inForce.beatUnit().value()),
                                                          inForce.beatUnit().dots() > 0));
    tempo.insert(QStringLiteral("own"), std::ranges::any_of(song.measureHeader(m).tempoChanges,
                                                            [](const core::TempoChange& change) {
                                                                return change.offset ==
                                                                       core::Fraction{};
                                                            }));
    tempo.insert(QStringLiteral("gradual"),
                 std::ranges::any_of(song.measureHeader(m).tempoChanges,
                                     [](const core::TempoChange& change) {
                                         return change.offset == core::Fraction{} && change.gradual;
                                     }));
    tempo.insert(QStringLiteral("first"), measure == 0);
    return tempo;
}

void ScoreDocument::setTempoGradual(int measure, bool gradual) {
    if (!document_ || measure < 0) {
        return;
    }
    if (auto change =
            core::planAddTempoPoint(
                document_->song(),
                {.at = {.measure = static_cast<std::size_t>(measure)}, .gradual = gradual}, true)
                .command) {
        execute(std::move(change));
    }
}

int ScoreDocument::tripletFeelAt(int measure) const {
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount())) {
        return 0;
    }
    return static_cast<int>(
        document_->song().measureHeader(static_cast<std::size_t>(measure)).tripletFeel);
}

void ScoreDocument::setTripletFeelFrom(int measure, int feel) {
    const std::optional<core::TripletFeel> wanted = core::enumFromIndex<core::TripletFeel>(feel);
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount()) || !wanted) {
        return;
    }
    if (auto change = core::changeTripletFeel(document_->song(), static_cast<std::size_t>(measure),
                                              *wanted)) {
        execute(std::move(change));
    }
}

void ScoreDocument::setTempoFrom(int measure, double bpm) {
    if (!document_ || measure < 0) {
        return;
    }
    const core::TempoPointKey at{.measure = static_cast<std::size_t>(measure)};
    auto change =
        bpm <= 0 ? core::planRemoveTempoPoint(document_->song(), at).command
                 : core::planAddTempoPoint(document_->song(), {.at = at, .bpm = bpm}, true).command;
    if (change) {
        execute(std::move(change));
    }
}

QString ScoreDocument::sectionAt(int measure) const {
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount())) {
        return {};
    }
    return QString::fromStdString(
        document_->song().measureHeader(static_cast<std::size_t>(measure)).section);
}

QVariantMap ScoreDocument::sectionPassage() const {
    if (!document_ || !hasSelection()) {
        return {};
    }
    const auto range = session_.selection();
    const auto p = core::previewSectionFromSelection(document_->song(), range.first, range.last());
    if (!p.valid) {
        return {};
    }
    QStringList inside;
    for (const auto& boundary : p.interiorBoundaries) {
        inside
            << QStringLiteral("%1 · %2").arg(boundary.startMeasure + 1).arg(qstring(boundary.name));
    }
    return {{QStringLiteral("first"), static_cast<int>(p.boundaryMeasure + 1)},
            {QStringLiteral("last"), static_cast<int>(p.effectiveEndMeasure + 1)},
            {QStringLiteral("existing"), qstring(p.existingBoundaryName)},
            {QStringLiteral("inside"), inside.join(QStringLiteral(", "))}};
}

bool ScoreDocument::namePassage(const QString& name, bool replace) {
    if (!document_ || !hasSelection()) {
        return false;
    }
    const auto range = session_.selection();
    auto result = core::planSectionFromSelection(document_->song(), range.first, range.last(),
                                                 name.trimmed().toStdString(), replace);
    if (!result.command) {
        return false;
    }
    endTyping();
    return execute(std::move(result.command));
}

void ScoreDocument::setSection(int measure, const QString& name) {
    if (!document_ || measure < 0 ||
        measure >= static_cast<int>(document_->song().measureCount())) {
        return;
    }
    if (auto change = core::changeSection(document_->song(), static_cast<std::size_t>(measure),
                                          name.trimmed().toStdString())) {
        execute(std::move(change));
    }
}

QVariantList ScoreDocument::loops() const {
    QVariantList out;
    if (!document_) {
        return out;
    }
    for (const core::NamedLoop& loop : document_->song().loops()) {
        out.append(QVariantMap{{QStringLiteral("name"), QString::fromStdString(loop.name)},
                               {QStringLiteral("first"), static_cast<int>(loop.first)},
                               {QStringLiteral("last"), static_cast<int>(loop.last)}});
    }
    return out;
}

void ScoreDocument::saveLoop(const QString& name, int first, int last) {
    if (!document_) {
        return;
    }
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        emit editFailed(tr("Enter a name to save this loop."));
        return;
    }
    if (first < 0 || last < first || last >= static_cast<int>(document_->song().measureCount())) {
        emit editFailed(tr("Select measures in this song, then save the loop again."));
        return;
    }
    auto save = core::saveLoop(document_->song(), {.name = trimmed.toStdString(),
                                                   .first = static_cast<std::size_t>(first),
                                                   .last = static_cast<std::size_t>(last)});
    if (save && execute(std::move(save))) {
        emit notice(
            tr("Saved the loop %1: measures %2 to %3.").arg(trimmed).arg(first + 1).arg(last + 1));
    }
}

void ScoreDocument::removeLoop(const QString& name) {
    if (!document_) {
        return;
    }
    if (auto remove = core::removeLoop(document_->song(), name.toStdString())) {
        execute(std::move(remove));
    }
}

const ScoreDocument::RecordingLocation* ScoreDocument::recordingLocation(
    const std::optional<core::RecordingAttachment>& recording) const noexcept {
    if (recordingLocation_ && recording && recordingLocation_->storedPath == recording->path &&
        recordingLocation_->storedHash == recording->sha256) {
        return &*recordingLocation_;
    }
    return nullptr;
}

void ScoreDocument::rememberRecordingLocation(const std::string& storedPath,
                                              std::string resolvedPath,
                                              std::array<std::uint8_t, 32> contentHash) {
    if (!document_) {
        return;
    }
    if (const auto& recording = document_->song().recording();
        recording && recording->path == storedPath) {
        recordingLocation_ =
            RecordingLocation{storedPath, recording->sha256, std::move(resolvedPath), contentHash};
    }
}

std::optional<audio::RecordingSettings> ScoreDocument::songRecording() const {
    if (!document_ || !document_->song().recording()) {
        return std::nullopt;
    }
    const core::RecordingAttachment& rec = *document_->song().recording();
    audio::RecordingSettings settings;
    const auto* location = recordingLocation(document_->song().recording());
    settings.path = location ? location->resolvedPath : rec.path;
    settings.sha256 = location ? location->contentHash : rec.sha256;
    settings.volume = rec.volume;
    settings.muted = rec.muted;
    settings.referenceA4Hz = rec.referenceA4Hz;
    settings.syncPoints = rec.syncPoints;
    settings.followsPlayOrder = rec.followsPlayOrder;
    return settings;
}

void ScoreDocument::setSongRecording(std::optional<audio::RecordingSettings> recording,
                                     const QString& undoName) {
    if (!document_) {
        return;
    }
    std::optional<core::RecordingAttachment> attachment;
    if (recording && !recording->path.empty()) {
        recording->volume = std::isfinite(recording->volume)
                                ? std::clamp(recording->volume, core::kMinRecordingVolume,
                                             core::kMaxRecordingVolume)
                                : 0.8;
        recording->referenceA4Hz = recording->clampedReferenceA4Hz();
        recording->normalizeSyncPoints(document_->song().measureCount());
        core::RecordingAttachment next;
        next.path = std::move(recording->path);
        next.sha256 = recording->sha256;
        next.volume = recording->volume;
        next.muted = recording->muted;
        next.referenceA4Hz = recording->referenceA4Hz;
        next.syncPoints = std::move(recording->syncPoints);
        next.followsPlayOrder = recording->followsPlayOrder;
        attachment = std::move(next);
    }
    if (auto change = core::changeRecording(document_->song(), std::move(attachment),
                                            undoName.trimmed().toStdString())) {
        execute(std::move(change));
    }
}

void ScoreDocument::syncRecordingState() {
    std::optional<core::RecordingAttachment> current;
    if (document_) {
        current = document_->song().recording();
    }
    if (current != lastRecording_) {
        lastRecording_ = std::move(current);
        emit recordingAttachmentChanged();
    }
}

QVariantList ScoreDocument::playedLoopSpan(int first, int last) const {
    if (first < 0 || last < first || last >= playedMeasures_.count()) {
        return {};
    }
    return {playedMeasures_.startOf(first), playedMeasures_.endOf(last)};
}

QVariantList ScoreDocument::loopSpan(int first, int last) const {
    if (!sequence_ || first < 0 || last < first) {
        return {};
    }
    const auto span =
        sequence_->passage(static_cast<std::size_t>(first), static_cast<std::size_t>(last));
    if (!span) {
        return {};
    }
    return {span->first, span->second};
}

int ScoreDocument::caretTrack() const {
    return states_.song() && core::hasCaret(*states_.song())
               ? static_cast<int>(session_.caret().track)
               : -1;
}

core::ValueReading ScoreDocument::valueReading() const {
    core::ValueReading reading;
    if (const core::Song* song = editedSong(); song != nullptr && song->measureCount() > 0) {
        const std::size_t measure = std::min(session_.caret().measure, song->measureCount() - 1);
        reading.secondsPerWhole = song->tempoAt(measure).secondsFor(core::Fraction(1));
    }
    return reading;
}

int ScoreDocument::caretOccupiedVoices() const {
    if (!document_ || !core::hasCaret(document_->song())) {
        return 0;
    }
    const core::Song& song = document_->song();
    const core::Caret caret = core::clampCaret(song, session_.caret());
    const core::Measure& measure =
        song.track(caret.track).staff(caret.staff).measure(caret.measure);
    int mask = 0;
    for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
        if (!measure.voices[v].isEmpty()) {
            mask |= (1 << static_cast<int>(v));
        }
    }
    return mask;
}

int ScoreDocument::caretMeasureVoiceCount() const {
    const int mask = caretOccupiedVoices();
    return (mask & 1) + ((mask >> 1) & 1) + ((mask >> 2) & 1) + ((mask >> 3) & 1);
}

int ScoreDocument::caretTimeNumerator() const {
    return document_ && session_.caret().measure < document_->song().measureCount()
               ? document_->song().measureHeader(session_.caret().measure).timeSignature.numerator()
               : 4;
}

int ScoreDocument::caretTimeDenominator() const {
    return document_ && session_.caret().measure < document_->song().measureCount()
               ? document_->song()
                     .measureHeader(session_.caret().measure)
                     .timeSignature.denominator()
               : 4;
}

int ScoreDocument::caretKeyFifths() const {
    return document_ && session_.caret().measure < document_->song().measureCount()
               ? document_->song().measureHeader(session_.caret().measure).keySignature.fifths()
               : 0;
}

bool ScoreDocument::caretKeyMinor() const {
    return document_ && session_.caret().measure < document_->song().measureCount() &&
           document_->song().measureHeader(session_.caret().measure).keySignature.mode() ==
               core::KeyMode::Minor;
}

QString ScoreDocument::caretKeyName() const {
    if (!document_ || session_.caret().measure >= document_->song().measureCount()) {
        return {};
    }
    return keyName(document_->song().measureHeader(session_.caret().measure).keySignature);
}

int ScoreDocument::measureBatchTotal(int mode, int count) const {
    if (!document_ || !core::hasCaret(document_->song()) || count < 1) {
        return -1;
    }
    const auto& song = document_->song();
    const auto n = static_cast<std::size_t>(count);
    core::MeasureBatchPreview p;
    if (mode == 0 || mode == 1) {
        p = core::previewInsertMeasuresBatch(
            song, session_.caret().measure,
            mode == 0 ? core::MeasureInsertSide::Before : core::MeasureInsertSide::After, n);
    } else if (mode == 2) {
        p = core::previewDuplicateLastMeasure(song, n);
    } else if (mode == 3 && hasSelection()) {
        const auto range = session_.selection();
        p = core::previewRepeatSelectionMeasures(song, range.first, range.last(), n);
    }
    return p.status == core::MeasureBatchStatus::Ready ? static_cast<int>(p.resultingMeasureCount)
                                                       : -1;
}

bool ScoreDocument::applyMeasureBatch(int mode, int count) {
    if (measureBatchTotal(mode, count) < 0) {
        return false;
    }
    const auto& song = document_->song();
    const auto n = static_cast<std::size_t>(count);
    core::MeasureBatchPlan plan;
    if (mode < 2) {
        plan = core::planInsertMeasuresBatch(
            song, session_.caret().measure,
            mode == 0 ? core::MeasureInsertSide::Before : core::MeasureInsertSide::After, n);
    } else if (mode == 2) {
        plan = core::planDuplicateLastMeasure(song, n);
    } else {
        const auto range = session_.selection();
        plan = core::planRepeatSelectionMeasures(song, range.first, range.last(), n);
    }
    endTyping();
    if (!execute(std::move(plan.command))) {
        return false;
    }
    caretToMeasure(static_cast<int>(plan.preview.insertAt));
    return true;
}

void ScoreDocument::insertMeasure(bool after) {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    if (!core::hasRoomForMeasures(document_->song(), 1)) {
        emit editFailed(tr("The song cannot hold more measures."));
        return;
    }
    core::Caret caret = session_.caret();
    caret.measure += after ? 1 : 0;
    caret.beat = 0;
    enter(core::Entry{.command = core::insertMeasures(document_->song(), caret.measure, 1),
                      .caret = caret});
}

void ScoreDocument::removeMeasure() {
    if (!document_ || document_->song().measureCount() < 2) {
        return;
    }
    session_.endTyping();
    if (auto change = core::removeMeasures(document_->song(), session_.caret().measure, 1)) {
        execute(std::move(change));
    }
}

void ScoreDocument::setMeasureCount(int count) {
    if (!document_ || count < 1) {
        return;
    }
    const std::size_t current = document_->song().measureCount();
    const auto target = static_cast<std::size_t>(count);
    std::unique_ptr<core::Command> change;
    if (target > current) {
        if (!core::hasRoomForMeasures(document_->song(), target - current)) {
            emit editFailed(tr("The song cannot hold more measures."));
            return;
        }
        change = core::insertMeasures(document_->song(), current, target - current);
    } else if (target < current) {
        change = core::removeMeasures(document_->song(), target, current - target);
    }
    if (change) {
        execute(std::move(change));
    }
}

void ScoreDocument::addTrack(const QString& presetId, const QString& icon) {
    const auto* preset = core::findInstrumentPreset(presetId.toStdString());
    if (preset == nullptr) {
        return;
    }
    core::Track track = core::Track::fromPreset(*preset);
    track.setName(instrumentPresetName(preset->id).toStdString());
    const QString own = icon.isEmpty() ? instrumentPresetIcon(*preset) : icon;
    if (const QString automatic = automaticIcon(track);
        own != automatic && (iconAlternatives(automatic).contains(own) || isInstrumentIcon(own))) {
        track.setIcon(own.toStdString());
    }
    const auto view =
        track.staff(0).isFretted() ? notation::TrackView::Both : notation::TrackView::Standard;
    appendTrack(std::move(track), view);
}

int ScoreDocument::appendTrack(core::Track track, notation::TrackView view) {
    if (!document_) {
        return -1;
    }
    const std::size_t at = document_->song().trackCount();
    if (at >= core::kMaxSongTracks) {
        emit editFailed(
            tr("A song holds at most %n track(s).", "", static_cast<int>(core::kMaxSongTracks)));
        return -1;
    }
    if (!core::hasRoomForTrack(document_->song(), track.staffCount())) {
        emit editFailed(tr("The song is too long to take another track."));
        return -1;
    }
    pendingAddedView_ = view;
    const bool inserted = execute(core::insertTrack(document_->song(), at, std::move(track)));
    pendingAddedView_.reset();
    if (!inserted) {
        return -1;
    }
    if (track_ == kAllTracks) {
        focusTrack(static_cast<int>(at));
    } else {
        setTrack(static_cast<int>(at));
    }
    return static_cast<int>(at);
}

void ScoreDocument::removeTrack(int index) {
    if (!document_ || index < 0 || document_->song().trackCount() < 2 ||
        index >= static_cast<int>(document_->song().trackCount())) {
        return;
    }
    execute(core::removeTrack(document_->song(), static_cast<std::size_t>(index)));
}

void ScoreDocument::undo() {
    emit historyStepping();
    if (canUndo()) {
        stepHistory(&core::EditSession::undo);
    }
}

void ScoreDocument::redo() {
    emit historyStepping();
    if (canRedo()) {
        stepHistory(&core::EditSession::redo);
    }
}

void ScoreDocument::stepHistory(void (core::EditSession::*step)(core::Document&)) {
    const bool hadRoll = session_.clearNotes();
    const core::Duration input = session_.input();
    const bool back = step == &core::EditSession::undo;
    const std::string_view name = back ? document_->undoName() : document_->redoName();
    const std::shared_ptr<const core::NoteClip> notes = session_.clipboard()->notes();
    // The next paste goes where the one undone was.
    const bool pasted = name == core::edit_names::kPasteNotes && notes && notesNext_ &&
                        notesNext_->copy == session_.clipboard()->revision() &&
                        notesNext_->caret == session_.caret() && (!back || notesNext_->pastes > 0);
    (session_.*step)(*document_);
    edited();
    if (pasted) {
        notesNext_->place.offset += back ? -notes->length : notes->length;
        notesNext_->pastes += back ? -1 : 1;
        notesNext_->caret = session_.caret();
    }
    inputMaybeChanged(input);
    if (hadRoll) {
        selectionMoved();
    }
    restoreReading();
}

void ScoreDocument::failLater(void (ScoreDocument::*finished)(const QUrl&, bool),
                              const QString& file, const QString& problem) {
    // After the call that failed returns, as the work's own result comes.
    QMetaObject::invokeMethod(
        this,
        [this, finished, file, problem] {
            emit editFailed(problem);
            emit(this->*finished)(QUrl::fromLocalFile(file), false);
        },
        Qt::QueuedConnection);
}

QString ScoreDocument::nativeSavePath(const QUrl& file) {
    QString local = file.isLocalFile() ? file.toLocalFile() : file.toString();
    if (!local.endsWith(QStringLiteral(".ghost"), Qt::CaseInsensitive)) {
        local += QStringLiteral(".ghost");
    }
    return local;
}

void ScoreDocument::save(const QUrl& file) {
    const QString local = nativeSavePath(file);
    if (!document_ || !states_.song()) {
        failLater(&ScoreDocument::saveFinished, local,
                  tr("Could not save %1: %2").arg(local, tr("There is no song to save.")));
        return;
    }
    if (saving_++ == 0) {
        emit savingChanged();
    }
    // The song as the last edit left it, shared with the worker instead of
    // copied, and the revision it is at: the state written is the one marked
    // saved (ADR-0284).
    const SongStates::State written = states_.now();
    std::optional<RecordingLocation> relocation;
    if (const auto* location = recordingLocation(written.song->recording())) {
        relocation = *location;
    }
    whenDone(
        QtConcurrent::run(
            &saveQueue_,
            [song = written.song, local, relocation = std::move(relocation)]() mutable {
                try {
                    const auto path = std::filesystem::path(local.toStdU16String());
                    if (relocation) {
                        core::Song snapshot = *song;
                        auto recording = *song->recording();
                        recording.path = std::move(relocation->resolvedPath);
                        recording.sha256 = relocation->contentHash;
                        snapshot.setRecording(std::move(recording));
                        io::saveNative(snapshot, path);
                    } else {
                        io::saveNative(*song, path);
                    }
                } catch (const std::exception& error) {
                    return failureText(error);
                }
                return QString();
            }),
        this,
        [this, local, revision = written.revision,
         document = documentsMade_](const QString& error) {
            if (--saving_ == 0) {
                emit savingChanged();
            }
            const QUrl saved = QUrl::fromLocalFile(local);
            if (!error.isEmpty()) {
                emit editFailed(tr("Could not save %1: %2").arg(local, error));
                emit saveFinished(saved, false);
                return;
            }
            // Unless another song replaced the one saved meanwhile.
            if (document == documentsMade_) {
                document_->markSaved(revision);
                if (saved != source_) {
                    source_ = saved;
                    emit sourceChanged();
                    emit songChanged(); // an untitled song is named after its file
                }
                emit historyChanged();
            }
            emit saveFinished(saved, true);
        },
        [this, local](const std::exception_ptr& failure) {
            if (--saving_ == 0) {
                emit savingChanged();
            }
            emit editFailed(tr("Could not save %1: %2").arg(local, workerError(failure)));
            emit saveFinished(QUrl::fromLocalFile(local), false);
        });
}

QUrl ScoreDocument::exportFile(const QString& extension) const {
    const QString suffix = QLatin1Char('.') + extension;
    if (source_.isLocalFile()) {
        const QFileInfo file(source_.toLocalFile());
        return QUrl::fromLocalFile(file.dir().filePath(file.completeBaseName() + suffix));
    }
    QString name = songTitle().trimmed();
    // Characters no file name may hold on any of the three systems.
    for (QChar& c : name) {
        if (QStringLiteral("\\/:*?\"<>|").contains(c) || c.unicode() < 0x20) {
            c = QLatin1Char('-');
        }
    }
    if (name.isEmpty()) {
        name = tr("Untitled");
    }
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QUrl::fromLocalFile(QDir(folder).filePath(name + suffix));
}

namespace {

// `file` as a local path ending in one of `extensions`, or with the first of
// them added.
QString exportPath(const QUrl& file, std::initializer_list<QLatin1StringView> extensions) {
    QString local = file.isLocalFile() ? file.toLocalFile() : file.toString();
    const bool known = std::ranges::any_of(extensions, [&local](QLatin1StringView extension) {
        return local.endsWith(extension, Qt::CaseInsensitive);
    });
    if (!known) {
        local += *extensions.begin();
    }
    return local;
}

} // namespace

void ScoreDocument::exportMusicXml(const QUrl& file) {
    const QString local = exportPath(file, {QLatin1StringView(".musicxml"),
                                            QLatin1StringView(".xml"), QLatin1StringView(".mxl")});
    // Written by io (compressed for .mxl), straight from the parts it writes,
    // without the whole file in memory at once.
    exportSong(local, tr("MusicXML"),
               [](const core::Song& song, const std::filesystem::path& path) {
                   return io::exportMusicXmlFile(song, path);
               });
}

namespace {

// The bank the song plays through: that of the audio controller that shares the
// document's window (the one that plays it). The keyswitches the MIDI export as
// it sounds writes are its libraries' (ADR-0445); null without a controller, as
// in a document of its own.
std::shared_ptr<const audio::SoundBank> soundBankAround(const QObject* document) {
    const QObject* root = document;
    while (root->parent() != nullptr) {
        root = root->parent();
    }
    const auto* controller = root->findChild<const AudioController*>();
    return controller != nullptr ? controller->soundBank() : nullptr;
}

} // namespace

void ScoreDocument::exportMidi(const QUrl& file, bool stringChannels, bool asItSounds) {
    const QString local = exportPath(file, {QLatin1StringView(".mid"), QLatin1StringView(".midi")});
    if (asItSounds) {
        // The notes as playback plays them, made on the export worker as
        // playback makes them (ADR-0440); with each string on a channel, the
        // pitch events for their bends too (ADR-0443), and with the
        // keyswitches of the libraries the tracks play through (ADR-0445).
        exportSong(local, tr("MIDI"),
                   [stringChannels, bank = soundBankAround(this)](
                       const core::Song& song, const std::filesystem::path& path) {
                       io::MidiOptions options{.stringChannels = stringChannels};
                       if (bank) {
                           options.techniques = audio::trackTechniques(song, *bank);
                       }
                       // The sequence is let go before the file is made.
                       std::vector<core::PerformedNote> performance;
                       std::vector<core::PerformedPitch> pitch;
                       {
                           const audio::Sequence sequence(song, {.keepPitch = stringChannels});
                           performance = sequence.performance();
                           if (stringChannels) {
                               pitch = sequence.performedPitch();
                           }
                       }
                       return stringChannels
                                  ? io::exportMidiAsPlayedFile(song, performance, pitch, path,
                                                               options)
                                  : io::exportMidiAsPlayedFile(song, performance, path, options);
                   });
    } else if (stringChannels) {
        exportSong(local, tr("MIDI"),
                   [](const core::Song& song, const std::filesystem::path& path) {
                       return io::exportMidiFile(song, path, {.stringChannels = true});
                   });
    } else {
        exportSong(local, tr("MIDI"),
                   [](const core::Song& song, const std::filesystem::path& path) {
                       return io::exportMidiFile(song, path);
                   });
    }
}

void ScoreDocument::exportSong(
    const QString& local, const QString& format,
    std::function<std::vector<core::Loss>(const core::Song&, const std::filesystem::path&)> write) {
    if (!states_.song()) {
        failLater(&ScoreDocument::exportFinished, local,
                  tr("Could not export %1: %2").arg(local, tr("There is no song to export.")));
        return;
    }
    struct Written {
        std::vector<core::Loss> leftOut; // what the format left out
        QString error;                   // why nothing was written
    };
    // The song shown is shared with the worker, not copied (edited() makes a
    // new one for the next edit). io writes the file whole or not at all:
    // flushed under a temporary name, then renamed over `local`.
    whenDone(
        QtConcurrent::run(&exportQueue_,
                          [song = states_.song(), local, write = std::move(write)] {
                              Written written;
                              try {
                                  written.leftOut =
                                      write(*song, std::filesystem::path(local.toStdU16String()));
                              } catch (const std::exception& error) {
                                  written.error = failureText(error);
                              }
                              return written;
                          }),
        this,
        [this, local, format](const Written& written) {
            if (written.error.isEmpty()) {
                reportExport(local, written.leftOut, format);
            } else {
                emit editFailed(tr("Could not export %1: %2").arg(local, written.error));
            }
            emit exportFinished(QUrl::fromLocalFile(local), written.error.isEmpty());
        },
        [this, local](const std::exception_ptr& failure) { exportFailed(local, failure); });
}

// An export whose job threw: nothing was written.
void ScoreDocument::exportFailed(const QString& local, const std::exception_ptr& failure) {
    emit editFailed(tr("Could not export %1: %2").arg(local, workerError(failure)));
    emit exportFinished(QUrl::fromLocalFile(local), false);
}

void ScoreDocument::reportExport(const QString& local, const std::vector<core::Loss>& warnings,
                                 const QString& format) {
    const QString name = QFileInfo(local).fileName();
    const QStringList details = lossTexts(warnings);
    emit report(details.isEmpty()
                    ? tr("Exported %1.").arg(name)
                    : tr("Exported %1. %2 left out %n thing(s).", "", int(details.size()))
                          .arg(name, format),
                details);
}

// What an export the audio module refused says, in the window's language: the
// wording the command line gives (ADR-0401).
static QString exportFailureText(const audio::ExportFailure& failure) {
    using Kind = audio::ExportFailure::Kind;
    switch (failure.kind) {
    case Kind::UnknownLoop:
        return ScoreDocument::tr("The song has no loop named \"%1\".")
            .arg(qstring(failure.subject));
    case Kind::NeverPlayed:
        return failure.subject.empty() ? ScoreDocument::tr("Measures %1 to %2 are never played.")
                                             .arg(failure.first + 1)
                                             .arg(failure.last + 1)
                                       : ScoreDocument::tr("The loop \"%1\" is never played.")
                                             .arg(qstring(failure.subject));
    case Kind::NoAudibleTracks:
        return ScoreDocument::tr("There are no audible tracks to export.");
    case Kind::FormatConflict:
    case Kind::QualityUnused:
    case Kind::Failed:
        break;
    }
    return qstring(failure.message);
}

void ScoreDocument::exportAudio(const QUrl& file, audio::ExportRequest request, OpenSounds sounds) {
    // The format is the extension's (ADR-0251); the request's when it names
    // none.
    QString local = file.isLocalFile() ? file.toLocalFile() : file.toString();
    const bool named = std::ranges::any_of(
        std::array{".wav", ".flac", ".mp3", ".ogg"}, [&local](const char* extension) {
            return local.endsWith(QLatin1StringView(extension), Qt::CaseInsensitive);
        });
    if (!named) {
        local += QLatin1Char('.') + QString::fromLatin1(audio::formatSuffix(request.format));
    }
    if (!states_.song()) {
        failLater(&ScoreDocument::exportFinished, local,
                  tr("Could not export %1: %2").arg(local, tr("There is no song to export.")));
        return;
    }
    // The song that is writing one, this or another of the window.
    const ScoreDocument* busy = this;
    if (!audioExport_ && audioExporter_) {
        busy = audioExporter_->data();
    }
    if (busy != nullptr && busy->audioExporting()) {
        failLater(&ScoreDocument::exportFinished, local,
                  tr("Could not export %1: %2")
                      .arg(local, tr("%1 is being exported. Stop it first, or wait until it is "
                                     "written.")
                                      .arg(busy->audioExportName())));
        return;
    }
    request.out = std::filesystem::path(local.toStdU16String());
    auto progress = std::make_shared<audio::ExportProgress>();
    audioExport_ = progress;
    audioExportStop_ = std::make_shared<std::atomic<bool>>(false);
    audioExportName_ = QFileInfo(local).fileName();
    audioExportShown_ = 0.0;
    audioExportStopShown_ = true;
    audioExportTimer_.start();
    if (audioExporter_) {
        *audioExporter_ = this;
    }
    emit audioExportChanged();
    // The song shown is shared with the worker, not copied, as for the other
    // exports: edits made meanwhile are not in the file.
    whenDone(
        QtConcurrent::run(&exportQueue_,
                          [song = states_.song(), request = std::move(request), progress,
                           sounds = std::move(sounds),
                           stop = std::shared_ptr<const std::atomic<bool>>(audioExportStop_)] {
                              if (!sounds) {
                                  return audio::runExport(*song, request, *progress);
                              }
                              audio::ExportRequest heard = request;
                              heard.bank = sounds(*song, stop);
                              return audio::runExport(*song, heard, *progress);
                          }),
        this,
        [this, local,
         progress](const std::expected<audio::ExportResult, audio::ExportFailure>& written) {
            if (audioExport_ == progress) {
                audioExport_.reset();
                audioExportName_.clear();
                audioExportShown_ = 0.0;
                audioExportTimer_.stop();
                emit audioExportChanged();
            }
            const QString name = QFileInfo(local).fileName();
            if (!written) {
                emit editFailed(
                    tr("Could not export %1: %2").arg(local, exportFailureText(written.error())));
            } else if (written->report.whole) {
                reportAudio(name, *written);
            } else {
                emit notice(tr("Stopped exporting %1: nothing was written.").arg(name));
            }
            emit exportFinished(QUrl::fromLocalFile(local), written && written->report.whole);
        },
        [this, local, progress](const std::exception_ptr& failure) {
            if (audioExport_ == progress) {
                audioExport_.reset();
                audioExportName_.clear();
                audioExportShown_ = 0.0;
                audioExportTimer_.stop();
                emit audioExportChanged();
            }
            exportFailed(local, failure);
        });
}

// Tells what an audio export wrote: the file, or each file a track, and the
// gain normalising it took.
void ScoreDocument::reportAudio(const QString& name, const audio::ExportResult& written) {
    QStringList details;
    QStringList names;
    for (const audio::ExportFile& file : written.files) {
        if (!file.path.empty()) {
            names.append(QString::fromStdU16String(file.path.filename().u16string()));
        }
    }
    const bool stems = names.size() != 1 || names.front() != name;
    if (stems) {
        details = names;
    }
    const audio::RenderedAudio rendered = written.report.mix.value_or(audio::RenderedAudio{});
    if (rendered.gain != 1.0) {
        const double gain = 20.0 * std::log10(rendered.gain);
        const double peak =
            rendered.peak > 0.0F ? 20.0 * std::log10(static_cast<double>(rendered.peak)) : -144.0;
        details.append(rendered.loudness ? tr("Normalised by %1 dB: %2 LUFS, the peak at %3 dBFS.")
                                               .arg(QLocale().toString(gain, 'f', 1),
                                                    QLocale().toString(*rendered.loudness, 'f', 1),
                                                    QLocale().toString(peak, 'f', 1))
                                         : tr("Normalised by %1 dB: the peak at %2 dBFS.")
                                               .arg(QLocale().toString(gain, 'f', 1),
                                                    QLocale().toString(peak, 'f', 1)));
    }
    emit report(stems ? tr("Exported %n file(s), one a track.", "", static_cast<int>(names.size()))
                      : tr("Exported %1.").arg(name),
                details);
}

void ScoreDocument::shareAudioExport(std::shared_ptr<QPointer<ScoreDocument>> exporter) {
    audioExporter_ = std::move(exporter);
}

void ScoreDocument::stopAudioExport() {
    if (audioExport_ && audioExport_->requestStop()) {
        audioExportStop_->store(true); // while its sounds open, too
        audioExportStopShown_ = false;
        emit audioExportChanged();
    }
}

bool ScoreDocument::audioExportCanStop() const noexcept {
    return audioExport_ && audioExport_->canStop();
}

double ScoreDocument::audioExportProgress() const noexcept {
    return audioExport_ ? audioExport_->fraction() : 0.0;
}

void ScoreDocument::exportPdf(const QUrl& file) {
    QString local = file.isLocalFile() ? file.toLocalFile() : file.toString();
    if (!local.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) {
        local += QStringLiteral(".pdf");
    }
    if (!states_.song()) {
        failLater(&ScoreDocument::exportFinished, local,
                  tr("Could not export %1: %2").arg(local, tr("There is no song to export.")));
        return;
    }
    const notation::EngravingFont* font = musicMetrics();
    const notation::FontOutlines* outlines = musicOutlines();
    if (font == nullptr || outlines == nullptr) {
        failLater(&ScoreDocument::exportFinished, local,
                  tr("Could not export %1: %2").arg(local, tr("The music font is missing.")));
        return;
    }
    const auto style = ScoreStyleSettings::styleOf(this);
    const auto symbols = ScoreStyleSettings::symbolsOf(this);
    whenDone(
        QtConcurrent::run(&exportQueue_,
                          [song = states_.song(), tracks = visibleTrackIndices(*states_.song()),
                           views = trackViews_, tabRhythms = trackTabRhythms_, font, outlines,
                           local, style, symbols, drawings = drawings_,
                           measureWidth = static_cast<std::uint8_t>(measureWidth_)] {
                              std::string pdf;
                              try {
                                  auto staves =
                                      notation::selectTracks(*song, tracks, viewsOf(tracks, views),
                                                             tabRhythmsOf(tracks, tabRhythms));
                                  for (notation::StaffSelection& staff : staves) {
                                      staff.drawings = drawings;
                                      staff.drawings.playedStrokes = false; // a reader's aid
                                  }
                                  core::LayoutSettings settings = song->layoutSettings();
                                  settings.density = settings.density.value_or(measureWidth);
                                  const notation::FittedPages fitted =
                                      notation::layoutView(*song, staves, *font, settings);
                                  pdf = scorePdf(fitted.pages, *outlines,
                                                 {.staffSpace = fitted.staffSpace * 72.0 / 25.4,
                                                  .title = song->info().title,
                                                  .compress = io::zlibCompress,
                                                  .style = style,
                                                  .colours = symbols});
                              } catch (const std::exception& error) {
                                  return failureText(error);
                              }
                              // Written whole or not at all: a failed export leaves no half
                              // file behind.
                              QSaveFile out(local);
                              const auto size = static_cast<qint64>(pdf.size());
                              if (!out.open(QIODevice::WriteOnly) ||
                                  out.write(pdf.data(), size) != size || !out.commit()) {
                                  return out.errorString();
                              }
                              return QString();
                          }),
        this,
        [this, local](const QString& error) {
            if (error.isEmpty()) {
                emit notice(tr("Exported %1.").arg(QFileInfo(local).fileName()));
            } else {
                emit editFailed(tr("Could not export %1: %2").arg(local, error));
            }
            emit exportFinished(QUrl::fromLocalFile(local), error.isEmpty());
        },
        [this, local](const std::exception_ptr& failure) { exportFailed(local, failure); });
}

const notation::EngravingFont* ScoreDocument::musicFont() {
    return musicMetrics();
}

bool ScoreDocument::execute(std::unique_ptr<core::Command> command, EditRun* run) {
    if (!document_ || !command) {
        return false;
    }
    const std::uint64_t parent = document_->revision();
    if (follow_) {
        command = std::make_unique<FollowedEdit>(std::move(command), std::exchange(follow_, {}));
    }
    try {
        document_->execute(std::move(command));
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
        return false;
    }
    if (run) {
        if (run->revision != 0 &&
            !document_->joinNewest(run->revision, std::string(document_->undoName()))) {
            run->split = true;
        }
        run->revision = document_->revision();
        run->measures = document_->lastChanges().measures;
    }
    readings_.discardHistory(document_->oldestRevision(), parent);
    const bool chosen = hasRollSelection();
    session_.songChanged(document_->song(), document_->lastChanges());
    edited();
    if (chosen) {
        selectionMoved();
    }
    return true;
}

// After an edit, undo or redo: show the new song, the indices held following
// the tracks and measures it moved.
void ScoreDocument::edited() {
    clearHighlights();
    if (retuned_ && !retuning_) {
        retuned_.reset();
        emit retunedChanged();
    }
    // What a drag shows names a measure as the song was before.
    const bool previewed = previewing();
    preview_.reset();
    const core::Changes changes = document_->lastChanges();
    // Playback hears the edit once its sequence is built (resequence()); until
    // then it plays on as before, with the new mix. An edit of no sound or
    // notation leaves the sequence or the pages following the song (ADR-0284).
    states_.edit(std::make_shared<const core::Song>(document_->song()), document_->revision(),
                 changes);
    // What each track shows moves only when the tracks do.
    const bool tracksMoved = changes.tracks.moves();
    std::vector<notation::TrackView> viewsBefore;
    std::vector<notation::TabRhythm> rhythmsBefore;
    if (tracksMoved) {
        viewsBefore = trackViews_;
        rhythmsBefore = trackTabRhythms_;
    }
    if (followMoves(changes)) {
        tracksOf_.reset();
        emit trackChanged();
        emit trackVisibilityChanged();
    }
    if (tracksMoved && trackViews_ != viewsBefore) {
        emit viewChanged();
    }
    if (tracksMoved && trackTabRhythms_ != rhythmsBefore) {
        emit tabRhythmChanged();
    }
    clampCaret();
    caretMoved();
    emit songChanged();
    emit historyChanged();
    syncRecordingState();
    // Only what the edit can have changed is made again (ADR-0111): the
    // sequence is built beside the layout, on another worker, so the pages
    // show as soon as they are laid out instead of waiting for it.
    if (changes.notation || tryingOut() || previewed) {
        requestLayout(true);
    }
    if (changes.sound) {
        resequence();
    }
    if (changes.notation) {
        emit scoreEdited();
    }
}

void ScoreDocument::setTrackName(int track, const QString& name, bool abbreviated) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return;
    }
    if (auto change = core::changeTrackName(document_->song(), static_cast<std::size_t>(track),
                                            name.trimmed().toStdString(), abbreviated)) {
        execute(std::move(change));
    }
}

void ScoreDocument::setTrackIcon(int track, const QString& key) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return;
    }
    const auto index = static_cast<std::size_t>(track);
    const auto& song = document_->song();
    if (!key.isEmpty() && !iconAlternatives(automaticIcon(song.track(index))).contains(key)) {
        return;
    }
    if (auto change = core::changeTrackIcon(song, index, key.toStdString())) {
        execute(std::move(change));
    }
}

void ScoreDocument::setPlayingStyle(int track, const QString& style) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return;
    }
    const auto index = static_cast<std::size_t>(track);
    const auto offered = core::playingStyles(document_->song().track(index));
    auto chosen = core::parseName<core::PlayingStyle>(style.toStdString());
    if (!chosen || std::ranges::find(offered, *chosen) == offered.end()) {
        return;
    }
    if (*chosen == offered.front()) {
        chosen = core::PlayingStyle::Auto;
    }
    if (auto change = core::changePlayingStyle(document_->song(), index, *chosen)) {
        execute(std::move(change));
    }
}

void ScoreDocument::setVariedTakes(int track, bool varied) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return;
    }
    if (auto change =
            core::changeVariedTakes(document_->song(), static_cast<std::size_t>(track), varied)) {
        execute(std::move(change));
    }
}

void ScoreDocument::setDoubled(int track, bool on) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return;
    }
    if (auto change = core::changeDoubled(document_->song(), static_cast<std::size_t>(track), on)) {
        execute(std::move(change));
    }
}

void ScoreDocument::setHumanTouch(int track, bool on) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return;
    }
    if (auto change =
            core::changeHumanTouch(document_->song(), static_cast<std::size_t>(track), on)) {
        execute(std::move(change));
    }
}

void ScoreDocument::setSmartArticulations(int track, bool on) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return;
    }
    if (auto change = core::changeSmartArticulations(document_->song(),
                                                     static_cast<std::size_t>(track), on)) {
        execute(std::move(change));
    }
}

void ScoreDocument::setTrackColour(int track, const QColor& colour) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount() || !colour.isValid()) {
        return;
    }
    const QColor rgb = colour.toRgb();
    const core::Colour stored{.red = static_cast<std::uint8_t>(rgb.red()),
                              .green = static_cast<std::uint8_t>(rgb.green()),
                              .blue = static_cast<std::uint8_t>(rgb.blue())};
    if (auto change =
            core::changeTrackColour(document_->song(), static_cast<std::size_t>(track), stored)) {
        execute(std::move(change));
    }
}

QList<QColor> ScoreDocument::trackColours() const {
    QList<QColor> colours;
    if (const auto& song = states_.song()) {
        colours.reserve(static_cast<qsizetype>(song->trackCount()));
        for (std::size_t t = 0; t < song->trackCount(); ++t) {
            const core::Colour colour = song->track(t).colour();
            colours.append(QColor(colour.red, colour.green, colour.blue));
        }
    }
    return colours;
}

void ScoreDocument::setTrackProgram(int track, int program) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount() ||
        !core::isMidi(program)) {
        return;
    }
    const auto index = static_cast<std::size_t>(track);
    if (document_->song().track(index).instrument().kind == core::InstrumentKind::Percussion) {
        emit editFailed(tr("A drum track plays the kit: its sound is the kit's."));
        return;
    }
    if (auto change = core::changeTrackProgram(document_->song(), index, program)) {
        execute(std::move(change));
    }
}

void ScoreDocument::setTrackMix(int track, double volume, double pan, bool mute, bool solo) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount() ||
        !std::isfinite(volume) || !std::isfinite(pan)) {
        return;
    }
    core::TrackMix mix = document_->song().track(static_cast<std::size_t>(track)).mix();
    mix.volume = std::clamp(volume, 0.0, 1.0);
    mix.pan = std::clamp(pan, -1.0, 1.0);
    mix.mute = mute;
    mix.solo = solo;
    if (auto change =
            core::changeTrackMix(document_->song(), static_cast<std::size_t>(track), mix)) {
        execute(std::move(change));
    }
}

void ScoreDocument::setMono(int track, bool mono) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return;
    }
    core::TrackMix mix = document_->song().track(static_cast<std::size_t>(track)).mix();
    mix.mono = mono;
    if (auto change =
            core::changeTrackMix(document_->song(), static_cast<std::size_t>(track), mix)) {
        execute(std::move(change));
    }
}

void ScoreDocument::clearMutesAndSolos() {
    if (!document_) {
        return;
    }
    const core::Song& song = document_->song();
    std::vector<std::unique_ptr<core::Command>> edits;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        core::TrackMix mix = song.track(t).mix();
        mix.mute = false;
        mix.solo = false;
        if (auto edit = core::changeTrackMix(song, t, mix)) {
            edits.push_back(std::move(edit));
        }
    }
    if (!edits.empty()) {
        execute(std::make_unique<core::CommandGroup>(std::string(core::edit_names::kChangeMix),
                                                     std::move(edits)));
    }
}

std::optional<ScoreDocument::MadeRetune> ScoreDocument::makeTrackRetune(const core::Song& song,
                                                                        int track,
                                                                        const QString& tuning,
                                                                        int capo, bool keepFrets) {
    if (track < 0 || static_cast<std::size_t>(track) >= song.trackCount()) {
        return std::nullopt;
    }
    const auto index = static_cast<std::size_t>(track);
    if (!song.track(index).staff(0).tuning()) {
        emit editFailed(tr("Tuning unchanged. Choose a track with strings and try again."));
        return std::nullopt;
    }
    const std::optional<core::Tuning> chosen = readTuning(tuning);
    if (!chosen) {
        emit editFailed(tr("%1 is not a tuning: give open strings from the lowest, such as "
                           "D2 A2 D3 G3 B3 E4.")
                            .arg(tuning));
        return std::nullopt;
    }
    const core::Retuning what{.track = index,
                              .staff = 0,
                              .tuning = *chosen,
                              .capo = std::clamp(capo, 0, core::Tuning::kMaxFret),
                              .keep = keepFrets ? core::Retune::Frets : core::Retune::Pitches};
    try {
        MadeRetune made;
        made.command = core::makeRetune(song, what, &made.moved);
        return made;
    } catch (const std::invalid_argument& error) {
        emit editFailed(retuneFailure(trackNames().value(track), keepFrets, error));
        return std::nullopt;
    }
}

int ScoreDocument::setTrackTuning(int track, const QString& tuning, int capo, bool keepFrets,
                                  bool preview) {
    if (!document_) {
        return -1;
    }
    auto made = makeTrackRetune(document_->song(), track, tuning, capo, keepFrets);
    if (!made) {
        return -1;
    }
    if (preview) {
        return made->moved;
    }
    if (made->command) {
        execute(std::move(made->command));
    }
    return 0;
}

bool ScoreDocument::retune(int track, const QString& tuning, int capo, bool keepFrets) {
    if (!document_) {
        return false;
    }
    const bool again =
        retuned_ && retuned_->track == track && retuned_->after == states_.song() && canUndo();
    const std::shared_ptr<const core::Song> before = again ? retuned_->before : states_.song();
    auto made = before ? makeTrackRetune(*before, track, tuning, capo, keepFrets) : std::nullopt;
    if (!made) {
        return false;
    }
    retuning_ = true;
    if (again) {
        undo();
    }
    if (made->command) {
        execute(std::move(made->command));
        retuned_ = Retuned{
            .before = before, .after = states_.song(), .track = track, .moved = made->moved};
    } else { // as it was before the first
        retuned_.reset();
    }
    retuning_ = false;
    emit retunedChanged();
    return true;
}

bool ScoreDocument::turnString(int track, int string, int semitones, bool keepFrets) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return false;
    }
    const core::Staff& staff = document_->song().track(static_cast<std::size_t>(track)).staff(0);
    const auto turned = staff.tuning() ? turnedString(*staff.tuning(), string, semitones)
                                       : std::optional<core::Tuning>{};
    return turned && retune(track, qstring(turned->toString()), staff.capo(), keepFrets);
}

QVariantMap ScoreDocument::retuned() const {
    if (!retuned_ || retuned_->after != states_.song()) {
        return {};
    }
    return {{QStringLiteral("track"), retuned_->track}, {QStringLiteral("moved"), retuned_->moved}};
}

int ScoreDocument::setCaretTuning(const QString& tuning, bool keepFrets, bool preview) {
    if (!document_ || !core::hasCaret(document_->song())) {
        return -1;
    }
    const core::Song& song = document_->song();
    const core::Caret caret = session_.caret();
    if (caret.track >= song.trackCount() || caret.measure >= song.measureCount() ||
        caret.staff >= song.track(caret.track).staffCount()) {
        return -1;
    }
    const core::Staff& staff = song.track(caret.track).staff(caret.staff);
    if (!staff.tuning()) {
        emit editFailed(tr("Tuning unchanged. Choose a track with strings and try again."));
        return -1;
    }
    std::optional<core::Tuning> chosen;
    if (!tuning.trimmed().isEmpty()) {
        chosen = readTuning(tuning);
        if (!chosen) {
            emit editFailed(tr("%1 is not a tuning: give open strings from the lowest, such as "
                               "D2 A2 D3 G3 B3 E4.")
                                .arg(tuning));
            return -1;
        }
        if (chosen->stringCount() != staff.tuning()->stringCount()) {
            emit editFailed(tr("A tuning that changes within a track keeps its %n strings.", "",
                               staff.tuning()->stringCount()));
            return -1;
        }
    }
    const core::TuningChange what{.track = caret.track,
                                  .staff = caret.staff,
                                  .measure = caret.measure,
                                  .tuning = chosen,
                                  .keep = keepFrets ? core::Retune::Frets : core::Retune::Pitches};
    std::unique_ptr<core::Command> command;
    int count = 0;
    try {
        command = core::makeTuningChange(song, what, preview ? &count : nullptr);
    } catch (const std::invalid_argument& error) {
        emit editFailed(
            retuneFailure(trackNames().value(static_cast<int>(caret.track)), keepFrets, error));
        return -1;
    }
    if (!preview && command) {
        execute(std::move(command));
    }
    return count;
}

void ScoreDocument::previewTrackMixes(
    std::span<const std::pair<std::size_t, core::TrackMix>> changes) {
    if (!states_.song()) {
        return;
    }
    previewMixes_.clear();
    for (std::size_t t = 0; t < states_.song()->trackCount(); ++t) {
        previewMixes_.push_back(states_.song()->track(t).mix());
    }
    for (const auto& [track, mix] : changes) {
        if (track < previewMixes_.size() && core::mixAccepted(mix)) {
            previewMixes_[track] = mix;
        }
    }
    emit mixPreviewed();
}

void ScoreDocument::previewEffect(const EffectPreview& preview) {
    if (!states_.song() || std::isnan(preview.value)) {
        return;
    }
    effectPreview_ = preview;
    emit effectPreviewed();
}

void ScoreDocument::previewRig(const RigPreview& preview) {
    if (!states_.song() || (preview.value && std::isnan(*preview.value))) {
        return;
    }
    rigPreview_ = preview;
    emit rigPreviewed();
}

void ScoreDocument::soloEffect(const EffectSolo& solo) {
    if (!states_.song()) {
        return;
    }
    effectSolo_ = solo;
    emit effectSoloed();
}

QVariantMap ScoreDocument::caretMix() const {
    if (!document_ || !hasCaret(document_->song())) {
        return {};
    }
    const core::Song& song = document_->song();
    const core::Caret& caret = session_.caret();
    const std::optional<BeatTime> time = caretBeatTime(song, caret);
    if (!time) {
        return {};
    }
    QVariantMap mix{
        {QStringLiteral("track"), static_cast<int>(caret.track)},
        {QStringLiteral("trackName"), trackNames().value(static_cast<qsizetype>(caret.track))},
        {QStringLiteral("measure"), static_cast<int>(caret.measure) + 1},
        {QStringLiteral("room"), time->room}};
    for (const core::MixParameter parameter :
         std::array{core::MixParameter::Volume, core::MixParameter::Pan}) {
        const std::optional<std::size_t> here = mixChangeIn(song, caret.track, parameter, *time);
        const core::MixChange* change =
            here ? &song.track(caret.track).mixChanges()[*here] : nullptr;
        mix.insert(qstring(core::nameOf(parameter)),
                   QVariantMap{{QStringLiteral("value"),
                                change != nullptr ? change->value
                                                  : core::mixValueAt(song, caret.track, parameter,
                                                                     time->measure, time->from)},
                               {QStringLiteral("here"), change != nullptr},
                               {QStringLiteral("gradual"), change != nullptr && change->gradual}});
    }
    // The sound from the beat on (ADR-0208); a drum track plays the kit.
    const core::Track& track = song.track(caret.track);
    const std::optional<std::size_t> here =
        mixChangeIn(song, caret.track, core::MixParameter::Program, *time);
    int program = -1;
    if (track.instrument().kind != core::InstrumentKind::Percussion) {
        program =
            here ? static_cast<int>(track.mixChanges()[*here].value)
                 : static_cast<int>(core::mixValueAt(song, caret.track, core::MixParameter::Program,
                                                     time->measure, time->from));
    }
    mix.insert(QStringLiteral("program"),
               QVariantMap{{QStringLiteral("value"), program},
                           {QStringLiteral("name"), program >= 0 ? soundName(program) : QString()},
                           {QStringLiteral("here"), here.has_value()}});
    return mix;
}

void ScoreDocument::setCaretMix(const QString& parameter, double value) {
    const std::optional<core::MixParameter> which = laneParameter(parameter);
    if (!document_ || !hasCaret(document_->song()) || !which || !std::isfinite(value)) {
        return;
    }
    const core::Caret& caret = session_.caret();
    if (const std::optional<BeatTime> time = caretBeatTime(document_->song(), caret)) {
        changeMix(caret.track, withMixAt(document_->song(), caret.track, *which, *time, value));
    }
}

void ScoreDocument::setCaretMixGradual(const QString& parameter, bool gradual) {
    const std::optional<core::MixParameter> which = laneParameter(parameter);
    if (!document_ || !hasCaret(document_->song()) || !which) {
        return;
    }
    const core::Caret& caret = session_.caret();
    if (const std::optional<BeatTime> time = caretBeatTime(document_->song(), caret)) {
        changeMix(caret.track,
                  withGradualAt(document_->song(), caret.track, *which, *time, gradual));
    }
}

void ScoreDocument::removeCaretMix(const QString& parameter) {
    const std::optional<core::MixParameter> which = laneParameter(parameter);
    if (!document_ || !hasCaret(document_->song()) || !which) {
        return;
    }
    const core::Caret& caret = session_.caret();
    if (const std::optional<BeatTime> time = caretBeatTime(document_->song(), caret)) {
        changeMix(caret.track, withoutMixAt(document_->song(), caret.track, *which, *time));
    }
}

void ScoreDocument::setCaretSound(int program) {
    if (!document_ || !hasCaret(document_->song()) || !core::isMidi(program)) {
        return;
    }
    const core::Song& song = document_->song();
    const core::Caret& caret = session_.caret();
    if (song.track(caret.track).instrument().kind == core::InstrumentKind::Percussion) {
        emit editFailed(tr("A drum track plays the kit: its sound is the kit's."));
        return;
    }
    if (const std::optional<BeatTime> time = caretBeatTime(song, caret)) {
        changeMix(caret.track, withSoundAt(song, caret.track, *time, program));
    }
}

void ScoreDocument::removeCaretSound() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    const core::Caret& caret = session_.caret();
    if (const std::optional<BeatTime> time = caretBeatTime(document_->song(), caret)) {
        changeMix(caret.track,
                  withoutMixAt(document_->song(), caret.track, core::MixParameter::Program, *time));
    }
}

void ScoreDocument::changeMix(std::size_t track, std::vector<core::MixChange> changes) {
    if (changes != document_->song().track(track).mixChanges()) {
        execute(std::make_unique<core::SetMixChanges>(track, std::move(changes)));
    }
}

void ScoreDocument::caretToMixChange(int track, int index) {
    if (!document_ || !hasCaret(document_->song()) || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount() || index < 0) {
        return;
    }
    const auto t = static_cast<std::size_t>(track);
    const std::vector<core::MixChange>& changes = document_->song().track(t).mixChanges();
    if (static_cast<std::size_t>(index) >= changes.size()) {
        return;
    }
    const core::MixChange change = changes[static_cast<std::size_t>(index)];
    if (track_ != kAllTracks && track_ != track) {
        setTrack(track); // the caret goes to the track shown
    }
    core::Caret caret = session_.caret();
    if (caret.track != t) {
        // Another track of those shown: its first staff and voice.
        core::Caret other;
        other.track = t;
        other.string = caret.string;
        caret = other;
    }
    caret.measure = change.measure;
    const core::Track& of = document_->song().track(t);
    caret.beat = beatHolding(of.staff(caret.staff).measure(change.measure).voices[caret.voice],
                             change.offset);
    placeCaretAt(caret);
}

void ScoreDocument::setMixPoint(int track, const QString& parameter, int measure, int offsetNum,
                                int offsetDen, double value, bool gradual) {
    const std::optional<core::MixParameter> which = laneParameter(parameter);
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount() || !which ||
        !std::isfinite(value)) {
        return;
    }
    const std::optional<core::Fraction> offset =
        mixOffset(document_->song(), measure, offsetNum, offsetDen);
    if (!offset) {
        return;
    }
    execute(core::changeMix(document_->song(), static_cast<std::size_t>(track),
                            static_cast<std::size_t>(measure), *offset, *which,
                            mixValue(*which, value), gradual));
}

void ScoreDocument::moveMixPoint(int track, const QString& parameter, int fromMeasure, int fromNum,
                                 int fromDen, int toMeasure, int toNum, int toDen, double value,
                                 bool gradual) {
    const std::optional<core::MixParameter> which = laneParameter(parameter);
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount() || !which ||
        !std::isfinite(value)) {
        return;
    }
    const std::optional<core::Fraction> fromOffset =
        mixOffset(document_->song(), fromMeasure, fromNum, fromDen);
    const std::optional<core::Fraction> toOffset =
        mixOffset(document_->song(), toMeasure, toNum, toDen);
    if (!fromOffset || !toOffset) {
        return;
    }
    changeMix(static_cast<std::size_t>(track),
              withMovedMix(document_->song(), static_cast<std::size_t>(track), *which,
                           static_cast<std::size_t>(fromMeasure), *fromOffset,
                           static_cast<std::size_t>(toMeasure), *toOffset, value, gradual));
}

void ScoreDocument::removeMixPoint(int track, const QString& parameter, int measure, int offsetNum,
                                   int offsetDen) {
    const std::optional<core::MixParameter> which = laneParameter(parameter);
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount() || !which) {
        return;
    }
    const std::optional<core::Fraction> offset =
        mixOffset(document_->song(), measure, offsetNum, offsetDen);
    if (!offset) {
        return;
    }
    execute(core::changeMix(document_->song(), static_cast<std::size_t>(track),
                            static_cast<std::size_t>(measure), *offset, *which, std::nullopt));
}

void ScoreDocument::setEffectPoint(int track, int effectId, const QString& paramName, int measure,
                                   int offsetNum, int offsetDen, double value, bool gradual) {
    if (!document_ || track < 0 || effectId < 1 || std::isnan(value)) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    if (t >= song.trackCount()) {
        return;
    }
    const std::span<const core::Effect> effects = song.track(t).effects();
    const std::optional<std::size_t> place =
        core::effectIndexOf(effects, static_cast<core::EffectId>(effectId));
    if (!place) {
        return;
    }
    const std::size_t e = *place;
    const QByteArray utf8 = paramName.toUtf8();
    const std::optional<std::size_t> paramIndex = core::parameterIndex(
        effects[e].kind, std::string_view(utf8.constData(), static_cast<std::size_t>(utf8.size())));
    if (!paramIndex) {
        return;
    }
    const core::EffectParameter& spec = core::effectParameters(effects[e].kind)[*paramIndex];
    const double clamped = effectLaneClampValue(spec, value);
    if (!spec.allows(clamped)) {
        return;
    }
    const std::optional<core::Fraction> offset = mixOffset(song, measure, offsetNum, offsetDen);
    if (!offset) {
        return;
    }
    execute(core::changeEffect(song, core::ChainPlace::ofTrack(t), e, *paramIndex,
                               static_cast<std::size_t>(measure), *offset, clamped,
                               spec.glides() && gradual));
}

void ScoreDocument::moveEffectPoint(int track, int effectId, const QString& paramName,
                                    int fromMeasure, int fromNum, int fromDen, int toMeasure,
                                    int toNum, int toDen, double value, bool gradual) {
    if (!document_ || track < 0 || effectId < 1 || std::isnan(value)) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    if (t >= song.trackCount()) {
        return;
    }
    const core::ChainPlace place = core::ChainPlace::ofTrack(t);
    const std::span<const core::Effect> currentEffects = song.effects(place);
    const std::optional<std::size_t> found =
        core::effectIndexOf(currentEffects, static_cast<core::EffectId>(effectId));
    if (!found) {
        return;
    }
    const std::size_t e = *found;
    const QByteArray utf8 = paramName.toUtf8();
    const std::optional<std::size_t> paramIndex = core::parameterIndex(
        currentEffects[e].kind,
        std::string_view(utf8.constData(), static_cast<std::size_t>(utf8.size())));
    if (!paramIndex) {
        return;
    }
    const core::EffectParameter& spec = core::effectParameters(currentEffects[e].kind)[*paramIndex];
    const double clamped = effectLaneClampValue(spec, value);
    if (!spec.allows(clamped)) {
        return;
    }
    const std::optional<core::Fraction> fromOffset = mixOffset(song, fromMeasure, fromNum, fromDen);
    const std::optional<core::Fraction> toOffset = mixOffset(song, toMeasure, toNum, toDen);
    if (!fromOffset || !toOffset) {
        return;
    }
    const bool appliedGradual = spec.glides() && gradual;
    if (fromMeasure == toMeasure && *fromOffset == *toOffset) {
        execute(core::changeEffect(song, place, e, *paramIndex, static_cast<std::size_t>(toMeasure),
                                   *toOffset, clamped, appliedGradual));
        return;
    }

    std::vector<core::Effect> updated(currentEffects.begin(), currentEffects.end());
    std::vector<core::EffectChange>& changes = updated[e].changes;
    const auto fromM = static_cast<std::size_t>(fromMeasure);
    const auto toM = static_cast<std::size_t>(toMeasure);
    std::erase_if(changes, [&](const core::EffectChange& change) {
        return change.parameter == *paramIndex &&
               ((change.measure == fromM && change.offset == *fromOffset) ||
                (change.measure == toM && change.offset == *toOffset));
    });
    const core::EffectChange moved{.measure = toM,
                                   .offset = *toOffset,
                                   .parameter = *paramIndex,
                                   .value = clamped,
                                   .gradual = appliedGradual};
    const auto pos = std::ranges::lower_bound(changes, moved, core::effectChangeBefore);
    changes.insert(pos, moved);
    if (updated[e].changes == currentEffects[e].changes) {
        return;
    }
    execute(std::make_unique<core::SetEffects>(place, std::move(updated), "Change effect changes"));
}

void ScoreDocument::removeEffectPoint(int track, int effectId, const QString& paramName,
                                      int measure, int offsetNum, int offsetDen) {
    if (!document_ || track < 0 || effectId < 1) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    if (t >= song.trackCount()) {
        return;
    }
    const std::span<const core::Effect> effects = song.track(t).effects();
    const std::optional<std::size_t> place =
        core::effectIndexOf(effects, static_cast<core::EffectId>(effectId));
    if (!place) {
        return;
    }
    const std::size_t e = *place;
    const QByteArray utf8 = paramName.toUtf8();
    const std::optional<std::size_t> paramIndex = core::parameterIndex(
        effects[e].kind, std::string_view(utf8.constData(), static_cast<std::size_t>(utf8.size())));
    if (!paramIndex) {
        return;
    }
    const std::optional<core::Fraction> offset = mixOffset(song, measure, offsetNum, offsetDen);
    if (!offset) {
        return;
    }
    execute(core::changeEffect(song, core::ChainPlace::ofTrack(t), e, *paramIndex,
                               static_cast<std::size_t>(measure), *offset, std::nullopt));
}

QVariantList ScoreDocument::trackEffectParameters(int track) const {
    QVariantList out;
    if (!document_ || track < 0) {
        return out;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    if (t >= song.trackCount()) {
        return out;
    }
    ++effectListBuilds_;
    const std::span<const core::Effect> effects = song.track(t).effects();
    out.reserve(static_cast<qsizetype>(effects.size()));
    for (std::size_t e = 0; e < effects.size(); ++e) {
        const core::Effect& effect = effects[e];
        const auto sameKindTotal = std::ranges::count(effects, effect.kind, &core::Effect::kind);
        int occurrence = 1;
        if (sameKindTotal > 1) {
            for (std::size_t prev = 0; prev < e; ++prev) {
                if (effects[prev].kind == effect.kind) {
                    ++occurrence;
                }
            }
        }
        const QString baseTitle = formatEffectName(effect.kind);
        const QString title =
            sameKindTotal > 1 ? QStringLiteral("%1 %2").arg(baseTitle).arg(occurrence) : baseTitle;

        const std::span<const core::EffectParameter> specs = core::effectParameters(effect.kind);
        const core::RepeatedParameters repeated = core::repeatedParameters(effect.kind);
        std::vector<std::uint8_t> paramHasPoints(specs.size(), 0);
        for (const core::EffectChange& change : effect.changes) {
            if (change.parameter < paramHasPoints.size()) {
                paramHasPoints[change.parameter] = 1;
            }
        }

        std::vector<std::uint8_t> groupActive(repeated.count, 0);
        for (std::size_t g = 0; g < repeated.count; ++g) {
            const std::size_t base = repeated.first + (g * repeated.size);
            bool anyPoints = false;
            bool anyNonDefault = false;
            for (std::size_t f = 0; f < repeated.size; ++f) {
                const std::size_t p = base + f;
                if (p < paramHasPoints.size() && paramHasPoints[p] != 0) {
                    anyPoints = true;
                }
                if (effect.kind != core::EffectKind::Equalizer && p < effect.values.size() &&
                    p < specs.size() && std::abs(effect.values[p] - specs[p].initial) > 1e-6) {
                    anyNonDefault = true;
                }
            }
            if (effect.kind == core::EffectKind::Equalizer) {
                const bool shapeActive =
                    core::eqBand(effect.values, g).shape != core::EqShape::None;
                groupActive[g] = (shapeActive || anyPoints) ? 1 : 0;
            } else {
                groupActive[g] = (anyNonDefault || anyPoints) ? 1 : 0;
            }
        }

        QVariantList params;
        params.reserve(static_cast<qsizetype>(specs.size()));
        for (std::size_t p = 0; p < specs.size(); ++p) {
            const bool isRepeated = repeated.count > 0 && p >= repeated.first &&
                                    p < repeated.first + (repeated.size * repeated.count);
            const int band =
                isRepeated ? static_cast<int>((p - repeated.first) / repeated.size) : -1;
            const bool active =
                isRepeated ? (groupActive[static_cast<std::size_t>(band)] != 0) : true;

            QVariantMap pMap;
            pMap.insert(QStringLiteral("name"), qstring(specs[p].name));
            pMap.insert(QStringLiteral("label"), formatEffectParamName(effect.kind, p));
            pMap.insert(QStringLiteral("hasPoints"), paramHasPoints[p] != 0);
            pMap.insert(QStringLiteral("active"), active);
            pMap.insert(QStringLiteral("band"), band);
            params.append(pMap);
        }

        QVariantMap fxMap;
        fxMap.insert(QStringLiteral("effectIndex"), static_cast<int>(e));
        fxMap.insert(QStringLiteral("effectId"), static_cast<int>(effect.id));
        fxMap.insert(QStringLiteral("title"), title);
        fxMap.insert(QStringLiteral("bypassed"), effect.bypassed);
        fxMap.insert(QStringLiteral("parameters"), params);
        out.append(fxMap);
    }
    return out;
}

void ScoreDocument::setCaretTrack(int track) {
    if (!document_ || !hasCaret(document_->song()) || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return;
    }
    const auto t = static_cast<std::size_t>(track);
    if (session_.caret().track == t && (track_ == kAllTracks || track_ == track)) {
        return;
    }
    if (track_ != kAllTracks && track_ != track) {
        setTrack(track);
    }
    core::Caret caret = session_.caret();
    if (caret.track != t) {
        core::Caret other;
        other.track = t;
        other.measure = caret.measure;
        other.string = caret.string;
        caret = other;
    }
    placeCaretAt(caret);
}

void ScoreDocument::caretToNote(int track, int staff, int measure, int voice, int beat,
                                int string) {
    if (!document_ || !hasCaret(document_->song()) || track < 0 || staff < 0 || measure < 0 ||
        voice < 0 || beat < 0) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    const auto s = static_cast<std::size_t>(staff);
    const auto m = static_cast<std::size_t>(measure);
    const auto v = static_cast<std::size_t>(voice);
    const auto b = static_cast<std::size_t>(beat);
    if (t >= song.trackCount() || m >= song.measureCount() || v >= core::Measure::kMaxVoices) {
        return;
    }
    const core::Track& trackObj = song.track(t);
    if (s >= trackObj.staffCount()) {
        return;
    }
    const core::Staff& staffObj = trackObj.staff(s);
    if (m >= staffObj.measureCount()) {
        return;
    }
    const core::Voice& voiceObj = staffObj.measure(core::repeatSource(song, staffObj, m)).voices[v];
    if (b > voiceObj.beats.size()) {
        return;
    }

    int resolvedString = std::max(string, 1);
    if (string <= 0 && staffObj.clef() == core::Clef::Percussion && b < voiceObj.beats.size() &&
        !voiceObj.beats[b].notes.empty()) {
        resolvedString = std::max(core::drumLane(voiceObj.beats[b].notes.front()), 1);
    }

    if (track_ != kAllTracks && track_ != track) {
        setTrack(track);
    }
    const core::Caret target{
        .track = t, .staff = s, .measure = m, .voice = v, .beat = b, .string = resolvedString};
    placeCaretAt(target);
}

void ScoreDocument::setDynamicAt(int track, int staff, int measure, int voice, int beat,
                                 int dynamic) {
    if (!document_ || track < 0 || staff < 0 || measure < 0 || voice < 0 || beat < 0) {
        return;
    }
    const std::optional<core::Dynamic> wanted = core::enumFromIndex<core::Dynamic>(dynamic);
    if (!wanted) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    const auto s = static_cast<std::size_t>(staff);
    const auto m = static_cast<std::size_t>(measure);
    const auto v = static_cast<std::size_t>(voice);
    const auto b = static_cast<std::size_t>(beat);
    if (t >= song.trackCount() || m >= song.measureCount() || v >= core::Measure::kMaxVoices) {
        return;
    }
    const core::Track& trackObj = song.track(t);
    if (s >= trackObj.staffCount()) {
        return;
    }
    const core::Staff& staffObj = trackObj.staff(s);
    if (m >= staffObj.measureCount()) {
        return;
    }
    const core::Voice& voiceObj = staffObj.measure(m).voices[v];
    if (b >= voiceObj.beats.size()) {
        return;
    }
    session_.endTyping();
    const core::Caret target{
        .track = t, .staff = s, .measure = m, .voice = v, .beat = b, .string = 1};
    core::Entry entry = core::setDynamic(song, target, *wanted);
    if (entry.command) {
        execute(std::move(entry.command));
    }
}

void ScoreDocument::setHairpinRange(int track, int staff, int voice, int firstMeasure,
                                    int firstBeat, int lastMeasure, int lastBeat, int hairpin) {
    if (!document_ || track < 0 || staff < 0 || voice < 0 || firstMeasure < 0 || firstBeat < 0 ||
        lastMeasure < 0 || lastBeat < 0) {
        return;
    }
    if (firstMeasure > lastMeasure || (firstMeasure == lastMeasure && firstBeat > lastBeat)) {
        return;
    }
    const std::optional<core::Hairpin> wanted = core::enumFromIndex<core::Hairpin>(hairpin);
    if (!wanted) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    const auto s = static_cast<std::size_t>(staff);
    const auto v = static_cast<std::size_t>(voice);
    const auto m0 = static_cast<std::size_t>(firstMeasure);
    const auto b0 = static_cast<std::size_t>(firstBeat);
    const auto m1 = static_cast<std::size_t>(lastMeasure);
    const auto b1 = static_cast<std::size_t>(lastBeat);
    if (t >= song.trackCount() || m1 >= song.measureCount() || v >= core::Measure::kMaxVoices) {
        return;
    }
    const core::Track& trackObj = song.track(t);
    if (s >= trackObj.staffCount()) {
        return;
    }
    const core::Staff& staffObj = trackObj.staff(s);
    if (m1 >= staffObj.measureCount()) {
        return;
    }
    if (b0 >= staffObj.measure(m0).voices[v].beats.size() ||
        b1 >= staffObj.measure(m1).voices[v].beats.size()) {
        return;
    }
    session_.endTyping();
    std::vector<std::unique_ptr<core::Command>> commands;
    for (std::size_t m = m0; m <= m1; ++m) {
        const core::Measure& original = staffObj.measure(m);
        const std::vector<core::Beat>& originalBeats = original.voices[v].beats;
        if (originalBeats.empty()) {
            continue;
        }
        const std::size_t startBeat = (m == m0) ? b0 : 0;
        const std::size_t endBeat = (m == m1) ? b1 : (originalBeats.size() - 1);
        if (startBeat > endBeat || endBeat >= originalBeats.size()) {
            continue;
        }
        core::Measure content = original;
        std::vector<core::Beat>& beats = content.voices[v].beats;
        for (std::size_t b = startBeat; b <= endBeat; ++b) {
            beats[b].effects.hairpin = *wanted;
        }
        if (content != original) {
            commands.push_back(std::make_unique<core::ReplaceMeasure>(t, s, m, std::move(content),
                                                                      "Change beat effects"));
        }
    }
    if (commands.empty()) {
        return;
    }
    if (commands.size() == 1) {
        execute(std::move(commands.front()));
    } else {
        execute(std::make_unique<core::CommandGroup>("Change beat effects", std::move(commands)));
    }
}

void ScoreDocument::fail(const QString& message) {
    status_ = Status::Error;
    errorMessage_ = message;
    emit statusChanged();
}

bool ScoreDocument::busy() const {
    return layouts_->busy() || sequences_->busy() || rereads_->busy();
}

LaneWork ScoreDocument::layoutWork() const {
    return layouts_->work();
}

LaneWork ScoreDocument::sequenceWork() const {
    return sequences_->work();
}

void ScoreDocument::updateBusy() {
    if (busy() != busy_) {
        busy_ = busy();
        emit busyChanged();
    }
}

// ---- Keyboard entry ---------------------------------------------------------

namespace {

core::Duration durationAt(const core::Song& song, const core::Caret& at) {
    return song.track(at.track)
        .staff(at.staff)
        .measure(at.measure)
        .voices.at(at.voice)
        .beats.at(at.beat)
        .duration;
}

core::CaretMove coreMove(ScoreDocument::CaretMove move) {
    switch (move) {
    case ScoreDocument::CaretMove::NextBeat:
        return core::CaretMove::NextBeat;
    case ScoreDocument::CaretMove::PreviousBeat:
        return core::CaretMove::PreviousBeat;
    case ScoreDocument::CaretMove::NextMeasure:
        return core::CaretMove::NextMeasure;
    case ScoreDocument::CaretMove::PreviousMeasure:
        return core::CaretMove::PreviousMeasure;
    case ScoreDocument::CaretMove::StringUp:
        return core::CaretMove::StringUp;
    case ScoreDocument::CaretMove::StringDown:
        break;
    }
    return core::CaretMove::StringDown;
}

} // namespace

int ScoreDocument::inputValue() const {
    return denominatorOf(session_.input().value());
}

void ScoreDocument::moveCaret(CaretMove move) {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    const core::Duration input = session_.input();
    session_.move(document_->song(), coreMove(move));
    inputMaybeChanged(input);
    placeCaretBox();
}

void ScoreDocument::setCaretVoice(int voice) {
    if (!document_ || !hasCaret(document_->song()) || voice < 1 ||
        voice > static_cast<int>(core::Measure::kMaxVoices) || voice == caretVoice()) {
        return;
    }
    const core::Duration input = session_.input();
    session_.setVoice(document_->song(), static_cast<std::size_t>(voice - 1));
    inputMaybeChanged(input);
    placeCaretBox();
}

void ScoreDocument::swapVoices(int voiceA, int voiceB) {
    if (!document_ || !core::hasCaret(document_->song()) || voiceA < 1 ||
        voiceA > static_cast<int>(core::Measure::kMaxVoices) || voiceB < 1 ||
        voiceB > static_cast<int>(core::Measure::kMaxVoices)) {
        return;
    }
    enter(core::swapVoices(document_->song(), session_.caret(),
                           static_cast<std::size_t>(voiceA - 1),
                           static_cast<std::size_t>(voiceB - 1)));
}

void ScoreDocument::moveCaretVoiceTo(int voice) {
    if (!document_ || !core::hasCaret(document_->song()) || voice < 1 ||
        voice > static_cast<int>(core::Measure::kMaxVoices)) {
        return;
    }
    enter(core::moveVoice(document_->song(), session_.caret(), session_.caret().voice,
                          static_cast<std::size_t>(voice - 1)));
}

void ScoreDocument::clearCaretVoice() {
    if (!document_ || !core::hasCaret(document_->song())) {
        return;
    }
    enter(core::clearVoice(document_->song(), session_.caret()));
}

bool ScoreDocument::placeCaret(int index, double x, double y, bool onNotation) {
    const notation::EngravingFont* font = musicMetrics();
    if (!document_ || !hasCaret(document_->song()) || !pages_ || !pagesSong() || font == nullptr ||
        index < 0 || index >= static_cast<int>(pages_->size())) {
        return false;
    }
    const auto picked = notation::caretAt(*(*pages_)[static_cast<std::size_t>(index)], *pagesSong(),
                                          {x, y}, session_.caret(), *font, onNotation);
    if (!picked) {
        return false;
    }
    placeCaretAt(*picked);
    return true;
}

QVariantMap ScoreDocument::notePlaceAt(int index, double x, double y, bool onNotation) const {
    const notation::EngravingFont* font = musicMetrics();
    if (!document_ || !hasCaret(document_->song()) || !pages_ || !pagesSong() || font == nullptr ||
        index < 0 || index >= static_cast<int>(pages_->size())) {
        return {};
    }
    const auto place =
        notation::notePlaceAt(*(*pages_)[static_cast<std::size_t>(index)], *pagesSong(), {x, y},
                              session_.caret(), *font, onNotation);
    // The pages show this song, which an edit still being laid out is ahead
    // of: the place has to be in the song being edited as well.
    const core::Song& song = document_->song();
    if (!place || place->caret.track >= song.trackCount() ||
        place->caret.staff >= song.track(place->caret.track).staffCount() ||
        place->caret.measure >= song.measureCount()) {
        return {};
    }
    const int octave = place->written >= 0 ? place->written / 7 : -((-place->written + 6) / 7);
    const QChar step = QStringLiteral("CDEFGAB").at(place->written - 7 * octave);
    QVariantMap map;
    map.insert(QStringLiteral("voice"), static_cast<int>(place->caret.voice) + 1);
    map.insert(QStringLiteral("written"), place->written);
    map.insert(QStringLiteral("name"), QString(step) + QString::number(octave));
    map.insert(QStringLiteral("x"), place->head.x);
    map.insert(QStringLiteral("y"), place->head.y);
    map.insert(QStringLiteral("top"), place->top);
    map.insert(QStringLiteral("bottom"), place->bottom);
    map.insert(QStringLiteral("space"), place->space);
    return map;
}

bool ScoreDocument::fillGap(int track, int staff, int measure, int voice) {
    if (!document_ || busy() || track < 0 || staff < 0 || measure < 0 || voice < 1) {
        return false;
    }
    auto plan = core::planVoiceGapFill(
        document_->song(), static_cast<std::size_t>(track), static_cast<std::size_t>(staff),
        static_cast<std::size_t>(measure), static_cast<std::size_t>(voice - 1));
    endTyping();
    return execute(std::move(plan.command));
}

QString ScoreDocument::advanceGapPreview(bool append) const {
    const auto c = session_.caret();
    if (!document_ || !core::hasCaret(document_->song()) ||
        !core::onFreeSlot(document_->song(), c)) {
        return {};
    }
    const auto p =
        core::previewVoiceGapFill(document_->song(), c.track, c.staff, c.measure, c.voice, append);
    if (p.status != core::VoiceGapFillStatus::CanFill) {
        return {};
    }
    return (p.willAppendMeasure ? tr("Fill %1 in voice %2 with rests and add one measure?")
                                : tr("Fill %1 in voice %2 with rests?"))
        .arg(qstring(p.gap.toString()))
        .arg(c.voice + 1);
}

bool ScoreDocument::fillAndAdvance(bool append) {
    const auto c = session_.caret();
    if (!document_ || !core::hasCaret(document_->song()) ||
        !core::onFreeSlot(document_->song(), c)) {
        return false;
    }
    auto plan =
        core::planVoiceGapFill(document_->song(), c.track, c.staff, c.measure, c.voice, append);
    endTyping();
    if (!execute(std::move(plan.command))) {
        return false;
    }
    if (c.measure + 1 < document_->song().measureCount()) {
        caretToMeasure(static_cast<int>(c.measure + 1));
    }
    return true;
}

bool ScoreDocument::canExtendWriting() const {
    if (!document_) {
        return false;
    }
    const auto& song = document_->song();
    const auto c = session_.caret();
    if (!core::shouldShowAddMeasureTarget(song, {.writeMode = true,
                                                 .track = c.track,
                                                 .staff = c.staff,
                                                 .measure = c.measure,
                                                 .voice = c.voice})) {
        return false;
    }
    return c.beat + 1 >=
           song.track(c.track).staff(c.staff).measure(c.measure).voices[c.voice].beats.size();
}

bool ScoreDocument::extendWriting(bool clicked) {
    if (!canExtendWriting()) {
        return false;
    }
    const auto c = session_.caret();
    auto plan = core::planExtendSongAtEnd(
        document_->song(), {.preferenceEnabled = !clicked,
                            .writeMode = true,
                            .track = c.track,
                            .staff = c.staff,
                            .measure = c.measure,
                            .voice = c.voice,
                            .trigger = clicked ? core::SongExtendTrigger::ProvisionalTargetClick
                                               : core::SongExtendTrigger::KeyAdvance});
    endTyping();
    if (!execute(std::move(plan.command))) {
        return false;
    }
    caretToMeasure(static_cast<int>(c.measure + 1));
    return true;
}

void ScoreDocument::caretToMeasure(int measure) {
    if (!document_ || !hasCaret(document_->song()) || measure < 0) {
        return;
    }
    core::Caret caret = session_.caret();
    caret.measure = static_cast<std::size_t>(measure);
    caret.beat = 0;
    placeCaretAt(caret);
}

void ScoreDocument::typeDigit(int digit) {
    typeDigit(digit, core::EditSession::Clock::now());
}

void ScoreDocument::typeDigit(int digit, core::EditSession::Clock::time_point at) {
    if (!document_ || !hasCaret(document_->song()) || digit < 0 || digit > 9) {
        return;
    }
    if (onDrumStaff(document_->song(), session_.caret())) {
        if (digit == 0) {
            emit percussionRequested();
            return;
        }
        const auto lane = core::clampCaret(document_->song(), session_.caret()).string;
        const int key = core::drumPieces()[static_cast<std::size_t>(lane - 1)].key;
        const int id = core::drumChoice(key, digit);
        if (id < 0) {
            emit editFailed(tr("This piece has no such stroke. Press 0 to see the kit."));
            return;
        }
        if (enterTyped(core::enterDrum(document_->song(), session_.caret(), session_.input(), id,
                                       false))) {
            emit noteEntered();
        }
        return;
    }
    if (!onStrings(document_->song(), session_.caret())) {
        emit editFailed(tr("Frets are typed on a track with strings."));
        return;
    }
    const bool hadSelection = hasRollSelection() || hasSelection();
    const core::EntryResult typed = session_.typeDigit(*document_, digit, at);
    if (typed.refused) {
        emit editFailed(refusalText(*typed.refused));
    }
    showEdit(typed.changed);
    if (hadSelection) {
        selectionMoved();
    }
    if (typed.changed) {
        emit noteEntered();
    }
}

void ScoreDocument::setInputValue(int value) {
    const auto it =
        std::ranges::find_if(core::EditSession::kInputValues, [value](core::NoteValue candidate) {
            return denominatorOf(candidate) == value;
        });
    if (it == core::EditSession::kInputValues.end()) {
        return;
    }
    if (const std::vector<core::Caret> beats = beatsGiven(); !beats.empty()) {
        giveEach(beats, [value = *it](const core::Duration& own) {
            return core::Duration(value, own.dots(), own.tuplet());
        });
        return;
    }
    giveInput(core::Duration(*it, session_.input().dots(), session_.input().tuplet()));
}

void ScoreDocument::toggleDot() {
    if (const std::vector<core::Caret> beats = beatsGiven(); !beats.empty()) {
        const bool all = std::ranges::all_of(beats, [this](const core::Caret& at) {
            return durationAt(document_->song(), at).dots() > 0;
        });
        giveEach(beats, [all](const core::Duration& own) {
            return core::Duration(own.value(), all ? 0 : std::max(own.dots(), 1), own.tuplet());
        });
        return;
    }
    const core::Duration input = session_.input();
    giveInput(core::Duration(input.value(), input.dots() > 0 ? 0 : 1, input.tuplet()));
}

void ScoreDocument::setInputTuplet(int actual) {
    const std::vector<core::Caret> beats = beatsGiven();
    const bool taken =
        beats.empty() ? actual == inputTuplet()
                      : std::ranges::all_of(beats, [this, actual](const core::Caret& at) {
                            const core::Tuplet own = durationAt(document_->song(), at).tuplet();
                            return !own.isNone() && own.actual() == actual;
                        });
    core::Tuplet tuplet;
    if (actual != 0 && !taken) {
        const auto found = std::ranges::find(core::EditSession::kInputTuplets, actual,
                                             &core::EditSession::InputTuplet::actual);
        if (found == core::EditSession::kInputTuplets.end()) {
            return;
        }
        tuplet = core::Tuplet(found->actual, found->normal);
    }
    if (!beats.empty()) {
        giveEach(beats, [tuplet](const core::Duration& own) {
            return core::Duration(own.value(), own.dots(), tuplet);
        });
        return;
    }
    giveInput(core::Duration(session_.input().value(), session_.input().dots(), tuplet));
}

void ScoreDocument::longerDuration() {
    stepLengths(1);
}

void ScoreDocument::shorterDuration() {
    stepLengths(-1);
}

void ScoreDocument::stepLengths(int steps) {
    if (rollSelectionCount() > 1) {
        resizeRollSelectionBy(steps);
        return;
    }
    if (notesGiven().size() < 2) {
        stepInputValue(-steps);
        return;
    }
    core::NoteGroupEdit edit;
    try {
        edit = core::resizeNotesEach(
            document_->song(), notesGiven(),
            [steps](const core::Fraction& length) { return core::steppedLength(length, steps); });
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
        return;
    }
    edit.notes.clear(); // the measures stay selected
    takeNotes(std::move(edit));
}

void ScoreDocument::stepInputValue(int steps) {
    const std::vector<core::Caret> beats = beatsGiven();
    const core::Duration from =
        beats.empty() ? session_.input() : durationAt(document_->song(), beats.front());
    if (const auto to = core::EditSession::steppedValue(from.value(), steps)) {
        setInputValue(denominatorOf(*to));
    }
}

std::vector<core::Caret> ScoreDocument::beatsGiven() const {
    if (notesGiven().empty()) {
        return {};
    }
    std::vector<core::Caret> beats = places(core::EffectScope::Beat);
    if (beats.size() == 1) {
        core::Caret caret = session_.caret();
        caret.string = beats.front().string;
        if (beats.front() == caret) {
            beats.clear();
        }
    }
    return beats;
}

void ScoreDocument::giveEach(std::span<const core::Caret> beats,
                             const std::function<core::Duration(const core::Duration&)>& change) {
    const core::Song& song = document_->song();
    core::NoteGroupEdit edit;
    try {
        core::Entry entry =
            core::editPlaces(song, beats, [&change](const core::Song& in, const core::Caret& at) {
                return core::setBeatDuration(in, at, change(durationAt(in, at)));
            });
        edit.command = std::move(entry.command);
        edit.refused = entry.refused;
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
        return;
    }
    edit.notes.reserve(rollSelection().size()); // none with measures selected, which stay so
    for (const core::RollNoteRef& ref : rollSelection()) {
        edit.notes.push_back({.ref = ref, .string = core::caretOn(song, ref).string});
    }
    if (takeNotes(std::move(edit))) {
        rollLastDuration_ = session_.input();
    }
}

bool ScoreDocument::enter(core::Entry entry) {
    const bool hadRoll = hasRollSelection();
    core::EntryResult entered;
    try {
        entered = session_.enter(*document_, std::move(entry));
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
    }
    if (entered.refused) {
        emit editFailed(refusalText(*entered.refused));
    }
    showEdit(entered.changed);
    if (hadRoll) {
        selectionMoved();
    }
    return entered.changed;
}

bool ScoreDocument::enterTyped(core::Entry entry) {
    const bool taken = !entry.refused;
    const bool changed = enter(std::move(entry));
    if (taken) {
        clearSelection();
    }
    return changed;
}

QString ScoreDocument::retuneFailure(const QString& track, bool keepFrets,
                                     const std::invalid_argument& error) {
    QStringList sentences{keepFrets
                              ? tr("Some frets of %1 do not fit that tuning and capo.").arg(track)
                              : tr("That tuning cannot play every note of %1.").arg(track)};
    if (const auto* unplayable = dynamic_cast<const core::UnplayableNote*>(&error)) {
        sentences.append(misfitText(unplayable->misfit()));
    }
    sentences.append(
        keepFrets ? tr("Tuning unchanged. Keep the notes instead, or adjust the open strings.")
                  : tr("Tuning unchanged. Keep the frets instead, or adjust the open strings."));
    return sentences.join(QLatin1Char(' '));
}

QString ScoreDocument::misfitText(const core::NoteMisfit& misfit) {
    const auto measure = static_cast<qulonglong>(misfit.measure + 1);
    switch (misfit.why) {
    case core::NoteMisfit::Why::NoFreeString:
        return tr("Measure %1: no free string can play %2.")
            .arg(measure)
            .arg(pitchText(misfit.pitch));
    case core::NoteMisfit::Why::NoString:
        return tr("Measure %1: the new tuning has no string %2.").arg(measure).arg(misfit.string);
    case core::NoteMisfit::Why::PastNeck:
        return tr("Measure %1: fret %2 is past the neck above the capo.")
            .arg(measure)
            .arg(misfit.fret);
    case core::NoteMisfit::Why::AboveMidi:
        return tr("Measure %1: fret %2 on string %3 is too high to play.")
            .arg(measure)
            .arg(misfit.fret)
            .arg(misfit.string);
    }
    return {};
}

QString ScoreDocument::refusalText(core::Refusal why) {
    switch (why) {
    case core::Refusal::NothingAtCaret:
        return tr("No note selected. Move the caret to a note and try again.");
    case core::Refusal::NeedsStrings:
        return tr("Choose a track with strings to apply this edit.");
    case core::Refusal::NeedsDrums:
        return tr("Select a drum track to enter hits.");
    case core::Refusal::NoNoteNames:
        return tr("Use the drum lanes to enter hits instead of note names.");
    case core::Refusal::NoString:
        return tr("No string can play that pitch. Choose another octave or change the tuning.");
    case core::Refusal::OffTheNeck:
        return tr(
            "The note is outside the fretboard. Choose another string or a smaller interval.");
    case core::Refusal::OutOfRange:
        return tr("The pitch is out of range. Try a note closer to the middle of the keyboard.");
    case core::Refusal::NoNoteToTie:
        return tr("No matching note to tie. Enter the same pitch on the adjacent beat.");
    case core::Refusal::NoNoteBefore:
        return tr("A hammer-on or pull-off joins a note to one before it on the same string. "
                  "Enter that note first.");
    case core::Refusal::NoNaturalHarmonic:
        return tr("No natural harmonic at this fret. Try fret 5, 7 or 12.");
    case core::Refusal::TrillTooWide:
        return tr("Choose a trill interval of one octave or less.");
    case core::Refusal::Occupied:
        return tr("Another note is there. Move it first or choose another beat.");
    case core::Refusal::NoRoom:
        return tr("The whole note must fit in the song and outside a measure repeat.");
    case core::Refusal::VoiceTaken:
        return tr("That voice has notes of its own in this measure. Swap the two voices, or "
                  "clear it first.");
    }
    return {};
}

bool ScoreDocument::showEdit(bool changed) {
    if (changed) {
        edited();
        return true; // the new layout places the caret
    }
    placeCaretBox();
    return false;
}

void ScoreDocument::startSession(std::size_t track) {
    clearHighlights();
    const core::Duration input = session_.input();
    const bool hadRoll = hasRollSelection();
    session_.start(track);
    rollLastDuration_ = session_.input();
    inputMaybeChanged(input);
    if (hadRoll) {
        selectionMoved();
    }
}

void ScoreDocument::inputMaybeChanged(core::Duration before) {
    if (session_.input() != before) {
        emit inputChanged();
    }
}

void ScoreDocument::giveInput(core::Duration duration) {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    const core::Duration before = session_.input();
    core::EntryResult given;
    try {
        given = session_.setInput(*document_, duration);
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
    }
    rollLastDuration_ = session_.input();
    inputMaybeChanged(before);
    showEdit(given.changed);
}

void ScoreDocument::placeCaretAt(const core::Caret& caret) {
    const core::Duration input = session_.input();
    session_.place(document_->song(), caret);
    inputMaybeChanged(input);
    placeCaretBox();
}

void ScoreDocument::clampCaret() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    if (track_ == kAllTracks) {
        const std::vector<std::size_t> visible = visibleTrackIndices(song);
        std::optional<std::size_t> target;
        if (!visible.empty() &&
            std::ranges::find(visible, session_.caret().track) == visible.end()) {
            // The next one shown, or the last.
            const auto next = std::ranges::upper_bound(visible, session_.caret().track);
            target = next != visible.end() ? *next : visible.back();
        }
        session_.showTrack(song, target);
        if (target) {
            session_.showTrack(song, std::nullopt); // it was only to move the caret
        }
    } else {
        session_.showTrack(song, std::optional<std::size_t>(static_cast<std::size_t>(track_)));
    }
}

void ScoreDocument::placeCaretBox(bool trying) {
    int page = -1;
    QRectF rect;
    QRectF column;
    const notation::EngravingFont* font = musicMetrics();
    if (pages_ && pagesSong() && font != nullptr) {
        for (std::size_t i = 0; i < pages_->size(); ++i) {
            if (const auto box =
                    notation::caretBox(*(*pages_)[i], *pagesSong(), session_.caret(), *font)) {
                page = static_cast<int>(i);
                rect = QRectF(box->x, box->y, box->width, box->height);
                const auto band =
                    notation::caretColumn(*(*pages_)[i], *pagesSong(), session_.caret(), *font);
                column = band ? QRectF(band->x, band->y, band->width, band->height) : rect;
                break;
            }
        }
    }
    caretPage_ = page;
    caretRect_ = rect;
    caretColumn_ = column;
    caretBoxCaret_ = session_.caret();
    caretBoxTracks_ = pagesSong() ? pagesSong()->trackCount() : 0;
    if (anchor_) {
        const CaretAnchor anchor = *anchor_;
        anchor_.reset();
        // Held only while the caret stays in the system it was in: one that
        // goes to another system is revealed as the keys reveal it.
        const auto inSystem = [&] {
            for (const notation::SystemBox& system :
                 (*pages_)[static_cast<std::size_t>(page)]->systems) {
                const std::size_t end = system.firstMeasure + system.measureCount;
                const std::size_t measure = caretBoxCaret_.measure;
                if (measure >= system.firstMeasure && measure < end) {
                    return anchor.caret.measure >= system.firstMeasure &&
                           anchor.caret.measure < end;
                }
            }
            return false;
        };
        if (page >= 0 && page < pageTops_.size() && inSystem()) {
            // By the staff the caret is on now, before and after: an edit that
            // takes the caret to another string or staff moves no staff. With a
            // track more or less, by the staff it was on.
            core::Caret before = anchor.caret;
            if (anchor.tracks == caretBoxTracks_) {
                before.track = caretBoxCaret_.track;
                before.staff = caretBoxCaret_.staff;
            }
            const auto from = notation::caretStaff(*anchor.shown, before);
            const auto to =
                notation::caretStaff(*(*pages_)[static_cast<std::size_t>(page)], session_.caret());
            if (from && to) {
                emit caretHeld(pageTops_[page] + to->y - (anchor.top + from->y),
                               page - anchor.page);
            }
        }
    }
    if (trying && preview_) {
        emit caretPlaced();
        ++selectionRevision_;
        emit selectionChanged();
        return;
    }
    emit caretChanged();
    selectionMoved();
}

int ScoreDocument::selectionFirst() const {
    return session_.hasSelection() ? static_cast<int>(session_.selection().first) : -1;
}

int ScoreDocument::selectionLast() const {
    return session_.hasSelection() ? static_cast<int>(session_.selection().last()) : -1;
}

void ScoreDocument::highlight(std::shared_ptr<const Highlights> ranges) {
    highlights_ = std::move(ranges);
    emit highlightsChanged();
}

void ScoreDocument::clearHighlights() {
    if (highlights_) {
        highlight(nullptr);
    }
}

QVariantList ScoreDocument::highlightBoxes(int index) const {
    QVariantList boxes;
    if (!hasHighlights() || !pages_ || index < 0 || index >= static_cast<int>(pages_->size())) {
        return boxes;
    }
    const auto& measures = (*pages_)[static_cast<std::size_t>(index)]->measures;
    if (measures.empty()) {
        return boxes;
    }
    // Both sequences are ordered. Skip everything before this visible page.
    auto range = std::ranges::lower_bound(*highlights_, measures.front().index, {},
                                          &steps::MeasureSpan::last);
    for (const auto& box : measures) {
        while (range != highlights_->end() && range->last < box.index) {
            ++range;
        }
        if (range == highlights_->end()) {
            break;
        }
        if (box.index >= range->first) {
            boxes.append(QRectF(box.x, box.y, box.width, box.height));
        }
    }
    return boxes;
}

QRectF ScoreDocument::measureBox(int index, int measure) const {
    if (!pages_ || index < 0 || index >= static_cast<int>(pages_->size()) || measure < 0) {
        return {};
    }
    for (const notation::MeasureBox& box : (*pages_)[static_cast<std::size_t>(index)]->measures) {
        if (box.index == static_cast<std::size_t>(measure)) {
            return {box.x, box.y, box.width, box.height};
        }
    }
    return {};
}

QVariantList ScoreDocument::measureSpans(int index, int first, int last) const {
    QVariantList spans;
    if (!pages_ || index < 0 || index >= static_cast<int>(pages_->size()) || first < 0 ||
        last < first) {
        return spans;
    }
    // A page's measures are in order, system after system: those of one system
    // share its top.
    QRectF span;
    for (const notation::MeasureBox& box : (*pages_)[static_cast<std::size_t>(index)]->measures) {
        if (box.index < static_cast<std::size_t>(first) ||
            box.index > static_cast<std::size_t>(last)) {
            continue;
        }
        const QRectF rect(box.x, box.y, box.width, box.height);
        if (!span.isEmpty() && rect.y() == span.y()) {
            span = span.united(rect);
            continue;
        }
        if (!span.isEmpty()) {
            spans.append(span);
        }
        span = rect;
    }
    if (!span.isEmpty()) {
        spans.append(span);
    }
    return spans;
}

QVariantList ScoreDocument::layoutMarks(int index) const {
    QVariantList marks;
    if (!pages_ || !pagesSong() || index < 0 || index >= static_cast<int>(pages_->size())) {
        return marks;
    }
    const std::vector<std::size_t> tracks = visibleTrackIndices(*pagesSong());
    const std::vector<notation::StaffSelection> staves = notation::selectTracks(
        *pagesSong(), tracks, viewsOf(tracks, trackViews_), tabRhythmsOf(tracks, trackTabRhythms_));
    for (const notation::LayoutMark& mark :
         notation::layoutMarks(*(*pages_)[static_cast<std::size_t>(index)], *pagesSong(), staves)) {
        // The breaks that hold the lines while a width is tried are no one's.
        if (preview_ && preview_->spacing && mark.kind != notation::LayoutMarkKind::Room &&
            mark.kind != notation::LayoutMarkKind::Spacing &&
            states_.song()->measureLayout(shownScope(), mark.measure).breakBefore ==
                core::Break::Auto) {
            continue;
        }
        const std::string_view kind = notation::markKindName(mark.kind);
        marks.append(
            QVariantMap{{QStringLiteral("kind"),
                         QString::fromLatin1(kind.data(), static_cast<qsizetype>(kind.size()))},
                        {QStringLiteral("measure"), static_cast<int>(mark.measure)},
                        {QStringLiteral("x"), mark.x},
                        {QStringLiteral("y"), mark.y},
                        {QStringLiteral("value"), mark.value}});
    }
    return marks;
}

namespace {
// "2 quarter notes missing", in the longest note that counts it whole.
QString missingText(const core::Fraction& gap) {
    if (gap.denominator() <= 4) {
        const auto quarters = static_cast<int>(gap.numerator() * (4 / gap.denominator()));
        return ScoreDocument::tr("%n quarter note(s) missing", nullptr, quarters);
    }
    const auto count = static_cast<int>(gap.numerator());
    if (gap.denominator() == 8) {
        return ScoreDocument::tr("%n eighth note(s) missing", nullptr, count);
    }
    if (gap.denominator() == 16) {
        return ScoreDocument::tr("%n sixteenth note(s) missing", nullptr, count);
    }
    return ScoreDocument::tr("%1 of a whole note missing").arg(qstring(gap.toString()));
}
} // namespace

QVariantList ScoreDocument::gapMarks(int index) const {
    QVariantList marks;
    const notation::EngravingFont* font = musicMetrics();
    if (!pages_ || !pagesSong() || !measureIssues_ || measureIssues_->empty() || font == nullptr ||
        index < 0 || index >= static_cast<int>(pages_->size())) {
        return marks;
    }
    for (const notation::GapMark& gap : notation::gapMarks(
             *(*pages_)[static_cast<std::size_t>(index)], *pagesSong(), *measureIssues_, *font)) {
        const auto& song = *pagesSong();
        const auto& voices = song.track(gap.track).staff(gap.staff).measure(gap.measure).voices;
        const auto& voice = voices[gap.voice];
        const auto remaining = core::voiceGap(voice, song.measureHeader(gap.measure).timeSignature);
        marks.append(QVariantMap{{QStringLiteral("polyphonic"), gap.polyphonic},
                                 {QStringLiteral("barY"), gap.barY},
                                 {QStringLiteral("barHeight"), gap.barHeight},
                                 {QStringLiteral("remaining"), qstring(remaining.toString())},
                                 {QStringLiteral("missing"), missingText(remaining)},
                                 {QStringLiteral("track"), static_cast<int>(gap.track)},
                                 {QStringLiteral("staff"), static_cast<int>(gap.staff)},
                                 {QStringLiteral("measure"), static_cast<int>(gap.measure)},
                                 {QStringLiteral("voice"), static_cast<int>(gap.voice) + 1},
                                 {QStringLiteral("x"), gap.box.x},
                                 {QStringLiteral("y"), gap.box.y},
                                 {QStringLiteral("width"), gap.box.width},
                                 {QStringLiteral("height"), gap.box.height}});
    }
    return marks;
}

void ScoreDocument::caretMoved() {
    emit caretChanged();
    editPlaceMoved();
}

void ScoreDocument::selectionMoved() {
    ++selectionRevision_;
    emit selectionChanged();
    editPlaceMoved();
}

void ScoreDocument::editPlaceMoved() {
    editPlaceStale_ = editPlaceHeld_;
    if (!editPlaceHeld_) {
        emit editPlaceChanged();
    }
}

void ScoreDocument::holdEditPlace(bool held) {
    editPlaceHeld_ = held;
    if (!held && editPlaceStale_) {
        editPlaceMoved();
    }
}

void ScoreDocument::extendSelection(int measures) {
    if (!document_ || !hasCaret(document_->song()) || measures == 0) {
        return;
    }
    const core::Duration input = session_.input();
    session_.extendSelection(document_->song(), measures);
    inputMaybeChanged(input);
    placeCaretBox();
}

void ScoreDocument::selectAll() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    const core::Duration input = session_.input();
    session_.selectAll(document_->song());
    inputMaybeChanged(input);
    placeCaretBox();
}

void ScoreDocument::clearSelection() {
    const bool hadMeasures = hasSelection();
    if (!session_.clearSelection()) {
        return;
    }
    if (hadMeasures) {
        emit caretChanged(); // the status line
    }
    selectionMoved();
}

void ScoreDocument::setRollSelection(std::vector<core::RollNoteRef> notes,
                                     const std::optional<core::RollNoteRef>& focus,
                                     const std::optional<core::RollNoteRef>& anchor) {
    if (!document_) {
        return;
    }
    if (!focus) {
        session_.selectNotes(document_->song(), std::move(notes));
        selectionMoved();
        return;
    }
    if (const int track = static_cast<int>(focus->track); track_ != kAllTracks && track_ != track) {
        setTrack(track);
    }
    const core::Duration input = session_.input();
    session_.selectNotes(document_->song(), std::move(notes), focus, anchor);
    inputMaybeChanged(input);
    placeCaretBox();
}

void ScoreDocument::clearRollSelection() {
    if (session_.clearNotes()) {
        selectionMoved();
    }
}

std::optional<core::RollNoteRef> ScoreDocument::resolveRollFocusRef() const {
    if (!document_ || !hasCaret(document_->song())) {
        return std::nullopt;
    }
    if (const std::optional<core::RollNoteRef> focused = session_.focusedNote()) {
        return focused;
    }
    const core::Song& song = document_->song();
    core::Caret at = core::clampCaret(song, session_.caret());
    const core::Staff& staff = song.track(at.track).staff(at.staff);
    at.measure = core::repeatSource(song, staff, at.measure);
    const std::vector<core::Beat>& beats = staff.measure(at.measure).voices[at.voice].beats;
    if (at.beat >= beats.size() || beats[at.beat].isRest()) {
        return std::nullopt;
    }
    if (const std::vector<core::RollNoteRef> notes = core::notesAtCaret(song, at); !notes.empty()) {
        return notes.front();
    }
    return core::RollNoteRef{.track = at.track,
                             .staff = at.staff,
                             .measure = at.measure,
                             .voice = at.voice,
                             .beat = at.beat,
                             .note = 0};
}

void ScoreDocument::selectRollNote(int track, int staff, int measure, int voice, int beat,
                                   int noteIndex, bool extendSelection, bool toggleSelection) {
    if (!document_) {
        return;
    }
    const core::Song& song = document_->song();
    const std::optional<core::RollNoteRef> place =
        writtenPlace(song, track, staff, measure, voice, beat, noteIndex);
    if (!place || core::noteAt(song, *place) == nullptr) {
        return;
    }
    const core::RollNoteRef ref = *place;
    rollLastDuration_ = durationAt(song, ref);
    if (extendSelection) {
        const core::RollNoteRef anchor = session_.anchorNote().value_or(ref);
        setRollSelection(notesBetween(song, anchor, ref), ref, anchor);
        return;
    }
    if (toggleSelection) {
        std::vector<core::RollNoteRef> next = rollSelection();
        if (std::erase(next, ref) > 0) {
            setRollSelection(std::move(next), session_.focusedNote(), session_.anchorNote());
            return;
        }
        next.push_back(ref);
        setRollSelection(std::move(next), ref);
        return;
    }
    setRollSelection({ref}, ref);
}

std::vector<core::RollNoteRef> ScoreDocument::notesEditedWith(const core::RollNoteRef& note) const {
    std::vector<core::RollNoteRef> notes{note};
    if (std::ranges::binary_search(rollSelection(), note)) {
        for (const core::RollNoteRef& other : rollSelection()) {
            if (other != note) {
                notes.push_back(other);
            }
        }
    }
    return notes;
}

bool ScoreDocument::takeNotes(core::NoteGroupEdit edit) {
    const core::Duration input = session_.input();
    core::EntryResult entered;
    try {
        entered = session_.enter(*document_, std::move(edit));
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
        return false;
    }
    if (entered.refused) {
        emit editFailed(refusalText(*entered.refused));
        return false;
    }
    inputMaybeChanged(input);
    showEdit(entered.changed);
    selectionMoved();
    return true;
}

template <typename Build>
bool ScoreDocument::editNotesWith(const core::RollNoteRef& note, Build&& build) {
    core::NoteGroupEdit edit;
    try {
        edit = build(document_->song(), notesEditedWith(note));
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
        return false;
    }
    return takeNotes(std::move(edit));
}

// A fixed grid draws one cell without changing the score's input duration.
core::Duration ScoreDocument::rollDurationFor(int gridDenominator) const {
    if (gridDenominator == 12 || gridDenominator == 24) {
        return core::Duration(gridDenominator == 12 ? core::NoteValue::Eighth
                                                    : core::NoteValue::Sixteenth,
                              0, core::Tuplet{3, 2});
    }
    const auto& values = core::EditSession::kInputValues;
    const auto value = std::ranges::find(values, gridDenominator, denominatorOf);
    return value == values.end() ? rollLastDuration_ : core::Duration(*value);
}

void ScoreDocument::changeEffectsOf(
    core::RollNoteRef ref, std::string_view name,
    const std::function<void(core::NoteEffects&, core::BeatEffects&)>& change) {
    if (!document_ || core::noteAt(document_->song(), ref) == nullptr) {
        return;
    }
    endTyping();
    const std::vector<core::RollNoteRef> chosen = rollSelection();
    const std::optional<core::RollNoteRef> anchor = session_.anchorNote();
    try {
        enter(core::changeEffectsAt(document_->song(), core::caretOn(document_->song(), ref), name,
                                    change));
        if (std::ranges::contains(chosen, ref)) {
            setRollSelection(chosen, ref, anchor); // they stay at hand for the next click
        }
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
    }
}

void ScoreDocument::setNoteBend(core::RollNoteRef ref, const core::BendCurve& curve) {
    if (!document_ || core::noteAt(document_->song(), ref) == nullptr) {
        return;
    }
    endTyping();
    try {
        enter(core::setBend(document_->song(), core::caretOn(document_->song(), ref), curve));
        setRollSelection({ref}, ref); // it stays at hand for its next point
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
    }
}

void ScoreDocument::addRollNoteAt(int track, int staff, int measure, int voice, int offsetNum,
                                  int offsetDen, int midiKey, int gridDenominator, int string,
                                  int stroke) {
    if (!document_ || !hasCaret(document_->song()) || track < 0 || staff < 0 || measure < 0 ||
        voice < 0 || offsetNum < 0 || offsetDen <= 0) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    const auto s = static_cast<std::size_t>(staff);
    const auto m = static_cast<std::size_t>(measure);
    const auto v = static_cast<std::size_t>(voice);
    if (t >= song.trackCount() || v >= core::Measure::kMaxVoices ||
        s >= song.track(t).staffCount() || m >= song.track(t).staff(s).measureCount()) {
        return;
    }
    const core::Staff& staffObj = song.track(t).staff(s);
    const std::size_t srcM = core::repeatSource(song, staffObj, m);
    const core::Fraction offset(offsetNum, offsetDen);
    const core::Fraction measLen = song.measureHeader(srcM).timeSignature.measureLength();
    if (offset < core::Fraction{} || offset >= measLen) {
        emit editFailed(refusalText(core::Refusal::OutOfRange));
        return;
    }

    const core::Duration duration = rollDurationFor(gridDenominator);
    session_.endTyping();
    core::Entry entry;
    try {
        entry = core::addRollNote(
            song, {.track = t, .staff = s, .measure = srcM, .voice = v, .offset = offset}, midiKey,
            duration, string > 0 ? std::optional(string) : std::nullopt,
            static_cast<std::uint8_t>(core::isMidi(stroke) || stroke == core::kDrumByPedal ? stroke
                                                                                           : 0));
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
        return;
    }
    if (entry.refused) {
        emit editFailed(refusalText(*entry.refused));
        return;
    }
    if (entry.command && !execute(std::move(entry.command))) {
        return;
    }
    const std::optional<core::RollNoteRef> added =
        noteAtCaret(document_->song(), entry.caret, midiKey);
    if (added) {
        setRollSelection({*added}, *added);
    } else {
        caretToNote(static_cast<int>(entry.caret.track), static_cast<int>(entry.caret.staff),
                    static_cast<int>(entry.caret.measure), static_cast<int>(entry.caret.voice),
                    static_cast<int>(entry.caret.beat), entry.caret.string);
    }
}

void ScoreDocument::moveRollNote(int track, int staff, int measure, int voice, int beat,
                                 int noteIndex, int toMeasure, int toOffsetNum, int toOffsetDen,
                                 int toMidiKey, int strings, const core::DrumKeys& strokes) {
    if (!document_ || toOffsetNum < 0 || toOffsetDen <= 0) {
        return;
    }
    const core::Song& song = document_->song();
    const std::optional<core::RollNoteRef> anchor =
        writtenPlace(song, track, staff, measure, voice, beat, noteIndex);
    const std::optional<core::RollNoteRef> to =
        writtenPlace(song, track, staff, toMeasure, voice, 0, 0);
    if (!anchor || !to || core::noteAt(song, *anchor) == nullptr) {
        return;
    }
    const int semitones = toMidiKey - core::noteAt(song, *anchor)->pitch.midiNumber();
    editNotesWith(*anchor, [&](const core::Song& in, std::span<const core::RollNoteRef> notes) {
        return core::moveNotesAcross(
            in, notes,
            core::writtenDistance(in, *anchor, to->measure,
                                  core::Fraction(toOffsetNum, toOffsetDen)),
            semitones, strings, strokes);
    });
}

void ScoreDocument::playAcross(const core::RollNoteRef& ref, int strings) {
    editNotesWith(ref, [strings](const core::Song& in, std::span<const core::RollNoteRef> notes) {
        return core::moveNotesAcross(in, notes, core::Fraction{}, 0, strings);
    });
}

void ScoreDocument::resizeRollNoteLength(const core::RollNoteRef& anchor,
                                         const core::Fraction& targetLen) {
    if (core::noteAt(document_->song(), anchor) == nullptr) {
        return;
    }
    const core::Fraction by = targetLen - rollNoteChainLength(document_->song(), anchor);
    const bool done = editNotesWith(
        anchor, [&by](const core::Song& in, std::span<const core::RollNoteRef> notes) {
            return core::resizeNotes(in, notes, by);
        });
    if (done) {
        keepRollLength();
    }
}

void ScoreDocument::keepRollLength() {
    // Read back: the note may not have got the length asked for.
    if (const std::optional<core::RollNoteRef> focused = session_.focusedNote()) {
        const core::Fraction length = rollNoteChainLength(document_->song(), *focused);
        if (const auto parts = core::splitIntoDurations(length); parts.size() == 1) {
            rollLastDuration_ = parts.front();
        }
    }
}

void ScoreDocument::resizeRollNote(int track, int staff, int measure, int voice, int beat,
                                   int noteIndex, int lengthNum, int lengthDen) {
    if (!document_ || lengthNum <= 0 || lengthDen <= 0) {
        return;
    }
    if (const std::optional<core::RollNoteRef> anchor =
            writtenPlace(document_->song(), track, staff, measure, voice, beat, noteIndex)) {
        resizeRollNoteLength(*anchor, core::Fraction(lengthNum, lengthDen));
    }
}

void ScoreDocument::removeRollSelection() {
    if (const std::optional<core::RollNoteRef> focused = resolveRollFocusRef()) {
        editNotesWith(*focused, core::removeNotes);
    }
}

std::vector<core::RollNoteRef>
ScoreDocument::notesInSelectedMeasures(std::span<const std::size_t> tracks) const {
    const core::Song& song = document_->song();
    const core::EditSession::Measures range = session_.selection();
    std::vector<core::RollNoteRef> notes;
    for (const std::size_t t : tracks) {
        for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
            const core::Staff& staff = song.track(t).staff(s);
            for (std::size_t m = range.first; m < std::min(range.last() + 1, staff.measureCount());
                 ++m) {
                const auto& voices = staff.measure(m).voices;
                for (std::size_t v = 0; v < voices.size(); ++v) {
                    for (std::size_t b = 0; b < voices[v].beats.size(); ++b) {
                        for (std::size_t n = 0; n < voices[v].beats[b].notes.size(); ++n) {
                            notes.push_back({t, s, m, v, b, n});
                        }
                    }
                }
            }
        }
    }
    return notes;
}

const std::vector<core::RollNoteRef>& ScoreDocument::notesGiven() const {
    if (!document_ || !hasSelection() || !hasCaret(document_->song())) {
        return rollSelection();
    }
    const core::EditSession::Measures range = session_.selection();
    const std::array track{session_.caret().track};
    const auto of =
        std::tuple(documentsMade_, document_->revision(), track.front(), range.first, range.count);
    if (givenOf_ != of) {
        given_ = notesInSelectedMeasures(track);
        givenOf_ = of;
    }
    return given_;
}

void ScoreDocument::emptySelectedMeasures() {
    if (!document_ || !hasSelection()) {
        return;
    }
    const core::Song& song = document_->song();
    const std::vector<core::RollNoteRef> notes = notesInSelectedMeasures(visibleTrackIndices(song));
    if (notes.empty()) {
        return;
    }
    session_.endTyping();
    execute(core::removeNotes(song, notes).command);
}

template <typename Use>
bool ScoreDocument::inSelectedMeasures(Use&& use) const {
    const core::EditSession::Measures range = session_.selection();
    const core::Track& track = document_->song().track(session_.caret().track);
    for (std::size_t s = 0; s < track.staffCount(); ++s) {
        const std::size_t end = std::min(range.last() + 1, track.staff(s).measureCount());
        for (std::size_t m = range.first; m < end; ++m) {
            if (use(s, m, track.staff(s).measure(m))) {
                return true;
            }
        }
    }
    return false;
}

template <typename Is, typename Clear>
void ScoreDocument::resetSelectedMeasures(const std::string& name, const Is& is,
                                          const Clear& clear) {
    const std::size_t track = session_.caret().track;
    std::vector<std::unique_ptr<core::Command>> commands;
    inSelectedMeasures([&](std::size_t s, std::size_t m, const core::Measure& measure) {
        if (anyEffects(measure, is)) {
            core::Measure content = measure;
            changeEffects(content, clear);
            commands.push_back(
                std::make_unique<core::ReplaceMeasure>(track, s, m, std::move(content), name));
        }
        return false;
    });
    if (commands.empty()) {
        return;
    }
    session_.endTyping();
    if (commands.size() == 1) {
        execute(std::move(commands.front()));
    } else {
        execute(std::make_unique<core::CommandGroup>(name, std::move(commands)));
    }
}

bool ScoreDocument::hasCustomSelectedVelocity() const {
    if (!document_ || !hasCaret(document_->song())) {
        return false;
    }
    const auto custom = [](const core::NoteEffects& effects) {
        return effects.velocity.isCustom();
    };
    if (hasSelection()) {
        return inSelectedMeasures(
            [&custom](std::size_t, std::size_t, const core::Measure& measure) {
                return anyEffects(measure, custom);
            });
    }
    const core::Song& song = document_->song();
    return std::ranges::any_of(resolveRollTargets(), [&](const core::RollNoteRef& ref) {
        return custom(core::noteAt(song, ref)->effects);
    });
}

std::vector<core::RollNoteRef> ScoreDocument::resolveRollTargets(bool* fromCaret) const {
    if (fromCaret != nullptr) {
        *fromCaret = false;
    }
    if (!document_ || !hasCaret(document_->song())) {
        return {};
    }
    const core::Song& song = document_->song();
    if (hasRollSelection()) {
        return rollSelection();
    }
    if (hasSelection()) {
        std::vector<core::RollNoteRef> refs = notesGiven();
        std::erase_if(refs, [&song](const core::RollNoteRef& ref) {
            return core::noteAt(song, ref)->effects.tiedFromPrevious;
        });
        return refs;
    }

    if (fromCaret != nullptr) {
        *fromCaret = true;
    }
    return core::notesAtCaret(song, session_.caret());
}

bool ScoreDocument::change(const std::function<core::Entry(const core::Song&)>& make,
                           bool sayRefusal) {
    if (!document_) {
        return false;
    }
    session_.endTyping();
    core::Entry entry;
    QString refusal;
    try {
        entry = make(document_->song());
        if (entry.refused) {
            refusal = refusalText(*entry.refused);
        }
    } catch (const std::exception& error) {
        refusal = failureText(error);
    }
    if (!refusal.isEmpty() && sayRefusal) {
        emit editFailed(refusal);
    }
    return execute(std::move(entry.command));
}

template <typename Build>
void ScoreDocument::applyToRollTargets(Build&& build) {
    const std::vector<core::RollNoteRef> targets = resolveRollTargets();
    if (targets.empty()) {
        emit editFailed(refusalText(core::Refusal::NothingAtCaret));
        return;
    }
    change([&](const core::Song& song) { return build(song, targets); });
}

void ScoreDocument::setRollNoteVelocity(int track, int staff, int measure, int voice, int beat,
                                        int noteIndex, int velocity) {
    if (!document_) {
        return;
    }
    const core::Song& song = document_->song();
    const std::optional<core::RollNoteRef> target =
        writtenPlace(song, track, staff, measure, voice, beat, noteIndex);
    if (!target) {
        return;
    }
    const std::vector<core::RollNoteRef> notes = notesEditedWith(*target);
    const bool seqCurrent = sequence_ && states_.follows(SongStates::Follower::Sequence);
    const std::vector<int> before =
        resolveEffectiveVelocities(song, sequence_.get(), seqCurrent, notes);
    const int clamped = core::clampVelocity(velocity);
    const int delta = clamped - before.front();
    if (notes.size() > 1 && delta == 0) {
        return;
    }
    std::vector<std::pair<core::RollNoteRef, int>> updates;
    updates.reserve(notes.size());
    for (std::size_t i = 0; i < notes.size(); ++i) {
        updates.emplace_back(notes[i], i == 0 ? clamped : offsetVelocity(before[i], delta));
    }
    setRollVelocities(updates, core::edit_names::kChangeNoteVelocity, true);
}

namespace {

std::vector<std::pair<core::RollNoteRef, core::NoteVelocity>>
asVelocities(std::span<const std::pair<core::RollNoteRef, int>> updates) {
    std::vector<std::pair<core::RollNoteRef, core::NoteVelocity>> values;
    values.reserve(updates.size());
    for (const auto& [ref, velocity] : updates) {
        values.emplace_back(ref, core::NoteVelocity{.mode = core::VelocityMode::Value,
                                                    .value = static_cast<std::int8_t>(
                                                        core::clampVelocity(velocity))});
    }
    return values;
}

} // namespace

void ScoreDocument::setRollVelocities(std::span<const std::pair<core::RollNoteRef, int>> updates,
                                      std::string_view name, bool sayRefusal) {
    const auto values = asVelocities(updates);
    change([&](const core::Song& song) { return core::setRollNoteVelocities(song, values, name); },
           sayRefusal);
}

void ScoreDocument::resetRollNoteVelocities(std::span<const core::RollNoteRef> refs) {
    std::vector<std::pair<core::RollNoteRef, core::NoteVelocity>> values;
    values.reserve(refs.size());
    for (const core::RollNoteRef& ref : refs) {
        values.emplace_back(ref, core::NoteVelocity{});
    }
    change([&values](const core::Song& song) { return core::setRollNoteVelocities(song, values); });
}

void ScoreDocument::setRollHatOpenings(std::span<const std::pair<core::RollNoteRef, int>> updates,
                                       bool sayRefusal) {
    std::vector<std::pair<core::RollNoteRef, core::HatPedal>> values;
    values.reserve(updates.size());
    for (const auto& [ref, opening] : updates) {
        core::HatPedal& pedal = values.emplace_back(ref, core::HatPedal{}).second;
        if (opening >= 0) {
            pedal.value = static_cast<std::int8_t>(hatPedalFrom(opening));
            const core::Note* const note =
                document_ ? core::noteAt(document_->song(), ref) : nullptr;
            pedal.to = note != nullptr ? note->effects.hatPedal.to : std::int8_t{-1};
        }
    }
    // An open hi-hat has a line of its own: the caret on one of these goes to it.
    std::optional<core::RollNoteRef> held;
    if (document_ && hasCaret(document_->song())) {
        const core::Note* const note = core::noteAtCaret(document_->song(), caret());
        for (const auto& [ref, opening] : updates) {
            if (note != nullptr && core::noteAt(document_->song(), ref) == note) {
                held = ref;
            }
        }
    }
    if (change([&values](const core::Song& song) { return core::setRollHatPedals(song, values); },
               sayRefusal) &&
        held) {
        core::Caret on = caret();
        on.string = core::drumLane(*core::noteAt(document_->song(), *held));
        placeCaretAt(on);
    }
}

void ScoreDocument::moveHatOpening(const core::RollNoteRef& ref, int opening) {
    if (!document_ || core::noteAt(document_->song(), ref) == nullptr) {
        return;
    }
    std::vector<std::pair<core::RollNoteRef, int>> updates;
    int by = 0;
    for (const core::RollNoteRef& each : notesEditedWith(ref)) { // `ref` is the first
        const int pedal = core::hatPedalOf(*core::noteAt(document_->song(), each));
        if (pedal < 0) {
            continue;
        }
        by = updates.empty() ? opening - hatOpeningFrom(pedal) : by;
        updates.emplace_back(each,
                             opening < 0 ? -1 : core::clampVelocity(hatOpeningFrom(pedal) + by));
    }
    setRollHatOpenings(updates, true);
}

void ScoreDocument::moveHatWhileItRings(const core::RollNoteRef& ref, int pedal) {
    if (!document_ || core::noteAt(document_->song(), ref) == nullptr) {
        return;
    }
    std::vector<std::pair<core::RollNoteRef, core::HatPedal>> values;
    for (const core::RollNoteRef& each : notesEditedWith(ref)) {
        const int from = core::hatPedalOf(*core::noteAt(document_->song(), each));
        if (from >= 0) {
            values.emplace_back(each, core::HatPedal{.value = static_cast<std::int8_t>(from),
                                                     .to = static_cast<std::int8_t>(pedal)});
        }
    }
    change([&values](const core::Song& song) { return core::setRollHatPedals(song, values); });
}

void ScoreDocument::nudgeHatOpenings(int by) {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    std::vector<std::pair<core::RollNoteRef, int>> updates;
    for (const core::RollNoteRef& ref : resolveRollTargets()) {
        if (const int pedal = core::hatPedalOf(*core::noteAt(document_->song(), ref)); pedal >= 0) {
            updates.emplace_back(ref, core::clampVelocity(hatOpeningFrom(pedal) + by));
        }
    }
    setRollHatOpenings(updates, true);
}

template <typename Transform>
void ScoreDocument::transformSelectedVelocities(const std::string& commandName,
                                                Transform&& transform) {
    bool fromCaret = false;
    const std::vector<core::RollNoteRef> targets = resolveRollTargets(&fromCaret);
    if (targets.empty()) {
        if (fromCaret) {
            emit editFailed(refusalText(core::Refusal::NothingAtCaret));
        }
        return;
    }
    const core::Song& song = document_->song();
    const bool seqCurrent = sequence_ && states_.follows(SongStates::Follower::Sequence);
    const std::vector<int> origVels =
        resolveEffectiveVelocities(song, sequence_.get(), seqCurrent, targets);
    std::vector<std::pair<core::RollNoteRef, int>> updates;
    updates.reserve(targets.size());
    bool anyVelocityChanged = false;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const int nextVel = transform(origVels[i]);
        if (nextVel != origVels[i]) {
            anyVelocityChanged = true;
        }
        updates.emplace_back(targets[i], nextVel);
    }
    if (!anyVelocityChanged) {
        return;
    }
    setRollVelocities(updates, commandName, false);
}

void ScoreDocument::scaleSelectedVelocities(double percent) {
    if (!document_ || !hasCaret(document_->song()) || !std::isfinite(percent) || !(percent > 0.0) ||
        std::abs(percent - 100.0) < 1e-6) {
        return;
    }
    const double factor = percent / 100.0;
    transformSelectedVelocities("Scale velocities",
                                [factor](int vel) noexcept { return scaledVelocity(vel, factor); });
}

void ScoreDocument::offsetSelectedVelocities(int delta) {
    if (!document_ || !hasCaret(document_->song()) || delta == 0) {
        return;
    }
    transformSelectedVelocities("Offset velocities",
                                [delta](int vel) noexcept { return offsetVelocity(vel, delta); });
}

void ScoreDocument::applyRollVelocities(std::span<const std::pair<core::RollNoteRef, int>> updates,
                                        const QString& editName) {
    if (document_ && !updates.empty()) {
        setRollVelocities(updates, editName.toStdString(), false);
    }
}

void ScoreDocument::drawVelocityLine(std::span<const std::pair<core::RollNoteRef, int>> updates,
                                     int rise) {
    if (!document_ || updates.empty()) {
        return;
    }
    constexpr std::string_view kName = "Draw velocity line";
    constexpr int kLevel = 13; // a tenth of the way is no crescendo yet
    const core::Hairpin hairpin = rise >= kLevel    ? core::Hairpin::Crescendo
                                  : rise <= -kLevel ? core::Hairpin::Diminuendo
                                                    : core::Hairpin::None;
    // Written once, under the voice of the first note: from each note to the
    // next, but where the song jumps over others.
    const core::RollNoteRef first = updates.front().first;
    const auto struckBetween = [&](std::size_t from, std::size_t to) {
        const core::Staff& staff = document_->song().track(first.track).staff(first.staff);
        return std::ranges::any_of(
            std::views::iota(from + 1, std::max(from + 1, to)), [&](std::size_t m) {
                const auto& beats = staff.measure(m).voices[first.voice].beats;
                return std::ranges::any_of(beats, [](const core::Beat& beat) {
                    return std::ranges::any_of(beat.notes, [](const core::Note& note) {
                        return !note.effects.tiedFromPrevious;
                    });
                });
            });
    };
    std::vector<std::pair<core::RollNoteRef, core::RollNoteRef>> runs;
    for (const auto& [ref, velocity] : updates) {
        if (ref.track != first.track || ref.staff != first.staff || ref.voice != first.voice) {
            continue;
        }
        if (runs.empty() || ref < runs.back().second ||
            struckBetween(runs.back().second.measure, ref.measure)) {
            runs.emplace_back(ref, ref);
        } else {
            runs.back().second = ref;
        }
    }
    const bool oneBeat = std::ranges::all_of(runs, [&first](const auto& run) {
        return run.first.measure == first.measure && run.second.measure == first.measure &&
               run.first.beat == first.beat && run.second.beat == first.beat;
    });
    const auto values = asVelocities(updates);
    change(
        [&](const core::Song& song) {
            core::Entry entry = core::setRollNoteVelocities(song, values, kName);
            if (entry.refused || oneBeat) {
                return entry;
            }
            core::Song working = song;
            if (entry.command) {
                entry.command->apply(working);
            }
            core::Staff& staff = working.track(first.track).staff(first.staff);
            for (const auto& [start, end] : runs) {
                for (std::size_t m = start.measure; m <= end.measure; ++m) {
                    const auto& written = std::as_const(staff).measure(m).voices[first.voice].beats;
                    const std::size_t from = m == start.measure ? start.beat : 0;
                    const std::size_t to =
                        m == end.measure ? std::min(end.beat + 1, written.size()) : written.size();
                    for (std::size_t b = from; b < to; ++b) {
                        if (written[b].effects.hairpin != hairpin) {
                            staff.measure(m).voices[first.voice].beats[b].effects.hairpin = hairpin;
                        }
                    }
                }
            }
            entry.command = core::replaceMeasures(song, working, kName);
            return entry;
        },
        false);
}

void ScoreDocument::resetSelectedVelocities() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    if (!hasSelection()) {
        resetRollNoteVelocities(resolveRollTargets());
        return;
    }
    resetSelectedMeasures(
        "Change note velocity",
        [](const core::NoteEffects& effects) { return effects.velocity.isCustom(); },
        [](core::NoteEffects& effects) { effects.velocity = {}; });
}

void ScoreDocument::resetNoteVelocityAt(int track, int staff, int measure, int voice, int beat,
                                        int noteIndex) {
    if (!document_) {
        return;
    }
    if (const std::optional<core::RollNoteRef> target =
            writtenPlace(document_->song(), track, staff, measure, voice, beat, noteIndex)) {
        resetRollNoteVelocities(notesEditedWith(*target));
    }
}

bool ScoreDocument::hasCustomSelectedTiming() const {
    if (!document_ || !hasCaret(document_->song())) {
        return false;
    }
    if (hasSelection()) {
        return inSelectedMeasures([](std::size_t, std::size_t, const core::Measure& measure) {
            return anyEffects(measure, [](const core::NoteEffects& effects) {
                return effects.timing.isCustom();
            });
        });
    }
    const core::Song& song = document_->song();
    return std::ranges::any_of(resolveRollTargets(), [&song](const core::RollNoteRef& ref) {
        return noteHasCustomTiming(song, ref);
    });
}

std::vector<int>
ScoreDocument::effectivePlayedLengthTicks(std::span<const core::RollNoteRef> refs) const {
    std::vector<int> out;
    if (!document_) {
        return out;
    }
    const bool current = sequence_ && states_.follows(SongStates::Follower::Sequence);
    out.reserve(refs.size());
    for (const PlayedAs& note :
         playedAs(document_->song(), current ? sequence_.get() : nullptr, refs)) {
        out.push_back(note.lengthTicks);
    }
    return out;
}

void ScoreDocument::applyRollTimings(
    std::span<const std::pair<core::RollNoteRef, core::NoteTiming>> updates,
    const QString& editName) {
    if (document_ && !updates.empty()) {
        change(
            [&](const core::Song& song) {
                return core::setRollNoteTimings(song, updates, editName.toStdString());
            },
            false);
    }
}

void ScoreDocument::resetRollNoteTimings(std::span<const core::RollNoteRef> refs) {
    std::vector<std::pair<core::RollNoteRef, core::NoteTiming>> values;
    values.reserve(refs.size());
    for (const core::RollNoteRef& ref : refs) {
        values.emplace_back(ref, core::NoteTiming{});
    }
    change([&values](const core::Song& song) {
        return core::setRollNoteTimings(song, values, "Reset played timing to notation");
    });
}

void ScoreDocument::resetSelectedTiming() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    if (!hasSelection()) {
        resetRollNoteTimings(resolveRollTargets());
        return;
    }
    resetSelectedMeasures(
        "Reset played timing to notation",
        [](const core::NoteEffects& effects) { return effects.timing.isCustom(); },
        [](core::NoteEffects& effects) { effects.timing = {}; });
}

void ScoreDocument::quantizePlayedStarts(int gridNum, int gridDen, double strength, double swing) {
    if (!document_ || !hasCaret(document_->song()) || gridNum <= 0 || gridDen <= 0 ||
        !std::isfinite(strength) || !std::isfinite(swing)) {
        return;
    }
    const core::QuantizeOptions options{
        .grid = core::Fraction(gridNum, gridDen),
        .strength = std::clamp(strength, 0.0, 1.0),
        .swing = std::clamp(swing, 0.0, 1.0),
    };
    applyToRollTargets(
        [&options](const core::Song& song, std::span<const core::RollNoteRef> targets) {
            return core::quantizePlayedStarts(song, targets, options);
        });
}

void ScoreDocument::humanizeSelectedNotes(double amount, quint64 seed) {
    if (!document_ || !hasCaret(document_->song()) || !std::isfinite(amount)) {
        return;
    }
    const double clampedAmount = std::clamp(amount, 0.0, 1.0);
    applyToRollTargets([this, clampedAmount, seed](const core::Song& song,
                                                   std::span<const core::RollNoteRef> targets) {
        if (clampedAmount == 0.0) {
            return core::Entry{};
        }
        const std::uint64_t effectiveSeed =
            seed != 0 ? static_cast<std::uint64_t>(seed) : humanizeSeed_++;
        return core::humanizeRollNotes(
            song, targets, core::HumanizeOptions{.amount = clampedAmount, .seed = effectiveSeed});
    });
}

void ScoreDocument::shiftRollString(bool up) {
    if (!document_) {
        return;
    }
    const std::optional<core::RollNoteRef> focused = resolveRollFocusRef();
    if (!focused) {
        emit editFailed(refusalText(core::Refusal::NothingAtCaret));
        return;
    }
    editNotesWith(*focused, [up](const core::Song& in, std::span<const core::RollNoteRef> notes) {
        return core::shiftNotesToString(in, notes, up ? -1 : 1);
    });
}

void ScoreDocument::moveRollSelectionTime(int steps, int stepNum, int stepDen) {
    const std::optional<core::RollNoteRef> focused = resolveRollFocusRef();
    if (steps == 0 || !focused) {
        return;
    }
    const core::Fraction step = (stepNum > 0 && stepDen > 0)
                                    ? core::Fraction(stepNum, stepDen)
                                    : core::Duration(rollLastDuration_.value()).length();
    editNotesWith(*focused, [&](const core::Song& in, std::span<const core::RollNoteRef> notes) {
        return core::moveNotes(in, notes, core::Fraction(steps) * step, 0);
    });
}

namespace {
core::Fraction steppedLength(core::Fraction origLen, int steps, int stepNum, int stepDen) {
    if (stepNum <= 0 || stepDen <= 0) {
        return core::steppedLength(origLen, steps);
    }
    core::Fraction targetLen = origLen + core::Fraction(steps) * core::Fraction(stepNum, stepDen);
    if (!(targetLen > core::Fraction{})) {
        targetLen = origLen;
        for (int s = 0; s < -steps; ++s) {
            targetLen = targetLen / core::Fraction(2);
        }
    }
    // Down to a 64th; a note already shorter stays as it is.
    return std::max(std::min(core::Fraction(1, 64), origLen), targetLen);
}
} // namespace

QVariantMap ScoreDocument::selectedNotePreview() const {
    if (!document_ || rollSelectionCount() != 1) {
        return {};
    }
    const auto& song = document_->song();
    const auto& ref = rollSelection().front();
    const auto* note = core::noteAt(song, ref);
    if (!note) {
        return {};
    }
    const auto length = rollNoteChainLength(song, ref);
    const auto showLength = [](core::Fraction value) {
        return QStringLiteral("%1/%2").arg(value.numerator()).arg(value.denominator());
    };
    const auto key = note->pitch.midiNumber();
    // As transposeSelection() would write it: that edit, tried on a copy of the
    // song (which shares its measures, ADR-0051). Empty where it is refused.
    const auto moved = [&song, &ref](int semitones) {
        if (song.track(ref.track).staff(ref.staff).clef() == core::Clef::Percussion) {
            return QString{};
        }
        core::NoteGroupEdit edit =
            core::moveNotes(song, std::span(&ref, 1), {}, semitones, core::edit_names::kTranspose);
        if (!edit.command) {
            return QString{};
        }
        core::Song after = song;
        edit.command->apply(after);
        return pitchText(core::noteAt(after, edit.notes.front().ref)->pitch);
    };
    const bool current = sequence_ && states_.follows(SongStates::Follower::Sequence);
    const int velocity =
        playedAs(song, current ? sequence_.get() : nullptr, std::span(&ref, 1)).front().velocity;
    // What the sheet's buttons take off or put on: those of the whole chord on
    // a staff without strings, as an effect goes on it.
    const core::Caret place = core::caretOn(song, ref);
    const auto has = [&](core::NoteEffect effect) {
        return core::hasEffectAtCaret(song, place, effect);
    };
    return {{QStringLiteral("pitch"), pitchText(note->pitch)},
            {QStringLiteral("midi"), key},
            {QStringLiteral("pitchUp"), moved(1)},
            {QStringLiteral("pitchDown"), moved(-1)},
            {QStringLiteral("length"), showLength(length)},
            {QStringLiteral("lengthUp"), showLength(core::steppedLength(length, 1))},
            {QStringLiteral("lengthDown"), showLength(core::steppedLength(length, -1))},
            {QStringLiteral("velocity"), velocity},
            {QStringLiteral("velocityUp"), offsetVelocity(velocity, 10)},
            {QStringLiteral("velocityDown"), offsetVelocity(velocity, -10)},
            {QStringLiteral("accent"), has(core::NoteEffect::Accent)},
            {QStringLiteral("staccato"), has(core::NoteEffect::Staccato)},
            {QStringLiteral("vibrato"), has(core::NoteEffect::Vibrato)},
            {QStringLiteral("dynamic"), static_cast<int>(note->effects.dynamic)}};
}

void ScoreDocument::resizeRollSelectionBy(int steps, int stepNum, int stepDen) {
    if (steps == 0 || !document_ || !hasCaret(document_->song())) {
        return;
    }
    const std::optional<core::RollNoteRef> anchor = resolveRollFocusRef();
    if (!anchor) {
        return;
    }
    if (core::noteAt(document_->song(), *anchor) == nullptr) {
        return;
    }
    // Each note chosen steps from its own length, so that a short one beside a
    // long one is not cut to a 64th.
    const auto stepped = [&](const core::Fraction& length) {
        return steppedLength(length, steps, stepNum, stepDen);
    };
    const bool done = editNotesWith(
        *anchor, [&stepped](const core::Song& in, std::span<const core::RollNoteRef> notes) {
            return core::resizeNotesEach(in, notes, stepped);
        });
    if (done) {
        keepRollLength();
    }
}

void ScoreDocument::navigateRollNote(int direction, bool extendSelection) {
    if (!document_ || !hasCaret(document_->song()) || direction < 0 || direction > 3) {
        return;
    }
    int deltaTime = 0;
    int deltaPitch = 0;
    switch (static_cast<RollDirection>(direction)) {
    case RollDirection::Left:
        deltaTime = -1;
        break;
    case RollDirection::Right:
        deltaTime = 1;
        break;
    case RollDirection::Up:
        deltaPitch = 1;
        break;
    case RollDirection::Down:
        deltaPitch = -1;
        break;
    }
    const core::Song& song = document_->song();
    const core::Caret& c = session_.caret();
    const core::RollNoteRef fallback{
        .track = c.track,
        .staff = c.staff,
        .measure = (c.track < song.trackCount() && c.staff < song.track(c.track).staffCount() &&
                    c.measure < song.track(c.track).staff(c.staff).measureCount())
                       ? core::repeatSource(song, song.track(c.track).staff(c.staff), c.measure)
                       : c.measure,
        .voice = c.voice,
        .beat = c.beat,
        .note = 0};
    const core::RollNoteRef current = resolveRollFocusRef().value_or(fallback);
    const std::optional<core::RollNoteRef> next =
        notesLaneNavigate(song, current, deltaTime, deltaPitch);
    if (!next) {
        return;
    }
    if (core::noteAt(song, *next) != nullptr) {
        rollLastDuration_ = durationAt(song, *next);
    }
    if (extendSelection) {
        const core::RollNoteRef anchor = session_.anchorNote().value_or(current);
        setRollSelection(notesBetween(song, anchor, *next), *next, anchor);
    } else {
        setRollSelection({*next}, *next);
    }
}

void ScoreDocument::copy() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    const core::EditSession::Measures copied = session_.copy(song, visibleTrackIndices(song));
    emit clipboardChanged();
    emit notice(copied.count == 1
                    ? tr("Copied measure %1.").arg(copied.first + 1)
                    : tr("Copied measures %1-%2.").arg(copied.first + 1).arg(copied.last() + 1));
}

void ScoreDocument::copyNotes(bool cut) {
    const std::optional<core::RollNoteRef> focused = resolveRollFocusRef();
    if (!focused) {
        return;
    }
    std::optional<core::NoteClip> clip =
        core::clipNotes(document_->song(), notesEditedWith(*focused));
    if (!clip) {
        return;
    }
    const auto count = static_cast<int>(clip->notes.size());
    core::RollPlace next = clip->start;
    if (cut) {
        removeRollSelection();
    } else {
        next.offset += clip->length;
    }
    core::Clipboard& clipboard = *session_.clipboard();
    clipboard.hold(std::make_shared<const core::NoteClip>(*std::move(clip)));
    notesNext_ = NotesNext{.copy = clipboard.revision(), .place = next, .caret = session_.caret()};
    emit clipboardChanged();
    emit notice(tr("%n note(s) copied.", nullptr, count));
}

void ScoreDocument::pasteNotes(std::optional<core::RollPlace> at) {
    // Held while it is pasted, whatever else is copied meanwhile.
    const std::shared_ptr<const core::NoteClip> clip = session_.clipboard()->notes();
    if (!document_ || !clip || !hasCaret(document_->song())) {
        return;
    }
    const std::uint64_t copied = session_.clipboard()->revision();
    const core::Song& song = document_->song();
    const core::Caret& caret = session_.caret();
    if (!at && notesNext_ && notesNext_->copy == copied && caret == notesNext_->caret) {
        at = notesNext_->place;
    } else if (!at) {
        at = core::RollPlace{.track = caret.track,
                             .staff = caret.staff,
                             .measure = caret.measure,
                             .voice = caret.voice};
        const std::vector<core::Beat>& beats = song.track(caret.track)
                                                   .staff(caret.staff)
                                                   .measure(caret.measure)
                                                   .voices[caret.voice]
                                                   .beats;
        for (const core::Beat& beat : beats | std::views::take(caret.beat)) {
            at->offset += beat.duration.length();
        }
    }
    endTyping();
    core::NoteGroupEdit edit;
    try {
        edit = core::pasteNotes(song, *clip, *at);
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
        return;
    }
    if (edit.refused == core::Refusal::NothingAtCaret) {
        emit editFailed(tr("Those notes do not fit this track."));
    } else if (takeNotes(std::move(edit))) {
        at->offset += clip->length;
        const int before = notesNext_ && notesNext_->copy == copied ? notesNext_->pastes : 0;
        notesNext_ = NotesNext{
            .copy = copied, .place = *at, .caret = session_.caret(), .pastes = before + 1};
    }
}

void ScoreDocument::shareClipboard(std::shared_ptr<core::Clipboard> clipboard) {
    session_.shareClipboard(std::move(clipboard));
    emit clipboardChanged();
}

void ScoreDocument::paste(bool insert) {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    if (!session_.canPaste()) {
        emit editFailed(tr("Copy some measures first."));
        return;
    }
    const bool hadRoll = hasRollSelection();
    bool changed = false;
    try {
        // Beside a track shown alone the others are not hidden: several tracks
        // copied go to those they came from (ADR-0036).
        changed =
            session_.paste(*document_, insert ? core::PasteMode::Insert : core::PasteMode::Replace,
                           track_ == kAllTracks ? visibleTrackIndices(document_->song())
                                                : std::vector<std::size_t>{});
        if (!changed) {
            refuse(tr("The tracks those measures go to are not in view."));
            return;
        }
    } catch (const std::out_of_range&) {
        emit editFailed(tr("The song has fewer tracks than were copied."));
        return;
    } catch (const core::UnplayableNote& error) {
        emit editFailed(failureText(error)); // which note fits no string there
        return;
    } catch (const std::invalid_argument&) {
        emit editFailed(tr("Those measures do not fit this track."));
        return;
    } catch (const std::length_error&) {
        emit editFailed(tr("The song cannot hold more measures."));
        return;
    } catch (const std::exception& error) {
        emit editFailed(failureText(error));
    }
    showEdit(changed);
    if (hadRoll) {
        selectionMoved();
    }
}

QString ScoreDocument::drumPitchText() {
    return tr("Percussion has no pitch to change. Choose another piece of the kit.");
}

void ScoreDocument::transposeSelection(int semitones) {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    if (hasRollSelection()) {
        const std::optional<core::RollNoteRef> focused = resolveRollFocusRef();
        if (!focused || semitones == 0) {
            return;
        }
        // Percussion never moves (ADR-0026): the drums chosen stay as they are,
        // and chosen.
        const auto drum = [&song = document_->song()](const core::RollNoteRef& note) {
            return song.track(note.track).staff(note.staff).clef() == core::Clef::Percussion;
        };
        if (std::ranges::all_of(notesEditedWith(*focused), drum)) {
            refuse(drumPitchText());
            return;
        }
        editNotesWith(*focused, [semitones, &drum](const core::Song& in,
                                                   std::span<const core::RollNoteRef> notes) {
            std::vector<core::RollNoteRef> pitched;
            std::vector<core::PlacedNote> still;
            for (const core::RollNoteRef& note : notes) {
                if (drum(note)) {
                    still.push_back({.ref = note,
                                     .string = core::caretOn(in, note).string,
                                     .key = core::noteAt(in, note)->pitch.midiNumber()});
                } else {
                    pitched.push_back(note);
                }
            }
            core::NoteGroupEdit edit =
                core::moveNotes(in, pitched, {}, semitones, core::edit_names::kTranspose);
            if (!edit.refused) {
                edit.notes.insert(edit.notes.end(), still.begin(), still.end());
            }
            return edit;
        });
        return;
    }
    const core::Song& song = document_->song();
    const std::vector<std::size_t> tracks = visibleTrackIndices(song);
    if (std::ranges::all_of(tracks, [&song](std::size_t t) {
            return song.track(t).instrument().kind == core::InstrumentKind::Percussion;
        })) {
        refuse(drumPitchText());
        return;
    }
    try {
        if (session_.transpose(*document_, semitones, tracks)) {
            edited();
        }
    } catch (const std::exception&) {
        emit editFailed(onStrings(document_->song(), session_.caret())
                            ? tr("A note would leave the range or the neck.")
                            : tr("A note would leave the range."));
    }
}

void LowerLanes::syncWithDocument(QObject* document) {
    auto* score = qobject_cast<ScoreDocument*>(document);
    if (score == nullptr) {
        syncWithSong(nullptr, -1);
        return;
    }
    syncWithSong(score->editedSong(), score->caretTrack());
}

} // namespace ghostnote::app

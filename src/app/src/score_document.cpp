// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_document.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/measure_batch.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/core/piano_roll.hpp>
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
#include "general_midi.hpp"
#include "instrument_catalogue.hpp"
#include "lower_panel.hpp"
#include "mix_changes.hpp"
#include "mix_lane.hpp"
#include "score_common.hpp"
#include "score_style.hpp"
#include "score_style_settings.hpp"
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
#include <optional>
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
    /// How each track of the song showed, by index (ADR-0418).
    std::vector<notation::TrackView> views;
    /// How each track draws rhythm on tablature, by index (SE-21).
    std::vector<notation::TabRhythm> tabRhythms;
    bool continuous = false; ///< the pages are strips of one endless page
    /// How the symbols were drawn (ADR-0476).
    notation::SymbolDrawings drawings;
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

// How each track of `song` shows when it opens (ADR-0418): notation above
// tablature for a track with a tuning, notation for the others.
std::vector<notation::TrackView> openingViews(const core::Song& song) {
    std::vector<notation::TrackView> views(song.trackCount(), notation::TrackView::Standard);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        if (hasTablatureTrack(song, t)) {
            views[t] = notation::TrackView::Both;
        }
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
                   const notation::SymbolDrawings& drawings, LayoutMemories& memories,
                   std::vector<std::size_t> hiddenTracks = {}) {
    ScoreLayout result;
    result.song = song;
    result.track = track;
    result.views = views;
    result.tabRhythms = tabRhythms;
    result.continuous = continuous;
    result.drawings = drawings;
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
                                    .drawings = drawings},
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
                       const notation::SymbolDrawings& drawings, LayoutMemories& memories) {
    ScoreLayout result;
    result.source = source;
    try {
        if (!opened) {
            result.error = qstring(opened.error().message);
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
                        drawings, memories);
        result.source = source;
        result.opened = true;
        result.sequence = std::move(sequence);
        for (const std::string& warning : opened->warnings) {
            result.warnings.append(qstring(warning));
        }
    } catch (const std::exception& error) {
        result.error = qstring(error.what());
    }
    return result;
}

// Opens `file` and lays out its first track (layOutRead()).
ScoreLayout openAndLayOut(const QUrl& file, audio::SequenceOptions practice, bool continuous,
                          const notation::SymbolDrawings& drawings, LayoutMemories& memories) {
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
                                                continuous, drawings, memories);
                result.text = std::move(text);
                return result;
            }
        }
        return layOutRead(io::openFile(std::filesystem::path(local.toStdU16String())), file,
                          practice, continuous, drawings, memories);
    } catch (const std::exception& error) {
        ScoreLayout result;
        result.source = file;
        result.error = qstring(error.what());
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

// "6 strings · E A D G B E", "Percussion", "2 staves".
QString trackDetail(const core::Track& track) {
    const core::Staff& staff = track.staff(0);
    if (staff.tuning()) {
        constexpr std::string_view kLetters = "CDEFGAB";
        QStringList names;
        for (int string = staff.tuning()->stringCount(); string >= 1; --string) {
            const core::Pitch open = staff.tuning()->openString(string);
            QString name(QChar::fromLatin1(kLetters[static_cast<std::size_t>(open.step())]));
            for (int i = 0; i < open.alter(); ++i) {
                name += QChar(0x266F);
            }
            for (int i = 0; i > open.alter(); --i) {
                name += QChar(0x266D);
            }
            names << name;
        }
        QString detail = QCoreApplication::translate("ghostnote::app::ScoreDocument", "%n strings",
                                                     "", staff.tuning()->stringCount()) +
                         QStringLiteral(" · ") + names.join(QLatin1Char(' '));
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

const core::Note* rollNoteAt(const core::Song& song, const core::RollNoteRef& ref) noexcept {
    if (ref.track >= song.trackCount() || ref.voice >= core::Measure::kMaxVoices) {
        return nullptr;
    }
    const core::Track& track = song.track(ref.track);
    if (ref.staff >= track.staffCount()) {
        return nullptr;
    }
    const core::Staff& staff = track.staff(ref.staff);
    if (ref.measure >= staff.measureCount()) {
        return nullptr;
    }
    const core::Voice& voice = staff.measure(ref.measure).voices[ref.voice];
    if (ref.beat >= voice.beats.size()) {
        return nullptr;
    }
    const core::Beat& beat = voice.beats[ref.beat];
    if (ref.note >= beat.notes.size()) {
        return nullptr;
    }
    return &beat.notes[ref.note];
}

int rollNoteString(const core::Song& song, const core::RollNoteRef& ref) noexcept {
    const core::Note* note = rollNoteAt(song, ref);
    if (note == nullptr) {
        return 1;
    }
    const core::Staff& staff = song.track(ref.track).staff(ref.staff);
    if (note->position) {
        return note->position->string;
    }
    if (staff.clef() == core::Clef::Percussion) {
        const int midi = note->pitch.midiNumber();
        const auto pieces = core::drumPieces();
        const auto found = std::ranges::find(pieces, midi, &core::DrumPiece::key);
        if (found != pieces.end()) {
            return static_cast<int>(found - pieces.begin()) + 1;
        }
    }
    return 1;
}

std::optional<core::RollNoteRef> findNoteAtOffset(const core::Song& song, std::size_t track,
                                                  std::size_t staff, std::size_t measure,
                                                  std::size_t voice, const core::Fraction& offset,
                                                  int midiKey, int preferredString) noexcept {
    if (track >= song.trackCount() || voice >= core::Measure::kMaxVoices) {
        return std::nullopt;
    }
    const core::Track& tr = song.track(track);
    if (staff >= tr.staffCount()) {
        return std::nullopt;
    }
    const core::Staff& st = tr.staff(staff);
    if (measure >= st.measureCount()) {
        return std::nullopt;
    }
    const core::Voice& vo = st.measure(measure).voices[voice];
    core::Fraction cursor{};
    for (std::size_t b = 0; b < vo.beats.size(); ++b) {
        const core::Beat& beat = vo.beats[b];
        if (cursor == offset) {
            std::optional<std::size_t> pitchMatch;
            for (std::size_t n = 0; n < beat.notes.size(); ++n) {
                const core::Note& note = beat.notes[n];
                if (note.pitch.midiNumber() != midiKey) {
                    continue;
                }
                if (preferredString > 0 && note.position &&
                    note.position->string == preferredString) {
                    return core::RollNoteRef{.track = track,
                                             .staff = staff,
                                             .measure = measure,
                                             .voice = voice,
                                             .beat = b,
                                             .note = n};
                }
                if (!pitchMatch) {
                    pitchMatch = n;
                }
            }
            if (pitchMatch) {
                return core::RollNoteRef{.track = track,
                                         .staff = staff,
                                         .measure = measure,
                                         .voice = voice,
                                         .beat = b,
                                         .note = *pitchMatch};
            }
            return std::nullopt;
        }
        if (cursor > offset) {
            break;
        }
        cursor += beat.duration.length();
    }
    return std::nullopt;
}

core::Fraction rollBeatOffset(const core::Song& song, const core::RollNoteRef& ref) noexcept {
    if (ref.track >= song.trackCount() || ref.voice >= core::Measure::kMaxVoices) {
        return {};
    }
    const core::Track& tr = song.track(ref.track);
    if (ref.staff >= tr.staffCount()) {
        return {};
    }
    const core::Staff& st = tr.staff(ref.staff);
    if (ref.measure >= st.measureCount()) {
        return {};
    }
    const core::Voice& vo = st.measure(ref.measure).voices[ref.voice];
    return ref.beat < vo.beats.size() ? vo.startOf(ref.beat) : core::Fraction{};
}

core::Fraction songWrittenOffset(const core::Song& song, std::size_t measure,
                                 const core::Fraction& offset) noexcept {
    core::Fraction total;
    const std::size_t limit = std::min(measure, song.measureCount());
    for (std::size_t m = 0; m < limit; ++m) {
        total += song.measureHeader(m).timeSignature.measureLength();
    }
    return total + offset;
}

std::optional<std::pair<std::size_t, core::Fraction>>
writtenOffsetToMeasure(const core::Song& song, const core::Fraction& absOffset) noexcept {
    if (absOffset < core::Fraction{}) {
        return std::nullopt;
    }
    core::Fraction cursor{};
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const core::Fraction len = song.measureHeader(m).timeSignature.measureLength();
        if (absOffset < cursor + len) {
            return std::pair{m, absOffset - cursor};
        }
        cursor += len;
    }
    return std::nullopt;
}

// How long the note at `ref` and the notes tied on to it are written
// (core::TieChains, ADR-0394); 0 when there is no note there.
core::Fraction rollNoteChainLength(const core::Song& song, const core::RollNoteRef& ref) {
    if (rollNoteAt(song, ref) == nullptr) {
        return {};
    }
    return core::TieChains(song, song.track(ref.track).staff(ref.staff), ref.voice)
        .lengthFrom({.measure = ref.measure, .beat = ref.beat, .note = ref.note});
}

void sortAndUniqueRollNotes(std::vector<core::RollNoteRef>& notes) {
    const auto tupleOf = [](const core::RollNoteRef& r) noexcept {
        return std::tie(r.track, r.staff, r.measure, r.voice, r.beat, r.note);
    };
    std::ranges::sort(notes, [&](const core::RollNoteRef& a, const core::RollNoteRef& b) noexcept {
        return tupleOf(a) < tupleOf(b);
    });
    const auto dup = std::ranges::unique(notes);
    notes.erase(dup.begin(), dup.end());
}

std::pair<std::size_t, std::size_t>
rollMeasureSpan(std::span<const core::RollNoteRef> notes) noexcept {
    std::size_t first = notes.front().measure;
    std::size_t last = notes.front().measure;
    for (const core::RollNoteRef& r : notes) {
        first = std::min(first, r.measure);
        last = std::max(last, r.measure);
    }
    return {first, last};
}

int writtenNoteVelocity(const core::Note& note) noexcept {
    if (note.effects.velocity.mode == core::VelocityMode::Value) {
        return core::clampVelocity(note.effects.velocity.value);
    }
    int vel = core::dynamicVelocity(note.effects.dynamic);
    constexpr int kDynamicStep = 16;
    if (note.effects.accent == core::Accent::Accent) {
        vel += kDynamicStep;
    } else if (note.effects.accent == core::Accent::Marcato) {
        vel += 2 * kDynamicStep;
    }
    if (note.effects.ghost) {
        vel -= 2 * kDynamicStep;
    }
    vel = core::clampVelocity(vel);
    if (note.effects.velocity.mode == core::VelocityMode::Offset) {
        vel = core::clampVelocity(vel + note.effects.velocity.value);
    }
    return vel;
}

int effectiveVelocityOf(const core::Song& song, const audio::Sequence* seq, bool seqCurrent,
                        const core::RollNoteRef& ref) noexcept {
    if (seq != nullptr && seqCurrent) {
        for (const audio::PlayedNote& pn : seq->notes()) {
            if (pn.grace == 0 && pn.track == ref.track && pn.staff == ref.staff &&
                pn.measure == ref.measure && pn.voice == ref.voice && pn.beat == ref.beat &&
                pn.note == ref.note) {
                return core::clampVelocity(pn.velocity);
            }
        }
    }
    const core::Note* note = rollNoteAt(song, ref);
    return note != nullptr ? writtenNoteVelocity(*note) : core::dynamicVelocity(core::Dynamic::MF);
}

std::vector<int> resolveEffectiveVelocities(const core::Song& song, const audio::Sequence* seq,
                                            bool seqCurrent,
                                            std::span<const core::RollNoteRef> refs) {
    std::vector<int> out;
    out.reserve(refs.size());
    for (const core::RollNoteRef& ref : refs) {
        const core::Note* note = rollNoteAt(song, ref);
        out.push_back(note != nullptr ? writtenNoteVelocity(*note)
                                      : core::dynamicVelocity(core::Dynamic::MF));
    }
    if (seq == nullptr || !seqCurrent || refs.empty()) {
        return out;
    }

    struct RefIndex {
        core::RollNoteRef ref{};
        std::size_t index = 0;
    };
    const auto refTuple = [](const core::RollNoteRef& r) noexcept {
        return std::tie(r.track, r.staff, r.measure, r.voice, r.beat, r.note);
    };
    std::vector<RefIndex> sorted;
    sorted.reserve(refs.size());
    for (std::size_t i = 0; i < refs.size(); ++i) {
        sorted.push_back({.ref = refs[i], .index = i});
    }
    std::ranges::sort(sorted, [&](const RefIndex& a, const RefIndex& b) noexcept {
        return refTuple(a.ref) < refTuple(b.ref);
    });
    std::vector<bool> fromSequence(refs.size(), false);
    for (const audio::PlayedNote& pn : seq->notes()) {
        if (pn.grace != 0) {
            continue;
        }
        const core::RollNoteRef key{.track = pn.track,
                                    .staff = pn.staff,
                                    .measure = pn.measure,
                                    .voice = pn.voice,
                                    .beat = pn.beat,
                                    .note = pn.note};
        auto it = std::ranges::lower_bound(
            sorted, refTuple(key), std::less<>{},
            [&](const RefIndex& entry) noexcept { return refTuple(entry.ref); });
        while (it != sorted.end() && it->ref == key) {
            if (!fromSequence[it->index]) {
                out[it->index] = core::clampVelocity(pn.velocity);
                fromSequence[it->index] = true;
            }
            ++it;
        }
    }
    return out;
}

core::RollNoteRef findRollAttackRef(const core::Song& song, const core::RollNoteRef& ref) {
    if (ref.track >= song.trackCount() || ref.voice >= core::Measure::kMaxVoices) {
        return ref;
    }
    const core::Track& track = song.track(ref.track);
    if (ref.staff >= track.staffCount()) {
        return ref;
    }
    const core::Staff& staff = track.staff(ref.staff);
    if (ref.measure >= staff.measureCount()) {
        return ref;
    }
    core::RollNoteRef headRef = ref;
    headRef.measure = core::repeatSource(song, staff, ref.measure);
    if (headRef.measure >= staff.measureCount()) {
        return ref;
    }
    const core::Voice& startVoice = staff.measure(headRef.measure).voices[headRef.voice];
    if (headRef.beat >= startVoice.beats.size() ||
        headRef.note >= startVoice.beats[headRef.beat].notes.size()) {
        return ref;
    }
    // The head of its tie chain as written (ADR-0394): the note struck.
    const core::TiePlace head =
        core::TieChains(song, staff, headRef.voice)
            .head({.measure = headRef.measure, .beat = headRef.beat, .note = headRef.note});
    headRef.measure = head.measure;
    headRef.beat = head.beat;
    headRef.note = head.note;
    return headRef;
}

bool noteHasCustomTiming(const core::Song& song, const core::RollNoteRef& ref) noexcept {
    const core::RollNoteRef attack = findRollAttackRef(song, ref);
    const core::Note* note = rollNoteAt(song, attack);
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
    // Tried where the caret was, not where it is.
    connect(this, &ScoreDocument::caretChanged, this, [this] {
        if (tryingOut() && session_.caret() != triedAt_) {
            endTryOut();
        }
    });
    connect(this, &ScoreDocument::songChanged, this, &ScoreDocument::customVelocityChanged);
    connect(this, &ScoreDocument::caretChanged, this, &ScoreDocument::customVelocityChanged);
    connect(this, &ScoreDocument::selectionChanged, this, &ScoreDocument::customVelocityChanged);
    connect(this, &ScoreDocument::songChanged, this, &ScoreDocument::customTimingChanged);
    connect(this, &ScoreDocument::caretChanged, this, &ScoreDocument::customTimingChanged);
    connect(this, &ScoreDocument::selectionChanged, this, &ScoreDocument::customTimingChanged);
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
    if (audioExport_) {
        audioExport_->requestStop();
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
    const bool clearedRoll = clearRollSelectionInternal();
    emit trackChanged();
    emit trackVisibilityChanged();
    if (session_.caret() != before) {
        emit caretChanged();
    }
    if (clearedRoll) {
        selectionMoved();
    }
    relayout();
}

void ScoreDocument::setMultiTrack(bool on) {
    if (!states_.song()) {
        return;
    }
    if (on) {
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

void ScoreDocument::setTrackVisible(int track, bool visible) {
    if (!states_.song() || track < 0 || track >= static_cast<int>(states_.song()->trackCount())) {
        return;
    }
    const auto idx = static_cast<std::size_t>(track);
    const std::size_t count = states_.song()->trackCount();
    const core::Caret before = session_.caret();

    if (track_ >= 0) {
        if (!visible || track == track_ || count < 2) {
            return;
        }
        // Comparing a hidden track from single-track view opens multitrack on those two.
        const auto current = static_cast<std::size_t>(track_);
        lastSingleTrack_ = track_;
        hiddenTracks_.clear();
        for (std::size_t t = 0; t < count; ++t) {
            if (t != current && t != idx) {
                hiddenTracks_.push_back(t);
            }
        }
        track_ = kAllTracks;
        tracksOf_.reset();
        clampCaret();
        emit trackChanged();
        emit trackVisibilityChanged();
        if (session_.caret() != before) {
            emit caretChanged();
        }
        relayout();
        return;
    }

    const bool currentlyVisible = trackVisible(track);
    if (currentlyVisible == visible) {
        return;
    }
    if (!visible) {
        if (visibleTrackCount() <= 1) {
            return;
        }
        hiddenTracks_.push_back(idx);
        std::ranges::sort(hiddenTracks_);
    } else {
        std::erase(hiddenTracks_, idx);
    }
    tracksOf_.reset();
    clampCaret();
    emit trackVisibilityChanged();
    if (session_.caret() != before) {
        emit caretChanged();
    }
    relayout();
}

void ScoreDocument::toggleTrackVisible(int track) {
    setTrackVisible(track, !trackVisible(track));
}

void ScoreDocument::showAllTracks() {
    if (!states_.song()) {
        return;
    }
    if (track_ != kAllTracks) {
        hiddenTracks_.clear();
        setTrack(kAllTracks);
        return;
    }
    if (hiddenTracks_.empty()) {
        return;
    }
    hiddenTracks_.clear();
    tracksOf_.reset();
    clampCaret();
    emit trackVisibilityChanged();
    relayout();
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
    const core::IndexMove& measures = changes.measures;
    const std::size_t count = states_.song()->trackCount();
    const auto follow = [&tracks](int track, bool& landed) {
        return track < 0
                   ? track
                   : static_cast<int>(tracks.followOrNext(static_cast<std::size_t>(track), landed));
    };
    const int shown = follow(track_, trackLanded_);
    bool moved = shown != track_ || tracks.moves();
    track_ = shown;
    lastSingleTrack_ = follow(lastSingleTrack_, lastSingleLanded_);
    // A hidden track removed is hidden no longer; the others follow, and stay
    // inside the song after a move not known.
    std::size_t kept = 0;
    for (const std::size_t hidden : hiddenTracks_) {
        const std::optional<std::size_t> now = tracks.follow(hidden);
        if (now && *now < count) {
            hiddenTracks_[kept++] = *now;
        }
    }
    moved = moved || kept != hiddenTracks_.size();
    hiddenTracks_.resize(kept);
    // Each view follows its track (ADR-0418); a track new to the song shows
    // as it would in a song just opened, unless an initial view was chosen for it.
    std::vector<notation::TrackView> views = openingViews(*states_.song());
    for (std::size_t t = 0; t < trackViews_.size(); ++t) {
        const std::optional<std::size_t> now = tracks.follow(t);
        if (now && *now < count) {
            views[*now] = trackViews_[t];
        }
    }
    if (changes.tracks.kind == core::IndexMove::Kind::Inserted && changes.tracks.count == 1 &&
        changes.tracks.at < count) {
        const std::uint64_t rev = document_ ? document_->revision() : 0;
        if (pendingAddedView_) {
            views[changes.tracks.at] = *pendingAddedView_;
            if (rev != 0) {
                std::erase_if(addedTrackViews_,
                              [rev](const auto& item) { return item.first == rev; });
                addedTrackViews_.emplace_back(rev, *pendingAddedView_);
            }
            pendingAddedView_.reset();
        } else if (rev != 0) {
            const auto found = std::ranges::find(
                addedTrackViews_, rev, &std::pair<std::uint64_t, notation::TrackView>::first);
            if (found != addedTrackViews_.end()) {
                views[changes.tracks.at] = found->second;
            }
        }
    }
    trackViews_ = std::move(views);
    std::vector<notation::TabRhythm> tabRhythms = openingTabRhythms(*states_.song());
    for (std::size_t t = 0; t < trackTabRhythms_.size(); ++t) {
        const std::optional<std::size_t> now = tracks.follow(t);
        if (now && *now < count) {
            tabRhythms[*now] = trackTabRhythms_[t];
        }
    }
    trackTabRhythms_ = std::move(tabRhythms);
    if (count > 0 && hiddenTracks_.size() >= count) {
        hiddenTracks_.clear();
        moved = true;
    }
    const int last = std::max(0, static_cast<int>(count) - 1);
    if (track_ > last) {
        track_ = last;
        moved = true;
    }
    lastSingleTrack_ = std::clamp(lastSingleTrack_, 0, last);

    const bool selected = !rollSelection_.empty() || rollAnchor_ || rollFocus_;
    if (!selected || (!tracks.moves() && !measures.moves())) {
        return moved;
    }
    if (tracks.kind == core::IndexMove::Kind::Unknown ||
        measures.kind == core::IndexMove::Kind::Unknown) {
        clearRollSelectionInternal();
        selectionMoved();
        return moved;
    }
    // A note in a track or measure removed leaves the selection.
    const auto followNote = [&tracks, &measures](core::RollNoteRef& note) {
        const std::optional<std::size_t> track = tracks.follow(note.track);
        const std::optional<std::size_t> measure = measures.follow(note.measure);
        if (!track || !measure) {
            return false;
        }
        note.track = *track;
        note.measure = *measure;
        return true;
    };
    kept = 0;
    for (core::RollNoteRef note : rollSelection_) {
        if (followNote(note)) {
            rollSelection_[kept++] = note;
        }
    }
    rollSelection_.resize(kept);
    for (std::optional<core::RollNoteRef>* note : {&rollAnchor_, &rollFocus_}) {
        if (*note && !followNote(**note)) {
            note->reset();
        }
    }
    selectionMoved();
    return moved;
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
    const auto chosen = notation::SymbolDrawings::parse(drawings.toStdString())
                            .value_or(notation::SymbolDrawings{});
    if (chosen == drawings_) {
        return;
    }
    drawings_ = chosen;
    emit symbolDrawingsChanged();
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
         continuous = continuous_, drawings = drawings_, memories = layoutMemories_] {
            ScoreLayout result = layOutRead(io::importTextTab(*text), QUrl(), practice, continuous,
                                            drawings, *memories);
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
         memories = layoutMemories_] {
            return openAndLayOut(file, practice, continuous, drawings, *memories);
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
         memories = layoutMemories_, hidden = hiddenTracks_] {
            ScoreLayout result = layOut(state.song, track, views, tabRhythms, continuous, drawings,
                                        *memories, std::move(hidden));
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
    // An edit's layout keeps the caret's staff where it was on screen: where
    // its box was is noted before the pages change (placeCaretBox()).
    anchor_.reset();
    if (edit && !reshaped_ && !layout.opened && layout.continuous == showsStrips_ &&
        caretPage_ >= 0 && caretPage_ + 1 < pageTops_.size()) {
        anchor_ = CaretAnchor{.top = pageTops_[caretPage_] + caretRect_.y(),
                              .page = caretPage_,
                              .measure = caretBoxMeasure_};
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
            states_.replace(layout.song, document_->revision());
            ++documentsMade_;
            recordingLocation_.reset();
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
            hiddenTracks_.clear();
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
        if (layout.views != trackViews_) {
            trackViews_ = layout.views;
            viewMoved = true;
        }
        if (layout.tabRhythms != trackTabRhythms_) {
            trackTabRhythms_ = layout.tabRhythms;
            tabRhythmMoved = true;
        }
    }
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
    placeCaretBox();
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
        if (layout.drawings != drawings_) { // chosen while it was read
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

int ScoreDocument::tempo() const {
    return states_.song() ? static_cast<int>(std::lround(states_.song()->tempoAt(0).bpm())) : 120;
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
        QVariantMap row{{QStringLiteral("name"), names[static_cast<qsizetype>(t)]},
                        {QStringLiteral("shortName"), qstring(track.shortName())},
                        {QStringLiteral("program"), program},
                        {QStringLiteral("sound"), soundName(program)},
                        {QStringLiteral("detail"), trackDetail(track)},
                        {QStringLiteral("icon"), trackIcon(track, automatic)},
                        {QStringLiteral("automaticIcon"), automatic},
                        {QStringLiteral("volume"), mix.volume},
                        {QStringLiteral("pan"), mix.pan},
                        {QStringLiteral("mute"), mix.mute},
                        {QStringLiteral("solo"), mix.solo},
                        {QStringLiteral("audible"), states_.song()->audible(t)},
                        {QStringLiteral("visible"), visible},
                        {QStringLiteral("canHide"), visible && visibleCount > 1},
                        {QStringLiteral("fretted"), tuning.value(QStringLiteral("fretted"))},
                        {QStringLiteral("tuning"), tuning.value(QStringLiteral("notes"))},
                        {QStringLiteral("tuningFamily"), tuning.value(QStringLiteral("family"))},
                        {QStringLiteral("tuningPreset"), tuning.value(QStringLiteral("preset"))},
                        {QStringLiteral("capo"), tuning.value(QStringLiteral("capo"))}};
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

QVariantList ScoreDocument::instrumentIcons() {
    return ghostnote::app::instrumentIconChoices();
}

QVariantList ScoreDocument::instrumentPresets() {
    return instrumentCataloguePresets();
}

QVariantList ScoreDocument::instrumentFamilies() {
    return instrumentCatalogueFamilies();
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

// The id of the preset that is `tuning`, else empty (ADR-0046).
QString presetOf(const core::Tuning& tuning) {
    for (const std::string_view id : core::Tuning::presetNames()) {
        if (core::Tuning::preset(id) == tuning) {
            return qstring(id);
        }
    }
    return {};
}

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
            tuning = presetOf(*given);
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
                reading.error = qstring(read.error().message);
                return reading;
            }
            reading.song = std::make_shared<core::Song>(std::move(read->song));
            for (const std::string& warning : read->warnings) {
                reading.warnings.append(qstring(warning));
            }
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
            {QStringLiteral("preset"), presetOf(*staff.tuning())},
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
            {QStringLiteral("preset"), presetOf(*tuning)},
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
    hiddenTracks_.clear();
    tracksOf_.reset();
    startSession(0);
    clampCaret(); // the session hears which track is shown
    trackViews_ = openingViews(*states_.song());
    trackTabRhythms_ = openingTabRhythms(*states_.song());
    pendingAddedView_.reset();
    addedTrackViews_.clear();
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
    QVariantMap values{{QStringLiteral("density"), static_cast<int>(settings.density)}};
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
    preview_ = wanted;
    preview(previewCommand());
}

void ScoreDocument::preview(std::unique_ptr<core::Command> command) {
    if (!command) {
        requestPreview(states_.song()); // the song as it is
        return;
    }
    // A copy shares every measure (ADR-0051): the command replaces one.
    auto copy = std::make_shared<core::Song>(*states_.song());
    command->apply(*copy);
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
    auto copy = std::make_shared<core::Song>(*states_.song());
    command->apply(*copy);
    requestPreview(std::move(copy), triedOver_);
}

void ScoreDocument::endTryOut() {
    if (tryingOut()) {
        requestLayout(true);
    }
}

void ScoreDocument::requestPreview(std::shared_ptr<const core::Song> song,
                                   std::shared_ptr<const notation::SharedPages> over) {
    if (!song) {
        return;
    }
    triedOver_ = over;
    layouts_->request(
        [song = std::move(song), track = track_, views = trackViews_, tabRhythms = trackTabRhythms_,
         continuous = continuous_, drawings = drawings_, memories = layoutMemories_,
         hidden = hiddenTracks_, over = std::move(over), measure = session_.caret().measure] {
            ScoreLayout result =
                layOut(song, track, views, tabRhythms, continuous, drawings, *memories, hidden);
            if (over && result.pages) {
                // An arc or a line may start a measure before, or end one after.
                result.pages = std::make_shared<const notation::SharedPages>(notation::markTried(
                    *over, *result.pages, measure > 0 ? measure - 1 : 0, measure + 1));
            }
            return result;
        },
        [this](const ScoreLayout& result) {
            if (!result.error.isEmpty()) {
                fail(result.error);
                return;
            }
            apply(result, true, true);
        },
        [this](std::exception_ptr error) { fail(workerError(error)); });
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
    core::EditSession::Measures measures = session_.selection();
    if (!rollSelection_.empty()) {
        const auto [minM, maxM] = rollMeasureSpan(rollSelection_);
        measures = {.first = minM, .count = maxM - minM + 1};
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
    RollSelectionScope preserve(this);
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
    tempo.insert(QStringLiteral("bpm"), static_cast<int>(std::lround(inForce.bpm())));
    tempo.insert(QStringLiteral("beat"), denominatorOf(inForce.beatUnit().value()));
    tempo.insert(QStringLiteral("dotted"), inForce.beatUnit().dots() > 0);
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
    settings.syncPoints.reserve(rec.syncPoints.size());
    for (const core::RecordingSyncAnchor& point : rec.syncPoints) {
        settings.syncPoints.push_back(audio::RecordingSyncPoint{
            .measure = point.measure,
            .recordingSeconds = point.recordingSeconds,
        });
    }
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
        recording->normalizeSyncPoints();
        const std::size_t measureCount = document_->song().measureCount();
        core::RecordingAttachment next;
        next.path = std::move(recording->path);
        next.sha256 = recording->sha256;
        next.volume = recording->volume;
        next.muted = recording->muted;
        next.referenceA4Hz = recording->referenceA4Hz;
        next.syncPoints.reserve(recording->syncPoints.size());
        for (const audio::RecordingSyncPoint& point : recording->syncPoints) {
            if (point.measure <= measureCount) {
                next.syncPoints.push_back(core::RecordingSyncAnchor{
                    .measure = point.measure,
                    .recordingSeconds = point.recordingSeconds,
                });
            }
        }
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
    const core::KeySignature& key =
        document_->song().measureHeader(session_.caret().measure).keySignature;
    // Core names keys in English ("F# minor"): the tonic is the first word.
    const std::string english = key.toString();
    const QString tonic = QString::fromStdString(english.substr(0, english.find(' ')));
    return key.mode() == core::KeyMode::Minor ? tr("%1 minor").arg(tonic)
                                              : tr("%1 major").arg(tonic);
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
    addConfiguredTrack(presetId, icon.isEmpty() ? QVariantMap{}
                                                : QVariantMap{{QStringLiteral("icon"), icon}});
}

QColor ScoreDocument::nextTrackColour() const {
    const core::Colour colour =
        states_.song() ? core::nextTrackColour(*states_.song()) : core::trackColours().front();
    return QColor(colour.red, colour.green, colour.blue);
}

QVariantMap ScoreDocument::resolveTuning(const QString& text, int requiredStrings) const {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return {
            {QStringLiteral("valid"), false},
            {QStringLiteral("preset"), QString()},
            {QStringLiteral("notes"), QString()},
            {QStringLiteral("stringCount"), 0},
            {QStringLiteral("error"),
             tr("Enter open strings from the lowest, such as E2 A2 D3 G3 B3 E4.")},
        };
    }
    const std::optional<core::Tuning> chosen = readTuning(trimmed);
    if (!chosen) {
        return {
            {QStringLiteral("valid"), false},
            {QStringLiteral("preset"), QString()},
            {QStringLiteral("notes"), QString()},
            {QStringLiteral("stringCount"), 0},
            {QStringLiteral("error"),
             tr("%1 is not a tuning: give open strings from the lowest, such as "
                "D2 A2 D3 G3 B3 E4.")
                 .arg(trimmed)},
        };
    }
    if (requiredStrings > 0 && chosen->stringCount() != requiredStrings) {
        return {
            {QStringLiteral("valid"), false},
            {QStringLiteral("preset"), QString()},
            {QStringLiteral("notes"), QString()},
            {QStringLiteral("stringCount"), chosen->stringCount()},
            {QStringLiteral("error"),
             tr("This instrument has %n string(s), not %1.", "", requiredStrings)
                 .arg(chosen->stringCount())},
        };
    }
    return {
        {QStringLiteral("valid"), true},
        {QStringLiteral("preset"), presetOf(*chosen)},
        {QStringLiteral("notes"), qstring(chosen->toString())},
        {QStringLiteral("stringCount"), chosen->stringCount()},
        {QStringLiteral("error"), QString()},
    };
}

void ScoreDocument::addConfiguredTrack(const QString& presetId, const QVariantMap& setup) {
    const auto* preset = core::findInstrumentPreset(presetId.toStdString());
    if (!document_ || preset == nullptr) {
        return;
    }
    core::Track track = core::Track::fromPreset(*preset);
    const QString requestedName = setup.value(QStringLiteral("name")).toString().trimmed();
    track.setName(
        (requestedName.isEmpty() ? instrumentPresetName(preset->id) : requestedName).toStdString());

    if (preset->kind != core::InstrumentKind::Percussion &&
        setup.contains(QStringLiteral("midiProgram"))) {
        bool ok = false;
        const int program = setup.value(QStringLiteral("midiProgram")).toInt(&ok);
        if (ok && core::isMidi(program)) {
            track.setMidiProgram(program);
        }
    }

    if (track.staff(0).isFretted() && setup.contains(QStringLiteral("tuning"))) {
        const QString tuningText = setup.value(QStringLiteral("tuning")).toString().trimmed();
        if (!tuningText.isEmpty()) {
            const std::optional<core::Tuning> chosen = readTuning(tuningText);
            if (!chosen) {
                emit editFailed(tr("%1 is not a tuning: give open strings from the lowest, such as "
                                   "D2 A2 D3 G3 B3 E4.")
                                    .arg(tuningText));
                return;
            }
            const int expectedStrings = track.staff(0).tuning()->stringCount();
            if (chosen->stringCount() != expectedStrings) {
                emit editFailed(tr("This instrument has %n string(s), not %1.", "", expectedStrings)
                                    .arg(chosen->stringCount()));
                return;
            }
            track.staff(0).setTuning(*chosen, 0);
        }
    }

    if (setup.contains(QStringLiteral("colour"))) {
        const QVariant colourVal = setup.value(QStringLiteral("colour"));
        QColor colour = colourVal.value<QColor>();
        if (!colour.isValid()) {
            colour = QColor::fromString(colourVal.toString().trimmed());
        }
        if (colour.isValid()) {
            const QColor rgb = colour.toRgb();
            track.setColour(core::Colour{.red = static_cast<std::uint8_t>(rgb.red()),
                                         .green = static_cast<std::uint8_t>(rgb.green()),
                                         .blue = static_cast<std::uint8_t>(rgb.blue())});
        }
    }

    const QString defaultIcon = automaticIcon(track);
    const QString chosenIcon = setup.value(QStringLiteral("icon")).toString().trimmed();
    if (!chosenIcon.isEmpty() && chosenIcon != defaultIcon &&
        (iconAlternatives(defaultIcon).contains(chosenIcon) || isInstrumentIcon(chosenIcon))) {
        track.setIcon(chosenIcon.toStdString());
    }

    notation::TrackView initialView =
        track.staff(0).isFretted() ? notation::TrackView::Both : notation::TrackView::Standard;
    if (track.staff(0).isFretted() && setup.contains(QStringLiteral("view"))) {
        bool ok = false;
        const int rawView = setup.value(QStringLiteral("view")).toInt(&ok);
        if (ok) {
            if (rawView == static_cast<int>(View::Standard)) {
                initialView = notation::TrackView::Standard;
            } else if (rawView == static_cast<int>(View::Tablature)) {
                initialView = notation::TrackView::Tablature;
            } else if (rawView == static_cast<int>(View::Both)) {
                initialView = notation::TrackView::Both;
            }
        }
    }
    const std::size_t at = document_->song().trackCount();
    if (at >= core::kMaxSongTracks) {
        emit editFailed(
            tr("A song holds at most %n track(s).", "", static_cast<int>(core::kMaxSongTracks)));
        return;
    }
    if (!core::hasRoomForTrack(document_->song(), track.staffCount())) {
        emit editFailed(tr("The song is too long to take another track."));
        return;
    }
    pendingAddedView_ = initialView;
    const bool inserted = execute(core::insertTrack(document_->song(), at, std::move(track)));
    pendingAddedView_.reset();
    if (inserted) {
        if (track_ == kAllTracks) {
            focusTrack(static_cast<int>(at));
        } else {
            setTrack(static_cast<int>(at));
        }
    }
}

void ScoreDocument::removeTrack(int index) {
    if (!document_ || index < 0 || document_->song().trackCount() < 2 ||
        index >= static_cast<int>(document_->song().trackCount())) {
        return;
    }
    execute(core::removeTrack(document_->song(), static_cast<std::size_t>(index)));
}

void ScoreDocument::undo() {
    if (canUndo()) {
        document_->undo();
        const bool hadRoll = clearRollSelectionInternal();
        session_.songChanged(document_->song(), document_->lastChanges());
        edited();
        if (hadRoll) {
            selectionMoved();
        }
        restoreReading();
    }
}

void ScoreDocument::redo() {
    if (canRedo()) {
        document_->redo();
        const bool hadRoll = clearRollSelectionInternal();
        session_.songChanged(document_->song(), document_->lastChanges());
        edited();
        if (hadRoll) {
            selectionMoved();
        }
        restoreReading();
    }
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
                    return qstring(error.what());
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

// The SFZ instruments the song plays through: those of the audio controller
// that shares the document's window (the one that plays it), as it stacks them,
// the basses' first. The keyswitches the MIDI export as it sounds writes are
// theirs (ADR-0445); empty without a controller, as in a document of its own.
std::vector<audio::SfzLayerSpec> sfzLayersAround(const QObject* document) {
    const QObject* root = document;
    while (root->parent() != nullptr) {
        root = root->parent();
    }
    std::vector<audio::SfzLayerSpec> layers;
    if (const auto* controller = root->findChild<const AudioController*>()) {
        const auto add = [&layers](const QString& file, audio::SfzTracks tracks) {
            if (!file.isEmpty()) {
                layers.push_back(
                    {.path = std::filesystem::path(file.toStdU16String()), .tracks = tracks});
            }
        };
        add(controller->bassSfz(), audio::SfzTracks::Basses);
        add(controller->guitarSfz(), audio::SfzTracks::Guitars);
    }
    return layers;
}

} // namespace

void ScoreDocument::exportMidi(const QUrl& file, bool stringChannels, bool asItSounds) {
    const QString local = exportPath(file, {QLatin1StringView(".mid"), QLatin1StringView(".midi")});
    if (asItSounds) {
        // The notes as playback plays them, made on the export worker as
        // playback makes them (ADR-0440); with each string on a channel, the
        // pitch events for their bends too (ADR-0443). The keyswitches of the
        // libraries the tracks play through are read there as well, without
        // their samples (ADR-0445).
        exportSong(
            local, tr("MIDI"),
            [stringChannels, layers = sfzLayersAround(this)](const core::Song& song,
                                                             const std::filesystem::path& path) {
                io::MidiOptions options{.stringChannels = stringChannels};
                std::vector<std::string> unread;
                if (!layers.empty()) {
                    if (auto libraries = audio::readSfzLibraries(layers)) {
                        options.techniques = audio::trackTechniques(song, *libraries);
                    } else {
                        unread.push_back("SFZ keyswitches not written: " + libraries.error());
                    }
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
                std::vector<std::string> warnings =
                    stringChannels
                        ? io::exportMidiAsPlayedFile(song, performance, pitch, path, options)
                        : io::exportMidiAsPlayedFile(song, performance, path, options);
                warnings.insert(warnings.end(), unread.begin(), unread.end());
                return warnings;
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
    std::function<std::vector<std::string>(const core::Song&, const std::filesystem::path&)>
        write) {
    if (!states_.song()) {
        failLater(&ScoreDocument::exportFinished, local,
                  tr("Could not export %1: %2").arg(local, tr("There is no song to export.")));
        return;
    }
    struct Written {
        std::vector<std::string> leftOut; // what the format left out
        QString error;                    // why nothing was written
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
                                  written.error = qstring(error.what());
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

void ScoreDocument::reportExport(const QString& local, const std::vector<std::string>& warnings,
                                 const QString& format) {
    const QString name = QFileInfo(local).fileName();
    QStringList details;
    details.reserve(static_cast<qsizetype>(warnings.size()));
    for (const std::string& warning : warnings) {
        details.append(qstring(warning));
    }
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

void ScoreDocument::exportAudio(const QUrl& file, audio::ExportRequest request) {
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
    if (audioExport_) {
        failLater(&ScoreDocument::exportFinished, local,
                  tr("Could not export %1: %2")
                      .arg(local, tr("%1 is being exported. Stop it first, or wait until it is "
                                     "written.")
                                      .arg(audioExportName_)));
        return;
    }
    request.out = std::filesystem::path(local.toStdU16String());
    auto progress = std::make_shared<audio::ExportProgress>();
    audioExport_ = progress;
    audioExportName_ = QFileInfo(local).fileName();
    audioExportShown_ = 0.0;
    audioExportStopShown_ = true;
    audioExportTimer_.start();
    emit audioExportChanged();
    // The song shown is shared with the worker, not copied, as for the other
    // exports: edits made meanwhile are not in the file.
    whenDone(
        QtConcurrent::run(&exportQueue_,
                          [song = states_.song(), request = std::move(request), progress] {
                              return audio::runExport(*song, request, *progress);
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

void ScoreDocument::stopAudioExport() {
    if (audioExport_ && audioExport_->requestStop()) {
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
                           local, style, symbols, drawings = drawings_] {
                              std::string pdf;
                              try {
                                  auto staves =
                                      notation::selectTracks(*song, tracks, viewsOf(tracks, views),
                                                             tabRhythmsOf(tracks, tabRhythms));
                                  for (notation::StaffSelection& staff : staves) {
                                      staff.drawings = drawings;
                                  }
                                  const notation::FittedPages fitted = notation::layoutView(
                                      *song, staves, *font, song->layoutSettings());
                                  pdf = scorePdf(fitted.pages, *outlines,
                                                 {.staffSpace = fitted.staffSpace * 72.0 / 25.4,
                                                  .title = song->info().title,
                                                  .compress = io::zlibCompress,
                                                  .style = style,
                                                  .colours = symbols});
                              } catch (const std::exception& error) {
                                  return qstring(error.what());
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
    try {
        document_->execute(std::move(command));
    } catch (const std::exception& error) {
        emit editFailed(qstring(error.what()));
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
    const std::uint64_t oldest = document_->oldestRevision();
    std::erase_if(addedTrackViews_, [oldest](const auto& item) { return item.first < oldest; });
    session_.songChanged(document_->song(), document_->lastChanges());
    edited();
    return true;
}

// After an edit, undo or redo: show the new song, the indices held following
// the tracks and measures it moved.
void ScoreDocument::edited() {
    clearHighlights();
    const core::Changes changes = document_->lastChanges();
    // Playback hears the edit once its sequence is built (resequence()); until
    // then it plays on as before, with the new mix. An edit of no sound or
    // notation leaves the sequence or the pages following the song (ADR-0284).
    states_.edit(std::make_shared<const core::Song>(document_->song()), document_->revision(),
                 changes);
    const std::vector<notation::TrackView> viewsBefore = trackViews_;
    const std::vector<notation::TabRhythm> rhythmsBefore = trackTabRhythms_;
    if (followMoves(changes)) {
        tracksOf_.reset();
        emit trackChanged();
        emit trackVisibilityChanged();
    }
    if (trackViews_ != viewsBefore) {
        emit viewChanged();
    }
    if (trackTabRhythms_ != rhythmsBefore) {
        emit tabRhythmChanged();
    }
    clampCaret();
    emit caretChanged();
    emit songChanged();
    emit historyChanged();
    syncRecordingState();
    // Only what the edit can have changed is made again (ADR-0111): the
    // sequence is built beside the layout, on another worker, so the pages
    // show as soon as they are laid out instead of waiting for it.
    if (changes.notation || tryingOut()) {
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
    const core::TrackMix mix{.volume = std::clamp(volume, 0.0, 1.0),
                             .pan = std::clamp(pan, -1.0, 1.0),
                             .mute = mute,
                             .solo = solo};
    if (auto change =
            core::changeTrackMix(document_->song(), static_cast<std::size_t>(track), mix)) {
        execute(std::move(change));
    }
}

int ScoreDocument::setTrackTuning(int track, const QString& tuning, int capo, bool keepFrets,
                                  bool preview) {
    if (!document_ || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song().trackCount()) {
        return -1;
    }
    const auto index = static_cast<std::size_t>(track);
    if (!document_->song().track(index).staff(0).tuning()) {
        emit editFailed(tr("Tuning unchanged. Choose a track with strings and try again."));
        return -1;
    }
    const std::optional<core::Tuning> chosen = readTuning(tuning);
    if (!chosen) {
        emit editFailed(tr("%1 is not a tuning: give open strings from the lowest, such as "
                           "D2 A2 D3 G3 B3 E4.")
                            .arg(tuning));
        return -1;
    }
    const core::Retuning what{.track = index,
                              .staff = 0,
                              .tuning = *chosen,
                              .capo = std::clamp(capo, 0, core::Tuning::kMaxFret),
                              .keep = keepFrets ? core::Retune::Frets : core::Retune::Pitches};
    std::unique_ptr<core::Command> command;
    int count = 0;
    try {
        command = core::makeRetune(document_->song(), what, preview ? &count : nullptr);
    } catch (const std::invalid_argument& error) {
        emit editFailed(retuneFailure(trackNames().value(track), keepFrets, error));
        return -1;
    }
    if (!preview && command) {
        execute(std::move(command));
    }
    return count;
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

void ScoreDocument::previewTrackMix(int track, double volume, double pan) {
    if (!states_.song() || track < 0 ||
        static_cast<std::size_t>(track) >= states_.song()->trackCount() || !std::isfinite(volume) ||
        !std::isfinite(pan)) {
        return;
    }
    previewMixes_.clear();
    for (std::size_t t = 0; t < states_.song()->trackCount(); ++t) {
        previewMixes_.push_back(states_.song()->track(t).mix());
    }
    core::TrackMix& mix = previewMixes_[static_cast<std::size_t>(track)];
    mix.volume = std::clamp(volume, 0.0, 1.0);
    mix.pan = std::clamp(pan, -1.0, 1.0);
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
        if (clearRollSelectionInternal()) {
            selectionMoved();
        }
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

    int resolvedString = string;
    if (resolvedString <= 0) {
        resolvedString = 1;
        if (staffObj.clef() == core::Clef::Percussion && b < voiceObj.beats.size() &&
            !voiceObj.beats[b].notes.empty()) {
            const int midi = voiceObj.beats[b].notes.front().pitch.midiNumber();
            const auto pieces = core::drumPieces();
            const auto found = std::ranges::find(pieces, midi, &core::DrumPiece::key);
            if (found != pieces.end()) {
                resolvedString = static_cast<int>(found - pieces.begin()) + 1;
            }
        }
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

std::optional<std::size_t> inputIndex(core::NoteValue value) {
    const auto it = std::ranges::find(core::EditSession::kInputValues, value);
    if (it == core::EditSession::kInputValues.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(it - core::EditSession::kInputValues.begin());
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
    clearRollSelectionInternal();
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
    clearRollSelectionInternal();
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

bool ScoreDocument::placeCaret(int index, double x, double y) {
    const notation::EngravingFont* font = musicMetrics();
    if (!document_ || !hasCaret(document_->song()) || !pages_ || !pagesSong() || font == nullptr ||
        index < 0 || index >= static_cast<int>(pages_->size())) {
        return false;
    }
    const auto picked = notation::caretAt(*(*pages_)[static_cast<std::size_t>(index)], *pagesSong(),
                                          {x, y}, session_.caret(), *font);
    if (!picked) {
        return false;
    }
    placeCaretAt(*picked);
    return true;
}

QVariantMap ScoreDocument::notePlaceAt(int index, double x, double y) const {
    const notation::EngravingFont* font = musicMetrics();
    if (!document_ || !hasCaret(document_->song()) || !pages_ || !pagesSong() || font == nullptr ||
        index < 0 || index >= static_cast<int>(pages_->size())) {
        return {};
    }
    const auto place = notation::notePlaceAt(*(*pages_)[static_cast<std::size_t>(index)],
                                             *pagesSong(), {x, y}, session_.caret(), *font);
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

int ScoreDocument::writeStringAt(int index, double x, double y, bool chord) const {
    const auto list = page(index);
    const auto* font = musicMetrics();
    if (!document_ || !list || busy() || !font || !hasCaret(document_->song())) {
        return 0;
    }
    const auto& song = document_->song();
    const auto place = notation::notePlaceAt(*list, song, {x, y}, session_.caret(), *font);
    if (!place || !song.track(place->caret.track).staff(place->caret.staff).isFretted()) {
        return 0;
    }
    // Ask the entry rule only when the hovered slot changes, never on a frame tick.
    const auto entry = core::enterWritten(
        song, place->caret, place->written, session_.input(),
        chord ? core::PitchMode::AddToChord : core::PitchMode::Replace, session_.typing());
    return entry.refused ? 0 : entry.caret.string;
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
    auto plan = core::planDeliberateAdvanceFill(document_->song(), c.track, c.staff, c.measure,
                                                c.voice, true, true, append);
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
        enter(core::enterDrum(document_->song(), session_.caret(), session_.input(), id, false));
        return;
    }
    if (!onStrings(document_->song(), session_.caret())) {
        emit editFailed(tr("Frets are typed on a track with strings."));
        return;
    }
    const core::EntryResult typed = session_.typeDigit(*document_, digit, at);
    if (typed.refused) {
        emit editFailed(refusalText(*typed.refused));
    }
    showEdit(typed.changed);
}

void ScoreDocument::setInputValue(int value) {
    const auto it =
        std::ranges::find_if(core::EditSession::kInputValues, [value](core::NoteValue candidate) {
            return denominatorOf(candidate) == value;
        });
    if (it == core::EditSession::kInputValues.end()) {
        return;
    }
    giveInput(core::Duration(*it, session_.input().dots(), session_.input().tuplet()));
}

void ScoreDocument::toggleDot() {
    const core::Duration input = session_.input();
    giveInput(core::Duration(input.value(), input.dots() > 0 ? 0 : 1, input.tuplet()));
}

void ScoreDocument::setInputTuplet(int actual) {
    core::Tuplet tuplet;
    if (actual != 0 && actual != inputTuplet()) {
        const auto found = std::ranges::find(core::EditSession::kInputTuplets, actual,
                                             &core::EditSession::InputTuplet::actual);
        if (found == core::EditSession::kInputTuplets.end()) {
            return;
        }
        tuplet = core::Tuplet(found->actual, found->normal);
    }
    giveInput(core::Duration(session_.input().value(), session_.input().dots(), tuplet));
}

void ScoreDocument::longerDuration() {
    const auto index = inputIndex(session_.input().value());
    if (index && *index > 0) {
        setInputValue(denominatorOf(core::EditSession::kInputValues.at(*index - 1)));
    }
}

void ScoreDocument::shorterDuration() {
    const auto index = inputIndex(session_.input().value());
    if (index && *index + 1 < core::EditSession::kInputValues.size()) {
        setInputValue(denominatorOf(core::EditSession::kInputValues.at(*index + 1)));
    }
}

bool ScoreDocument::enter(core::Entry entry) {
    if (!preservingRollSelection_ && clearRollSelectionInternal()) {
        selectionMoved();
    }
    core::EntryResult entered;
    try {
        entered = session_.enter(*document_, std::move(entry));
    } catch (const std::exception& error) {
        emit editFailed(qstring(error.what()));
    }
    if (entered.refused) {
        emit editFailed(refusalText(*entered.refused));
    }
    return showEdit(entered.changed);
}

QString ScoreDocument::retuneFailure(const QString& track, bool keepFrets,
                                     const std::invalid_argument& error) {
    QStringList sentences{keepFrets
                              ? tr("Some frets of %1 do not fit that tuning and capo.").arg(track)
                              : tr("That tuning cannot play every note of %1.").arg(track)};
    if (const auto* unplayable = dynamic_cast<const core::UnplayableNote*>(&error)) {
        sentences.append(misfitText(unplayable->misfit()));
    }
    sentences.append(tr("Tuning unchanged. Switch between Pitches and Fret positions or "
                        "adjust the open strings."));
    return sentences.join(QLatin1Char(' '));
}

QString ScoreDocument::misfitText(const core::NoteMisfit& misfit) {
    const auto measure = static_cast<qulonglong>(misfit.measure + 1);
    switch (misfit.why) {
    case core::NoteMisfit::Why::NoFreeString:
        return tr("Measure %1: no free string can play %2.")
            .arg(measure)
            .arg(QString::fromStdString(misfit.pitch.toString()));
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
    const bool hadRoll = clearRollSelectionInternal();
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
        emit editFailed(qstring(error.what()));
    }
    rollLastDuration_ = session_.input();
    inputMaybeChanged(before);
    showEdit(given.changed);
}

void ScoreDocument::placeCaretAt(const core::Caret& caret) {
    if (!preservingRollSelection_) {
        clearRollSelectionInternal();
    }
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
            target = visible.front();
        }
        session_.showTrack(song, target);
    } else {
        session_.showTrack(song, std::optional<std::size_t>(static_cast<std::size_t>(track_)));
    }
}

void ScoreDocument::placeCaretBox() {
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
    caretBoxMeasure_ = session_.caret().measure;
    if (anchor_) {
        const CaretAnchor anchor = *anchor_;
        anchor_.reset();
        // Held only while the caret stays in the system it was in: one that
        // goes to another system is revealed as the keys reveal it.
        const auto inSystem = [&] {
            for (const notation::SystemBox& system :
                 (*pages_)[static_cast<std::size_t>(page)]->systems) {
                const std::size_t end = system.firstMeasure + system.measureCount;
                if (caretBoxMeasure_ >= system.firstMeasure && caretBoxMeasure_ < end) {
                    return anchor.measure >= system.firstMeasure && anchor.measure < end;
                }
            }
            return false;
        };
        if (page >= 0 && page < pageTops_.size() && inSystem()) {
            emit caretHeld(pageTops_[page] + rect.y() - anchor.top, page - anchor.page);
        }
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

QVariantList ScoreDocument::selectionBoxes(int index) const {
    QVariantList boxes;
    if (!session_.hasSelection() || !pages_ || index < 0 ||
        index >= static_cast<int>(pages_->size())) {
        return boxes;
    }
    const core::EditSession::Measures selected = session_.selection();
    for (const notation::MeasureBox& box : (*pages_)[static_cast<std::size_t>(index)]->measures) {
        if (box.index >= selected.first && box.index <= selected.last()) {
            boxes.append(QRectF(box.x, box.y, box.width, box.height));
        }
    }
    return boxes;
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

void ScoreDocument::selectionMoved() {
    ++selectionRevision_;
    emit selectionChanged();
}

void ScoreDocument::extendSelection(int measures) {
    if (!document_ || !hasCaret(document_->song()) || measures == 0) {
        return;
    }
    clearRollSelectionInternal();
    const core::Duration input = session_.input();
    session_.extendSelection(document_->song(), measures);
    inputMaybeChanged(input);
    placeCaretBox();
}

void ScoreDocument::selectAll() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    clearRollSelectionInternal();
    const core::Duration input = session_.input();
    session_.selectAll(document_->song());
    inputMaybeChanged(input);
    placeCaretBox();
}

void ScoreDocument::clearSelection() {
    const bool hadMeasures = session_.clearSelection();
    const bool hadRoll = clearRollSelectionInternal();
    if (!hadMeasures && !hadRoll) {
        return;
    }
    if (hadMeasures) {
        emit caretChanged(); // the status line
    }
    selectionMoved();
}

void ScoreDocument::setRollSelection(std::vector<core::RollNoteRef> notes) {
    sortAndUniqueRollNotes(notes);
    if (notes == rollSelection_) {
        return;
    }
    rollSelection_ = std::move(notes);
    if (rollSelection_.empty()) {
        rollAnchor_.reset();
        rollFocus_.reset();
    } else if (!rollFocus_ ||
               std::ranges::find(rollSelection_, *rollFocus_) == rollSelection_.end()) {
        rollFocus_ = rollSelection_.back();
    }
    selectionMoved();
}

void ScoreDocument::editPickedNote(const QString& property, int value) {
    if (!document_ || rollSelection_.size() != 1) {
        return;
    }
    const auto ref = rollSelection_.front();
    const auto& song = document_->song();
    const auto* original = rollNoteAt(song, ref);
    if (!original) {
        return;
    }
    auto content = song.track(ref.track).staff(ref.staff).measure(ref.measure);
    auto& fx = content.voices[ref.voice].beats[ref.beat].notes[ref.note].effects;
    if (property == QStringLiteral("dynamic") && value >= 0 &&
        value <= static_cast<int>(core::Dynamic::FFF)) {
        fx.dynamic = static_cast<core::Dynamic>(value);
    } else if (property == QStringLiteral("staccato")) {
        fx.staccato = !fx.staccato;
        if (fx.staccato) {
            fx.staccatissimo = false;
        }
    } else if (property == QStringLiteral("accent")) {
        fx.accent = fx.accent == core::Accent::None ? core::Accent::Accent : core::Accent::None;
    } else if (property == QStringLiteral("vibrato")) {
        fx.vibrato =
            fx.vibrato == core::Vibrato::None ? core::Vibrato::Slight : core::Vibrato::None;
    }
    if (fx == original->effects) {
        return;
    }
    endTyping();
    RollSelectionScope guard(this);
    execute(std::make_unique<core::ReplaceMeasure>(ref.track, ref.staff, ref.measure,
                                                   std::move(content), "Change note properties"));
}

void ScoreDocument::clearRollSelection() {
    if (clearRollSelectionInternal()) {
        selectionMoved();
    }
}

bool ScoreDocument::clearRollSelectionInternal() {
    const bool had = !rollSelection_.empty() || rollAnchor_.has_value() || rollFocus_.has_value();
    rollSelection_.clear();
    rollAnchor_.reset();
    rollFocus_.reset();
    return had;
}

std::optional<core::RollNoteRef> ScoreDocument::resolveRollFocusRef() const {
    if (!document_ || !hasCaret(document_->song())) {
        return std::nullopt;
    }
    const core::Song& song = document_->song();
    if (rollFocus_ && rollNoteAt(song, *rollFocus_) != nullptr) {
        return rollFocus_;
    }
    if (!rollSelection_.empty()) {
        for (const core::RollNoteRef& r : rollSelection_) {
            if (rollNoteAt(song, r) != nullptr) {
                return r;
            }
        }
    }
    const core::Caret& c = session_.caret();
    if (c.track >= song.trackCount()) {
        return std::nullopt;
    }
    const core::Track& tr = song.track(c.track);
    if (c.staff >= tr.staffCount() || c.voice >= core::Measure::kMaxVoices ||
        c.measure >= tr.staff(c.staff).measureCount()) {
        return std::nullopt;
    }
    const core::Staff& st = tr.staff(c.staff);
    const std::size_t srcM = core::repeatSource(song, st, c.measure);
    const core::Voice& vo = st.measure(srcM).voices[c.voice];
    if (c.beat >= vo.beats.size() || vo.beats[c.beat].isRest() || vo.beats[c.beat].notes.empty()) {
        return std::nullopt;
    }
    const core::Beat& beat = vo.beats[c.beat];
    std::size_t chosen = 0;
    for (std::size_t n = 0; n < beat.notes.size(); ++n) {
        if (beat.notes[n].position && beat.notes[n].position->string == c.string) {
            chosen = n;
            break;
        }
        if (st.clef() == core::Clef::Percussion) {
            const auto pieces = core::drumPieces();
            if (c.string >= 1 && static_cast<std::size_t>(c.string - 1) < pieces.size() &&
                core::drumLaneKey(beat.notes[n]) ==
                    pieces[static_cast<std::size_t>(c.string - 1)].key) {
                chosen = n;
                break;
            }
        }
    }
    return core::RollNoteRef{.track = c.track,
                             .staff = c.staff,
                             .measure = srcM,
                             .voice = c.voice,
                             .beat = c.beat,
                             .note = chosen};
}

void ScoreDocument::focusRollNote(const core::RollNoteRef& ref) {
    if (!document_) {
        return;
    }
    const core::Song& song = document_->song();
    if (rollNoteAt(song, ref) == nullptr) {
        return;
    }
    const int str = rollNoteString(song, ref);
    RollSelectionScope preserve(this);
    caretToNote(static_cast<int>(ref.track), static_cast<int>(ref.staff),
                static_cast<int>(ref.measure), static_cast<int>(ref.voice),
                static_cast<int>(ref.beat), str);
}

void ScoreDocument::selectRollNote(int track, int staff, int measure, int voice, int beat,
                                   int noteIndex, bool extendSelection, bool toggleSelection) {
    if (!document_ || !hasCaret(document_->song()) || track < 0 || staff < 0 || measure < 0 ||
        voice < 0 || beat < 0 || noteIndex < 0) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    const auto s = static_cast<std::size_t>(staff);
    const auto m = static_cast<std::size_t>(measure);
    const auto v = static_cast<std::size_t>(voice);
    const auto b = static_cast<std::size_t>(beat);
    const auto n = static_cast<std::size_t>(noteIndex);
    if (t >= song.trackCount() || v >= core::Measure::kMaxVoices ||
        s >= song.track(t).staffCount() || m >= song.track(t).staff(s).measureCount()) {
        return;
    }
    const std::size_t srcM = core::repeatSource(song, song.track(t).staff(s), m);
    const core::RollNoteRef ref{
        .track = t, .staff = s, .measure = srcM, .voice = v, .beat = b, .note = n};
    if (rollNoteAt(song, ref) == nullptr) {
        return;
    }
    rollLastDuration_ = song.track(t).staff(s).measure(srcM).voices[v].beats[b].duration;

    std::vector<core::RollNoteRef> next = rollSelection_;
    if (extendSelection) {
        const core::RollNoteRef anchor =
            (rollAnchor_ && rollNoteAt(song, *rollAnchor_) != nullptr) ? *rollAnchor_ : ref;
        rollAnchor_ = anchor;
        const std::vector<core::RollNoteRef> ordered = notesLaneOrderedNotes(song, t, s, v);
        const auto anchorIt = std::ranges::find(ordered, anchor);
        const auto targetIt = std::ranges::find(ordered, ref);
        if (anchorIt != ordered.end() && targetIt != ordered.end()) {
            const auto first = std::min(anchorIt, targetIt);
            const auto last = std::max(anchorIt, targetIt);
            next.assign(first, last + 1);
        } else {
            next = {anchor, ref};
        }
        rollFocus_ = ref;
    } else if (toggleSelection) {
        const auto it = std::ranges::find(next, ref);
        if (it != next.end()) {
            next.erase(it);
        } else {
            next.push_back(ref);
            rollAnchor_ = ref;
            rollFocus_ = ref;
        }
    } else {
        next = {ref};
        rollAnchor_ = ref;
        rollFocus_ = ref;
    }

    sortAndUniqueRollNotes(next);
    rollSelection_ = std::move(next);
    if (!rollSelection_.empty() &&
        (!rollFocus_ || std::ranges::find(rollSelection_, *rollFocus_) == rollSelection_.end())) {
        rollFocus_ = rollSelection_.back();
    }
    const int str = rollNoteString(song, ref);
    {
        RollSelectionScope preserve(this);
        caretToNote(static_cast<int>(t), static_cast<int>(s), static_cast<int>(srcM),
                    static_cast<int>(v), static_cast<int>(b), str);
    }
    selectionMoved();
}

bool ScoreDocument::executeSongBatch(const core::Song& after, const std::string& commandName) {
    if (!document_) {
        return false;
    }
    const core::Song& before = document_->song();
    std::vector<std::unique_ptr<core::Command>> commands;
    const std::size_t tracks = std::min(before.trackCount(), after.trackCount());
    for (std::size_t t = 0; t < tracks; ++t) {
        const core::Track& bt = before.track(t);
        const core::Track& at = after.track(t);
        const std::size_t staves = std::min(bt.staffCount(), at.staffCount());
        for (std::size_t s = 0; s < staves; ++s) {
            const core::Staff& bs = bt.staff(s);
            const core::Staff& as = at.staff(s);
            const std::size_t measures = std::min(bs.measureCount(), as.measureCount());
            for (std::size_t m = 0; m < measures; ++m) {
                if (bs.measure(m) != as.measure(m)) {
                    commands.push_back(std::make_unique<core::ReplaceMeasure>(
                        t, s, m, as.measure(m), commandName));
                }
            }
        }
    }
    if (commands.empty()) {
        return false;
    }
    if (commands.size() == 1) {
        return execute(std::move(commands.front()));
    }
    return execute(std::make_unique<core::CommandGroup>(commandName, std::move(commands)));
}

void ScoreDocument::addRollNoteAt(int track, int staff, int measure, int voice, int offsetNum,
                                  int offsetDen, int midiKey, int gridDenominator) {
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

    // A fixed grid draws one cell without changing the score's input duration.
    core::Duration duration = rollLastDuration_;
    if (gridDenominator != 0) {
        const auto& values = core::EditSession::kInputValues;
        const auto value = std::ranges::find(values, gridDenominator, denominatorOf);
        if (value == values.end()) {
            return;
        }
        duration = core::Duration(*value);
    }
    session_.endTyping();
    core::Entry entry;
    try {
        entry = core::addRollNote(
            song, {.track = t, .staff = s, .measure = srcM, .voice = v, .offset = offset}, midiKey,
            duration);
    } catch (const std::exception& error) {
        emit editFailed(qstring(error.what()));
        return;
    }
    if (entry.refused) {
        emit editFailed(refusalText(*entry.refused));
        return;
    }
    if (entry.command) {
        RollSelectionScope preserve(this);
        if (!execute(std::move(entry.command))) {
            return;
        }
    }
    const std::optional<core::RollNoteRef> added = findNoteAtOffset(
        document_->song(), entry.caret.track, entry.caret.staff, entry.caret.measure,
        entry.caret.voice, offset, midiKey, entry.caret.string);
    if (added) {
        rollSelection_ = {*added};
        rollAnchor_ = *added;
        rollFocus_ = *added;
        focusRollNote(*added);
    } else {
        RollSelectionScope preserve(this);
        caretToNote(static_cast<int>(entry.caret.track), static_cast<int>(entry.caret.staff),
                    static_cast<int>(entry.caret.measure), static_cast<int>(entry.caret.voice),
                    static_cast<int>(entry.caret.beat), entry.caret.string);
    }
    selectionMoved();
}

void ScoreDocument::moveRollNoteTo(const core::RollNoteRef& anchor, std::size_t toMeasure,
                                   const core::Fraction& toOffset, int toMidiKey) {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    if (rollNoteAt(song, anchor) == nullptr || toMeasure >= song.measureCount()) {
        return;
    }
    const core::Staff& staffObj = song.track(anchor.track).staff(anchor.staff);
    const std::size_t toSrcM = core::repeatSource(song, staffObj, toMeasure);
    const core::Fraction destLen = song.measureHeader(toSrcM).timeSignature.measureLength();
    if (toOffset < core::Fraction{} || toOffset >= destLen) {
        emit editFailed(refusalText(core::Refusal::OutOfRange));
        return;
    }
    if (!core::isMidi(toMidiKey)) {
        emit editFailed(refusalText(core::Refusal::OutOfRange));
        return;
    }

    session_.endTyping();
    const bool multi = rollSelection_.size() > 1 &&
                       std::ranges::find(rollSelection_, anchor) != rollSelection_.end();
    if (!multi) {
        core::Entry entry;
        try {
            entry = core::moveRollNote(song, anchor, toSrcM, toOffset, toMidiKey);
        } catch (const std::exception& error) {
            emit editFailed(qstring(error.what()));
            return;
        }
        if (entry.refused) {
            emit editFailed(refusalText(*entry.refused));
            return;
        }
        if (entry.command) {
            RollSelectionScope preserve(this);
            if (!execute(std::move(entry.command))) {
                return;
            }
        }
        const std::optional<core::RollNoteRef> moved = findNoteAtOffset(
            document_->song(), entry.caret.track, entry.caret.staff, entry.caret.measure,
            entry.caret.voice, toOffset, toMidiKey, entry.caret.string);
        if (moved) {
            rollSelection_ = {*moved};
            rollAnchor_ = *moved;
            rollFocus_ = *moved;
            focusRollNote(*moved);
        } else {
            RollSelectionScope preserve(this);
            caretToNote(static_cast<int>(entry.caret.track), static_cast<int>(entry.caret.staff),
                        static_cast<int>(entry.caret.measure), static_cast<int>(entry.caret.voice),
                        static_cast<int>(entry.caret.beat), entry.caret.string);
        }
        selectionMoved();
        return;
    }

    const core::Note* anchorNote = rollNoteAt(song, anchor);
    if (anchorNote == nullptr) {
        return;
    }
    const core::Fraction anchorOrigOffset = rollBeatOffset(song, anchor);
    const core::Fraction anchorAbsOld = songWrittenOffset(song, anchor.measure, anchorOrigOffset);
    const core::Fraction anchorAbsNew = songWrittenOffset(song, toSrcM, toOffset);
    const core::Fraction deltaTime = anchorAbsNew - anchorAbsOld;
    const int deltaPitch = toMidiKey - anchorNote->pitch.midiNumber();
    if (deltaTime == core::Fraction{} && deltaPitch == 0) {
        return;
    }

    struct MovePlan {
        bool isAnchor = false;
        std::size_t track = 0;
        std::size_t staff = 0;
        std::size_t voice = 0;
        std::size_t origMeasure = 0;
        core::Fraction origOffset{};
        core::Fraction origAbs{};
        int origKey = 60;
        int origString = 0;
        std::size_t destMeasure = 0;
        core::Fraction destOffset{};
        int destKey = 60;
        int destString = 0;
    };

    std::vector<MovePlan> plans;
    plans.reserve(rollSelection_.size());
    for (const core::RollNoteRef& ref : rollSelection_) {
        const core::Note* note = rollNoteAt(song, ref);
        if (note == nullptr) {
            continue;
        }
        const core::Fraction origOffset = rollBeatOffset(song, ref);
        const core::Fraction origAbs = songWrittenOffset(song, ref.measure, origOffset);
        const auto destLoc = writtenOffsetToMeasure(song, origAbs + deltaTime);
        const int destKey = note->pitch.midiNumber() + deltaPitch;
        if (!destLoc || !core::isMidi(destKey)) {
            emit editFailed(refusalText(core::Refusal::OutOfRange));
            return;
        }
        const std::size_t destSrcM =
            core::repeatSource(song, song.track(ref.track).staff(ref.staff), destLoc->first);
        plans.push_back({.isAnchor = (ref == anchor),
                         .track = ref.track,
                         .staff = ref.staff,
                         .voice = ref.voice,
                         .origMeasure = ref.measure,
                         .origOffset = origOffset,
                         .origAbs = origAbs,
                         .origKey = note->pitch.midiNumber(),
                         .origString = note->position ? note->position->string : 0,
                         .destMeasure = destSrcM,
                         .destOffset = destLoc->second,
                         .destKey = destKey,
                         .destString = note->position ? note->position->string : 0});
    }
    if (plans.empty()) {
        return;
    }

    const bool reverseOrder =
        deltaTime > core::Fraction{} || (deltaTime == core::Fraction{} && deltaPitch > 0);
    std::ranges::sort(plans, [&](const MovePlan& a, const MovePlan& b) {
        const auto keyA = std::pair{a.origAbs, a.origKey};
        const auto keyB = std::pair{b.origAbs, b.origKey};
        return reverseOrder ? (keyA > keyB) : (keyA < keyB);
    });

    core::Song working = song;
    for (MovePlan& plan : plans) {
        const std::optional<core::RollNoteRef> curRef =
            findNoteAtOffset(working, plan.track, plan.staff, plan.origMeasure, plan.voice,
                             plan.origOffset, plan.origKey, plan.origString);
        if (!curRef) {
            emit editFailed(refusalText(core::Refusal::NothingAtCaret));
            return;
        }
        core::Entry step;
        try {
            step = core::moveRollNote(working, *curRef, plan.destMeasure, plan.destOffset,
                                      plan.destKey);
        } catch (const std::exception& error) {
            emit editFailed(qstring(error.what()));
            return;
        }
        if (step.refused) {
            emit editFailed(refusalText(*step.refused));
            return;
        }
        if (step.command) {
            step.command->apply(working);
        }
        plan.destString = step.caret.string;
    }

    {
        RollSelectionScope preserve(this);
        if (!executeSongBatch(working, "Move note")) {
            return;
        }
    }

    std::vector<core::RollNoteRef> updated;
    std::optional<core::RollNoteRef> movedAnchor;
    for (const MovePlan& plan : plans) {
        if (const auto found =
                findNoteAtOffset(document_->song(), plan.track, plan.staff, plan.destMeasure,
                                 plan.voice, plan.destOffset, plan.destKey, plan.destString)) {
            updated.push_back(*found);
            if (plan.isAnchor) {
                movedAnchor = *found;
            }
        }
    }
    sortAndUniqueRollNotes(updated);
    rollSelection_ = std::move(updated);
    rollFocus_ = movedAnchor ? movedAnchor
                             : (rollSelection_.empty() ? std::nullopt
                                                       : std::optional{rollSelection_.front()});
    rollAnchor_ = rollFocus_;
    if (rollFocus_) {
        focusRollNote(*rollFocus_);
    }
    selectionMoved();
}

void ScoreDocument::moveRollNote(int track, int staff, int measure, int voice, int beat,
                                 int noteIndex, int toMeasure, int toOffsetNum, int toOffsetDen,
                                 int toMidiKey) {
    if (!document_ || track < 0 || staff < 0 || measure < 0 || voice < 0 || beat < 0 ||
        noteIndex < 0 || toMeasure < 0 || toOffsetNum < 0 || toOffsetDen <= 0) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    const auto s = static_cast<std::size_t>(staff);
    const auto m = static_cast<std::size_t>(measure);
    if (t >= song.trackCount() || s >= song.track(t).staffCount() ||
        m >= song.track(t).staff(s).measureCount()) {
        return;
    }
    const std::size_t srcM = core::repeatSource(song, song.track(t).staff(s), m);
    const core::RollNoteRef anchor{.track = t,
                                   .staff = s,
                                   .measure = srcM,
                                   .voice = static_cast<std::size_t>(voice),
                                   .beat = static_cast<std::size_t>(beat),
                                   .note = static_cast<std::size_t>(noteIndex)};
    moveRollNoteTo(anchor, static_cast<std::size_t>(toMeasure),
                   core::Fraction(toOffsetNum, toOffsetDen), toMidiKey);
}

void ScoreDocument::resizeRollNoteLength(const core::RollNoteRef& anchor,
                                         const core::Fraction& targetLen) {
    if (!document_ || !hasCaret(document_->song()) || targetLen <= core::Fraction{}) {
        return;
    }
    const core::Song& song = document_->song();
    const core::Note* anchorNote = rollNoteAt(song, anchor);
    if (anchorNote == nullptr) {
        return;
    }
    if (anchorNote == nullptr) {
        return;
    }

    session_.endTyping();
    const auto singleDur = core::splitIntoDurations(targetLen);
    const bool multi = rollSelection_.size() > 1 &&
                       std::ranges::find(rollSelection_, anchor) != rollSelection_.end();
    if (!multi) {
        const core::Fraction anchorOffset = rollBeatOffset(song, anchor);
        const int anchorKey = anchorNote->pitch.midiNumber();
        const int anchorStr = anchorNote->position ? anchorNote->position->string : 0;
        core::Entry entry;
        try {
            entry = singleDur.size() == 1 ? core::resizeRollNote(song, anchor, singleDur.front())
                                          : core::resizeRollNote(song, anchor, targetLen);
        } catch (const std::exception& error) {
            emit editFailed(qstring(error.what()));
            return;
        }
        if (entry.refused) {
            emit editFailed(refusalText(*entry.refused));
            return;
        }
        if (entry.command) {
            RollSelectionScope preserve(this);
            if (!execute(std::move(entry.command))) {
                return;
            }
        }
        if (singleDur.size() == 1) {
            rollLastDuration_ = singleDur.front();
        }
        const std::optional<core::RollNoteRef> resized = findNoteAtOffset(
            document_->song(), entry.caret.track, entry.caret.staff, entry.caret.measure,
            entry.caret.voice, anchorOffset, anchorKey, anchorStr);
        if (resized) {
            rollSelection_ = {*resized};
            rollAnchor_ = *resized;
            rollFocus_ = *resized;
            focusRollNote(*resized);
        } else {
            RollSelectionScope preserve(this);
            caretToNote(static_cast<int>(entry.caret.track), static_cast<int>(entry.caret.staff),
                        static_cast<int>(entry.caret.measure), static_cast<int>(entry.caret.voice),
                        static_cast<int>(entry.caret.beat), entry.caret.string);
        }
        selectionMoved();
        return;
    }

    const core::Fraction anchorOldLen = rollNoteChainLength(song, anchor);
    const core::Fraction deltaLen = targetLen - anchorOldLen;

    struct ResizePlan {
        bool isAnchor = false;
        std::size_t track = 0;
        std::size_t staff = 0;
        std::size_t measure = 0;
        std::size_t voice = 0;
        std::size_t beat = 0;
        std::size_t note = 0;
        core::Fraction offset{};
        int key = 60;
        int str = 0;
        core::Fraction targetLength{};
    };

    std::vector<ResizePlan> plans;
    plans.reserve(rollSelection_.size());
    for (const core::RollNoteRef& ref : rollSelection_) {
        const core::Note* note = rollNoteAt(song, ref);
        if (note == nullptr) {
            continue;
        }
        const core::Fraction oldLen = rollNoteChainLength(song, ref);
        const core::Fraction nextLen =
            std::max(core::Fraction(1, 64), ref == anchor ? targetLen : (oldLen + deltaLen));
        plans.push_back({.isAnchor = (ref == anchor),
                         .track = ref.track,
                         .staff = ref.staff,
                         .measure = ref.measure,
                         .voice = ref.voice,
                         .beat = ref.beat,
                         .note = ref.note,
                         .offset = rollBeatOffset(song, ref),
                         .key = note->pitch.midiNumber(),
                         .str = note->position ? note->position->string : 0,
                         .targetLength = nextLen});
    }
    if (plans.empty()) {
        return;
    }
    std::ranges::sort(plans, [](const ResizePlan& a, const ResizePlan& b) {
        return std::tie(a.measure, a.beat, a.note) > std::tie(b.measure, b.beat, b.note);
    });

    core::Song working = song;
    for (const ResizePlan& plan : plans) {
        const std::optional<core::RollNoteRef> curRef =
            findNoteAtOffset(working, plan.track, plan.staff, plan.measure, plan.voice, plan.offset,
                             plan.key, plan.str);
        if (!curRef) {
            emit editFailed(refusalText(core::Refusal::NothingAtCaret));
            return;
        }
        const auto parts = core::splitIntoDurations(plan.targetLength);
        core::Entry step;
        try {
            step = parts.size() == 1 ? core::resizeRollNote(working, *curRef, parts.front())
                                     : core::resizeRollNote(working, *curRef, plan.targetLength);
        } catch (const std::exception& error) {
            emit editFailed(qstring(error.what()));
            return;
        }
        if (step.refused) {
            emit editFailed(refusalText(*step.refused));
            return;
        }
        if (step.command) {
            step.command->apply(working);
        }
    }

    {
        RollSelectionScope preserve(this);
        if (!executeSongBatch(working, "Resize note")) {
            return;
        }
    }
    if (singleDur.size() == 1) {
        rollLastDuration_ = singleDur.front();
    }

    std::vector<core::RollNoteRef> updated;
    std::optional<core::RollNoteRef> resizedAnchor;
    for (const ResizePlan& plan : plans) {
        if (const auto found =
                findNoteAtOffset(document_->song(), plan.track, plan.staff, plan.measure,
                                 plan.voice, plan.offset, plan.key, plan.str)) {
            updated.push_back(*found);
            if (plan.isAnchor) {
                resizedAnchor = *found;
            }
        }
    }
    sortAndUniqueRollNotes(updated);
    rollSelection_ = std::move(updated);
    rollFocus_ = resizedAnchor ? resizedAnchor
                               : (rollSelection_.empty() ? std::nullopt
                                                         : std::optional{rollSelection_.front()});
    rollAnchor_ = rollFocus_;
    if (rollFocus_) {
        focusRollNote(*rollFocus_);
    }
    selectionMoved();
}

void ScoreDocument::resizeRollNote(int track, int staff, int measure, int voice, int beat,
                                   int noteIndex, int lengthNum, int lengthDen) {
    if (!document_ || track < 0 || staff < 0 || measure < 0 || voice < 0 || beat < 0 ||
        noteIndex < 0 || lengthNum <= 0 || lengthDen <= 0) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    const auto s = static_cast<std::size_t>(staff);
    const auto m = static_cast<std::size_t>(measure);
    if (t >= song.trackCount() || s >= song.track(t).staffCount() ||
        m >= song.track(t).staff(s).measureCount()) {
        return;
    }
    const std::size_t srcM = core::repeatSource(song, song.track(t).staff(s), m);
    const core::RollNoteRef anchor{.track = t,
                                   .staff = s,
                                   .measure = srcM,
                                   .voice = static_cast<std::size_t>(voice),
                                   .beat = static_cast<std::size_t>(beat),
                                   .note = static_cast<std::size_t>(noteIndex)};
    resizeRollNoteLength(anchor, core::Fraction(lengthNum, lengthDen));
}

void ScoreDocument::removeRollNote(int track, int staff, int measure, int voice, int beat,
                                   int noteIndex) {
    if (!document_ || !hasCaret(document_->song()) || track < 0 || staff < 0 || measure < 0 ||
        voice < 0 || beat < 0 || noteIndex < 0) {
        return;
    }
    const core::Song& song = document_->song();
    const auto t = static_cast<std::size_t>(track);
    const auto s = static_cast<std::size_t>(staff);
    const auto m = static_cast<std::size_t>(measure);
    if (t >= song.trackCount() || s >= song.track(t).staffCount() ||
        m >= song.track(t).staff(s).measureCount()) {
        return;
    }
    const std::size_t srcM = core::repeatSource(song, song.track(t).staff(s), m);
    const core::RollNoteRef target{.track = t,
                                   .staff = s,
                                   .measure = srcM,
                                   .voice = static_cast<std::size_t>(voice),
                                   .beat = static_cast<std::size_t>(beat),
                                   .note = static_cast<std::size_t>(noteIndex)};
    session_.endTyping();
    core::Entry entry;
    try {
        entry = core::removeRollNote(song, target);
    } catch (const std::exception& error) {
        emit editFailed(qstring(error.what()));
        return;
    }
    if (entry.refused) {
        emit editFailed(refusalText(*entry.refused));
        return;
    }
    const bool hadRoll = clearRollSelectionInternal();
    if (entry.command && execute(std::move(entry.command))) {
        if (hadRoll) {
            selectionMoved();
        }
    } else if (hadRoll) {
        selectionMoved();
    }
}

void ScoreDocument::removeRollSelection() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    std::vector<core::RollNoteRef> targets = rollSelection_;
    if (targets.empty()) {
        if (const auto focused = resolveRollFocusRef()) {
            targets.push_back(*focused);
        } else {
            return;
        }
    }
    if (targets.size() == 1) {
        const core::RollNoteRef& r = targets.front();
        removeRollNote(static_cast<int>(r.track), static_cast<int>(r.staff),
                       static_cast<int>(r.measure), static_cast<int>(r.voice),
                       static_cast<int>(r.beat), static_cast<int>(r.note));
        return;
    }

    session_.endTyping();
    std::ranges::sort(targets, [](const core::RollNoteRef& a, const core::RollNoteRef& b) {
        return std::tie(a.measure, a.beat, a.note, a.voice, a.staff, a.track) >
               std::tie(b.measure, b.beat, b.note, b.voice, b.staff, b.track);
    });
    core::Song working = song;
    std::optional<core::Refusal> firstRefusal;
    bool anyChanged = false;
    for (const core::RollNoteRef& r : targets) {
        if (rollNoteAt(working, r) == nullptr) {
            continue;
        }
        core::Entry step;
        try {
            step = core::removeRollNote(working, r);
        } catch (const std::exception& error) {
            emit editFailed(qstring(error.what()));
            return;
        }
        if (step.refused) {
            if (!firstRefusal) {
                firstRefusal = step.refused;
            }
            continue;
        }
        if (step.command) {
            step.command->apply(working);
            anyChanged = true;
        }
    }
    if (!anyChanged) {
        if (firstRefusal) {
            emit editFailed(refusalText(*firstRefusal));
        }
        return;
    }
    const bool hadRoll = clearRollSelectionInternal();
    if (executeSongBatch(working, "Delete note") && hadRoll) {
        selectionMoved();
    }
}

bool ScoreDocument::hasCustomSelectedVelocity() const {
    if (!document_ || !hasCaret(document_->song())) {
        return false;
    }
    const core::Song& song = document_->song();
    if (!rollSelection_.empty()) {
        for (const core::RollNoteRef& ref : rollSelection_) {
            const core::Note* note = rollNoteAt(song, ref);
            if (note != nullptr && note->effects.velocity.isCustom()) {
                return true;
            }
        }
        return false;
    }
    if (hasSelection()) {
        const int firstSel = selectionFirst();
        const int lastSel = selectionLast();
        const std::size_t t = session_.caret().track;
        if (firstSel < 0 || lastSel < firstSel || t >= song.trackCount()) {
            return false;
        }
        const core::Track& trackObj = song.track(t);
        const auto first = static_cast<std::size_t>(firstSel);
        const auto last = static_cast<std::size_t>(lastSel);
        for (std::size_t s = 0; s < trackObj.staffCount(); ++s) {
            const core::Staff& staff = trackObj.staff(s);
            if (first >= staff.measureCount()) {
                continue;
            }
            const std::size_t endM = std::min(last, staff.measureCount() - 1);
            for (std::size_t m = first; m <= endM; ++m) {
                for (const core::Voice& voice : staff.measure(m).voices) {
                    for (const core::Beat& beat : voice.beats) {
                        for (const core::Note& note : beat.notes) {
                            if (note.effects.velocity.isCustom()) {
                                return true;
                            }
                        }
                        for (const core::Grace& grace : beat.graces) {
                            for (const core::Note& note : grace.notes) {
                                if (note.effects.velocity.isCustom()) {
                                    return true;
                                }
                            }
                        }
                    }
                }
            }
        }
        return false;
    }

    const core::Caret c = core::clampCaret(song, session_.caret());
    if (core::onFreeSlot(song, c)) {
        return false;
    }
    const core::Staff& staff = song.track(c.track).staff(c.staff);
    const std::vector<core::Note>& notes =
        staff.measure(c.measure).voices[c.voice].beats[c.beat].notes;
    if (staff.isFretted()) {
        return std::ranges::any_of(notes, [&](const core::Note& note) {
            return note.position && note.position->string == c.string &&
                   note.effects.velocity.isCustom();
        });
    }
    if (staff.clef() == core::Clef::Percussion) {
        const auto pieces = core::drumPieces();
        if (c.string < 1 || static_cast<std::size_t>(c.string - 1) >= pieces.size()) {
            return false;
        }
        const int key = pieces[static_cast<std::size_t>(c.string - 1)].key;
        return std::ranges::any_of(notes, [&](const core::Note& note) {
            return core::drumLaneKey(note) == key && note.effects.velocity.isCustom();
        });
    }
    return std::ranges::any_of(
        notes, [](const core::Note& note) { return note.effects.velocity.isCustom(); });
}

std::vector<core::RollNoteRef> ScoreDocument::resolveRollTargets(bool* fromCaret) const {
    if (fromCaret != nullptr) {
        *fromCaret = false;
    }
    if (!document_ || !hasCaret(document_->song())) {
        return {};
    }
    const core::Song& song = document_->song();
    if (!rollSelection_.empty()) {
        std::vector<core::RollNoteRef> refs;
        refs.reserve(rollSelection_.size());
        for (const core::RollNoteRef& ref : rollSelection_) {
            if (rollNoteAt(song, ref) != nullptr) {
                refs.push_back(ref);
            }
        }
        sortAndUniqueRollNotes(refs);
        return refs;
    }
    if (hasSelection()) {
        const int firstSel = selectionFirst();
        const int lastSel = selectionLast();
        const std::size_t t = session_.caret().track;
        if (firstSel < 0 || lastSel < firstSel || t >= song.trackCount()) {
            return {};
        }
        const core::Track& trackObj = song.track(t);
        const auto first = static_cast<std::size_t>(firstSel);
        const auto last = static_cast<std::size_t>(lastSel);
        std::vector<core::RollNoteRef> refs;
        for (std::size_t s = 0; s < trackObj.staffCount(); ++s) {
            const core::Staff& staff = trackObj.staff(s);
            if (first >= staff.measureCount()) {
                continue;
            }
            const std::size_t endM = std::min(last, staff.measureCount() - 1);
            for (std::size_t m = first; m <= endM; ++m) {
                const core::Measure& measure = staff.measure(m);
                for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
                    const std::vector<core::Beat>& beats = measure.voices[v].beats;
                    for (std::size_t b = 0; b < beats.size(); ++b) {
                        const std::vector<core::Note>& notes = beats[b].notes;
                        for (std::size_t n = 0; n < notes.size(); ++n) {
                            if (!notes[n].effects.tiedFromPrevious) {
                                refs.push_back({.track = t,
                                                .staff = s,
                                                .measure = m,
                                                .voice = v,
                                                .beat = b,
                                                .note = n});
                            }
                        }
                    }
                }
            }
        }
        return refs;
    }

    if (fromCaret != nullptr) {
        *fromCaret = true;
    }
    const core::Caret c = core::clampCaret(song, session_.caret());
    if (core::onFreeSlot(song, c)) {
        return {};
    }
    const core::Staff& staff = song.track(c.track).staff(c.staff);
    const std::size_t srcM = core::repeatSource(song, staff, c.measure);
    if (srcM >= staff.measureCount() ||
        c.beat >= staff.measure(srcM).voices[c.voice].beats.size()) {
        return {};
    }
    const std::vector<core::Note>& notes = staff.measure(srcM).voices[c.voice].beats[c.beat].notes;
    std::optional<int> drumKey;
    if (staff.clef() == core::Clef::Percussion) {
        const auto pieces = core::drumPieces();
        if (c.string < 1 || static_cast<std::size_t>(c.string - 1) >= pieces.size()) {
            return {};
        }
        drumKey = pieces[static_cast<std::size_t>(c.string - 1)].key;
    }
    std::vector<core::RollNoteRef> refs;
    for (std::size_t n = 0; n < notes.size(); ++n) {
        const core::Note& note = notes[n];
        bool match = true;
        if (staff.isFretted()) {
            match = note.position && note.position->string == c.string;
        } else if (drumKey) {
            match = core::drumLaneKey(note) == *drumKey;
        }
        if (match) {
            refs.push_back({.track = c.track,
                            .staff = c.staff,
                            .measure = srcM,
                            .voice = c.voice,
                            .beat = c.beat,
                            .note = n});
        }
    }
    return refs;
}

template <typename BuildEntry>
void ScoreDocument::applyRollEntry(BuildEntry&& buildEntry) {
    const std::vector<core::RollNoteRef> targets = resolveRollTargets();
    if (targets.empty()) {
        emit editFailed(refusalText(core::Refusal::NothingAtCaret));
        return;
    }
    core::Entry entry;
    try {
        entry = buildEntry(document_->song(), targets);
    } catch (const std::exception& error) {
        emit editFailed(qstring(error.what()));
        return;
    }
    if (entry.refused) {
        emit editFailed(refusalText(*entry.refused));
        return;
    }
    if (!entry.command) {
        return;
    }
    session_.endTyping();
    RollSelectionScope preserve(this);
    execute(std::move(entry.command));
}

bool ScoreDocument::applyRollVelocityTargets(
    std::span<const std::pair<core::RollNoteRef, core::NoteVelocity>> updates,
    const std::string& commandName, bool emitRefusal) {
    if (!document_ || updates.empty()) {
        return false;
    }
    const core::Song& song = document_->song();
    struct IndexedUpdate {
        core::RollNoteRef ref{};
        core::NoteVelocity vel{};
        std::size_t order = 0;
    };
    std::vector<IndexedUpdate> indexed;
    indexed.reserve(updates.size());
    for (std::size_t i = 0; i < updates.size(); ++i) {
        core::RollNoteRef ref = updates[i].first;
        if (ref.track < song.trackCount() && ref.voice < core::Measure::kMaxVoices &&
            ref.staff < song.track(ref.track).staffCount() &&
            ref.measure < song.track(ref.track).staff(ref.staff).measureCount()) {
            ref.measure =
                core::repeatSource(song, song.track(ref.track).staff(ref.staff), ref.measure);
        }
        indexed.push_back({.ref = ref, .vel = updates[i].second, .order = i});
    }
    const auto refTuple = [](const core::RollNoteRef& r) noexcept {
        return std::tie(r.track, r.staff, r.measure, r.voice, r.beat, r.note);
    };
    std::ranges::sort(indexed, [&](const IndexedUpdate& a, const IndexedUpdate& b) noexcept {
        const auto ta = refTuple(a.ref);
        const auto tb = refTuple(b.ref);
        if (ta != tb) {
            return ta < tb;
        }
        return a.order > b.order;
    });
    const auto dup =
        std::ranges::unique(indexed, [](const IndexedUpdate& a, const IndexedUpdate& b) noexcept {
            return a.ref == b.ref;
        });
    indexed.erase(dup.begin(), dup.end());
    if (indexed.empty()) {
        return false;
    }

    session_.endTyping();
    if (indexed.size() == 1 && commandName == "Change note velocity") {
        core::Entry entry;
        try {
            entry = core::setRollNoteVelocity(song, indexed.front().ref, indexed.front().vel);
        } catch (const std::exception& error) {
            if (emitRefusal) {
                emit editFailed(qstring(error.what()));
            }
            return false;
        }
        if (entry.refused) {
            if (emitRefusal) {
                emit editFailed(refusalText(*entry.refused));
            }
            return false;
        }
        if (entry.command) {
            return execute(std::move(entry.command));
        }
        return false;
    }

    core::Song working = song;
    std::optional<core::Refusal> firstRefusal;
    bool anyChanged = false;
    for (const IndexedUpdate& item : indexed) {
        if (rollNoteAt(working, item.ref) == nullptr) {
            continue;
        }
        core::Entry step;
        try {
            step = core::setRollNoteVelocity(working, item.ref, item.vel);
        } catch (const std::exception& error) {
            if (emitRefusal) {
                emit editFailed(qstring(error.what()));
            }
            return false;
        }
        if (step.refused) {
            if (!firstRefusal) {
                firstRefusal = step.refused;
            }
            continue;
        }
        if (step.command) {
            step.command->apply(working);
            anyChanged = true;
        }
    }
    if (!anyChanged) {
        if (firstRefusal && emitRefusal) {
            emit editFailed(refusalText(*firstRefusal));
        }
        return false;
    }
    return executeSongBatch(working, commandName);
}

void ScoreDocument::setRollNoteVelocity(int track, int staff, int measure, int voice, int beat,
                                        int noteIndex, int velocity) {
    if (!document_ || !hasCaret(document_->song()) || track < 0 || staff < 0 || measure < 0 ||
        voice < 0 || beat < 0 || noteIndex < 0) {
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
    const std::size_t srcM = core::repeatSource(song, song.track(t).staff(s), m);
    const core::RollNoteRef targetRef{.track = t,
                                      .staff = s,
                                      .measure = srcM,
                                      .voice = v,
                                      .beat = static_cast<std::size_t>(beat),
                                      .note = static_cast<std::size_t>(noteIndex)};
    const int clamped = core::clampVelocity(velocity);
    const core::NoteVelocity wanted{.mode = core::VelocityMode::Value,
                                    .value = static_cast<std::int8_t>(clamped)};

    const bool multi = rollSelection_.size() > 1 && rollNoteAt(song, targetRef) != nullptr &&
                       std::ranges::find(rollSelection_, targetRef) != rollSelection_.end();
    if (!multi) {
        const std::array<std::pair<core::RollNoteRef, core::NoteVelocity>, 1> single{
            std::pair{targetRef, wanted}};
        applyRollVelocityTargets(single, "Change note velocity", true);
        return;
    }

    const bool seqCurrent = sequence_ && states_.follows(SongStates::Follower::Sequence);
    const int anchorOrigVel = effectiveVelocityOf(song, sequence_.get(), seqCurrent, targetRef);
    const int delta = clamped - anchorOrigVel;
    if (delta == 0) {
        return;
    }

    const std::vector<int> origVels =
        resolveEffectiveVelocities(song, sequence_.get(), seqCurrent, rollSelection_);
    std::vector<std::pair<core::RollNoteRef, core::NoteVelocity>> updates;
    updates.reserve(rollSelection_.size());
    for (std::size_t i = 0; i < rollSelection_.size(); ++i) {
        const core::RollNoteRef& ref = rollSelection_[i];
        if (rollNoteAt(song, ref) == nullptr) {
            continue;
        }
        const int nextVel = (ref == targetRef) ? clamped : offsetVelocity(origVels[i], delta);
        updates.emplace_back(ref, core::NoteVelocity{.mode = core::VelocityMode::Value,
                                                     .value = static_cast<std::int8_t>(nextVel)});
    }
    applyRollVelocityTargets(updates, "Change note velocity", true);
}

void ScoreDocument::resetRollNoteVelocities(std::span<const core::RollNoteRef> refs) {
    if (!document_ || refs.empty()) {
        return;
    }
    std::vector<std::pair<core::RollNoteRef, core::NoteVelocity>> updates;
    updates.reserve(refs.size());
    for (const core::RollNoteRef& ref : refs) {
        updates.emplace_back(ref, core::NoteVelocity{});
    }
    applyRollVelocityTargets(updates, "Change note velocity", true);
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
    std::vector<std::pair<core::RollNoteRef, core::NoteVelocity>> updates;
    updates.reserve(targets.size());
    bool anyVelocityChanged = false;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const int nextVel = transform(origVels[i]);
        if (nextVel != origVels[i]) {
            anyVelocityChanged = true;
        }
        updates.emplace_back(targets[i],
                             core::NoteVelocity{.mode = core::VelocityMode::Value,
                                                .value = static_cast<std::int8_t>(nextVel)});
    }
    if (!anyVelocityChanged) {
        return;
    }
    applyRollVelocityTargets(updates, commandName, false);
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
    if (!document_ || !hasCaret(document_->song()) || updates.empty()) {
        return;
    }
    std::vector<std::pair<core::RollNoteRef, core::NoteVelocity>> mapped;
    mapped.reserve(updates.size());
    for (const auto& [ref, velocity] : updates) {
        const int clamped = core::clampVelocity(velocity);
        mapped.emplace_back(ref, core::NoteVelocity{.mode = core::VelocityMode::Value,
                                                    .value = static_cast<std::int8_t>(clamped)});
    }
    const std::string commandName =
        editName.isEmpty() ? std::string("Change note velocity") : editName.toStdString();
    applyRollVelocityTargets(mapped, commandName, false);
}

void ScoreDocument::resetSelectedVelocities() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    if (!rollSelection_.empty()) {
        resetRollNoteVelocities(rollSelection_);
        return;
    }
    const core::Song& song = document_->song();
    if (hasSelection()) {
        const int firstSel = selectionFirst();
        const int lastSel = selectionLast();
        const std::size_t t = session_.caret().track;
        if (firstSel < 0 || lastSel < firstSel || t >= song.trackCount()) {
            return;
        }
        const core::Track& trackObj = song.track(t);
        const auto first = static_cast<std::size_t>(firstSel);
        const auto last = static_cast<std::size_t>(lastSel);
        std::vector<std::unique_ptr<core::Command>> commands;
        for (std::size_t s = 0; s < trackObj.staffCount(); ++s) {
            const core::Staff& staff = trackObj.staff(s);
            if (first >= staff.measureCount()) {
                continue;
            }
            const std::size_t endM = std::min(last, staff.measureCount() - 1);
            for (std::size_t m = first; m <= endM; ++m) {
                const core::Measure& original = staff.measure(m);
                bool measureHasCustom = false;
                for (const core::Voice& voice : original.voices) {
                    for (const core::Beat& beat : voice.beats) {
                        for (const core::Note& note : beat.notes) {
                            if (note.effects.velocity.isCustom()) {
                                measureHasCustom = true;
                                break;
                            }
                        }
                        if (measureHasCustom) {
                            break;
                        }
                        for (const core::Grace& grace : beat.graces) {
                            for (const core::Note& note : grace.notes) {
                                if (note.effects.velocity.isCustom()) {
                                    measureHasCustom = true;
                                    break;
                                }
                            }
                            if (measureHasCustom) {
                                break;
                            }
                        }
                        if (measureHasCustom) {
                            break;
                        }
                    }
                    if (measureHasCustom) {
                        break;
                    }
                }
                if (!measureHasCustom) {
                    continue;
                }
                core::Measure content = original;
                for (core::Voice& voice : content.voices) {
                    for (core::Beat& beat : voice.beats) {
                        for (core::Note& note : beat.notes) {
                            note.effects.velocity = core::NoteVelocity{};
                        }
                        for (core::Grace& grace : beat.graces) {
                            for (core::Note& note : grace.notes) {
                                note.effects.velocity = core::NoteVelocity{};
                            }
                        }
                    }
                }
                commands.push_back(std::make_unique<core::ReplaceMeasure>(
                    t, s, m, std::move(content), "Change note velocity"));
            }
        }
        if (commands.empty()) {
            return;
        }
        session_.endTyping();
        if (commands.size() == 1) {
            execute(std::move(commands.front()));
        } else {
            execute(
                std::make_unique<core::CommandGroup>("Change note velocity", std::move(commands)));
        }
        return;
    }

    session_.endTyping();
    core::Entry entry;
    try {
        entry = core::setNoteVelocity(song, session_.caret(), core::NoteVelocity{});
    } catch (const std::exception& error) {
        emit editFailed(qstring(error.what()));
        return;
    }
    if (entry.refused) {
        emit editFailed(refusalText(*entry.refused));
        return;
    }
    if (entry.command) {
        execute(std::move(entry.command));
    }
}

void ScoreDocument::resetNoteVelocityAt(int track, int staff, int measure, int voice, int beat,
                                        int noteIndex) {
    if (!document_ || !hasCaret(document_->song()) || track < 0 || staff < 0 || measure < 0 ||
        voice < 0 || beat < 0 || noteIndex < 0) {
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
    const std::size_t srcM = core::repeatSource(song, song.track(t).staff(s), m);
    const core::RollNoteRef targetRef{.track = t,
                                      .staff = s,
                                      .measure = srcM,
                                      .voice = v,
                                      .beat = static_cast<std::size_t>(beat),
                                      .note = static_cast<std::size_t>(noteIndex)};
    if (rollSelection_.size() > 1 &&
        std::ranges::find(rollSelection_, targetRef) != rollSelection_.end()) {
        resetRollNoteVelocities(rollSelection_);
        return;
    }
    const std::array<core::RollNoteRef, 1> single{targetRef};
    resetRollNoteVelocities(single);
}

bool ScoreDocument::hasCustomSelectedTiming() const {
    if (!document_ || !hasCaret(document_->song())) {
        return false;
    }
    const core::Song& song = document_->song();
    if (!rollSelection_.empty()) {
        return std::ranges::any_of(rollSelection_, [&](const core::RollNoteRef& ref) {
            return noteHasCustomTiming(song, ref);
        });
    }
    if (hasSelection()) {
        const int firstSel = selectionFirst();
        const int lastSel = selectionLast();
        const std::size_t t = session_.caret().track;
        if (firstSel < 0 || lastSel < firstSel || t >= song.trackCount()) {
            return false;
        }
        const core::Track& trackObj = song.track(t);
        const auto first = static_cast<std::size_t>(firstSel);
        const auto last = static_cast<std::size_t>(lastSel);
        for (std::size_t s = 0; s < trackObj.staffCount(); ++s) {
            const core::Staff& staff = trackObj.staff(s);
            if (first >= staff.measureCount()) {
                continue;
            }
            const std::size_t endM = std::min(last, staff.measureCount() - 1);
            for (std::size_t m = first; m <= endM; ++m) {
                for (const core::Voice& voice : staff.measure(m).voices) {
                    for (const core::Beat& beat : voice.beats) {
                        for (const core::Note& note : beat.notes) {
                            if (note.effects.timing.isCustom()) {
                                return true;
                            }
                        }
                        for (const core::Grace& grace : beat.graces) {
                            for (const core::Note& note : grace.notes) {
                                if (note.effects.timing.isCustom()) {
                                    return true;
                                }
                            }
                        }
                    }
                }
            }
        }
        return false;
    }

    const core::Caret c = core::clampCaret(song, session_.caret());
    if (core::onFreeSlot(song, c)) {
        return false;
    }
    const core::Staff& staff = song.track(c.track).staff(c.staff);
    const std::size_t srcM = core::repeatSource(song, staff, c.measure);
    if (srcM >= staff.measureCount() ||
        c.beat >= staff.measure(srcM).voices[c.voice].beats.size()) {
        return false;
    }
    const std::vector<core::Note>& notes = staff.measure(srcM).voices[c.voice].beats[c.beat].notes;
    for (std::size_t n = 0; n < notes.size(); ++n) {
        const core::Note& note = notes[n];
        bool match = true;
        if (staff.isFretted()) {
            match = note.position && note.position->string == c.string;
        } else if (staff.clef() == core::Clef::Percussion) {
            const auto pieces = core::drumPieces();
            if (c.string < 1 || static_cast<std::size_t>(c.string - 1) >= pieces.size()) {
                return false;
            }
            match = core::drumLaneKey(note) == pieces[static_cast<std::size_t>(c.string - 1)].key;
        }
        if (match && noteHasCustomTiming(song, {.track = c.track,
                                                .staff = c.staff,
                                                .measure = srcM,
                                                .voice = c.voice,
                                                .beat = c.beat,
                                                .note = n})) {
            return true;
        }
    }
    return false;
}

std::vector<int>
ScoreDocument::effectivePlayedLengthTicks(std::span<const core::RollNoteRef> refs) const {
    std::vector<int> out;
    if (!document_ || refs.empty()) {
        return out;
    }
    const core::Song& song = document_->song();
    const bool seqCurrent = sequence_ && states_.follows(SongStates::Follower::Sequence);
    out.reserve(refs.size());
    for (const core::RollNoteRef& rawRef : refs) {
        const core::RollNoteRef attackRef = findRollAttackRef(song, rawRef);
        const core::Note* note = rollNoteAt(song, attackRef);
        if (note != nullptr && note->effects.timing.hasPlayedLength()) {
            out.push_back(static_cast<int>(note->effects.timing.playedLength));
            continue;
        }
        std::optional<int> seqTicks;
        if (seqCurrent && sequence_ != nullptr) {
            const std::span<const audio::PlayedMeasure> measures = sequence_->measures();
            for (const audio::PlayedNote& pn : sequence_->notes()) {
                if (pn.grace == 0 && pn.track == attackRef.track && pn.staff == attackRef.staff &&
                    pn.measure == attackRef.measure && pn.voice == attackRef.voice &&
                    pn.beat == attackRef.beat && pn.note == attackRef.note &&
                    pn.pass < measures.size()) {
                    const audio::PlayedMeasure& pm = measures[pn.pass];
                    const double pmDur = pm.end - pm.start;
                    if (pmDur > 0.0 && pm.measure < song.measureCount()) {
                        const double measTicks =
                            song.measureHeader(pm.measure)
                                .timeSignature.measureLength()
                                .toDouble() *
                            static_cast<double>(core::NoteTiming::kTicksPerWhole);
                        seqTicks = std::clamp(
                            static_cast<int>(std::lround((pn.end - pn.start) * measTicks / pmDur)),
                            1, core::NoteTiming::kMaxLength);
                    }
                    break;
                }
            }
        }
        if (seqTicks) {
            out.push_back(*seqTicks);
        } else {
            const core::Fraction chainLen = rollNoteChainLength(song, attackRef);
            const double rawTicks =
                chainLen.toDouble() * static_cast<double>(core::NoteTiming::kTicksPerWhole);
            out.push_back(std::clamp(static_cast<int>(std::lround(rawTicks)), 1,
                                     core::NoteTiming::kMaxLength));
        }
    }
    return out;
}

bool ScoreDocument::applyRollTimingTargets(
    std::span<const std::pair<core::RollNoteRef, core::NoteTiming>> updates,
    const std::string& commandName, bool emitRefusal) {
    if (!document_ || updates.empty()) {
        return false;
    }
    const core::Song& song = document_->song();
    struct IndexedUpdate {
        core::RollNoteRef ref{};
        core::NoteTiming timing{};
        std::size_t order = 0;
    };
    std::vector<IndexedUpdate> indexed;
    indexed.reserve(updates.size());
    for (std::size_t i = 0; i < updates.size(); ++i) {
        core::RollNoteRef ref = updates[i].first;
        if (ref.track < song.trackCount() && ref.voice < core::Measure::kMaxVoices &&
            ref.staff < song.track(ref.track).staffCount() &&
            ref.measure < song.track(ref.track).staff(ref.staff).measureCount()) {
            ref.measure =
                core::repeatSource(song, song.track(ref.track).staff(ref.staff), ref.measure);
            if (rollNoteAt(song, ref) != nullptr) {
                ref = findRollAttackRef(song, ref);
            }
        }
        indexed.push_back({.ref = ref, .timing = updates[i].second, .order = i});
    }
    const auto refTuple = [](const core::RollNoteRef& r) noexcept {
        return std::tie(r.track, r.staff, r.measure, r.voice, r.beat, r.note);
    };
    std::ranges::sort(indexed, [&](const IndexedUpdate& a, const IndexedUpdate& b) noexcept {
        const auto ta = refTuple(a.ref);
        const auto tb = refTuple(b.ref);
        if (ta != tb) {
            return ta < tb;
        }
        return a.order > b.order;
    });
    const auto dup =
        std::ranges::unique(indexed, [](const IndexedUpdate& a, const IndexedUpdate& b) noexcept {
            return a.ref == b.ref;
        });
    indexed.erase(dup.begin(), dup.end());
    if (indexed.empty()) {
        return false;
    }

    session_.endTyping();
    if (indexed.size() == 1 && commandName == "Change note timing") {
        core::Entry entry;
        try {
            entry = core::setRollNoteTiming(song, indexed.front().ref, indexed.front().timing);
        } catch (const std::exception& error) {
            if (emitRefusal) {
                emit editFailed(qstring(error.what()));
            }
            return false;
        }
        if (entry.refused) {
            if (emitRefusal) {
                emit editFailed(refusalText(*entry.refused));
            }
            return false;
        }
        if (entry.command) {
            RollSelectionScope preserve(this);
            return execute(std::move(entry.command));
        }
        return false;
    }

    core::Song working = song;
    std::optional<core::Refusal> firstRefusal;
    bool anyChanged = false;
    for (const IndexedUpdate& item : indexed) {
        if (rollNoteAt(working, item.ref) == nullptr) {
            if (!firstRefusal) {
                firstRefusal = core::Refusal::NothingAtCaret;
            }
            continue;
        }
        core::Entry step;
        try {
            step = core::setRollNoteTiming(working, item.ref, item.timing);
        } catch (const std::exception& error) {
            if (emitRefusal) {
                emit editFailed(qstring(error.what()));
            }
            return false;
        }
        if (step.refused) {
            if (!firstRefusal) {
                firstRefusal = step.refused;
            }
            continue;
        }
        if (step.command) {
            step.command->apply(working);
            anyChanged = true;
        }
    }
    if (!anyChanged) {
        if (firstRefusal && emitRefusal) {
            emit editFailed(refusalText(*firstRefusal));
        }
        return false;
    }
    RollSelectionScope preserve(this);
    return executeSongBatch(working, commandName);
}

void ScoreDocument::setRollNoteTiming(int track, int staff, int measure, int voice, int beat,
                                      int noteIndex, int startOffset, int playedLength) {
    if (!document_ || !hasCaret(document_->song()) || track < 0 || staff < 0 || measure < 0 ||
        voice < 0 || beat < 0 || noteIndex < 0) {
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
    const std::size_t srcM = core::repeatSource(song, song.track(t).staff(s), m);
    const core::RollNoteRef targetRef{.track = t,
                                      .staff = s,
                                      .measure = srcM,
                                      .voice = v,
                                      .beat = static_cast<std::size_t>(beat),
                                      .note = static_cast<std::size_t>(noteIndex)};
    const int clampedOffset = std::clamp(startOffset, -core::NoteTiming::kMaxStartOffset,
                                         core::NoteTiming::kMaxStartOffset);
    const int clampedLength = std::clamp(playedLength, 0, core::NoteTiming::kMaxLength);
    const core::NoteTiming wanted{.startOffset = static_cast<std::int16_t>(clampedOffset),
                                  .playedLength = static_cast<std::uint16_t>(clampedLength)};
    const std::array<std::pair<core::RollNoteRef, core::NoteTiming>, 1> single{
        std::pair{targetRef, wanted}};
    applyRollTimingTargets(single, "Change note timing", true);
}

void ScoreDocument::applyRollTimings(
    std::span<const std::pair<core::RollNoteRef, core::NoteTiming>> updates,
    const QString& editName) {
    if (!document_ || !hasCaret(document_->song()) || updates.empty()) {
        return;
    }
    const std::string commandName =
        editName.isEmpty() ? std::string("Change note timing") : editName.toStdString();
    applyRollTimingTargets(updates, commandName, false);
}

void ScoreDocument::resetSelectedTiming() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    if (!rollSelection_.empty()) {
        std::vector<std::pair<core::RollNoteRef, core::NoteTiming>> updates;
        updates.reserve(rollSelection_.size());
        for (const core::RollNoteRef& ref : rollSelection_) {
            updates.emplace_back(ref, core::NoteTiming{});
        }
        applyRollTimingTargets(updates, "Reset played timing to notation", true);
        return;
    }
    const core::Song& song = document_->song();
    if (hasSelection()) {
        const int firstSel = selectionFirst();
        const int lastSel = selectionLast();
        const std::size_t t = session_.caret().track;
        if (firstSel < 0 || lastSel < firstSel || t >= song.trackCount()) {
            return;
        }
        const core::Track& trackObj = song.track(t);
        const auto first = static_cast<std::size_t>(firstSel);
        const auto last = static_cast<std::size_t>(lastSel);
        std::vector<std::unique_ptr<core::Command>> commands;
        for (std::size_t s = 0; s < trackObj.staffCount(); ++s) {
            const core::Staff& staff = trackObj.staff(s);
            if (first >= staff.measureCount()) {
                continue;
            }
            const std::size_t endM = std::min(last, staff.measureCount() - 1);
            for (std::size_t m = first; m <= endM; ++m) {
                const core::Measure& original = staff.measure(m);
                bool measureHasCustom = false;
                for (const core::Voice& voice : original.voices) {
                    for (const core::Beat& beat : voice.beats) {
                        for (const core::Note& note : beat.notes) {
                            if (note.effects.timing.isCustom()) {
                                measureHasCustom = true;
                                break;
                            }
                        }
                        if (measureHasCustom) {
                            break;
                        }
                        for (const core::Grace& grace : beat.graces) {
                            for (const core::Note& note : grace.notes) {
                                if (note.effects.timing.isCustom()) {
                                    measureHasCustom = true;
                                    break;
                                }
                            }
                            if (measureHasCustom) {
                                break;
                            }
                        }
                        if (measureHasCustom) {
                            break;
                        }
                    }
                    if (measureHasCustom) {
                        break;
                    }
                }
                if (!measureHasCustom) {
                    continue;
                }
                core::Measure content = original;
                for (core::Voice& voice : content.voices) {
                    for (core::Beat& beat : voice.beats) {
                        for (core::Note& note : beat.notes) {
                            note.effects.timing = core::NoteTiming{};
                        }
                        for (core::Grace& grace : beat.graces) {
                            for (core::Note& note : grace.notes) {
                                note.effects.timing = core::NoteTiming{};
                            }
                        }
                    }
                }
                commands.push_back(std::make_unique<core::ReplaceMeasure>(
                    t, s, m, std::move(content), "Reset played timing to notation"));
            }
        }
        if (commands.empty()) {
            return;
        }
        session_.endTyping();
        if (commands.size() == 1) {
            execute(std::move(commands.front()));
        } else {
            execute(std::make_unique<core::CommandGroup>("Reset played timing to notation",
                                                         std::move(commands)));
        }
        return;
    }

    session_.endTyping();
    core::Song working = song;
    core::Entry entry;
    try {
        entry = core::setNoteTiming(working, session_.caret(), core::NoteTiming{});
    } catch (const std::exception& error) {
        emit editFailed(qstring(error.what()));
        return;
    }
    if (entry.refused) {
        emit editFailed(refusalText(*entry.refused));
        return;
    }
    if (entry.command) {
        entry.command->apply(working);
        executeSongBatch(working, "Reset played timing to notation");
    }
}

void ScoreDocument::resetNoteTimingAt(int track, int staff, int measure, int voice, int beat,
                                      int noteIndex) {
    if (!document_ || !hasCaret(document_->song()) || track < 0 || staff < 0 || measure < 0 ||
        voice < 0 || beat < 0 || noteIndex < 0) {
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
    const std::size_t srcM = core::repeatSource(song, song.track(t).staff(s), m);
    const core::RollNoteRef targetRef{.track = t,
                                      .staff = s,
                                      .measure = srcM,
                                      .voice = v,
                                      .beat = static_cast<std::size_t>(beat),
                                      .note = static_cast<std::size_t>(noteIndex)};
    if (rollSelection_.size() > 1 &&
        std::ranges::find(rollSelection_, targetRef) != rollSelection_.end()) {
        std::vector<std::pair<core::RollNoteRef, core::NoteTiming>> updates;
        updates.reserve(rollSelection_.size());
        for (const core::RollNoteRef& ref : rollSelection_) {
            updates.emplace_back(ref, core::NoteTiming{});
        }
        applyRollTimingTargets(updates, "Reset played timing to notation", true);
        return;
    }
    const std::array<std::pair<core::RollNoteRef, core::NoteTiming>, 1> single{
        std::pair{targetRef, core::NoteTiming{}}};
    applyRollTimingTargets(single, "Reset played timing to notation", true);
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
    applyRollEntry([&options](const core::Song& song, std::span<const core::RollNoteRef> targets) {
        return core::quantizePlayedStarts(song, targets, options);
    });
}

void ScoreDocument::humanizeSelectedNotes(double amount, quint64 seed) {
    if (!document_ || !hasCaret(document_->song()) || !std::isfinite(amount)) {
        return;
    }
    const double clampedAmount = std::clamp(amount, 0.0, 1.0);
    applyRollEntry([this, clampedAmount, seed](const core::Song& song,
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
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    const int deltaString = up ? -1 : 1;
    session_.endTyping();
    if (rollSelection_.size() <= 1) {
        const core::RollNoteRef target =
            !rollSelection_.empty() ? rollSelection_.front()
                                    : resolveRollFocusRef().value_or(
                                          core::RollNoteRef{.track = session_.caret().track,
                                                            .staff = session_.caret().staff,
                                                            .measure = session_.caret().measure,
                                                            .voice = session_.caret().voice,
                                                            .beat = session_.caret().beat,
                                                            .note = 0});
        const core::Note* notePtr = rollNoteAt(song, target);
        if (notePtr == nullptr) {
            emit editFailed(refusalText(core::Refusal::NothingAtCaret));
            return;
        }
        const core::Fraction origOffset = rollBeatOffset(song, target);
        const int origKey = notePtr->pitch.midiNumber();
        const int origString = rollNoteString(song, target);
        const core::Caret at{.track = target.track,
                             .staff = target.staff,
                             .measure = target.measure,
                             .voice = target.voice,
                             .beat = target.beat,
                             .string = origString};
        core::Entry entry;
        try {
            entry = core::shiftNoteString(song, at, deltaString);
        } catch (const std::exception& error) {
            emit editFailed(qstring(error.what()));
            return;
        }
        if (entry.refused) {
            emit editFailed(refusalText(*entry.refused));
            return;
        }
        if (entry.command) {
            RollSelectionScope preserve(this);
            if (!execute(std::move(entry.command))) {
                return;
            }
        }
        if (const auto moved = findNoteAtOffset(
                document_->song(), entry.caret.track, entry.caret.staff, entry.caret.measure,
                entry.caret.voice, origOffset, origKey, entry.caret.string)) {
            if (!rollSelection_.empty()) {
                rollSelection_ = {*moved};
                rollAnchor_ = *moved;
                rollFocus_ = *moved;
            }
            RollSelectionScope preserve(this);
            caretToNote(static_cast<int>(moved->track), static_cast<int>(moved->staff),
                        static_cast<int>(moved->measure), static_cast<int>(moved->voice),
                        static_cast<int>(moved->beat), entry.caret.string);
        }
        if (!rollSelection_.empty()) {
            selectionMoved();
        }
        return;
    }

    struct StringPlan {
        bool isFocus = false;
        std::size_t track = 0;
        std::size_t staff = 0;
        std::size_t measure = 0;
        std::size_t voice = 0;
        core::Fraction offset{};
        int key = 60;
        int origString = 1;
        int destString = 1;
    };

    std::vector<StringPlan> plans;
    plans.reserve(rollSelection_.size());
    for (const core::RollNoteRef& ref : rollSelection_) {
        const core::Note* note = rollNoteAt(song, ref);
        if (note == nullptr) {
            continue;
        }
        plans.push_back({.isFocus = (rollFocus_ && ref == *rollFocus_),
                         .track = ref.track,
                         .staff = ref.staff,
                         .measure = ref.measure,
                         .voice = ref.voice,
                         .offset = rollBeatOffset(song, ref),
                         .key = note->pitch.midiNumber(),
                         .origString = rollNoteString(song, ref),
                         .destString = rollNoteString(song, ref)});
    }
    if (plans.empty()) {
        return;
    }

    core::Song working = song;
    std::optional<core::Refusal> firstRefusal;
    bool anyChanged = false;
    for (StringPlan& plan : plans) {
        const auto curRef = findNoteAtOffset(working, plan.track, plan.staff, plan.measure,
                                             plan.voice, plan.offset, plan.key, plan.origString);
        if (!curRef) {
            continue;
        }
        const core::Caret at{.track = curRef->track,
                             .staff = curRef->staff,
                             .measure = curRef->measure,
                             .voice = curRef->voice,
                             .beat = curRef->beat,
                             .string = plan.origString};
        core::Entry step;
        try {
            step = core::shiftNoteString(working, at, deltaString);
        } catch (const std::exception& error) {
            emit editFailed(qstring(error.what()));
            return;
        }
        if (step.refused) {
            if (!firstRefusal) {
                firstRefusal = step.refused;
            }
            continue;
        }
        if (step.command) {
            step.command->apply(working);
            plan.destString = step.caret.string;
            anyChanged = true;
        }
    }
    if (!anyChanged) {
        if (firstRefusal) {
            emit editFailed(refusalText(*firstRefusal));
        }
        return;
    }
    {
        RollSelectionScope preserve(this);
        if (!executeSongBatch(working, "Move note to another string")) {
            return;
        }
    }
    std::vector<core::RollNoteRef> updated;
    std::optional<core::RollNoteRef> nextFocus;
    for (const StringPlan& plan : plans) {
        if (const auto found =
                findNoteAtOffset(document_->song(), plan.track, plan.staff, plan.measure,
                                 plan.voice, plan.offset, plan.key, plan.destString)) {
            updated.push_back(*found);
            if (plan.isFocus) {
                nextFocus = *found;
            }
        }
    }
    sortAndUniqueRollNotes(updated);
    rollSelection_ = std::move(updated);
    rollFocus_ =
        nextFocus ? nextFocus
                  : (rollSelection_.empty() ? std::nullopt : std::optional{rollSelection_.front()});
    rollAnchor_ = rollFocus_;
    if (rollFocus_) {
        focusRollNote(*rollFocus_);
    }
    selectionMoved();
}

void ScoreDocument::moveRollSelectionTime(int steps, int stepNum, int stepDen) {
    if (steps == 0 || !document_ || !hasCaret(document_->song())) {
        return;
    }
    const std::optional<core::RollNoteRef> anchor = resolveRollFocusRef();
    if (!anchor) {
        return;
    }
    const core::Song& song = document_->song();
    const core::Note* anchorNote = rollNoteAt(song, *anchor);
    if (anchorNote == nullptr) {
        return;
    }
    const core::Fraction step = (stepNum > 0 && stepDen > 0)
                                    ? core::Fraction(stepNum, stepDen)
                                    : core::Duration(rollLastDuration_.value()).length();
    const core::Fraction anchorOldAbs =
        songWrittenOffset(song, anchor->measure, rollBeatOffset(song, *anchor));
    const core::Fraction anchorNewAbs = anchorOldAbs + core::Fraction(steps) * step;
    const auto dest = writtenOffsetToMeasure(song, anchorNewAbs);
    if (!dest) {
        emit editFailed(refusalText(core::Refusal::OutOfRange));
        return;
    }
    moveRollNoteTo(*anchor, dest->first, dest->second, anchorNote->pitch.midiNumber());
}

namespace {
core::Fraction steppedLength(core::Fraction origLen, int steps, int stepNum, int stepDen) {
    core::Fraction targetLen = origLen;
    if (stepNum > 0 && stepDen > 0) {
        const core::Fraction step(stepNum, stepDen);
        const core::Fraction delta = core::Fraction(steps) * step;
        if (origLen + delta > core::Fraction{}) {
            targetLen = origLen + delta;
        } else {
            for (int s = 0; s < -steps; ++s) {
                targetLen = std::max(core::Fraction(1, 64), targetLen / core::Fraction(2));
            }
        }
    } else {
        const auto single = core::splitIntoDurations(origLen);
        bool stepped = false;
        if (single.size() == 1 && single.front().dots() == 0 && single.front().tuplet().isNone()) {
            const auto& vals = core::EditSession::kInputValues;
            const auto it = std::ranges::find(vals, single.front().value());
            if (it != vals.end()) {
                const int idx = static_cast<int>(it - vals.begin());
                const int nextIdx = idx - steps;
                if (nextIdx >= 0 && nextIdx < static_cast<int>(vals.size())) {
                    targetLen = core::Duration(vals[static_cast<std::size_t>(nextIdx)]).length();
                    stepped = true;
                }
            }
        }
        if (!stepped) {
            const core::Fraction unit(1, 8);
            targetLen = std::max(core::Fraction(1, 64), origLen + core::Fraction(steps) * unit);
        }
    }
    return targetLen;
}
} // namespace

QVariantMap ScoreDocument::selectedNotePreview() const {
    if (!document_ || rollSelection_.size() != 1) {
        return {};
    }
    const auto& song = document_->song();
    const auto& ref = rollSelection_.front();
    const auto* note = rollNoteAt(song, ref);
    if (!note) {
        return {};
    }
    const auto length = rollNoteChainLength(song, ref);
    const auto showLength = [](core::Fraction value) {
        return QStringLiteral("%1/%2").arg(value.numerator()).arg(value.denominator());
    };
    const auto key = note->pitch.midiNumber();
    const auto pitchAt = [](int midi) {
        return core::isMidi(midi) ? QString::fromStdString(core::Pitch::fromMidi(midi).toString())
                                  : QString{};
    };
    const bool current = sequence_ && states_.follows(SongStates::Follower::Sequence);
    const int velocity = effectiveVelocityOf(song, sequence_.get(), current, ref);
    const auto& fx = note->effects;
    return {{QStringLiteral("pitch"), QString::fromStdString(note->pitch.toString())},
            {QStringLiteral("midi"), key},
            {QStringLiteral("pitchUp"), pitchAt(key + 1)},
            {QStringLiteral("pitchDown"), pitchAt(key - 1)},
            {QStringLiteral("length"), showLength(length)},
            {QStringLiteral("lengthUp"), showLength(steppedLength(length, 1, 0, 0))},
            {QStringLiteral("lengthDown"), showLength(steppedLength(length, -1, 0, 0))},
            {QStringLiteral("velocity"), velocity},
            {QStringLiteral("velocityUp"), offsetVelocity(velocity, 10)},
            {QStringLiteral("velocityDown"), offsetVelocity(velocity, -10)},
            {QStringLiteral("accent"), fx.accent != core::Accent::None},
            {QStringLiteral("staccato"), fx.staccato},
            {QStringLiteral("vibrato"), fx.vibrato != core::Vibrato::None},
            {QStringLiteral("dynamic"), static_cast<int>(fx.dynamic)}};
}

void ScoreDocument::resizeRollSelectionBy(int steps, int stepNum, int stepDen) {
    if (steps == 0 || !document_ || !hasCaret(document_->song())) {
        return;
    }
    const std::optional<core::RollNoteRef> anchor = resolveRollFocusRef();
    if (!anchor) {
        return;
    }
    const core::Song& song = document_->song();
    const core::Fraction origLen = rollNoteChainLength(song, *anchor);
    if (!(origLen > core::Fraction{})) {
        return;
    }
    resizeRollNoteLength(*anchor, steppedLength(origLen, steps, stepNum, stepDen));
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
    const std::optional<core::RollNoteRef> prevAnchor =
        extendSelection
            ? (rollAnchor_ && rollNoteAt(song, *rollAnchor_) != nullptr ? rollAnchor_
                                                                        : std::optional{current})
            : std::nullopt;

    if (extendSelection) {
        const std::vector<core::RollNoteRef> ordered =
            notesLaneOrderedNotes(song, next->track, next->staff, next->voice);
        const core::RollNoteRef anchor = prevAnchor.value_or(*next);
        rollAnchor_ = anchor;
        const auto anchorIt = std::ranges::find(ordered, anchor);
        const auto targetIt = std::ranges::find(ordered, *next);
        if (anchorIt != ordered.end() && targetIt != ordered.end()) {
            const auto first = std::min(anchorIt, targetIt);
            const auto last = std::max(anchorIt, targetIt);
            rollSelection_.assign(first, last + 1);
        } else {
            rollSelection_ = {anchor, *next};
        }
        sortAndUniqueRollNotes(rollSelection_);
    } else {
        rollSelection_ = {*next};
        rollAnchor_ = *next;
    }
    rollFocus_ = *next;
    if (rollNoteAt(song, *next) != nullptr) {
        rollLastDuration_ = song.track(next->track)
                                .staff(next->staff)
                                .measure(next->measure)
                                .voices[next->voice]
                                .beats[next->beat]
                                .duration;
    }
    focusRollNote(*next);
    selectionMoved();
}

void ScoreDocument::copy() {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    const core::Song& song = document_->song();
    if (!rollSelection_.empty()) {
        const auto [minM, maxM] = rollMeasureSpan(rollSelection_);
        const std::size_t count = maxM - minM + 1;
        const std::size_t firstTrack = track_ == kAllTracks ? 0 : rollSelection_.front().track;
        const std::size_t trackCount = track_ == kAllTracks ? 0 : 1;
        session_.clipboard()->hold(core::copyMeasures(song, minM, count, firstTrack, trackCount));
        emit clipboardChanged();
        emit notice(count == 1 ? tr("Copied measure %1.").arg(minM + 1)
                               : tr("Copied measures %1-%2.").arg(minM + 1).arg(maxM + 1));
        return;
    }
    const core::EditSession::Measures copied = session_.copy(song);
    emit clipboardChanged();
    emit notice(copied.count == 1
                    ? tr("Copied measure %1.").arg(copied.first + 1)
                    : tr("Copied measures %1-%2.").arg(copied.first + 1).arg(copied.last() + 1));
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
    bool changed = false;
    try {
        changed =
            session_.paste(*document_, insert ? core::PasteMode::Insert : core::PasteMode::Replace);
    } catch (const std::out_of_range&) {
        emit editFailed(tr("The song has fewer tracks than were copied."));
        return;
    } catch (const std::invalid_argument&) {
        emit editFailed(tr("Those measures do not fit this track."));
        return;
    } catch (const std::length_error&) {
        emit editFailed(tr("The song cannot hold more measures."));
        return;
    } catch (const std::exception& error) {
        emit editFailed(qstring(error.what()));
    }
    const bool hadRoll = changed && clearRollSelectionInternal();
    showEdit(changed);
    if (hadRoll) {
        selectionMoved();
    }
}

void ScoreDocument::transposeSelection(int semitones) {
    if (!document_ || !hasCaret(document_->song())) {
        return;
    }
    if (!rollSelection_.empty()) {
        if (semitones == 0) {
            return;
        }
        const core::Song& song = document_->song();
        struct TransposePlan {
            bool isFocus = false;
            std::size_t track = 0;
            std::size_t staff = 0;
            std::size_t measure = 0;
            std::size_t voice = 0;
            core::Fraction offset{};
            int origKey = 60;
            int destKey = 60;
            int origString = 0;
            int destString = 0;
        };
        std::vector<TransposePlan> plans;
        plans.reserve(rollSelection_.size());
        for (const core::RollNoteRef& ref : rollSelection_) {
            const core::Note* note = rollNoteAt(song, ref);
            if (note == nullptr) {
                continue;
            }
            const int origKey = note->pitch.midiNumber();
            const int destKey = origKey + semitones;
            if (!core::isMidi(destKey)) {
                emit editFailed(onStrings(song, session_.caret())
                                    ? tr("A note would leave the range or the neck.")
                                    : tr("A note would leave the range."));
                return;
            }
            plans.push_back({.isFocus = (rollFocus_ && ref == *rollFocus_),
                             .track = ref.track,
                             .staff = ref.staff,
                             .measure = ref.measure,
                             .voice = ref.voice,
                             .offset = rollBeatOffset(song, ref),
                             .origKey = origKey,
                             .destKey = destKey,
                             .origString = note->position ? note->position->string : 0,
                             .destString = note->position ? note->position->string : 0});
        }
        if (plans.empty()) {
            return;
        }
        std::ranges::sort(plans, [&](const TransposePlan& a, const TransposePlan& b) {
            const auto ka = std::tie(a.measure, a.offset, a.origKey);
            const auto kb = std::tie(b.measure, b.offset, b.origKey);
            return semitones > 0 ? (ka > kb) : (ka < kb);
        });
        core::Song working = song;
        for (TransposePlan& plan : plans) {
            const auto cur =
                findNoteAtOffset(working, plan.track, plan.staff, plan.measure, plan.voice,
                                 plan.offset, plan.origKey, plan.origString);
            if (!cur) {
                continue;
            }
            core::Entry step;
            try {
                step = core::moveRollNote(working, *cur, plan.measure, plan.offset, plan.destKey);
            } catch (const std::exception& error) {
                emit editFailed(qstring(error.what()));
                return;
            }
            if (step.refused) {
                emit editFailed(refusalText(*step.refused));
                return;
            }
            if (step.command) {
                step.command->apply(working);
            }
            plan.destString = step.caret.string;
        }
        {
            RollSelectionScope preserve(this);
            if (!executeSongBatch(working, "Transpose")) {
                return;
            }
        }
        std::vector<core::RollNoteRef> updated;
        std::optional<core::RollNoteRef> nextFocus;
        for (const TransposePlan& plan : plans) {
            if (const auto found =
                    findNoteAtOffset(document_->song(), plan.track, plan.staff, plan.measure,
                                     plan.voice, plan.offset, plan.destKey, plan.destString)) {
                updated.push_back(*found);
                if (plan.isFocus) {
                    nextFocus = *found;
                }
            }
        }
        sortAndUniqueRollNotes(updated);
        rollSelection_ = std::move(updated);
        rollFocus_ = nextFocus ? nextFocus
                               : (rollSelection_.empty() ? std::nullopt
                                                         : std::optional{rollSelection_.front()});
        rollAnchor_ = rollFocus_;
        if (rollFocus_) {
            focusRollNote(*rollFocus_);
        }
        selectionMoved();
        return;
    }
    try {
        if (session_.transpose(*document_, semitones)) {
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

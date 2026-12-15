// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chord_positions_model.hpp"

#include <ghostnote/core/chord_builder.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/names.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace ghostnote::app {

namespace {

[[nodiscard]] core::Fraction beatOffsetInMeasure(const core::Song& song, const core::Caret& caret) {
    if (caret.track >= song.trackCount()) {
        return {};
    }
    const auto& track = song.track(caret.track);
    if (caret.staff >= track.staffCount() || caret.measure >= song.measureCount()) {
        return {};
    }
    const core::Measure& measure = track.staff(caret.staff).measure(caret.measure);
    if (caret.voice >= measure.voices.size()) {
        return {};
    }
    const auto& beats = measure.voices[caret.voice].beats;
    core::Fraction offset{};
    const std::size_t limit = std::min(caret.beat, beats.size());
    for (std::size_t i = 0; i < limit; ++i) {
        offset = offset + beats[i].duration.length();
    }
    const core::Fraction measureLength =
        song.measureHeader(caret.measure).timeSignature.measureLength();
    if (offset >= measureLength && measureLength > core::Fraction{}) {
        return {};
    }
    return offset;
}

[[nodiscard]] QVariantList
diagramStringsToVariant(const std::vector<core::ChordDiagramString>& strings) {
    QVariantList list;
    list.reserve(static_cast<qsizetype>(strings.size()));
    for (const core::ChordDiagramString& s : strings) {
        QVariantMap item;
        item.insert(QStringLiteral("string"), s.string);
        item.insert(QStringLiteral("fret"), s.fret);
        item.insert(QStringLiteral("physicalFret"), s.physicalFret);
        item.insert(QStringLiteral("finger"), s.finger);
        item.insert(QStringLiteral("muted"), s.muted);
        item.insert(QStringLiteral("open"), s.open);
        item.insert(QStringLiteral("midi"), s.midi ? QVariant(*s.midi) : QVariant());
        item.insert(QStringLiteral("pitchName"), QString::fromStdString(s.pitchName));
        list.append(item);
    }
    return list;
}

[[nodiscard]] QVariantList barresToVariant(const std::vector<core::BarreSpan>& barres) {
    QVariantList list;
    list.reserve(static_cast<qsizetype>(barres.size()));
    for (const core::BarreSpan& b : barres) {
        list.append(QVariantMap{
            {QStringLiteral("finger"), b.finger},
            {QStringLiteral("fret"), b.fret},
            {QStringLiteral("highString"), b.highString},
            {QStringLiteral("lowString"), b.lowString},
        });
    }
    return list;
}

[[nodiscard]] QVariantList intVectorToVariant(const std::vector<int>& values) {
    QVariantList list;
    list.reserve(static_cast<qsizetype>(values.size()));
    for (const int v : values) {
        list.append(v);
    }
    return list;
}

[[nodiscard]] QStringList stringVectorToQStringList(const std::vector<std::string>& values) {
    QStringList list;
    list.reserve(static_cast<qsizetype>(values.size()));
    for (const std::string& v : values) {
        list.append(QString::fromStdString(v));
    }
    return list;
}

} // namespace

ChordPositionsModel::ChordPositionsModel(QObject* parent)
    : QAbstractListModel(parent), cache_(std::make_shared<core::ChordSearchCache>()),
      cacheMutex_(std::make_shared<std::mutex>()),
      searchLane_(this, [this] { emit searchingChanged(); }) {
    auditionTimer_.setInterval(45);
    connect(&auditionTimer_, &QTimer::timeout, this, &ChordPositionsModel::tickAudition);
    refreshPreview();
}

ChordPositionsModel::~ChordPositionsModel() {
    stopAudition();
    searchLane_.drop();
}

void ChordPositionsModel::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::songChanged, this,
                &ChordPositionsModel::onContextInvalidated);
        connect(document_, &ScoreDocument::songReplaced, this,
                &ChordPositionsModel::onContextInvalidated);
        connect(document_, &ScoreDocument::trackChanged, this,
                &ChordPositionsModel::onContextInvalidated);
        connect(document_, &ScoreDocument::caretChanged, this,
                &ChordPositionsModel::onContextInvalidated);
    }
    emit documentChanged();
    emit trackSoundChanged();
    onContextInvalidated();
}

void ChordPositionsModel::setAudio(AudioController* audio) {
    if (audio == audio_) {
        return;
    }
    stopAudition();
    audio_ = audio;
    emit audioChanged();
    emit trackSoundChanged();
}

void ChordPositionsModel::setActive(bool active) {
    if (active == active_) {
        return;
    }
    active_ = active;
    emit activeChanged();
    if (!active_) {
        ++generation_;
        stopAudition();
        searchLane_.drop();
        clearResults();
        return;
    }
    requestedOffset_ = 0;
    scheduleSearch();
}

void ChordPositionsModel::setChordSymbol(const QString& symbol) {
    if (symbol == chordSymbol_) {
        return;
    }
    chordSymbol_ = symbol;
    emit chordSymbolChanged();
    requestedOffset_ = 0;
    if (active_) {
        stopAudition();
        scheduleSearch();
    }
}

void ChordPositionsModel::setPageSize(int size) {
    const int clamped = std::clamp(size, 1, 48);
    if (clamped == pageSize_) {
        return;
    }
    pageSize_ = clamped;
    emit pageSizeChanged();
    requestedOffset_ = 0;
    if (active_) {
        stopAudition();
        scheduleSearch();
    }
}

QString ChordPositionsModel::status() const {
    const std::string_view key = core::nameOf(page_.status);
    return QString::fromUtf8(key.data(), static_cast<qsizetype>(key.size()));
}

QString ChordPositionsModel::limitation() const {
    return QString::fromStdString(page_.limitation);
}

QString ChordPositionsModel::suggestionReason() const {
    return QString::fromStdString(page_.suggestionReason);
}

QString ChordPositionsModel::trackSoundName() const {
    if (!document_) {
        return {};
    }
    const int trackIdx = std::max(0, document_->caretTrack());
    if (audio_) {
        const QString sound = audio_->trackSound(trackIdx);
        if (!sound.isEmpty()) {
            return sound;
        }
    }
    if (const core::Song* song = document_->editedSong()) {
        if (static_cast<std::size_t>(trackIdx) < song->trackCount()) {
            return QString::fromStdString(
                song->track(static_cast<std::size_t>(trackIdx)).instrument().name);
        }
    }
    return {};
}

quint64 ChordPositionsModel::cacheBytes() const noexcept {
    std::scoped_lock lock(*cacheMutex_);
    return cache_ ? static_cast<quint64>(cache_->cachedBytes()) : 0;
}

int ChordPositionsModel::cacheEntries() const noexcept {
    std::scoped_lock lock(*cacheMutex_);
    return cache_ ? static_cast<int>(cache_->entryCount()) : 0;
}

int ChordPositionsModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(page_.cards.size());
}

QVariant ChordPositionsModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 ||
        static_cast<std::size_t>(index.row()) >= page_.cards.size()) {
        return {};
    }
    const core::ChordPositionCard& card = page_.cards[static_cast<std::size_t>(index.row())];
    switch (role) {
    case RankRole:
        return static_cast<qulonglong>(card.rank);
    case ShapeTextRole:
        return QString::fromStdString(card.shapeText);
    case FrettedRole:
        return card.fretted;
    case BaseFretRole:
        return card.baseFret;
    case LowestFretRole:
        return card.lowestFret;
    case HighestFretRole:
        return card.highestFret;
    case CapoRole:
        return card.capo;
    case StringsRole:
        return diagramStringsToVariant(card.strings);
    case BarresRole:
        return barresToVariant(card.barres);
    case SoundingMidiRole:
        return intVectorToVariant(card.soundingMidi);
    case SoundingNotesRole:
        return stringVectorToQStringList(card.soundingNoteNames);
    case DifficultyRole: {
        const std::string_view diff = core::nameOf(card.difficulty);
        return QString::fromUtf8(diff.data(), static_cast<qsizetype>(diff.size()));
    }
    case ExplanationRole:
        return QString::fromStdString(card.explanation);
    case SelectedRole:
        return index.row() == selectedIndex_;
    default:
        return {};
    }
}

QHash<int, QByteArray> ChordPositionsModel::roleNames() const {
    return {
        {RankRole, QByteArrayLiteral("rank")},
        {ShapeTextRole, QByteArrayLiteral("shapeText")},
        {FrettedRole, QByteArrayLiteral("fretted")},
        {BaseFretRole, QByteArrayLiteral("baseFret")},
        {LowestFretRole, QByteArrayLiteral("lowestFret")},
        {HighestFretRole, QByteArrayLiteral("highestFret")},
        {CapoRole, QByteArrayLiteral("capo")},
        {StringsRole, QByteArrayLiteral("strings")},
        {BarresRole, QByteArrayLiteral("barres")},
        {SoundingMidiRole, QByteArrayLiteral("soundingMidi")},
        {SoundingNotesRole, QByteArrayLiteral("soundingNotes")},
        {DifficultyRole, QByteArrayLiteral("difficulty")},
        {ExplanationRole, QByteArrayLiteral("explanation")},
        {SelectedRole, QByteArrayLiteral("selected")},
    };
}

void ChordPositionsModel::open() {
    setActive(true);
}

void ChordPositionsModel::close() {
    setActive(false);
}

void ChordPositionsModel::selectIndex(int index) {
    const int count = rowCount();
    const int normalized = (index >= 0 && index < count) ? index : -1;
    if (normalized == selectedIndex_) {
        return;
    }
    stopAudition();
    const int previous = selectedIndex_;
    selectedIndex_ = normalized;
    refreshPreview();
    if (previous >= 0 && previous < count) {
        const QModelIndex idx = this->index(previous);
        emit dataChanged(idx, idx, {SelectedRole});
    }
    if (selectedIndex_ >= 0 && selectedIndex_ < count) {
        const QModelIndex idx = this->index(selectedIndex_);
        emit dataChanged(idx, idx, {SelectedRole});
    }
    emit selectionChanged();
}

void ChordPositionsModel::selectNext() {
    const int count = rowCount();
    if (count == 0) {
        return;
    }
    if (selectedIndex_ < 0) {
        selectIndex(0);
    } else if (selectedIndex_ + 1 < count) {
        selectIndex(selectedIndex_ + 1);
    }
}

void ChordPositionsModel::selectPrevious() {
    const int count = rowCount();
    if (count == 0) {
        return;
    }
    if (selectedIndex_ > 0) {
        selectIndex(selectedIndex_ - 1);
    } else if (selectedIndex_ < 0) {
        selectIndex(0);
    }
}

void ChordPositionsModel::selectFirst() {
    if (rowCount() > 0) {
        selectIndex(0);
    }
}

void ChordPositionsModel::selectLast() {
    const int count = rowCount();
    if (count > 0) {
        selectIndex(count - 1);
    }
}

void ChordPositionsModel::nextPage() {
    if (!active_ || !page_.hasMore) {
        return;
    }
    stopAudition();
    requestedOffset_ = page_.nextPageOffset;
    scheduleSearch();
}

void ChordPositionsModel::previousPage() {
    if (!active_ || page_.pageOffset == 0) {
        return;
    }
    stopAudition();
    const std::size_t step = static_cast<std::size_t>(std::max(1, pageSize_));
    requestedOffset_ = page_.pageOffset > step ? page_.pageOffset - step : 0;
    scheduleSearch();
}

void ChordPositionsModel::setFilterPreset(int preset) {
    core::ChordDifficulty diff = core::ChordDifficulty::Intermediate;
    if (preset <= 0) {
        diff = core::ChordDifficulty::Beginner;
    } else if (preset >= 2) {
        diff = core::ChordDifficulty::Advanced;
    }
    const core::ChordShapeFilters nextFilters = core::chordFilterPreset(diff);
    if (diff == difficultyPreset_ && nextFilters == filters_) {
        return;
    }
    difficultyPreset_ = diff;
    filters_ = nextFilters;
    requestedOffset_ = 0;
    emit filtersChanged();
    if (active_) {
        stopAudition();
        scheduleSearch();
    }
}

void ChordPositionsModel::setCustomFilters(int minFret, int maxFret, int maxSpan,
                                           bool allowBarres) {
    core::ChordShapeFilters next = filters_;
    next.minFret = std::max(0, minFret);
    next.maxFret = std::max(next.minFret, maxFret);
    next.maxSpan = std::max(0, maxSpan);
    next.barres = allowBarres ? core::TriStatePolicy::Allow : core::TriStatePolicy::Forbid;
    next.preset = core::ChordDifficulty::Custom;
    if (next == filters_) {
        return;
    }
    filters_ = next;
    requestedOffset_ = 0;
    emit filtersChanged();
    if (active_) {
        stopAudition();
        scheduleSearch();
    }
}

void ChordPositionsModel::setRankingPreference(int pref) {
    core::ChordRankingPreference nextPref = core::ChordRankingPreference::Easy;
    if (pref == 1) {
        nextPref = core::ChordRankingPreference::MinimalMovement;
    } else if (pref >= 2) {
        nextPref = core::ChordRankingPreference::Balanced;
    }
    if (nextPref == rankingPreference_) {
        return;
    }
    rankingPreference_ = nextPref;
    requestedOffset_ = 0;
    emit filtersChanged();
    if (active_) {
        stopAudition();
        scheduleSearch();
    }
}

void ChordPositionsModel::auditionSelected() {
    if (!active_ || selectedIndex_ < 0 ||
        static_cast<std::size_t>(selectedIndex_) >= page_.cards.size()) {
        return;
    }
    stopAudition();
    const core::ChordPositionCard& card = page_.cards[static_cast<std::size_t>(selectedIndex_)];
    if (card.soundingMidi.empty()) {
        return;
    }

    auditioning_ = true;
    emit auditionChanged();

    if (onAuditionStart_) {
        AuditionRequest req;
        req.trackSoundName = trackSoundName();
        req.card = card;
        if (document_ && document_->editedSong()) {
            const core::Song& src = *document_->editedSong();
            const core::Caret caret = document_->session().caret();
            if (caret.track < src.trackCount() &&
                caret.staff < src.track(caret.track).staffCount() &&
                caret.measure < src.measureCount()) {
                req.song = core::buildChordAuditionSong(src, caret.track, caret.staff,
                                                        caret.measure, card);
            }
        }
        onAuditionStart_(req);
        return;
    }

    auditionQueue_ = card.soundingMidi;
    auditionStep_ = 0;
    tickAudition();
    if (!auditionQueue_.empty() && auditionStep_ < auditionQueue_.size()) {
        auditionTimer_.start();
    }
}

void ChordPositionsModel::stopAudition() {
    auditionTimer_.stop();
    auditionQueue_.clear();
    auditionStep_ = 0;
    if (!auditioning_) {
        return;
    }
    auditioning_ = false;
    if (onAuditionStop_) {
        onAuditionStop_();
    }
    emit auditionChanged();
}

void ChordPositionsModel::clearCache() {
    std::scoped_lock lock(*cacheMutex_);
    if (cache_) {
        cache_->clear();
    }
    emit resultsChanged();
}

void ChordPositionsModel::setAuditionCallbacks(AuditionStartCallback onStart,
                                               AuditionStopCallback onStop) {
    onAuditionStart_ = std::move(onStart);
    onAuditionStop_ = std::move(onStop);
}

void ChordPositionsModel::onContextInvalidated() {
    emit trackSoundChanged();
    if (!active_) {
        return;
    }
    stopAudition();
    requestedOffset_ = 0;
    scheduleSearch();
}

void ChordPositionsModel::scheduleSearch() {
    if (!active_) {
        return;
    }
    ++generation_;
    const std::uint64_t requestGen = generation_;

    const std::string queryText = chordSymbol_.trimmed().toStdString();
    if (!document_ || !document_->editedSong() || queryText.empty()) {
        searchLane_.drop();
        clearResults();
        return;
    }

    const core::Song* rawSong = document_->editedSong();
    const core::Caret caret = document_->session().caret();
    if (rawSong->trackCount() == 0 || rawSong->measureCount() == 0 ||
        caret.track >= rawSong->trackCount() ||
        caret.staff >= rawSong->track(caret.track).staffCount() ||
        caret.measure >= rawSong->measureCount()) {
        searchLane_.drop();
        clearResults();
        return;
    }

    auto songCopy = std::make_shared<const core::Song>(*rawSong);
    const core::ChordShapeFilters filters = filters_;
    const core::ChordRankingPreference rankPref = rankingPreference_;
    const std::size_t pageOffset = requestedOffset_;
    const std::size_t pageSize = static_cast<std::size_t>(std::max(1, pageSize_));
    auto cache = cache_;
    auto cacheMutex = cacheMutex_;

    searchLane_.request(
        [requestGen, songCopy = std::move(songCopy), caret, queryText, filters, rankPref,
         pageOffset, pageSize, cache = std::move(cache),
         cacheMutex = std::move(cacheMutex)]() -> SearchOutput {
            SearchOutput out;
            out.generation = requestGen;
            out.chordSymbol = queryText;
            out.instrument =
                core::resolveChordInstrument(*songCopy, caret.track, caret.measure, caret.staff);

            core::ChordQueryResult query = core::queryChordByName(queryText, 1);
            std::optional<core::ChordAnalysis> analysis = std::move(query.analysis);
            if (!analysis) {
                analysis = core::describeChordName(queryText);
            }
            if (!analysis) {
                out.page = core::ChordBrowsePage{
                    .status = core::ChordSearchStatus::NoValidShape,
                    .pageOffset = pageOffset,
                    .pageSize = pageSize,
                    .limitation = query.message.empty()
                                      ? "Enter a valid chord symbol to browse positions."
                                      : query.message,
                };
                return out;
            }

            const core::Fraction beatOffset = beatOffsetInMeasure(*songCopy, caret);
            const std::vector<int> reserved = core::reservedStringsAt(
                *songCopy, caret.track, caret.staff, caret.measure, beatOffset, caret.voice);
            const core::SpellingPreference spelling =
                songCopy->measureHeader(caret.measure).keySignature.fifths() < 0
                    ? core::SpellingPreference::Flats
                    : core::SpellingPreference::Sharps;
            core::ChordRankContext rankContext;
            rankContext.preference = rankPref;
            core::ChordSearchBounds bounds;
            bounds.pageSize = pageSize;

            std::scoped_lock lock(*cacheMutex);
            out.page =
                core::browseChordPositions(out.instrument, *analysis, filters, rankContext,
                                           reserved, spelling, bounds, pageOffset, cache.get());
            out.chordSymbol = analysis->canonicalName.empty() ? queryText : analysis->canonicalName;
            return out;
        },
        [this](const SearchOutput& output) { applySearchOutput(output); });
}

void ChordPositionsModel::applySearchOutput(const SearchOutput& output) {
    if (!active_ || output.generation != generation_) {
        return;
    }
    beginResetModel();
    page_ = output.page;
    resolvedInstrument_ = output.instrument;
    deliveredSymbol_ = output.chordSymbol;
    selectedIndex_ = page_.cards.empty() ? -1 : 0;
    refreshPreview();
    endResetModel();
    emit resultsChanged();
    emit selectionChanged();
}

void ChordPositionsModel::clearResults() {
    beginResetModel();
    page_ = core::ChordBrowsePage{};
    resolvedInstrument_ = core::ResolvedInstrument{};
    deliveredSymbol_.clear();
    selectedIndex_ = -1;
    refreshPreview();
    endResetModel();
    emit resultsChanged();
    emit selectionChanged();
}

void ChordPositionsModel::refreshPreview() {
    const core::ChordPositionCard* selected =
        (selectedIndex_ >= 0 && static_cast<std::size_t>(selectedIndex_) < page_.cards.size())
            ? &page_.cards[static_cast<std::size_t>(selectedIndex_)]
            : nullptr;
    const std::string& sym =
        deliveredSymbol_.empty() ? chordSymbol_.trimmed().toStdString() : deliveredSymbol_;
    const core::ChordPreviewSnapshot snap =
        core::buildChordPreview(selected, resolvedInstrument_, sym);

    preview_ = QVariantMap{
        {QStringLiteral("hasSelection"), snap.hasSelection},
        {QStringLiteral("fretted"), snap.fretted},
        {QStringLiteral("keyboard"), snap.keyboard},
        {QStringLiteral("capo"), snap.capo},
        {QStringLiteral("baseFret"), snap.baseFret},
        {QStringLiteral("chordSymbol"), QString::fromStdString(snap.chordSymbol)},
        {QStringLiteral("trackName"), QString::fromStdString(snap.trackName)},
        {QStringLiteral("staffMidi"), intVectorToVariant(snap.staffMidi)},
        {QStringLiteral("staffNoteNames"), stringVectorToQStringList(snap.staffNoteNames)},
        {QStringLiteral("tablatureStrings"), diagramStringsToVariant(snap.tablatureStrings)},
        {QStringLiteral("fretboardBarres"), barresToVariant(snap.fretboardBarres)},
        {QStringLiteral("keyboardMidi"), intVectorToVariant(snap.keyboardMidi)},
        {QStringLiteral("auditionMidi"), intVectorToVariant(snap.auditionMidi)},
    };
}

void ChordPositionsModel::tickAudition() {
    if (!auditioning_ || auditionStep_ >= auditionQueue_.size()) {
        auditionTimer_.stop();
        return;
    }
    if (audio_) {
        audio_->auditionMidi(auditionQueue_[auditionStep_]);
    }
    ++auditionStep_;
    if (auditionStep_ >= auditionQueue_.size()) {
        auditionTimer_.stop();
    }
}

} // namespace ghostnote::app

// SPDX-License-Identifier: AGPL-3.0-or-later
// Reactive QAbstractListModel and audition/preview controller for browsing
// ranked chord positions across fretted and keyboard instruments (CH-08).
#pragma once

#include <ghostnote/core/chord_browser.hpp>
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_rank.hpp>
#include <ghostnote/core/chord_search.hpp>

#include "audio_controller.hpp"
#include "job_lane.hpp"
#include "score_document.hpp"
#include <QAbstractListModel>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// Exposes paged, ranked chord position cards, synchronised notation / tab /
/// fretboard / keyboard previews, track-sound audition, and cancellable worker
/// search (zero idle cost or active audition when closed).
class ChordPositionsModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(AudioController* audio READ audio WRITE setAudio NOTIFY audioChanged)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QString chordSymbol READ chordSymbol WRITE setChordSymbol NOTIFY chordSymbolChanged)
    Q_PROPERTY(int pageSize READ pageSize WRITE setPageSize NOTIFY pageSizeChanged)
    Q_PROPERTY(int pageOffset READ pageOffset NOTIFY resultsChanged)
    Q_PROPERTY(int totalRetained READ totalRetained NOTIFY resultsChanged)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY resultsChanged)
    Q_PROPERTY(bool hasPrevious READ hasPrevious NOTIFY resultsChanged)
    Q_PROPERTY(int count READ count NOTIFY resultsChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)
    Q_PROPERTY(bool noMatches READ noMatches NOTIFY resultsChanged)
    Q_PROPERTY(QString status READ status NOTIFY resultsChanged)
    Q_PROPERTY(QString limitation READ limitation NOTIFY resultsChanged)
    Q_PROPERTY(QString suggestionReason READ suggestionReason NOTIFY resultsChanged)
    Q_PROPERTY(int selectedIndex READ selectedIndex WRITE selectIndex NOTIFY selectionChanged)
    Q_PROPERTY(bool auditioning READ auditioning NOTIFY auditionChanged)
    Q_PROPERTY(QString trackSoundName READ trackSoundName NOTIFY trackSoundChanged)
    Q_PROPERTY(
        int difficultyPreset READ difficultyPreset WRITE setFilterPreset NOTIFY filtersChanged)
    Q_PROPERTY(int rankingPreference READ rankingPreference WRITE setRankingPreference NOTIFY
                   filtersChanged)
    Q_PROPERTY(int maxSpan READ maxSpan NOTIFY filtersChanged)
    Q_PROPERTY(int fretMin READ fretMin NOTIFY filtersChanged)
    Q_PROPERTY(int fretMax READ fretMax NOTIFY filtersChanged)
    Q_PROPERTY(bool allowBarres READ allowBarres NOTIFY filtersChanged)
    Q_PROPERTY(QVariantMap preview READ preview NOTIFY selectionChanged)
    Q_PROPERTY(quint64 searchesAsked READ searchesAsked NOTIFY searchingChanged)
    Q_PROPERTY(quint64 searchesRun READ searchesRun NOTIFY searchingChanged)
    Q_PROPERTY(quint64 searchesSkipped READ searchesSkipped NOTIFY searchingChanged)
    Q_PROPERTY(quint64 searchesStale READ searchesStale NOTIFY searchingChanged)
    Q_PROPERTY(quint64 cacheBytes READ cacheBytes NOTIFY resultsChanged)
    Q_PROPERTY(int cacheEntries READ cacheEntries NOTIFY resultsChanged)

public:
    enum Roles {
        RankRole = Qt::UserRole + 1,
        ShapeTextRole,
        FrettedRole,
        BaseFretRole,
        LowestFretRole,
        HighestFretRole,
        CapoRole,
        StringsRole,
        BarresRole,
        SoundingMidiRole,
        SoundingNotesRole,
        DifficultyRole,
        ExplanationRole,
        SelectedRole,
    };
    Q_ENUM(Roles)

    struct AuditionRequest {
        QString trackSoundName{};
        core::ChordPositionCard card{};
        std::optional<core::Song> song{};
    };
    using AuditionStartCallback = std::function<void(const AuditionRequest&)>;
    using AuditionStopCallback = std::function<void()>;

    explicit ChordPositionsModel(QObject* parent = nullptr);
    ~ChordPositionsModel() override;

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);

    [[nodiscard]] AudioController* audio() const { return audio_; }
    void setAudio(AudioController* audio);

    [[nodiscard]] bool active() const noexcept { return active_; }
    void setActive(bool active);

    [[nodiscard]] QString chordSymbol() const { return chordSymbol_; }
    void setChordSymbol(const QString& symbol);

    [[nodiscard]] int pageSize() const noexcept { return pageSize_; }
    void setPageSize(int size);

    [[nodiscard]] int pageOffset() const noexcept { return static_cast<int>(page_.pageOffset); }
    [[nodiscard]] int totalRetained() const noexcept {
        return static_cast<int>(page_.totalRetained);
    }
    [[nodiscard]] bool hasMore() const noexcept { return page_.hasMore; }
    [[nodiscard]] bool hasPrevious() const noexcept { return page_.pageOffset > 0; }
    [[nodiscard]] int count() const noexcept { return rowCount(); }
    [[nodiscard]] bool searching() const noexcept { return searchLane_.busy(); }
    [[nodiscard]] bool noMatches() const noexcept {
        return page_.cards.empty() && !searchLane_.busy() && !chordSymbol_.trimmed().isEmpty();
    }
    [[nodiscard]] QString status() const;
    [[nodiscard]] QString limitation() const;
    [[nodiscard]] QString suggestionReason() const;
    [[nodiscard]] int selectedIndex() const noexcept { return selectedIndex_; }
    [[nodiscard]] bool auditioning() const noexcept { return auditioning_; }
    [[nodiscard]] QString trackSoundName() const;

    [[nodiscard]] int difficultyPreset() const noexcept {
        return static_cast<int>(difficultyPreset_);
    }
    [[nodiscard]] int rankingPreference() const noexcept {
        return static_cast<int>(rankingPreference_);
    }
    [[nodiscard]] int maxSpan() const noexcept { return filters_.maxSpan; }
    [[nodiscard]] int fretMin() const noexcept { return filters_.minFret; }
    [[nodiscard]] int fretMax() const noexcept { return filters_.maxFret; }
    [[nodiscard]] bool allowBarres() const noexcept {
        return filters_.barres != core::TriStatePolicy::Forbid;
    }
    [[nodiscard]] QVariantMap preview() const { return preview_; }

    [[nodiscard]] quint64 searchesAsked() const noexcept { return searchLane_.work().asked; }
    [[nodiscard]] quint64 searchesRun() const noexcept { return searchLane_.work().run; }
    [[nodiscard]] quint64 searchesSkipped() const noexcept { return searchLane_.work().skipped; }
    [[nodiscard]] quint64 searchesStale() const noexcept { return searchLane_.work().stale; }
    [[nodiscard]] quint64 cacheBytes() const noexcept;
    [[nodiscard]] int cacheEntries() const noexcept;

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void open();
    Q_INVOKABLE void close();
    Q_INVOKABLE void selectIndex(int index);
    Q_INVOKABLE void selectNext();
    Q_INVOKABLE void selectPrevious();
    Q_INVOKABLE void selectFirst();
    Q_INVOKABLE void selectLast();
    Q_INVOKABLE void nextPage();
    Q_INVOKABLE void previousPage();
    Q_INVOKABLE void setFilterPreset(int preset);
    Q_INVOKABLE void setCustomFilters(int minFret, int maxFret, int maxSpan, bool allowBarres);
    Q_INVOKABLE void setRankingPreference(int pref);
    Q_INVOKABLE void auditionSelected();
    Q_INVOKABLE void stopAudition();
    Q_INVOKABLE void clearCache();

    /// Installs optional callbacks for testing or custom audio drivers.
    void setAuditionCallbacks(AuditionStartCallback onStart, AuditionStopCallback onStop);

signals:
    void documentChanged();
    void audioChanged();
    void activeChanged();
    void chordSymbolChanged();
    void pageSizeChanged();
    void filtersChanged();
    void searchingChanged();
    void resultsChanged();
    void selectionChanged();
    void auditionChanged();
    void trackSoundChanged();

private:
    struct SearchOutput {
        std::uint64_t generation = 0;
        core::ChordBrowsePage page{};
        core::ResolvedInstrument instrument{};
        std::string chordSymbol{};
    };

    void onContextInvalidated();
    void scheduleSearch();
    void applySearchOutput(const SearchOutput& output);
    void clearResults();
    void refreshPreview();
    void tickAudition();

    QPointer<ScoreDocument> document_;
    QPointer<AudioController> audio_;
    bool active_ = false;
    QString chordSymbol_;
    int pageSize_ = 12;
    std::size_t requestedOffset_ = 0;

    core::ChordDifficulty difficultyPreset_ = core::ChordDifficulty::Intermediate;
    core::ChordRankingPreference rankingPreference_ = core::ChordRankingPreference::Easy;
    core::ChordShapeFilters filters_ = core::chordFilterPreset(core::ChordDifficulty::Intermediate);

    std::uint64_t generation_ = 0;
    std::shared_ptr<core::ChordSearchCache> cache_;
    std::shared_ptr<std::mutex> cacheMutex_;
    JobLane<SearchOutput> searchLane_;

    core::ChordBrowsePage page_;
    core::ResolvedInstrument resolvedInstrument_;
    std::string deliveredSymbol_;
    int selectedIndex_ = -1;
    QVariantMap preview_;

    bool auditioning_ = false;
    QTimer auditionTimer_;
    std::vector<int> auditionQueue_;
    std::size_t auditionStep_ = 0;
    AuditionStartCallback onAuditionStart_;
    AuditionStopCallback onAuditionStop_;
};

} // namespace ghostnote::app

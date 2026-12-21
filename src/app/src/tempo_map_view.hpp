// SPDX-License-Identifier: AGPL-3.0-or-later
// QML list model and graph item for the written tempo map popover (SE-22).
#pragma once

#include <ghostnote/core/tempo_map.hpp>

#include "score_document.hpp"
#include "tempo_map_model.hpp"
#include <QAbstractListModel>
#include <QColor>
#include <QPointF>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// Shared by the transport and the popup. Cache the written time map for
/// the playing sequence, never the editable song or an audio buffer.
class TempoClock : public QObject {
    Q_OBJECT
    QML_ELEMENT
public:
    using QObject::QObject;
    Q_INVOKABLE double writtenBpm(ScoreDocument* document, double seconds);
    Q_INVOKABLE QString beatSymbol() const;

private:
    std::weak_ptr<const core::Song> song_;
    std::optional<core::TempoMap> map_;
    std::size_t measure_ = 0;
    int denominator_ = 4;
    bool dotted_ = false;
    double beatLength_ = 0.25;
};

/// Exposes a song's written tempo points, beat units, transitions and
/// effective playback tempo to QML. Stays idle while `active` is false so
/// closed popovers add no per-edit work.
class TempoMapModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(
        int currentMeasure READ currentMeasure WRITE setCurrentMeasure NOTIFY currentMeasureChanged)
    Q_PROPERTY(int practiceSpeed READ practiceSpeed NOTIFY practiceChanged)
    Q_PROPERTY(double currentWrittenBpm READ currentWrittenBpm NOTIFY currentChanged)
    Q_PROPERTY(QString currentWrittenBpmText READ currentWrittenBpmText NOTIFY currentChanged)
    Q_PROPERTY(double currentEffectiveBpm READ currentEffectiveBpm NOTIFY currentChanged)
    Q_PROPERTY(QString currentEffectiveBpmText READ currentEffectiveBpmText NOTIFY currentChanged)
    Q_PROPERTY(int currentBeatDenominator READ currentBeatDenominator NOTIFY currentChanged)
    Q_PROPERTY(bool currentBeatDotted READ currentBeatDotted NOTIFY currentChanged)
    Q_PROPERTY(QString currentBeatSymbol READ currentBeatSymbol NOTIFY currentChanged)
    Q_PROPERTY(QString currentBeatLabel READ currentBeatLabel NOTIFY currentChanged)
    Q_PROPERTY(int activePointIndex READ activePointIndex NOTIFY currentChanged)
    Q_PROPERTY(int measureCount READ measureCount NOTIFY mapChanged)
    Q_PROPERTY(bool hasRepeats READ hasRepeats NOTIFY mapChanged)
    Q_PROPERTY(int count READ count NOTIFY mapChanged)
    Q_PROPERTY(int revision READ revision NOTIFY mapChanged)
    Q_PROPERTY(double minBpm READ minBpm CONSTANT)
    Q_PROPERTY(double maxBpm READ maxBpm CONSTANT)
    Q_PROPERTY(QVariantList beatUnitOptions READ beatUnitOptions CONSTANT)

public:
    enum Roles {
        MeasureNumberRole = Qt::UserRole + 1,
        MeasureIndexRole,
        OffsetNumeratorRole,
        OffsetDenominatorRole,
        PositionLabelRole,
        BeatDenominatorRole,
        BeatDottedRole,
        BeatSymbolRole,
        BeatLabelRole,
        WrittenBpmRole,
        WrittenBpmTextRole,
        EffectiveBpmRole,
        EffectiveBpmTextRole,
        GradualRole,
        TransitionRole,
        TransitionLabelRole,
        FirstRole,
        CanRemoveRole,
        PlayCountRole,
        IsCurrentRole,
    };
    Q_ENUM(Roles)

    explicit TempoMapModel(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);

    [[nodiscard]] bool active() const noexcept { return active_; }
    void setActive(bool active);

    [[nodiscard]] int currentMeasure() const noexcept { return currentMeasure_; }
    void setCurrentMeasure(int measure);

    [[nodiscard]] int practiceSpeed() const noexcept;
    [[nodiscard]] double currentWrittenBpm() const noexcept;
    [[nodiscard]] QString currentWrittenBpmText() const;
    [[nodiscard]] double currentEffectiveBpm() const noexcept;
    [[nodiscard]] QString currentEffectiveBpmText() const;
    [[nodiscard]] int currentBeatDenominator() const noexcept;
    [[nodiscard]] bool currentBeatDotted() const noexcept;
    [[nodiscard]] QString currentBeatSymbol() const;
    [[nodiscard]] QString currentBeatLabel() const;
    [[nodiscard]] int activePointIndex() const noexcept { return activePointIndex_; }
    [[nodiscard]] int measureCount() const noexcept { return snapshot_.measureCount; }
    [[nodiscard]] bool hasRepeats() const noexcept { return snapshot_.hasRepeats; }
    [[nodiscard]] int count() const noexcept { return rowCount(); }
    [[nodiscard]] int revision() const noexcept { return revision_; }
    [[nodiscard]] double minBpm() const noexcept;
    [[nodiscard]] double maxBpm() const noexcept;
    [[nodiscard]] QVariantList beatUnitOptions() const;

    [[nodiscard]] const TempoMapSnapshot& snapshot() const noexcept { return snapshot_; }

    /// Index in `beatUnitOptions` matching `(denominator, dotted)`, or -1.
    Q_INVOKABLE [[nodiscard]] int beatUnitOptionIndex(int denominator, bool dotted) const;

    /// Suggested 1-based measure number when adding a new tempo point.
    Q_INVOKABLE [[nodiscard]] int defaultNewMeasureNumber() const;

    /// Validates and commits adding a written tempo point.
    Q_INVOKABLE QVariantMap addPoint(const QString& measureText, const QString& bpmText,
                                     int beatDenominator, bool dotted, bool gradual = false,
                                     bool replaceExisting = false);

    /// Validates and commits editing (or moving) row `row` in the tempo table.
    Q_INVOKABLE QVariantMap updatePoint(int row, const QString& measureText, const QString& bpmText,
                                        int beatDenominator, bool dotted, bool gradual,
                                        bool replaceExisting = false);

    /// Validates and commits adding a written tempo point at 0-based `measureIndex`.
    Q_INVOKABLE QVariantMap addPointAt(int measureIndex, double bpm, bool gradual = false);

    /// Validates and commits moving/retuning `row` to 0-based `measureIndex` and `bpm` in one undo
    /// step.
    Q_INVOKABLE QVariantMap movePoint(int row, int measureIndex, double bpm);

    /// Sets only the gradual flag on `row` in one undo step.
    Q_INVOKABLE QVariantMap setPointGradual(int row, bool gradual);

    /// True when `row` is the final written point in the song (always holds until another point
    /// exists).
    Q_INVOKABLE [[nodiscard]] bool isFinalPoint(int row) const noexcept;

    /// Transition label an added/edited point would produce against the next point.
    Q_INVOKABLE [[nodiscard]] QString previewTransitionLabel(int row, int measureNumber, double bpm,
                                                             int beatDenominator, bool dotted,
                                                             bool gradual) const;

    /// Removes the interior tempo point at `row`, preserving the initial tempo.
    Q_INVOKABLE QVariantMap removePoint(int row);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

signals:
    void documentChanged();
    void activeChanged();
    void currentMeasureChanged();
    void practiceChanged();
    void currentChanged();
    void mapChanged();

private:
    void markDirtyOrRefresh();
    void refresh();
    void onPracticeChanged();
    [[nodiscard]] const TempoMapPoint* activePoint() const noexcept;
    [[nodiscard]] TempoMapSnapshot currentOrLiveSnapshot() const;

    QPointer<ScoreDocument> document_;
    TempoMapSnapshot snapshot_;
    int currentMeasure_ = 0;
    int activePointIndex_ = -1;
    int revision_ = 0;
    bool active_ = false;
    bool dirty_ = true;
};

/// Zoomable written tempo curve with point labels and a live drag preview.
class TempoMapGraph : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::TempoMapModel* model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(QColor lineColor MEMBER lineColor_ NOTIFY appearanceChanged)
    Q_PROPERTY(QColor areaColor MEMBER areaColor_ NOTIFY appearanceChanged)
    Q_PROPERTY(QColor gridColor MEMBER gridColor_ NOTIFY appearanceChanged)
    Q_PROPERTY(QColor cursorColor MEMBER cursorColor_ NOTIFY appearanceChanged)
    Q_PROPERTY(QColor textColor MEMBER textColor_ NOTIFY appearanceChanged)
    Q_PROPERTY(QColor activePointColor MEMBER activePointColor_ NOTIFY appearanceChanged)
    Q_PROPERTY(QColor surfaceColor MEMBER surfaceColor_ NOTIFY appearanceChanged)
    Q_PROPERTY(QColor borderColor MEMBER borderColor_ NOTIFY appearanceChanged)
    Q_PROPERTY(bool previewActive READ previewActive NOTIFY previewChanged)
    Q_PROPERTY(int dragPointIndex READ dragPointIndex NOTIFY previewChanged)
    Q_PROPERTY(int previewMeasure READ previewMeasure NOTIFY previewChanged)
    Q_PROPERTY(double previewBpm READ previewBpm NOTIFY previewChanged)
    Q_PROPERTY(QString previewTransition READ previewTransition NOTIFY previewChanged)
    Q_PROPERTY(QString previewLabel READ previewLabel NOTIFY previewChanged)
    Q_PROPERTY(double viewStart MEMBER viewStart_ NOTIFY appearanceChanged)
    Q_PROPERTY(double viewSpan MEMBER viewSpan_ NOTIFY appearanceChanged)
    Q_PROPERTY(bool miniature MEMBER miniature_ NOTIFY appearanceChanged)
    Q_PROPERTY(int selectedRow READ selectedRow WRITE setSelectedRow NOTIFY selectedRowChanged)

public:
    explicit TempoMapGraph(QQuickItem* parent = nullptr);

    [[nodiscard]] TempoMapModel* model() const { return model_; }
    void setModel(TempoMapModel* model);

    [[nodiscard]] bool previewActive() const noexcept { return preview_.active; }
    [[nodiscard]] int dragPointIndex() const noexcept { return preview_.pointIndex; }
    [[nodiscard]] int previewMeasure() const noexcept { return preview_.measure; }
    [[nodiscard]] double previewBpm() const noexcept { return preview_.bpm; }
    [[nodiscard]] QString previewTransition() const;
    [[nodiscard]] QString previewLabel() const;

    [[nodiscard]] int selectedRow() const noexcept { return selectedRow_; }
    void setSelectedRow(int row);

    void paint(QPainter* painter) override;
    Q_INVOKABLE double secondsAtX(double x, bool snapToLabel = false) const;
    Q_INVOKABLE double cursorX(double seconds) const;
    Q_INVOKABLE QVariantMap guideAt(double x, double y) const;
    Q_INVOKABLE QVariantMap measureGuide(int measure) const;

    /// Returns the 0-based written measure at horizontal pixel `x`, or -1.
    Q_INVOKABLE [[nodiscard]] int measureAtX(double x) const;

    /// Maps vertical pixel `y` to a clamped integer BPM in `core::Tempo` range.
    Q_INVOKABLE [[nodiscard]] double bpmAtY(double y) const;

    /// Returns the point index closest to `(x, y)` within `radius` px, or -1.
    Q_INVOKABLE [[nodiscard]] int pointIndexAt(double x, double y, double radius = 10.0) const;

    /// Returns the pixel center of point `row` on the plot, or `QPointF(-1, -1)`.
    Q_INVOKABLE [[nodiscard]] QPointF pointPosition(int row) const;

    /// Starts a lightweight visual drag preview for `row` without modifying `core::Song`.
    Q_INVOKABLE bool beginDrag(int row);

    /// Updates the drag preview horizontally and vertically within valid neighbor bounds.
    Q_INVOKABLE void updateDrag(double x, double y);

    /// Commits the current drag preview as a single undoable edit.
    Q_INVOKABLE QVariantMap commitDrag();

    /// Cancels an active drag preview without altering the song.
    Q_INVOKABLE void cancelDrag();

    /// Adds a tempo point at the measure and BPM under pixel `(x, y)` as one undo step.
    Q_INVOKABLE QVariantMap addPointAtPosition(double x, double y);

signals:
    void modelChanged();
    void appearanceChanged();
    void previewChanged();
    void selectedRowChanged();

private:
    struct AxisRange {
        double minBpm = 100.0;
        double maxBpm = 140.0;
    };

    struct RulerMark {
        int measure;
        double x;
    };
    [[nodiscard]] std::vector<RulerMark> rulerMarks() const;
    [[nodiscard]] QRectF plotRect() const;
    [[nodiscard]] AxisRange currentAxisRange(const TempoMapSnapshot& snapshot) const noexcept;
    void handleModelReset();

    QPointer<TempoMapModel> model_;
    TempoDragPreview preview_;
    TempoPointDragBounds dragBounds_;
    AxisRange dragRange_{};
    double viewStart_ = 0;
    double viewSpan_ = 1;
    bool miniature_ = false;
    int selectedRow_ = -1;
    QColor lineColor_{QStringLiteral("#4C7AF0")};
    QColor areaColor_{QStringLiteral("#334C7AF0")};
    QColor gridColor_{QStringLiteral("#33888888")};
    QColor cursorColor_{QStringLiteral("#00A392")};
    QColor textColor_{QStringLiteral("#888888")};
    QColor activePointColor_{QStringLiteral("#4C7AF0")};
    QColor surfaceColor_{QStringLiteral("#FFFFFF")};
    QColor borderColor_{QStringLiteral("#44888888")};
};

} // namespace ghostnote::app

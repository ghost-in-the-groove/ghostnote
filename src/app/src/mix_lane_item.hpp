// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel's volume and pan lane view: paints the track's changes as a
// stepped/ramped curve with interactive points and edits each change as one
// undo step.
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/song.hpp>

#include "lane_item.hpp"
#include "lower_panel.hpp"
#include "mix_lane.hpp"
#include <QColor>
#include <QFont>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QtQmlIntegration>

#include <cstddef>
#include <optional>
#include <vector>

class QHoverEvent;
class QKeyEvent;
class QMouseEvent;
class QPainter;

namespace ghostnote::app {

class ScoreDocument;

/// A pan, -1 to 1, as the window writes it wherever it shows one: "30 L", "C",
/// "30 R".
class PanText : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    using QObject::QObject;

    Q_INVOKABLE [[nodiscard]] static QString written(double value);
};

/// Painted interactive volume or pan lane in the lower panel. Reads
/// `document->song()` for immediate feedback on edits, `axis->sequence()` for
/// played-measure timing, and `document->caretTrack()` for the track shown.
class MixLaneView : public LaneItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(MixLaneView)
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(int pinnedTrack READ pinnedTrack WRITE setPinnedTrack NOTIFY parameterChanged)
    Q_PROPERTY(QString parameter READ parameter WRITE setParameter NOTIFY parameterChanged)
    /// The caret's track's effect whose parameter `parameter` names, by its
    /// identifier (ADR-0415), so the lane follows it wherever its chain puts
    /// it; 0 for a lane of the track's mix.
    Q_PROPERTY(int effectId READ effectId WRITE setEffectId NOTIFY effectIdChanged)
    Q_PROPERTY(bool canGlide READ canGlide NOTIFY parameterChanged)
    Q_PROPERTY(QString minLabel READ minLabel NOTIFY parameterChanged)
    Q_PROPERTY(QString maxLabel READ maxLabel NOTIFY parameterChanged)
    /// How far from the lane's top and bottom edges maxLabel's and minLabel's
    /// values are drawn.
    Q_PROPERTY(double scalePad READ scalePad CONSTANT)
    Q_PROPERTY(QColor hue READ hue WRITE setHue NOTIFY coloursChanged)
    Q_PROPERTY(QColor surface READ surface WRITE setSurface NOTIFY coloursChanged)
    Q_PROPERTY(QColor lineColour READ lineColour WRITE setLineColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY coloursChanged)
    Q_PROPERTY(int paints READ paints NOTIFY painted)
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)

public:
    explicit MixLaneView(QQuickItem* parent = nullptr);

    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);
    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] QString parameter() const { return parameter_; }
    [[nodiscard]] int pinnedTrack() const noexcept { return pinnedTrack_; }
    void setPinnedTrack(int track);
    void setParameter(const QString& parameter);
    [[nodiscard]] int effectId() const noexcept { return effectId_; }
    void setEffectId(int effectId);
    [[nodiscard]] bool canGlide() const;
    [[nodiscard]] QString minLabel() const;
    [[nodiscard]] QString maxLabel() const;
    [[nodiscard]] double scalePad() const noexcept { return kMixLanePad; }
    [[nodiscard]] QColor hue() const { return hue_; }
    void setHue(const QColor& colour);
    [[nodiscard]] QColor surface() const { return surface_; }
    void setSurface(const QColor& colour);
    [[nodiscard]] QColor lineColour() const { return lineColour_; }
    void setLineColour(const QColor& colour);
    [[nodiscard]] QColor ink() const { return ink_; }
    void setInk(const QColor& colour);
    [[nodiscard]] QFont font() const { return font_; }
    void setFont(const QFont& font);
    [[nodiscard]] bool dragging() const noexcept { return dragging_; }
    [[nodiscard]] static int paints();

    void paint(QPainter* painter) override;

    // Samples are transient until release. A change of song or target cancels them.
    Q_INVOKABLE void capture(double share);
    Q_INVOKABLE bool finishCapture();
    Q_INVOKABLE bool clearAutomation();
    Q_INVOKABLE void cancelCapture() { samples_.clear(); }
    Q_INVOKABLE void toggleContextGradual();
    Q_INVOKABLE void removeContextPoint();
    Q_INVOKABLE void addContextPoint();

signals:
    void axisChanged();
    void documentChanged();
    void parameterChanged();
    void effectIdChanged();
    void coloursChanged();
    void painted();
    void draggingChanged();
    void contextMenuRequested(qreal x, qreal y, bool onPoint, bool gradual);

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void hoverEnterEvent(QHoverEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    struct PointRef {
        std::size_t measure = 0;
        core::Fraction offset{};
        std::optional<std::size_t> pass = std::nullopt;
        friend bool operator==(const PointRef&, const PointRef&) = default;
    };
    struct Target {
        std::optional<core::MixParameter> mix{};
        std::optional<std::size_t> effectParam{};
        /// The effect's place in its chain when the target was resolved.
        std::size_t effectPlace = 0;
        core::EffectParameter spec{};
    };

    // The song as the axis's sequence plays it across this lane, with the song
    // it was built from: what the lane draws and places gestures by.
    [[nodiscard]] std::optional<PlayedTime> played() const;
    [[nodiscard]] int currentTrack() const noexcept;
    [[nodiscard]] std::optional<Target> resolvedTarget() const;
    [[nodiscard]] bool hasSongAndSequence() const noexcept;
    [[nodiscard]] bool isPointSelected(const MixLanePoint& point) const noexcept;
    [[nodiscard]] std::optional<std::size_t> selectedPointIndex() const noexcept;
    [[nodiscard]] double yForValue(const Target& target, double value) const noexcept;
    [[nodiscard]] double valueAtY(const Target& target, double y) const noexcept;
    [[nodiscard]] double baselineValue(const Target& target) const noexcept;
    [[nodiscard]] bool hasZeroGuide(const Target& target) const noexcept;
    [[nodiscard]] QString formatMixValue(core::MixParameter parameter, double value) const;
    [[nodiscard]] QString formatTargetValue(const Target& target, double value) const;
    [[nodiscard]] std::optional<std::pair<double, bool>>
    pointStateAt(const Target& target, std::size_t measure, const core::Fraction& offset) const;

    void commitSetPoint(const Target& target, int track, std::size_t measure,
                        const core::Fraction& offset, double value, bool gradual);
    void commitMovePoint(const Target& target, int track, const MixLaneDrag& commit);
    void commitRemovePoint(const Target& target, int track, std::size_t measure,
                           const core::Fraction& offset);

    void previewDragValue(const Target& target, int track, double value);
    void restoreDragPreview();
    void invalidateGeometry();
    void ensureGeometry() const;
    void syncSelectionWithSong();
    void updateHover();
    void setDragging(bool dragging);
    void cancelDrag(bool restorePreview = true);
    void openContextAt(double x, double y);

    void drawZeroGuide(QPainter* painter, const Target& target) const;
    void drawAreaFill(QPainter* painter, const Target& target) const;
    void drawCurve(QPainter* painter) const;
    void drawPoints(QPainter* painter) const;
    void drawValuePill(QPainter* painter, const Target& target) const;

    QPointer<TimeAxis> axis_;
    QPointer<ScoreDocument> document_;
    QString parameter_;
    int effectId_ = 0;
    QColor hue_{Qt::cyan};
    QColor surface_{Qt::white};
    QColor lineColour_{Qt::gray};
    QColor ink_{Qt::black};
    QFont font_;

    struct Sample {
        MixLanePlace place;
        double value;
    };
    std::vector<Sample> samples_;
    bool applyCapture(bool clear);
    int pinnedTrack_ = -1;
    int lastCaretTrack_ = -1;
    mutable MixLaneGeometry geometry_;
    mutable bool geometryDirty_ = true;

    bool hovering_ = false;
    QPointF hoverPos_{};
    std::optional<std::size_t> hoveredIndex_;
    std::optional<PointRef> selected_;

    bool dragging_ = false;
    MixLaneDrag drag_{};
    double dragOriginalValue_ = 0.0;
    QPointF pressPos_{};
    QPointF grab_{};            ///< from the point taken to where it was pressed
    MixLanePlace pressPlace_{}; ///< the place taken or pressed
    bool dragMoved_ = false;    ///< went far enough to be more than a click
    bool dragPreviewed_ = false;
    int dragTrack_ = -1;
    int dragEffectId_ = 0;
    std::optional<Target> dragTarget_;

    std::optional<PointRef> contextPoint_;
    std::optional<MixLanePlace> contextPlace_;
    double contextValue_ = 0.0;
};

} // namespace ghostnote::app

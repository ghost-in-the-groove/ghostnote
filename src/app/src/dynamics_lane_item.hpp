// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel's dynamics lane view: paints written dynamic marks, hairpin
// wedges, and note velocity stalks over TimeAxis, writing dynamic and hairpin
// edits straight into ScoreDocument as single undo steps.
#pragma once

#include <ghostnote/core/effects.hpp>

#include "dynamics_lane.hpp"
#include "lane_item.hpp"
#include "lower_panel.hpp"
#include <QColor>
#include <QFont>
#include <QList>
#include <QPointF>
#include <QPointer>
#include <QtQmlIntegration>

#include <cstddef>
#include <cstdint>
#include <optional>

class QFocusEvent;
class QHoverEvent;
class QKeyEvent;
class QMouseEvent;
class QPainter;

namespace ghostnote::app {

class ScoreDocument;

/// Painted interactive dynamics lane in the lower panel.
/// Repaints only on view, song, track, caret, selection, hover, drag, focus,
/// size, or colour changes — never on playback cursor ticks.
class DynamicsLaneView : public LaneItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(DynamicsLaneView)
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// How far open each hi-hat is struck, in place of how loud the notes are
    /// (ADR-0508).
    Q_PROPERTY(bool hatOpenings MEMBER hatOpenings_ NOTIFY documentChanged)
    Q_PROPERTY(QColor hue READ hue WRITE setHue NOTIFY coloursChanged)
    /// With colours, one per string from the first, each head takes its own;
    /// empty, they are all as the track.
    Q_PROPERTY(QVariantList stringHues MEMBER stringHues_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor surface READ surface WRITE setSurface NOTIFY coloursChanged)
    Q_PROPERTY(QColor lineColour READ lineColour WRITE setLineColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor inkSoft READ inkSoft WRITE setInkSoft NOTIFY coloursChanged)
    Q_PROPERTY(QColor accent READ accent WRITE setAccent NOTIFY coloursChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY coloursChanged)
    Q_PROPERTY(int paints READ paints NOTIFY painted)
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)
    /// What is under the pointer: "stalk", "mark", "wedge" or "".
    Q_PROPERTY(QString pointing READ pointing NOTIFY pointingChanged)

public:
    explicit DynamicsLaneView(QQuickItem* parent = nullptr);

    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);
    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] QColor hue() const { return hue_; }
    void setHue(const QColor& colour);
    [[nodiscard]] QColor surface() const { return surface_; }
    void setSurface(const QColor& colour);
    [[nodiscard]] QColor lineColour() const { return lineColour_; }
    void setLineColour(const QColor& colour);
    [[nodiscard]] QColor ink() const { return ink_; }
    void setInk(const QColor& colour);
    [[nodiscard]] QColor inkSoft() const { return inkSoft_; }
    void setInkSoft(const QColor& colour);
    [[nodiscard]] QColor accent() const { return accent_; }
    void setAccent(const QColor& colour);
    [[nodiscard]] QFont font() const { return font_; }
    void setFont(const QFont& font);
    [[nodiscard]] bool dragging() const noexcept { return dragging_; }
    [[nodiscard]] QString pointing() const;
    [[nodiscard]] static int paints();

    [[nodiscard]] const DynamicsLaneGeometry& geometry() const noexcept { return geometry_; }
    [[nodiscard]] const std::optional<VelocityLineDraft>& lineDraft() const noexcept {
        return lineDraft_;
    }

    void paint(QPainter* painter) override;

    Q_INVOKABLE void applyContextDynamic(int dynamic);
    Q_INVOKABLE void applyContextHairpin(int hairpin);
    Q_INVOKABLE void applyContextResetVelocity();
    /// Where the pedal of the hi-hat under the menu goes while it rings (ADR-0511),
    /// -1 when it stays.
    [[nodiscard]] Q_INVOKABLE int contextHatEnd() const;
    Q_INVOKABLE void applyContextHatEnd(int pedal);
    /// Where the names fff, mf and ppp of the scale, or those of an open, a
    /// half-open and a shut hi-hat, beside a lane `height`
    /// pixels tall stand (dynamicsScaleYs()).
    Q_INVOKABLE [[nodiscard]] QList<double> scaleYs(double height) const;

signals:
    void axisChanged();
    void documentChanged();
    void coloursChanged();
    void painted();
    void draggingChanged();
    void pointingChanged();
    void contextMenuRequested(qreal x, qreal y, bool hasTarget, int currentDynamic,
                              int currentHairpin, bool onWedge, bool hasCustomVelocity);

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void hoverEnterEvent(QHoverEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    struct ContextTarget {
        std::uint32_t track = 0;
        std::uint32_t staff = 0;
        std::uint32_t voice = 0;
        std::uint32_t measure = 0;
        std::uint32_t beat = 0;
        std::optional<std::uint32_t> noteIndex{};
        std::uint32_t grace = 0;
        bool hasCustomVelocity = false;
        std::optional<HairpinWedge> wedge{};
        bool onWedge = false;

        [[nodiscard]] core::RollNoteRef ref() const noexcept {
            return {.track = track,
                    .staff = staff,
                    .measure = measure,
                    .voice = voice,
                    .beat = beat,
                    .note = noteIndex.value_or(0)};
        }
    };

    [[nodiscard]] bool hasSongAndSequence() const noexcept;
    // The song as the axis's sequence plays it across this lane, with the song
    // it was built from: what the lane draws and places gestures by.
    [[nodiscard]] std::optional<PlayedTime> played() const;
    [[nodiscard]] int currentTrack() const noexcept;
    [[nodiscard]] double stalkTop() const noexcept;
    [[nodiscard]] double stalkBottom() const noexcept;
    [[nodiscard]] bool hasSelectionFilter() const noexcept;
    [[nodiscard]] bool dragTargetMatches(const VelocityStalk& stalk) const noexcept;

    void invalidateGeometry();
    void ensureGeometry() const;
    void updateHover();
    void setDragging(bool dragging);
    void cancelDrag();
    /// What the pill beside a value says: the number, or the stroke it opens to.
    [[nodiscard]] QString valueText(int value) const;
    void openContextAt(double x, double y);

    void drawSelectionBand(QPainter* painter) const;
    void drawTopStrip(QPainter* painter) const;
    void drawLevelGuides(QPainter* painter, double top, double bottom) const;
    void drawStalks(QPainter* painter, double top, double bottom) const;
    void drawDragPreview(QPainter* painter, double top, double bottom) const;

    QPointer<TimeAxis> axis_;
    QPointer<ScoreDocument> document_;
    QColor hue_{Qt::cyan};
    QVariantList stringHues_;
    QColor surface_{Qt::white};
    QColor lineColour_{Qt::gray};
    QColor ink_{Qt::black};
    QColor inkSoft_{Qt::darkGray};
    QColor accent_{Qt::blue};
    QFont font_;
    bool hatOpenings_ = false;

    int lastCaretTrack_ = -1;
    mutable DynamicsLaneGeometry geometry_{};
    mutable bool geometryDirty_ = true;

    bool hovering_ = false;
    QPointF hoverPos_{};
    std::optional<std::size_t> hoveredStalk_{};
    std::optional<std::size_t> hoveredWedge_{};
    std::optional<std::size_t> hoveredMark_{};
    bool pressedSign_ = false; ///< on a mark or a hairpin, whose menu a click opens

    std::optional<VelocityStalk> pressedStalk_{};
    std::optional<VelocityLineDraft> lineDraft_{};
    QPointF dragStartPos_{};
    bool dragMoved_ = false;
    bool dragSelectionUpdatedOnPress_ = false;
    bool shiftPressedOnPress_ = false;
    bool dragging_ = false;
    std::optional<int> dragVelocity_{};

    std::optional<ContextTarget> contextTarget_{};

    /// The mark written nearest `x`, where one is near.
    [[nodiscard]] std::optional<std::size_t> markAt(double x) const;
};

} // namespace ghostnote::app

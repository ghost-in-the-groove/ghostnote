// SPDX-License-Identifier: AGPL-3.0-or-later
// The meters' displays (ADR-0413): items that ask the window's MeterHub for
// their point while they show and paint what it reads as scene-graph
// rectangles (MeterBars), never QPainter images (ADR-0413, section 5).
#pragma once

#include "meter_bars.hpp"
#include "meter_hub.hpp"
#include <QColor>
#include <QMetaObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <optional>

namespace ghostnote::app {

/// A display of a point of the mix: it asks `hub` for `point` while it shows
/// (`active`, visible with all its parents, in a window that is not
/// minimised) and lets it go when it does not, so that a display hidden
/// costs nothing; it paints again on each of the hub's ticks.
class MeterItem : public QQuickItem {
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(ghostnote::app::MeterHub* hub READ hub WRITE setHub NOTIFY hubChanged)
    /// The point as meterPointOf() reads it ("master", "track:2"); empty for
    /// none.
    Q_PROPERTY(QString point READ point WRITE setPoint NOTIFY pointChanged)
    /// False hides it from the hub though it is visible (a view folded).
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    /// Whether it asks for its point's spectrum too (ADR-0424).
    Q_PROPERTY(bool spectrum READ spectrum WRITE setSpectrum NOTIFY spectrumChanged)
    /// Whether it asks the hub for its point now.
    Q_PROPERTY(bool asking READ asking NOTIFY askingChanged)
    /// Whether the hub reads its point: the song plays or a tail sounds.
    Q_PROPERTY(bool live READ live NOTIFY numbersChanged)
    Q_PROPERTY(QColor track READ track WRITE setTrack NOTIFY coloursChanged)
    Q_PROPERTY(QColor colour READ colour WRITE setColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor hot READ hot WRITE setHot NOTIFY coloursChanged)

public:
    explicit MeterItem(QQuickItem* parent = nullptr);
    ~MeterItem() override;
    MeterItem(const MeterItem&) = delete;
    MeterItem& operator=(const MeterItem&) = delete;
    MeterItem(MeterItem&&) = delete;
    MeterItem& operator=(MeterItem&&) = delete;

    [[nodiscard]] MeterHub* hub() const noexcept { return hub_; }
    void setHub(MeterHub* hub);
    [[nodiscard]] QString point() const { return point_; }
    void setPoint(const QString& point);
    [[nodiscard]] bool active() const noexcept { return active_; }
    void setActive(bool active);
    [[nodiscard]] bool spectrum() const noexcept { return spectrum_; }
    void setSpectrum(bool spectrum);
    [[nodiscard]] bool asking() const noexcept { return asked_.has_value(); }
    [[nodiscard]] bool live() const noexcept { return live_; }
    [[nodiscard]] QColor track() const { return track_; }
    void setTrack(const QColor& colour);
    [[nodiscard]] QColor colour() const { return colour_; }
    void setColour(const QColor& colour);
    [[nodiscard]] QColor hot() const { return hot_; }
    void setHot(const QColor& colour);

signals:
    void hubChanged();
    void pointChanged();
    void activeChanged();
    void spectrumChanged();
    void askingChanged();
    void coloursChanged();
    /// What it writes in words changed (at most a few times a second).
    void numbersChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;

    /// The hub read its point (`levels`, none once it lets it go): the
    /// display takes what it shows from it; `numbers` when its words should
    /// follow too.
    virtual void take(const MeterLevels* levels, bool numbers) = 0;
    /// What it paints at its size now.
    [[nodiscard]] virtual MeterShapes shapes(double ratio) const = 0;
    /// The colour of `ink`.
    [[nodiscard]] virtual QColor colourOf(MeterInk ink) const;

    /// The seconds between two of the hub's ticks.
    static constexpr double kTickSeconds = MeterHub::kInterval / 1000.0;
    void setLive(bool live);

private:
    void follow();
    void ticked();
    void repaint();

    QPointer<MeterHub> hub_;
    QString point_;
    bool active_ = true;
    bool spectrum_ = false;
    bool live_ = false;
    std::optional<audio::MeterPoint> asked_; // the point it asks for now
    bool askedSpectrum_ = false;             // and whether its spectrum too
    QMetaObject::Connection tickedConnection_;
    QMetaObject::Connection windowConnection_;
    QPointer<QQuickWindow> watched_; // the window whose visibility it follows
    int ticks_ = 0;                  // since the words last followed
    QColor track_{0x80, 0x80, 0x80, 0x40};
    QColor colour_{Qt::darkGreen};
    QColor hot_{Qt::red};
};

/// A point's level and loudness (QML `LevelMeter`): its sample peak falling
/// as meters do, the true peak held, the momentary loudness and, under them,
/// the stereo correlation; in words the short-term and integrated loudness,
/// the true peak held and the correlation.
class LevelMeterItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(LevelMeter)
    /// Whether the correlation shows under the bars.
    Q_PROPERTY(
        bool showsCorrelation READ showsCorrelation WRITE setShowsCorrelation NOTIFY shapeChanged)
    Q_PROPERTY(QColor loudness READ loudness WRITE setLoudness NOTIFY coloursChanged)
    Q_PROPERTY(QColor hold READ hold WRITE setHold NOTIFY coloursChanged)
    /// In LUFS and dBTP; -inf for nothing yet.
    Q_PROPERTY(double shortTerm READ shortTerm NOTIFY numbersChanged)
    Q_PROPERTY(double integrated READ integrated NOTIFY numbersChanged)
    Q_PROPERTY(double truePeakHeld READ truePeakHeld NOTIFY numbersChanged)
    Q_PROPERTY(double correlation READ correlation NOTIFY numbersChanged)

public:
    explicit LevelMeterItem(QQuickItem* parent = nullptr);

    [[nodiscard]] bool showsCorrelation() const noexcept { return showsCorrelation_; }
    void setShowsCorrelation(bool shows);
    [[nodiscard]] QColor loudness() const { return loudness_; }
    void setLoudness(const QColor& colour);
    [[nodiscard]] QColor hold() const { return hold_; }
    void setHold(const QColor& colour);
    [[nodiscard]] double shortTerm() const noexcept { return shortTerm_; }
    [[nodiscard]] double integrated() const noexcept { return integrated_; }
    [[nodiscard]] double truePeakHeld() const noexcept { return truePeakHeld_; }
    [[nodiscard]] double correlation() const noexcept { return correlation_; }
    /// What it paints now, for the tests.
    [[nodiscard]] LevelValues values() const noexcept { return values_; }

signals:
    void shapeChanged();

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    [[nodiscard]] QColor colourOf(MeterInk ink) const override;

private:
    bool showsCorrelation_ = true;
    QColor loudness_;
    QColor hold_{Qt::black};
    LevelValues values_;
    double shortTerm_ = LevelValues::kNothing;
    double integrated_ = LevelValues::kNothing;
    double truePeakHeld_ = LevelValues::kNothing;
    double correlation_ = 0.0;
};

/// What one effect of the point's chain takes off (QML `ReductionMeter`), band
/// by band, named by its identifier (ADR-0415), never its place: a
/// compressor's, a limiter's, each band of a multiband's.
class ReductionMeterItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(ReductionMeter)
    Q_PROPERTY(int effectId READ effectId WRITE setEffectId NOTIFY effectIdChanged)
    /// The deepest band alone, as a bare line from the right edge.
    Q_PROPERTY(bool line MEMBER line_ NOTIFY lineChanged)
    /// The deepest band's reduction as it falls, in dB; 0 for none.
    Q_PROPERTY(double reduction READ reduction NOTIFY numbersChanged)
    /// How many bands it shows; 0 while the effect reduces nothing.
    Q_PROPERTY(int bands READ bands NOTIFY numbersChanged)

public:
    explicit ReductionMeterItem(QQuickItem* parent = nullptr);

    [[nodiscard]] int effectId() const noexcept { return effectId_; }
    void setEffectId(int id);
    [[nodiscard]] double reduction() const noexcept { return reduction_; }
    [[nodiscard]] int bands() const noexcept { return static_cast<int>(count_); }
    /// Each band's reduction as it falls, for the tests.
    [[nodiscard]] std::span<const float> shown() const noexcept {
        return std::span(shown_).first(count_);
    }

signals:
    void effectIdChanged();
    void lineChanged();

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;

private:
    int effectId_ = 0;
    bool line_ = false;
    std::array<float, audio::kMeteredBands> shown_{};
    std::size_t count_ = 0;
    double reduction_ = 0.0;
};

/// One continuous bar per track, two independent bars for the master.
class TrackPeakItem : public MeterItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(TrackPeak)
    Q_PROPERTY(bool stereo MEMBER stereo_ NOTIFY paletteChanged)
    Q_PROPERTY(bool dots MEMBER dots_ NOTIFY paletteChanged)
    Q_PROPERTY(double leftLevel READ leftLevel NOTIFY sampleChanged)
    Q_PROPERTY(double rightLevel READ rightLevel NOTIFY sampleChanged)
    Q_PROPERTY(double heldLeft READ heldLeft NOTIFY sampleChanged)
    Q_PROPERTY(double heldRight READ heldRight NOTIFY sampleChanged)
    Q_PROPERTY(QColor warning MEMBER warning_ NOTIFY paletteChanged)
    Q_PROPERTY(QColor marker MEMBER marker_ NOTIFY paletteChanged)
    Q_PROPERTY(double peak READ peak NOTIFY numbersChanged)
    Q_PROPERTY(double level READ level NOTIFY numbersChanged)
    /// How loud it sounds, from 0 to 1 in twelfths: a light that follows it
    /// binds to this, which changes far less often than the levels.
    Q_PROPERTY(double glow READ glow NOTIFY glowChanged)
public:
    [[nodiscard]] double glow() const noexcept { return glow_; }
    [[nodiscard]] double leftLevel() const noexcept { return left_.level; }
    [[nodiscard]] double rightLevel() const noexcept { return right_.level; }
    [[nodiscard]] double heldLeft() const noexcept { return left_.held; }
    [[nodiscard]] double heldRight() const noexcept { return right_.held; }
    explicit TrackPeakItem(QQuickItem* parent = nullptr);
    Q_INVOKABLE void clearPeak();
    Q_INVOKABLE void preview();
    [[nodiscard]] double peak() const noexcept { return peak_; }
    [[nodiscard]] double level() const noexcept { return level_; }
signals:
    void paletteChanged();
    void sampleChanged();
    void glowChanged();

protected:
    void take(const MeterLevels* levels, bool numbers) override;
    [[nodiscard]] MeterShapes shapes(double ratio) const override;
    [[nodiscard]] QColor colourOf(MeterInk ink) const override;

private:
    QColor warning_;
    QColor marker_;
    ChannelPeak left_;
    ChannelPeak right_;
    double peak_ = LevelValues::kNothing;
    double level_ = LevelValues::kNothing;
    double glow_ = 0;
    bool dots_ = false;
    bool stereo_ = false;

    void setGlow(double decibels);
};

} // namespace ghostnote::app

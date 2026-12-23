// SPDX-License-Identifier: AGPL-3.0-or-later
// The equaliser's full view as the window edits it (ADR-0424): its bands as
// nodes on the curve, dragged, turned and added there, its response worked
// out by core when a value changes and kept until the next.
#pragma once

#include <ghostnote/core/eq_response.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "eq_geometry.hpp"
#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QMetaObject>
#include <QModelIndex>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariant>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

class EffectEditor;

/// The open equaliser of an EffectEditor, as its view shows and edits it
/// (ADR-0424): one row a band in use, in band order, each a node.
///
/// Every gesture is one undo step of core's edits of a band ("Add band",
/// "Change band", "Remove band", ADR-0341), run through the chain's editor;
/// while a node is dragged or turned, each value is heard at once through
/// Player::previewEffect() and the song changes only when it is let go. A
/// band added takes a free band past the four the macros set up
/// (core::firstFreeEqBand()). A node held is heard alone (`solo()`), through
/// the player only: never in the song.
///
/// The response is core's (core::EqCurve) on fixed frequencies, worked out
/// again only for a band whose values move; positions are shares of the
/// display, 0 to 1 across and down, so that QML places the nodes at any size.
class EqEditor : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_MOC_INCLUDE("effect_editor.hpp")
    Q_PROPERTY(
        ghostnote::app::EffectEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    /// Whether the chain's editor has an equaliser open.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    /// The band chosen last, its node lit; -1 for none.
    Q_PROPERTY(int selected READ selected WRITE setSelected NOTIFY selectedChanged)
    /// The band heard alone, -1 for none.
    Q_PROPERTY(int soloed READ soloed NOTIFY soloedChanged)
    /// The gain either side of 0 dB the display shows: 12, 24 or 30, grown to
    /// show every band's gain, and while a node is dragged near its edge.
    Q_PROPERTY(double range READ range NOTIFY rangeChanged)
    /// The output's gain and the auto gain's estimate added to it while it
    /// is on, in dB; whether it is on.
    Q_PROPERTY(double output READ output NOTIFY curveChanged)
    Q_PROPERTY(double autoGain READ autoGain NOTIFY curveChanged)
    Q_PROPERTY(bool autoGainOn READ autoGainOn NOTIFY curveChanged)
    /// The band a click would add where the pointer is: a map of `x`, `y`
    /// (shares) and `shape`; empty while the pointer is not over the curve's
    /// empty room.
    Q_PROPERTY(QVariantMap ghost READ ghost NOTIFY ghostChanged)
    /// Whether a band can be added: one is free.
    Q_PROPERTY(bool room READ room NOTIFY countChanged)

public:
    enum Role : int {
        BandRole = Qt::UserRole + 1, ///< its place among the 24 bands
        ShapeRole,                   ///< its shape in the native format: "bell"...
        FrequencyRole,               ///< Hz
        GainRole,                    ///< dB
        QRole,
        BypassedRole,
        XRole,     ///< where its node stands across, a share of the width
        YRole,     ///< and down, a share of the height
        TextRole,  ///< what it is, as an accessible name says it
        ShapedRole ///< whether its height is its gain (a bell, a shelf)
    };

    /// The points the curve is worked out at, across the display.
    static constexpr std::size_t kPoints = 481;
    /// The sample rate it is worked out for: the player's own.
    static constexpr double kSampleRate = 48000.0;
    /// How long after the wheel or a key stops a node's turn is one step.
    static constexpr int kSettleMs = 400;

    explicit EqEditor(QObject* parent = nullptr);
    ~EqEditor() override;
    EqEditor(const EqEditor&) = delete;
    EqEditor& operator=(const EqEditor&) = delete;
    EqEditor(EqEditor&&) = delete;
    EqEditor& operator=(EqEditor&&) = delete;

    [[nodiscard]] EffectEditor* editor() const noexcept;
    void setEditor(EffectEditor* editor);
    [[nodiscard]] bool active() const noexcept { return active_; }
    [[nodiscard]] int count() const noexcept { return static_cast<int>(rows_.size()); }
    [[nodiscard]] int selected() const noexcept { return selected_; }
    void setSelected(int band);
    [[nodiscard]] int soloed() const noexcept { return soloed_; }
    [[nodiscard]] double range() const noexcept { return range_; }
    [[nodiscard]] double output() const noexcept;
    [[nodiscard]] double autoGain() const noexcept { return autoGain_; }
    [[nodiscard]] bool autoGainOn() const noexcept;
    [[nodiscard]] QVariantMap ghost() const;
    [[nodiscard]] bool room() const noexcept;

    // ---- Gestures (positions are shares of the display, 0 to 1) -------------

    /// A press on the curve's empty room: a band of the shape the place
    /// calls for (core::eqShapeAt()) is drawn and heard there, not yet in
    /// the song; moved with move() and put in the song by release(), one
    /// "Add band". Returns its band, or -1 when every band is taken.
    Q_INVOKABLE int press(double x, double y);
    /// Node `band` pressed: a drag begins; heard alone with `solo`.
    Q_INVOKABLE void grab(int band, bool solo);
    /// The node of `band` (pressed, or being added) dragged to (x, y): its
    /// frequency, and its gain where it has one. A cut added at an end
    /// dragged away from it becomes a shelf.
    Q_INVOKABLE void move(int band, double x, double y);
    /// The node let go: one undo step, "Add band" or "Change band"; nothing
    /// when it is where it was.
    Q_INVOKABLE void release(int band);
    /// The gesture given up: the song's values heard and drawn again.
    Q_INVOKABLE void cancel(int band);
    /// The wheel over node `band`: its width, a notch an eighth of an octave
    /// of Q (`fine`, a tenth of that); one step once it rests kSettleMs.
    Q_INVOKABLE void turn(int band, double notches, bool fine);
    /// Arrow keys on node `band`: `across` semitones of frequency (`fine`, a
    /// quarter of one) and `up` half decibels of gain (`fine`, a tenth); one
    /// step once they rest kSettleMs.
    Q_INVOKABLE void nudge(int band, int across, int up, bool fine);
    /// Takes band `band` out: "Remove band".
    Q_INVOKABLE void remove(int band);
    /// Band `band`'s frequency typed: "250", "2k", "2.5 kHz", or a note,
    /// "A4", "C#3", "Bb2" (A4 at 440 Hz); one "Change band". Returns whether
    /// the text was a frequency the band can take.
    Q_INVOKABLE bool typeFrequency(int band, const QString& text);
    /// Band `band` heard alone, or none for -1, through the player only.
    Q_INVOKABLE void solo(int band);
    /// The pointer over the display at (x, y), or gone (`over` false): where a
    /// click would add a band, drawn faintly.
    Q_INVOKABLE void hover(double x, double y, bool over);

    // ---- Mapping, for the labels -------------------------------------------
    Q_INVOKABLE [[nodiscard]] double xOf(double frequency) const;
    Q_INVOKABLE [[nodiscard]] double yOf(double decibels) const;
    Q_INVOKABLE [[nodiscard]] double frequencyAt(double x) const;
    /// A frequency as a label writes it: "50", "1k", "2.5k".
    Q_INVOKABLE [[nodiscard]] static QString frequencyText(double frequency);
    /// The note nearest `frequency`, A4 at 440 Hz: "A4", "C♯3".
    Q_INVOKABLE [[nodiscard]] static QString noteText(double frequency);
    /// A frequency typed as typeFrequency() reads it, in Hz; NaN for text
    /// that is none.
    [[nodiscard]] static double frequencyOf(const QString& text);
    /// The grid's gains for the range shown, from the top down.
    Q_INVOKABLE [[nodiscard]] QVariantList gridGains() const;
    Q_INVOKABLE [[nodiscard]] static QVariantList gridFrequencies();

    // ---- What the display draws (C++) -------------------------------------
    /// The curve as heard, the bands, the output and the auto gain together,
    /// at frequencies(), in dB.
    [[nodiscard]] std::span<const float> curve() const noexcept { return total_; }
    /// Band `band`'s own response; the ghost's while one shows (`ghosting`).
    [[nodiscard]] std::span<const float> bandCurve(int band) const noexcept;
    [[nodiscard]] std::span<const float> ghostCurve() const noexcept { return ghostCurve_; }
    [[nodiscard]] bool ghosting() const noexcept { return ghost_.has_value(); }
    [[nodiscard]] std::span<const double> frequencies() const noexcept;
    /// Bumped each time what the display draws changes.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }
    /// The band as the view shows it now: the song's, or the gesture's.
    [[nodiscard]] core::EqBand bandValue(int band) const noexcept;

    // ---- QAbstractListModel ---------------------------------------------------
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

signals:
    void editorChanged();
    void activeChanged();
    void countChanged();
    void selectedChanged();
    void soloedChanged();
    void rangeChanged();
    void curveChanged();
    void ghostChanged();

private:
    // A gesture under way on one band: what the song holds, what is heard.
    struct Gesture {
        std::size_t band = 0;
        core::EqBand from{};
        core::EqBand now{};
        bool adding = false;   // not in the song yet
        double startX = 0.0;   // where an add began, for a cut become a shelf
        bool settling = false; // the wheel or keys: committed once they rest
    };
    struct Ghost {
        double x = 0.0;
        double y = 0.0;
        core::EqBand band{};
    };

    /// Reads the open effect again: its rows, the curve.
    void sync();
    /// The song's values of the open equaliser; none while none is open.
    [[nodiscard]] std::span<const double> songValues() const;
    /// Hands `value` of band `band` to the player at once (previewEffect()).
    void hear(std::size_t band, const core::EqBand& value);
    /// The player hears the song's band `band` again.
    void unhear(std::size_t band);
    /// The gesture's band drawn as `value`.
    void show(const core::EqBand& value);
    /// Commits the gesture under way, one step.
    void commit();
    /// Before an undo or a redo: a node held is given up, and what the wheel
    /// or the keys moved is kept.
    void onHistoryStepping();
    /// The curve, output and auto gain again; tells the display.
    void redraw();
    /// The range again, from the bands shown (and a drag).
    void refit(double extra = 0.0);
    /// Rows again from the bands shown: rows added, removed or changed.
    void rows();
    [[nodiscard]] QString describe(std::size_t band, const core::EqBand& value) const;
    [[nodiscard]] EqAxes axes() const noexcept;
    [[nodiscard]] double nodeY(const core::EqBand& value) const noexcept;

    QPointer<EffectEditor> editor_;
    std::vector<QMetaObject::Connection> connections_;
    bool active_ = false;
    std::vector<std::size_t> rows_; // the bands in use, in order
    std::array<core::EqBand, core::EqParameter::kBands> shown_{};
    core::EqCurve curve_;
    std::vector<float> total_;
    std::vector<float> ghostCurve_;
    std::optional<Gesture> gesture_;
    std::optional<Ghost> ghost_;
    QTimer settle_;
    int selected_ = -1;
    int soloed_ = -1;
    double range_ = 12.0;
    double autoGain_ = 0.0;
    std::uint64_t version_ = 0;
};

} // namespace ghostnote::app

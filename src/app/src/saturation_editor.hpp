// SPDX-License-Identifier: AGPL-3.0-or-later
// The saturation's full view as the window edits it (ADR-0413, ADR-0444): the
// transfer curve of the band it shows, worked out by core when a value changes
// and kept until the next, the harmonics a sine at the present level comes
// out with, and one handle on the curve, its knee, dragged to set the drive as
// the knob does.
#pragma once

#include <ghostnote/core/saturation_curve.hpp>

#include "saturation_geometry.hpp"
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

class EffectEditor;

/// The open saturation of an EffectEditor, as its view shows and edits it.
/// The handle dragged is heard at once through Player::previewEffect() (a
/// store on the player, no song copied) and the song changes only when it is
/// let go: one "Change effect", as a knob turned is (ADR-0413, section 3).
/// While it is dragged the curve is the gesture's, worked out again by core;
/// positions are shares of the display, 0 to 1 across and down, so that QML
/// places the handle at any size.
class SaturationEditor : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_MOC_INCLUDE("effect_editor.hpp")
    Q_PROPERTY(
        ghostnote::app::EffectEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    /// Whether the chain's editor has a saturation open.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    /// The band whose curve is shown: 0 the lows, 1 the middle (the whole
    /// sound with one band), 2 the highs. Back to the middle when the saturation
    /// shown changes or its band is gone.
    Q_PROPERTY(int band READ band WRITE setBand NOTIFY bandChanged)
    /// How many bands the sound is split into: 1, 2 or 3.
    Q_PROPERTY(int bands READ bands NOTIFY curveChanged)
    /// Whether the band shown is heard (not muted, not left out by a solo).
    Q_PROPERTY(bool heard READ heard NOTIFY curveChanged)
    /// Whether more than the curve shapes the sound: the emphasis, the tone, the
    /// cuts, the dynamics or a style's roll-off.
    Q_PROPERTY(bool filtered READ filtered NOTIFY curveChanged)
    /// The parameters of the band shown that the handle and the caption read.
    Q_PROPERTY(int driveParameter READ driveParameter NOTIFY curveChanged)
    Q_PROPERTY(int styleParameter READ styleParameter NOTIFY curveChanged)
    /// The band's drive in dB and style as shown: the song's, or the gesture's.
    Q_PROPERTY(double drive READ drive NOTIFY curveChanged)
    Q_PROPERTY(double style READ style NOTIFY curveChanged)
    /// The highest sample out the display shows: 1, 2, 4, 8 or 16, grown to
    /// hold the curve, shrunk only once no gesture runs.
    Q_PROPERTY(double top READ top NOTIFY curveChanged)
    /// Where the curve's knee stands on the input axis, as a size from 0 to 1:
    /// the input at which the gain into the curve reaches 1.
    Q_PROPERTY(double kneeSize READ kneeSize NOTIFY curveChanged)
    /// The knee in dB.
    Q_PROPERTY(double kneeDb READ kneeDb NOTIFY curveChanged)
    /// The level the harmonics are of, in dB, and whether it is the live level
    /// of the sound (else the reference, -12 dB).
    Q_PROPERTY(double harmonicsLevel READ harmonicsLevel NOTIFY harmonicsChanged)
    Q_PROPERTY(bool harmonicsLive READ harmonicsLive NOTIFY harmonicsChanged)
    /// Whether the handle is held.
    Q_PROPERTY(bool held READ held NOTIFY heldChanged)

public:
    /// How long after the wheel or a key stops a handle's move is one step.
    static constexpr int kSettleMs = 400;
    /// The reference level of the harmonics when nothing is heard, in dB.
    static constexpr double kReferenceDb = -12.0;
    /// The live level below which the sound is taken as silence, in dB.
    static constexpr double kQuietDb = -60.0;
    /// How far the live level moves the harmonics' level, in dB, at least.
    static constexpr double kLevelStep = 0.5;
    /// The drive dragged: dB for a move of half the display's width.
    static constexpr double kDriveDbPerHalfWidth = 30.0;

    explicit SaturationEditor(QObject* parent = nullptr);
    ~SaturationEditor() override;
    SaturationEditor(const SaturationEditor&) = delete;
    SaturationEditor& operator=(const SaturationEditor&) = delete;
    SaturationEditor(SaturationEditor&&) = delete;
    SaturationEditor& operator=(SaturationEditor&&) = delete;

    [[nodiscard]] EffectEditor* editor() const noexcept;
    void setEditor(EffectEditor* editor);
    [[nodiscard]] bool active() const noexcept { return active_; }
    [[nodiscard]] int band() const noexcept { return static_cast<int>(band_); }
    void setBand(int band);
    [[nodiscard]] int bands() const noexcept;
    [[nodiscard]] bool heard() const noexcept;
    [[nodiscard]] bool filtered() const noexcept;
    [[nodiscard]] int driveParameter() const noexcept;
    [[nodiscard]] int styleParameter() const noexcept;
    [[nodiscard]] double drive() const noexcept;
    [[nodiscard]] double style() const noexcept;
    [[nodiscard]] double top() const noexcept { return top_; }
    [[nodiscard]] double kneeSize() const noexcept;
    [[nodiscard]] double kneeDb() const noexcept;
    [[nodiscard]] double harmonicsLevel() const noexcept { return harmonicsDb_; }
    [[nodiscard]] bool harmonicsLive() const noexcept { return live_; }
    [[nodiscard]] bool held() const noexcept { return gesture_.has_value(); }

    // ---- Gestures ------------------------------------------------------------

    /// The handle pressed: a drag begins.
    Q_INVOKABLE void grab();
    /// The pointer moved `shift` of half the display's width from where it was
    /// pressed (to the right is less drive): the drive follows, a tenth of a dB
    /// at a time.
    Q_INVOKABLE void move(double shift);
    /// The handle let go: one undo step; nothing when it is where it was.
    Q_INVOKABLE void release();
    /// The gesture given up: the song's values heard and drawn again.
    Q_INVOKABLE void cancel();
    /// The wheel or the arrows on the handle: `steps` of a dB of drive (`fine`,
    /// a tenth); one step once they rest kSettleMs.
    Q_INVOKABLE void nudge(double steps, bool fine);

    /// The level of the sound going in, in dB, as the display reads it: the
    /// harmonics are those of a sine at it (kReferenceDb for silence).
    Q_INVOKABLE void setLevel(double decibels);

    /// Where an output stands up the display, 0 at the top, 1 at the bottom.
    Q_INVOKABLE [[nodiscard]] double yOf(double output) const noexcept;
    /// Where an input stands across the display, 0 at the left, 1 at the right.
    Q_INVOKABLE [[nodiscard]] static double xOf(double input) noexcept;
    /// What a steady input of `x` comes out as, on the curve.
    Q_INVOKABLE [[nodiscard]] double outputAt(double x) const noexcept;
    /// The outputs the grid marks up the display, from the top down: top, half
    /// of it, 0, and the negatives.
    Q_INVOKABLE [[nodiscard]] QVariantList gridOutputs() const;
    /// The level of harmonic `n` (1 the fundamental) in dB; -120 for none.
    Q_INVOKABLE [[nodiscard]] double harmonicLevel(int n) const noexcept;

    // ---- What the display draws (C++) --------------------------------------------
    /// The sample out at each of core::SaturationInputs.
    [[nodiscard]] std::span<const float> output() const noexcept { return curve_.output(); }
    /// The level of each harmonic, in dB, the first the fundamental.
    [[nodiscard]] std::span<const float> harmonics() const noexcept {
        return harmonics_.levels();
    }
    /// Bumped each time what the curve draws changes, and the harmonics.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }
    [[nodiscard]] std::uint64_t harmonicsVersion() const noexcept { return harmonicsVersion_; }
    [[nodiscard]] const core::SaturationCurve& curve() const noexcept { return curve_; }
    /// The values as shown, in the order of SaturationParameter; none while no
    /// saturation is open.
    [[nodiscard]] std::span<const double> shown() const noexcept { return shown_; }

signals:
    void editorChanged();
    void activeChanged();
    void bandChanged();
    void curveChanged();
    void harmonicsChanged();
    void heldChanged();

private:
    struct Gesture {
        double from = 0.0;
        double now = 0.0;
        bool settling = false; // the wheel or keys: committed once they rest
    };

    void onOpen();
    void sync();
    void takeHarmonics();
    [[nodiscard]] std::span<const double> songValues() const;
    /// The handle's gesture drawn and heard as `drive` dB.
    void show(double drive);
    void commit();
    void refit();

    QPointer<EffectEditor> editor_;
    std::vector<QMetaObject::Connection> connections_;
    bool active_ = false;
    core::SaturationBand band_ = core::SaturationBand::Mid;
    std::vector<double> shown_;
    core::SaturationCurve curve_;
    core::SaturationHarmonics harmonics_;
    std::optional<Gesture> gesture_;
    QTimer settle_;
    double top_ = 1.0;
    double level_ = kReferenceDb; // as given by setLevel(), rounded
    double harmonicsDb_ = kReferenceDb;
    bool live_ = false;
    std::uint64_t version_ = 0;
    std::uint64_t harmonicsVersion_ = 0;
};

} // namespace ghostnote::app

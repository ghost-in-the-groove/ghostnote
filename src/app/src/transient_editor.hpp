// SPDX-License-Identifier: AGPL-3.0-or-later
// The transient shaper's full view as the window edits it (ADR-0413,
// ADR-0449): its response, the gain for how far the fast follower stands
// from the slow one, with two handles on it, the attack's where it is all the
// way in and the sustain's, dragged up and down to set them as the knobs do.
#pragma once

#include <ghostnote/audio/meters.hpp>

#include "handle_editor.hpp"
#include "transient_geometry.hpp"
#include <QtQml/qqmlregistration.h>

#include <optional>

namespace ghostnote::app {

/// The open transient shaper of an EffectEditor (QML `TransientEditor`).
class TransientEditor : public HandleEditor {
    Q_OBJECT
    QML_ELEMENT
    /// The values as shown, in dB.
    Q_PROPERTY(double attack READ attack NOTIFY curveChanged)
    Q_PROPERTY(double sustain READ sustain NOTIFY curveChanged)
    /// Where the handles stand, as shares of the response display.
    Q_PROPERTY(double attackX READ attackX CONSTANT)
    Q_PROPERTY(double attackY READ attackY NOTIFY curveChanged)
    Q_PROPERTY(double sustainX READ sustainX CONSTANT)
    Q_PROPERTY(double sustainY READ sustainY NOTIFY curveChanged)
    /// Where the dead zone's edges stand across the display, as shares.
    Q_PROPERTY(double deadLeft READ deadLeft CONSTANT)
    Q_PROPERTY(double deadRight READ deadRight CONSTANT)

public:
    enum Handle : int { Attack = 0, Sustain = 1 };
    Q_ENUM(Handle)

    explicit TransientEditor(QObject* parent = nullptr);

    [[nodiscard]] double attack() const noexcept;
    [[nodiscard]] double sustain() const noexcept;
    [[nodiscard]] static double attackX() noexcept;
    [[nodiscard]] static double sustainX() noexcept;
    [[nodiscard]] double attackY() const noexcept;
    [[nodiscard]] double sustainY() const noexcept;
    [[nodiscard]] static double deadLeft() noexcept;
    [[nodiscard]] static double deadRight() noexcept;

    /// Where `decibels` stands on the history's level scale, 0 at the bottom, 1
    /// at the top (DecibelScale).
    Q_INVOKABLE [[nodiscard]] static double levelShare(double decibels) noexcept;
    /// The share of the history's height its levels have; the gain has the rest.
    Q_PROPERTY(double levelsShare READ levelsShare CONSTANT)
    [[nodiscard]] static double levelsShare() noexcept { return FollowerLayout::kLevels; }

    /// What the followers are to be run with, from the values as shown: the
    /// shaper's speed, link, attack and sustain; none while none is open.
    [[nodiscard]] std::optional<audio::FollowerSettings> listening() const noexcept;

signals:
    void curveChanged();

protected:
    [[nodiscard]] bool hasHandle(int handle) const noexcept override {
        return handle == Attack || handle == Sustain;
    }
    [[nodiscard]] std::size_t parameterOf(int handle) const noexcept override;
    [[nodiscard]] std::optional<double> valueAt(int handle, double x,
                                                double y) const noexcept override;
    [[nodiscard]] double nudged(int handle, double value, double steps,
                                bool fine) const noexcept override;
    void shownChanged() override { emit curveChanged(); }
};

} // namespace ghostnote::app

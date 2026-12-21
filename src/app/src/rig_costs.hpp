// SPDX-License-Identifier: AGPL-3.0-or-later
// What the Rig tab says of the rig's cost, its clips and its level (ADR-0441,
// section 8): the share of one core each block takes, measured by the player
// while the song plays and predicted from the machine's timings while it is
// stopped; the lights of the blocks that clipped, kept until clicked; and the
// gain the probe set at the rig's input. Nothing is read, measured or kept
// until the tab asks (`wanted`): a hidden tab costs nothing.
#pragma once

#include <ghostnote/core/rig.hpp>

#include "audio_controller.hpp"
#include <QObject>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace ghostnote::app {

class RigEditor;

/// Made by a `RigEditor`, one each (`RigEditor::costs`). Interface thread only.
class RigCosts : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("made by the rig's editor")
    /// The tab shows the rig: costs, clips and the level are read. Off, nothing
    /// is read, timed or kept, and the player is told to stop timing.
    Q_PROPERTY(bool wanted READ wanted WRITE setWanted NOTIFY wantedChanged)
    /// "measured" (the player's probe, while the song plays), "predicted" (from
    /// the machine's timings, while it is stopped) or "none".
    Q_PROPERTY(QString source READ sourceName NOTIFY changed)
    /// The whole rig's share in words, for the header; empty for none.
    Q_PROPERTY(QString rigText READ rigText NOTIFY changed)
    /// Counts up at each change of anything a card shows, for bindings.
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    /// The sound into the rig went past full scale, or some block did.
    Q_PROPERTY(bool inputClipped READ inputClipped NOTIFY changed)
    Q_PROPERTY(bool anyClipped READ anyClipped NOTIFY changed)
    /// The gain the probe set and the trim, in words; and why it is greyed:
    /// empty when the instrument reaches the level the amp was made for.
    Q_PROPERTY(QString levelText READ levelText NOTIFY changed)
    Q_PROPERTY(QString levelWhy READ levelWhy NOTIFY changed)
    Q_PROPERTY(QString levelTip READ levelTip NOTIFY changed)

public:
    enum class Source : std::uint8_t { None, Predicted, Measured };

    explicit RigCosts(RigEditor& editor);
    ~RigCosts() override;

    [[nodiscard]] bool wanted() const noexcept { return wanted_; }
    void setWanted(bool wanted);
    [[nodiscard]] Source source() const noexcept { return source_; }
    [[nodiscard]] QString sourceName() const;
    [[nodiscard]] QString rigText() const;
    [[nodiscard]] int revision() const noexcept { return revision_; }
    [[nodiscard]] bool inputClipped() const noexcept { return inputClipped_; }
    [[nodiscard]] bool anyClipped() const noexcept;
    [[nodiscard]] QString levelText() const;
    [[nodiscard]] QString levelWhy() const;
    [[nodiscard]] QString levelTip() const;

    /// The share of one core block `id` takes (1.0 is all of it); none when it
    /// is not known (nothing read, or its kind is not timed on this machine yet).
    [[nodiscard]] std::optional<double> shareOf(core::RigBlockId id) const;
    /// Whether a block's share is predicted, not measured.
    [[nodiscard]] bool predicted() const noexcept { return source_ == Source::Predicted; }
    /// What the card says of its cost: "3 %", "about 3 %", "light" under 0.1 %,
    /// "Not timed yet" when it is not known; empty before anything is read.
    Q_INVOKABLE [[nodiscard]] QString textOf(int blockId) const;
    /// The words of the card's tip for its cost.
    Q_INVOKABLE [[nodiscard]] QString tipOf(int blockId) const;
    /// Whether the block clipped since its light was last cleared (0: the
    /// sound into the rig), and what its tip says.
    Q_INVOKABLE [[nodiscard]] bool clippedOf(int blockId) const;
    Q_INVOKABLE [[nodiscard]] QString clipTipOf(int blockId) const;
    /// Clears one light (0: the input's) or all of them.
    Q_INVOKABLE void clearClip(int blockId);
    Q_INVOKABLE void clearClips();

    /// What a test reads: the calls made to the player for costs, for clips and
    /// the predictions made, and whether the player is told to time the rig.
    [[nodiscard]] std::size_t costReads() const noexcept { return costReads_; }
    [[nodiscard]] std::size_t clipReads() const noexcept { return clipReads_; }
    [[nodiscard]] std::size_t predictions() const noexcept { return predictions_; }
    [[nodiscard]] bool measuring() const noexcept { return timed_.has_value(); }
    [[nodiscard]] bool ticking() const noexcept { return timer_.isActive(); }

signals:
    void wantedChanged();
    /// A figure, a light or the level changed.
    void changed();

private:
    struct Share {
        core::RigBlockId id = 0;
        std::optional<double> share;

        friend bool operator==(const Share&, const Share&) = default;
    };
    struct Placed {
        std::size_t track = 0;
        core::RigId rig = 0;

        friend bool operator==(const Placed&, const Placed&) = default;
    };

    /// Decides what is read now (nothing, a prediction, the player's probe),
    /// reads it once and starts or stops the timer.
    void refresh();
    void tick();
    void predict(const core::Rig& rig, const AudioController& audio);
    void readCosts(AudioController& audio, const Placed& at);
    void readClips(const AudioController& audio, const Placed& at);
    void readLevel(const AudioController& audio, const Placed& at);
    void stopTiming();
    void clear();
    void note(bool different);

    RigEditor& editor_;
    bool wanted_ = false;
    Source source_ = Source::None;
    std::vector<Share> shares_;
    double rigShare_ = 0.0;
    bool rigUntimed_ = false;
    std::vector<core::RigBlockId> clipped_;
    bool inputClipped_ = false;
    bool haveLevel_ = false;
    double levelDb_ = 0.0; ///< the probe's gain and the trim, in dB
    double probeDb_ = 0.0; ///< the probe's gain, in dB
    double trimDb_ = 0.0;  ///< the player's own trim, in dB
    bool levelLimited_ = false;
    bool levelSilent_ = false;
    std::optional<Placed> timed_; ///< the rig the player is told to time
    int revision_ = 0;
    std::size_t costReads_ = 0;
    std::size_t clipReads_ = 0;
    std::size_t predictions_ = 0;
    QTimer timer_;
};

} // namespace ghostnote::app

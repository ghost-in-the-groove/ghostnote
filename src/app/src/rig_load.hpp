// SPDX-License-Identifier: AGPL-3.0-or-later
// The status bar's word on what the song's rigs cost (ADR-0441, section 8):
// shown only while the song has a rig, the share of the time of an audio block
// the whole song takes (the device's median) and the dropouts since playback
// began, in the warning colour while they grow. Read twice a second, and only
// while the song plays.
#pragma once

#include "audio_controller.hpp"
#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <cstdint>

namespace ghostnote::app {

class RigLoad : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(ghostnote::app::AudioController* audio READ audio WRITE setAudio NOTIFY audioChanged)
    /// The song has a rig on some track.
    Q_PROPERTY(bool present READ present NOTIFY changed)
    /// What it says, and what its tip says.
    Q_PROPERTY(QString text READ text NOTIFY changed)
    Q_PROPERTY(QString tip READ tip NOTIFY changed)
    /// Dropouts grew in the last few seconds.
    Q_PROPERTY(bool warning READ warning NOTIFY changed)

public:
    explicit RigLoad(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const noexcept { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] AudioController* audio() const noexcept { return audio_; }
    void setAudio(AudioController* audio);
    [[nodiscard]] bool present() const noexcept { return present_; }
    [[nodiscard]] QString text() const;
    [[nodiscard]] QString tip() const;
    [[nodiscard]] bool warning() const noexcept { return warnTicks_ > 0; }

    /// What a test reads: the readings taken of the device, and whether the
    /// timer runs.
    [[nodiscard]] int reads() const noexcept { return reads_; }
    [[nodiscard]] bool ticking() const noexcept { return timer_.isActive(); }

signals:
    void documentChanged();
    void audioChanged();
    void changed();

private:
    void look();
    void arm();
    void tick();

    QPointer<ScoreDocument> document_;
    QPointer<AudioController> audio_;
    QTimer timer_;
    bool present_ = false;
    bool read_ = false;       ///< a reading was taken
    double percent_ = 0.0;    ///< the median block's share of its time
    std::uint64_t overruns_ = 0;
    int warnTicks_ = 0;
    int reads_ = 0;
};

} // namespace ghostnote::app

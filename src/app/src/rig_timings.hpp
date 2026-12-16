// SPDX-License-Identifier: AGPL-3.0-or-later
// The timings of a rig's kinds of block, kept by the app (ADR-0441, sections 8
// and 10; ADR-0410, section 12).
#pragma once

#include <ghostnote/audio/capture.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "job_lane.hpp"
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>

namespace ghostnote::app {

/// Who the timings are of: the processor, its cores and the build (its version,
/// and whether it is optimised), as one line. Timings kept under another line
/// are not this machine's, and are forgotten.
[[nodiscard]] std::string machineIdentity();

/// What `RigTimings` needs from outside, which a test gives in place of the
/// machine's.
struct RigTimingsEnvironment {
    using Clock = std::function<std::chrono::steady_clock::time_point()>;
    /// Times one block at a rate and a capture's size on the calling thread
    /// (a worker), none when it cannot be played, and gives up, returning
    /// none, once `stop` is set.
    using Probe = std::function<std::optional<double>(const core::RigBlock& block,
                                                      double sampleRate, audio::CaptureSize size,
                                                      const std::atomic<bool>& stop)>;

    /// Whether anything is read, measured or kept; empty is what RigTimings::
    /// allow() says, which is no, as at first, for a check and a test: the app
    /// says yes once, when it is not checking itself.
    std::optional<bool> enabled;
    Clock clock;          ///< the steady clock when empty
    Probe probe;          ///< audio::measureBlock() on the NAM captures when empty
    std::string machine;  ///< machineIdentity() when empty
    QString settingsFile; ///< an ini file, or the app's own settings when empty
    /// How long nothing plays and no key or button is pressed before a block
    /// is timed, and how often that is looked at.
    std::chrono::milliseconds quiet{30000};
    std::chrono::milliseconds poll{1000};
    /// Whether key and mouse events of the application count as input; a
    /// test says so with RigTimings::noteInput() instead.
    bool watchInput = true;
};

/// The timings of the kinds of block a rig uses, on this machine: measured
/// when it can be (nothing plays, the window idle, one block at a time, on a
/// worker of its own, given up the moment playback starts), kept in the
/// app's settings with who they are of (machineIdentity()), read back at the
/// next start, and handed to what predicts a rig's cost
/// (audio::predictedCost(), audio::chooseCaptureSizes()). Nothing is
/// measured for a song with no rig, and nothing at all while the object is
/// not enabled. The keys carry the sample rate and the block size
/// (audio::costKey()), so a device that runs at another rate is measured for
/// it, and the timings of the first stay.
///
/// Interface thread only, but store() may be handed to a worker.
class RigTimings : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool measuring READ measuring NOTIFY measuringChanged)

public:
    using Environment = RigTimingsEnvironment;

    explicit RigTimings(Environment environment = {}, QObject* parent = nullptr);
    ~RigTimings() override;

    /// Lets the objects made from now on, with the default environment, read,
    /// measure and keep timings: the app does it once, when it is not
    /// checking itself.
    static void allow() noexcept;

    /// What the rest of the app asks.
    struct Cost {
        /// The share of one core (1.0 is all of it) the blocks timed take.
        double share = 0.0;
        /// Something in it, that costs enough to be timed, is not timed yet.
        bool untimed = false;
    };
    /// The predicted cost of `rig` at the device's rate, its captures at
    /// `sizes` (one per block, Light where none is given). Costs the time of a
    /// cabinet's response being read, so a list of many files asks from a
    /// worker, with store() and sampleRate().
    [[nodiscard]] Cost predictedCost(const core::Rig& rig,
                                     std::span<const audio::CaptureSize> sizes = {}) const;
    /// The timings now, as they are handed to the players: never changed once
    /// handed out, a new one made at each change.
    [[nodiscard]] std::shared_ptr<const audio::CostStore> store() const;
    /// The rate the costs are read for: the device's, or kDefaultRate until it
    /// is known.
    [[nodiscard]] double sampleRate() const noexcept;
    /// How many timings are kept.
    [[nodiscard]] std::size_t known() const noexcept;
    /// Whether a block is being timed.
    [[nodiscard]] bool measuring() const noexcept { return lane_.busy(); }
    /// How many blocks have been timed since the object was made.
    [[nodiscard]] std::size_t measured() const noexcept { return measured_; }
    /// Whether anything remains to be timed for the song and rate now: false
    /// once a look found nothing (or until the song or the rate changes).
    [[nodiscard]] bool pending() const noexcept { return wanted(); }

    // ---- what the app tells it ----------------------------------------------

    /// The song whose rigs are timed; none, or one with no rig, and nothing is.
    void setSong(std::shared_ptr<const core::Song> song);
    /// The device's rate, 0 when there is none.
    void setSampleRate(double rate);
    /// Whether something plays (or is about to): a block being timed is given
    /// up, and nothing is timed until the quiet has passed again.
    void setBusy(bool busy);
    /// A key or a button was pressed.
    void noteInput();

signals:
    /// The timings kept, or the rate they are read at, changed: what was
    /// predicted is to be asked again.
    void changed();
    void measuringChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /// What the worker found: a block timed, or that nothing is left to time,
    /// or that it was given up.
    struct Measured {
        std::string key;
        std::optional<double> share;
        bool nothingLeft = false;
        bool stopped = false;
        std::uint64_t plan = 0;
    };
    [[nodiscard]] bool wanted() const;
    void look();
    void tick();
    void start();
    void finished(const Measured& found);
    void read();
    void save() const;
    void put(const std::string& key, double share);
    [[nodiscard]] std::chrono::steady_clock::time_point now() const;

    Environment env_;
    std::shared_ptr<const audio::MemoryCostStore> store_;
    std::shared_ptr<const core::Song> song_;
    double rate_ = 0.0;
    bool busy_ = false;
    bool settled_ = false;   ///< a look found nothing left for this plan
    std::uint64_t plan_ = 0; ///< advanced when the song or the rate changes
    std::chrono::steady_clock::time_point input_;
    std::set<std::string> failed_; ///< keys whose block could not be played
    std::size_t measured_ = 0;
    std::shared_ptr<std::atomic<bool>> stop_;
    bool watching_ = false;
    QTimer timer_;
    QThreadPool pool_;
    JobLane<Measured> lane_;
};

} // namespace ghostnote::app

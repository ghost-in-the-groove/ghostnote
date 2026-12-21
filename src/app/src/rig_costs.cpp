// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_costs.hpp"

#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/rig_cost.hpp>

#include "audio_controller.hpp"
#include "mix_lane.hpp"
#include "rig_editor.hpp"
#include "rig_timings.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace ghostnote::app {

namespace {

// Costs are read 4 times a second while the song plays (ADR-0441, section 9).
constexpr int kReadMs = 250;
// Under a tenth of a percent of a core a block is light: a strip is not a row of zeros.
constexpr double kLight = 0.001;

QString percentOf(double share, bool predicted) {
    if (share < kLight) {
        return RigCosts::tr("light");
    }
    const int percent = std::max(1, static_cast<int>(std::lround(share * 100.0)));
    return predicted ? RigCosts::tr("about %1 %").arg(percent) : RigCosts::tr("%1 %").arg(percent);
}

} // namespace

RigCosts::RigCosts(RigEditor& editor) : QObject(&editor), editor_(editor) {
    timer_.setInterval(kReadMs);
    connect(&timer_, &QTimer::timeout, this, &RigCosts::tick);
    const auto again = [this] {
        if (wanted_) {
            refresh();
        }
    };
    connect(&editor, &RigEditor::placeChanged, this, again);
    connect(&editor, &RigEditor::rigSynced, this, again);
    // Whatever audio the editor has, its player starting, stopping or being
    // made again changes what is read.
    connect(&editor, &RigEditor::audioChanged, this, [this, again] {
        AudioController* audio = editor_.audio();
        if (audio == nullptr) {
            again();
            return;
        }
        connect(audio, &AudioController::playingSongChanged, this, again);
        connect(audio, &AudioController::playerChanged, this, [this, again] {
            timed_.reset(); // another player knows nothing of what was timed
            again();
        });
        if (RigTimings* timings = audio->rigTimings()) {
            connect(timings, &RigTimings::changed, this, again);
        }
        again();
    });
}

RigCosts::~RigCosts() = default;

QString RigCosts::sourceName() const {
    switch (source_) {
    case Source::None:
        break;
    case Source::Predicted:
        return QStringLiteral("predicted");
    case Source::Measured:
        return QStringLiteral("measured");
    }
    return QStringLiteral("none");
}

bool RigCosts::anyClipped() const noexcept {
    return inputClipped_ || !clipped_.empty();
}

void RigCosts::setWanted(bool wanted) {
    if (wanted_ == wanted) {
        return;
    }
    wanted_ = wanted;
    refresh();
    emit wantedChanged();
}

// ---- What is shown -------------------------------------------------------------------

std::optional<double> RigCosts::shareOf(core::RigBlockId id) const {
    const auto found =
        std::ranges::find_if(shares_, [id](const Share& share) { return share.id == id; });
    return found == shares_.end() ? std::nullopt : found->share;
}

QString RigCosts::textOf(int blockId) const {
    if (source_ == Source::None || blockId <= 0) {
        return {};
    }
    const std::optional<double> share = shareOf(static_cast<core::RigBlockId>(blockId));
    if (share) {
        return percentOf(*share, predicted());
    }
    // A block read while the song played that was added since: the next reading has it.
    return predicted() ? tr("Not timed yet") : QString();
}

QString RigCosts::tipOf(int blockId) const {
    const std::optional<double> share = shareOf(static_cast<core::RigBlockId>(blockId));
    if (source_ == Source::None) {
        return {};
    }
    if (!share) {
        return predicted() ? tr("This kind of block has not been timed on this machine yet; it "
                                "is timed when nothing plays and the window is idle")
                           : QString();
    }
    return predicted() ? tr("About this share of one processor core, predicted from the timings "
                            "of this machine while the song is stopped")
                       : tr("This share of one processor core, measured while the song plays");
}

QString RigCosts::rigText() const {
    if (source_ == Source::None) {
        return {};
    }
    if (predicted() && rigUntimed_) {
        return rigShare_ < kLight ? tr("Not timed yet")
                                  : tr("At least %1").arg(percentOf(rigShare_, true));
    }
    return percentOf(rigShare_, predicted());
}

bool RigCosts::clippedOf(int blockId) const {
    if (blockId <= 0) {
        return inputClipped_;
    }
    return std::ranges::find(clipped_, static_cast<core::RigBlockId>(blockId)) != clipped_.end();
}

QString RigCosts::clipTipOf(int blockId) const {
    if (blockId <= 0) {
        return tr("The sound into the rig went past full scale. Lower the trim, or click to clear "
                  "the light.");
    }
    QString name;
    if (const core::Rig* rig = editor_.boardRig()) {
        if (const core::RigBlock* block = rig->find(static_cast<core::RigBlockId>(blockId))) {
            name = formatEffectName(block->effect.kind);
        }
    }
    return tr("%1 gave more than full scale. Click to clear the light.").arg(name);
}

QString RigCosts::levelText() const {
    if (!haveLevel_) {
        return {};
    }
    if (levelSilent_) {
        return tr("Level in: silent");
    }
    return tr("Level in: %1 dB").arg(QString::number(levelDb_, 'f', 1));
}

QString RigCosts::levelWhy() const {
    if (!haveLevel_) {
        return {};
    }
    if (levelSilent_) {
        return tr("The track's sound is silent, so there is no level to set.");
    }
    return levelLimited_ ? tr("The instrument does not reach the level the amp was made for.")
                         : QString();
}

QString RigCosts::levelTip() const {
    if (!haveLevel_) {
        return {};
    }
    if (levelSilent_) {
        return tr("The track's sound is silent, so there is no level to set.");
    }
    const QString probe = QString::number(probeDb_, 'f', 1);
    const QString trim = QString::number(trimDb_, 'f', 1);
    if (levelLimited_) {
        return tr("The probe stopped at its 30 dB limit (%1 dB probe, %2 dB trim): the instrument "
                  "does not reach the level the amp was made for.")
            .arg(probe, trim);
    }
    return tr("Input gain into the rig (%1 dB probe, %2 dB trim), matched to the level the amp "
              "and captures were made for.")
        .arg(probe, trim);
}

// ---- Reading ----------------------------------------------------------------------------

void RigCosts::note(bool different) {
    if (different) {
        ++revision_;
        emit changed();
    }
}

void RigCosts::clear() {
    const bool had = source_ != Source::None || !shares_.empty() || !clipped_.empty() ||
                     inputClipped_ || haveLevel_;
    source_ = Source::None;
    shares_.clear();
    rigShare_ = 0.0;
    rigUntimed_ = false;
    clipped_.clear();
    inputClipped_ = false;
    haveLevel_ = false;
    levelDb_ = 0.0;
    probeDb_ = 0.0;
    trimDb_ = 0.0;
    levelLimited_ = false;
    levelSilent_ = false;
    note(had);
}

void RigCosts::stopTiming() {
    if (!timed_) {
        return;
    }
    if (AudioController* audio = editor_.audio()) {
        audio->measureRig(timed_->track, timed_->rig, false);
    }
    timed_.reset();
}

void RigCosts::refresh() {
    AudioController* audio = editor_.audio();
    const core::Rig* rig = editor_.boardRig();
    const bool can =
        wanted_ && audio != nullptr && rig != nullptr && editor_.hasRig() && editor_.track() >= 0;
    if (!can) {
        stopTiming();
        timer_.stop();
        clear();
        return;
    }
    const Placed at{.track = static_cast<std::size_t>(editor_.track()),
                    .rig = static_cast<core::RigId>(editor_.rigId())};
    bool different = false;
    if (audio->playingSong()) {
        if (timed_ != at) {
            stopTiming();
            audio->measureRig(at.track, at.rig, true);
            timed_ = at;
            // Another rig: what was read of the last is not its.
            if (source_ == Source::Measured) {
                source_ = Source::None;
            }
        }
        if (!timer_.isActive()) {
            timer_.start();
        }
        // The prediction stands in until the player's first reading arrives.
        if (source_ != Source::Measured) {
            predict(*rig, *audio);
            different = true;
        }
    } else {
        stopTiming();
        timer_.stop();
        predict(*rig, *audio);
        different = true;
    }
    readClips(*audio, at);
    readLevel(*audio, at);
    note(different);
}

void RigCosts::predict(const core::Rig& rig, const AudioController& audio) {
    const RigTimings* timings = audio.rigTimings();
    if (timings == nullptr) {
        return;
    }
    const std::shared_ptr<const audio::CostStore> store = timings->store();
    const audio::RigCost cost = audio::predictedCost(rig, timings->sampleRate(), *store);
    ++predictions_;
    std::vector<Share> fresh;
    fresh.reserve(cost.blocks.size());
    for (const audio::BlockCost& block : cost.blocks) {
        fresh.push_back({.id = block.block, .share = block.share});
    }
    shares_ = std::move(fresh);
    rigShare_ = cost.share;
    rigUntimed_ = cost.unmeasured > 0;
    source_ = Source::Predicted;
}

void RigCosts::readCosts(AudioController& audio, const Placed& at) {
    ++costReads_;
    const audio::MeasuredRig took = audio.rigCosts(at.track, at.rig);
    if (took.frames == 0) {
        return; // nothing ran since the last reading: what shows stands
    }
    std::vector<Share> fresh;
    fresh.reserve(took.blocks.size());
    double total = 0.0;
    for (const audio::MeasuredBlock& block : took.blocks) {
        fresh.push_back({.id = block.id, .share = block.share});
        total += block.share;
    }
    const bool different = source_ != Source::Measured || fresh != shares_;
    shares_ = std::move(fresh);
    rigShare_ = total;
    rigUntimed_ = false;
    source_ = Source::Measured;
    note(different);
}

void RigCosts::readClips(const AudioController& audio, const Placed& at) {
    ++clipReads_;
    std::vector<core::RigBlockId> now;
    bool input = false;
    for (const audio::RigClips& clips : audio.rigClips()) {
        if (clips.track != at.track || clips.rig != at.rig) {
            continue;
        }
        input = clips.input > 0;
        for (const audio::BlockClips& block : clips.blocks) {
            if (block.over > 0 || block.captured > 0) {
                now.push_back(block.block);
            }
        }
    }
    if (input != inputClipped_ || now != clipped_) {
        inputClipped_ = input;
        clipped_ = std::move(now);
        note(true);
    }
}

void RigCosts::readLevel(const AudioController& audio, const Placed& at) {
    bool found = false;
    double db = 0.0;
    double probeDb = 0.0;
    double trimDb = 0.0;
    bool limited = false;
    bool silent = false;
    for (const audio::RigLevel& level : audio.rigLevels()) {
        if (level.track == at.track && level.rig == at.rig) {
            found = true;
            probeDb = 20.0 * std::log10(std::max(level.probe.gain, 1e-9));
            trimDb = level.trimDb;
            db = probeDb + trimDb;
            limited = level.probe.limited;
            silent = level.probe.silent;
        }
    }
    if (found != haveLevel_ || db != levelDb_ || probeDb != probeDb_ || trimDb != trimDb_ ||
        limited != levelLimited_ || silent != levelSilent_) {
        haveLevel_ = found;
        levelDb_ = db;
        probeDb_ = probeDb;
        trimDb_ = trimDb;
        levelLimited_ = limited;
        levelSilent_ = silent;
        note(true);
    }
}

void RigCosts::tick() {
    AudioController* audio = editor_.audio();
    if (!wanted_ || audio == nullptr || !timed_ || !audio->playingSong()) {
        timer_.stop();
        return;
    }
    readCosts(*audio, *timed_);
    readClips(*audio, *timed_);
    readLevel(*audio, *timed_);
}

void RigCosts::clearClip(int blockId) {
    AudioController* audio = editor_.audio();
    if (audio == nullptr || !editor_.hasRig() || editor_.track() < 0) {
        return;
    }
    const Placed at{.track = static_cast<std::size_t>(editor_.track()),
                    .rig = static_cast<core::RigId>(editor_.rigId())};
    audio->resetRigClips(at.track, at.rig, static_cast<core::RigBlockId>(std::max(blockId, 0)));
    readClips(*audio, at);
}

void RigCosts::clearClips() {
    AudioController* audio = editor_.audio();
    if (audio == nullptr || !editor_.hasRig() || editor_.track() < 0) {
        return;
    }
    const Placed at{.track = static_cast<std::size_t>(editor_.track()),
                    .rig = static_cast<core::RigId>(editor_.rigId())};
    audio->resetRigClips(at.track, at.rig, std::nullopt);
    readClips(*audio, at);
}

} // namespace ghostnote::app

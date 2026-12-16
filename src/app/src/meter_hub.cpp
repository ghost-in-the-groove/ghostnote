// SPDX-License-Identifier: AGPL-3.0-or-later
#include "meter_hub.hpp"

#include "audio_controller.hpp"
#include <QList>
#include <QStringView>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ghostnote::app {

std::optional<audio::MeterPoint> meterPointOf(const QString& text) {
    using audio::MeterPoint;
    const QList<QStringView> parts = QStringView(text).split(u':');
    std::optional<MeterPoint> chain;
    qsizetype used = 1;
    if (parts.front() == QLatin1StringView("master")) {
        chain = MeterPoint::master();
    } else if (parts.front() == QLatin1StringView("reverb")) {
        chain = MeterPoint::ofBus(core::Bus::Reverb);
    } else if (parts.front() == QLatin1StringView("delay")) {
        chain = MeterPoint::ofBus(core::Bus::Delay);
    } else if (parts.front() == QLatin1StringView("track") && parts.size() >= 2) {
        bool ok = false;
        const int track = parts[1].toInt(&ok);
        if (ok && track >= 0) {
            chain = MeterPoint::ofTrack(static_cast<std::size_t>(track));
            used = 2;
        }
    }
    if (!chain || parts.size() == used) {
        return chain;
    }
    // In a rig of the track: ":rig:<id>:in", ":rig:<id>:out", or with a block
    // ":rig:<id>:before:<block>" or ":rig:<id>:after:<block>".
    if (parts[used] == QLatin1StringView("rig")) {
        const qsizetype left = parts.size() - used;
        if (chain->kind != MeterPoint::Kind::Track || (left != 3 && left != 4)) {
            return std::nullopt;
        }
        bool ok = false;
        const uint rig = parts[used + 1].toUInt(&ok);
        if (!ok || rig == 0) {
            return std::nullopt;
        }
        const QStringView side = parts[used + 2];
        if (left == 3) {
            if (side == QLatin1StringView("in")) {
                return MeterPoint::rigInput(chain->track, rig);
            }
            return side == QLatin1StringView("out")
                       ? std::optional(MeterPoint::rigOutput(chain->track, rig))
                       : std::nullopt;
        }
        const uint block = parts[used + 3].toUInt(&ok);
        if (!ok || block == 0) {
            return std::nullopt;
        }
        if (side == QLatin1StringView("before")) {
            return MeterPoint::beforeBlock(chain->track, rig, block);
        }
        return side == QLatin1StringView("after")
                   ? std::optional(MeterPoint::afterBlock(chain->track, rig, block))
                   : std::nullopt;
    }
    // Inside the chain: ":before:<id>" or ":after:<id>".
    if (parts.size() != used + 2) {
        return std::nullopt;
    }
    bool ok = false;
    const uint id = parts[used + 1].toUInt(&ok);
    if (!ok || id == 0 || id > core::kMaxEffectId) {
        return std::nullopt;
    }
    if (parts[used] == QLatin1StringView("before")) {
        return MeterPoint::before(chain->place(), static_cast<core::EffectId>(id));
    }
    if (parts[used] == QLatin1StringView("after")) {
        return MeterPoint::after(chain->place(), static_cast<core::EffectId>(id));
    }
    return std::nullopt;
}

std::size_t MeterLevels::reductionOf(core::EffectId id,
                                     std::span<float, audio::kMeteredBands> bands) const noexcept {
    const std::size_t effects = std::min(reading.effects, audio::kMeteredEffects);
    for (std::size_t e = 0; e < effects; ++e) {
        if (ids[e] == id && id != 0) {
            const std::size_t count = std::min(reading.bands[e], audio::kMeteredBands);
            std::copy_n(reading.bandReduction[e].begin(), count, bands.begin());
            return count;
        }
    }
    return 0;
}

MeterHub::MeterHub(QObject* parent) : QObject(parent) {
    timer_.setInterval(kInterval);
    connect(&timer_, &QTimer::timeout, this, &MeterHub::tick);
}

MeterHub::~MeterHub() = default;

AudioController* MeterHub::transport() const noexcept {
    return transport_;
}

void MeterHub::setTransport(AudioController* transport) {
    if (transport == transport_) {
        return;
    }
    if (transport_) {
        disconnect(transport_, nullptr, this, nullptr);
    }
    stop();
    for (Point& point : points_) {
        point.meter.reset();
    }
    transport_ = transport;
    tail_ = false;
    if (transport_) {
        connect(transport_, &AudioController::playingSongChanged, this, &MeterHub::playingChanged);
        connect(transport_, &AudioController::playerChanged, this, &MeterHub::playerChanged);
        connect(transport_, &QObject::destroyed, this, [this] {
            stop();
            for (Point& point : points_) {
                point.meter.reset();
            }
        });
    }
    emit transportChanged();
    follow();
}

MeterHub::Point* MeterHub::find(const audio::MeterPoint& point) noexcept {
    const auto found =
        std::ranges::find_if(points_, [&point](const Point& p) { return p.point == point; });
    return found != points_.end() ? &*found : nullptr;
}

const MeterHub::Point* MeterHub::find(const audio::MeterPoint& point) const noexcept {
    const auto found =
        std::ranges::find_if(points_, [&point](const Point& p) { return p.point == point; });
    return found != points_.end() ? &*found : nullptr;
}

void MeterHub::ask(const audio::MeterPoint& point, bool spectrum) {
    if (Point* asked = find(point)) {
        ++asked->askers;
        asked->spectra += spectrum ? 1 : 0;
        return;
    }
    Point& added = points_.emplace_back();
    added.point = point;
    added.askers = 1;
    added.spectra = spectrum ? 1 : 0;
    if (running() && transport_) {
        added.meter = transport_->meter(point);
    }
    emit askedChanged();
    follow();
}

void MeterHub::listen(const audio::MeterPoint& point,
                      const std::optional<audio::FollowerSettings>& settings) {
    if (Point* asked = find(point)) {
        asked->followers = settings;
    }
}

void MeterHub::letGo(const audio::MeterPoint& point, bool spectrum) {
    Point* asked = find(point);
    if (asked == nullptr) {
        return;
    }
    if (spectrum && asked->spectra > 0) {
        --asked->spectra;
        asked->levels.spectral = asked->spectra > 0 && asked->levels.spectral;
    }
    if (--asked->askers > 0) {
        return;
    }
    // The meter goes with it: the audio thread stops copying the point.
    points_.erase(points_.begin() + (asked - points_.data()));
    emit askedChanged();
    follow();
}

int MeterHub::askers(const audio::MeterPoint& point) const noexcept {
    const Point* asked = find(point);
    return asked != nullptr ? asked->askers : 0;
}

int MeterHub::spectrumAskers(const audio::MeterPoint& point) const noexcept {
    const Point* asked = find(point);
    return asked != nullptr ? asked->spectra : 0;
}

int MeterHub::meters() const noexcept {
    return static_cast<int>(
        std::ranges::count_if(points_, [](const Point& p) { return p.meter.has_value(); }));
}

const MeterLevels* MeterHub::levels(const audio::MeterPoint& point) const noexcept {
    const Point* asked = find(point);
    return asked != nullptr ? &asked->levels : nullptr;
}

void MeterHub::playingChanged() {
    // Paused, what still sounds (a reverb's tail, a delay's repeats) is read
    // until it is silent.
    tail_ = transport_ && !transport_->playingSong() && running();
    follow();
}

void MeterHub::playerChanged() {
    // The meters of the player that went read nothing more.
    for (Point& point : points_) {
        point.meter.reset();
        point.reads = 0;
        if (running() && transport_) {
            point.meter = transport_->meter(point.point);
        }
    }
}

void MeterHub::follow() {
    const bool wanted = !points_.empty() && transport_ && (transport_->playingSong() || tail_);
    if (wanted == running()) {
        return;
    }
    if (!wanted) {
        stop();
        return;
    }
    for (Point& point : points_) {
        if (!point.meter) {
            point.meter = transport_->meter(point.point);
            point.reads = 0;
        }
    }
    timer_.start();
    emit runningChanged();
}

void MeterHub::stop() {
    tail_ = false;
    if (!running()) {
        return;
    }
    timer_.stop();
    // Paused and silent: no meter, so the audio thread copies nothing.
    for (Point& point : points_) {
        point.meter.reset();
        point.levels.live = false;
    }
    emit ticked();
    emit runningChanged();
}

void MeterHub::tick() {
    QElapsedTimer clock;
    clock.start();
    ++ticks_;
    bool sounding = false;
    for (Point& point : points_) {
        if (!point.meter && transport_ && running()) {
            point.meter = transport_->meter(point.point); // a player made since, or a tap freed
            point.reads = 0;
        }
        if (!point.meter) {
            continue;
        }
        MeterLevels& levels = point.levels;
        point.meter->follow(point.followers); // a comparison, unless it changed
        levels.reading = point.meter->read();
        levels.ids.fill(0);
        if (point.point.insideRig()) {
            // A rig's blocks come named with the reading.
            levels.ids = levels.reading.blocks;
        } else if (levels.reading.effects > 0 && transport_) {
            static_cast<void>(transport_->effectIds(point.point.place(), levels.ids));
        }
        levels.live = true;
        levels.tick = ticks_;
        // A spectrum only where a display shows it (72 us in release, ADR-0386).
        levels.spectral = point.spectra > 0;
        if (levels.spectral) {
            point.meter->spectrum(levels.spectrum);
        }
        // A meter the audio thread has not served yet says nothing of
        // silence, for its first few ticks.
        const bool waiting = levels.reading.frames == 0 && ++point.reads <= kWaitTicks;
        sounding = sounding || waiting ||
                   std::max(levels.reading.peak, levels.reading.truePeak) > kSilence;
    }
    lastTick_ = std::chrono::nanoseconds(clock.nsecsElapsed());
    longestTick_ = std::max(longestTick_, lastTick_);
    emit ticked();
    if (tail_ && !sounding) {
        tail_ = false;
        follow();
    }
}

} // namespace ghostnote::app

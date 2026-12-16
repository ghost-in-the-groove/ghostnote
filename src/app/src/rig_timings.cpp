// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_timings.hpp"

#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/sample_rate.hpp>

#include <QCoreApplication>
#include <QEvent>
#include <QMetaType>
#include <QSettings>
#include <QSysInfo>
#include <QThread>
#include <QVariant>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#define GHOSTNOTE_CPUID_MSVC 1
#elif defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#define GHOSTNOTE_CPUID_GNU 1
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#endif

namespace ghostnote::app {

namespace {

// Where the timings are kept in the settings: who they are of, and the text
// audio::MemoryCostStore writes.
constexpr auto kMachineKey = "rigTimings/machine";
constexpr auto kCostsKey = "rigTimings/costs";
constexpr auto kGroup = "rigTimings";
// What a settings entry may hold before it is taken for damaged: the text's
// size, how many timings it keeps, and the largest share of a core one may be
// (a block that takes more than that was not timed in earnest).
constexpr qsizetype kMostBytes = 1 << 20;
constexpr std::size_t kMostKnown = 2048;
constexpr double kMostShare = 16.0;
constexpr std::size_t kMostKeyBytes = 256;

std::atomic<bool> gAllowed{false};

std::string cpuBrand() {
    std::string brand;
#if defined(GHOSTNOTE_CPUID_MSVC) || defined(GHOSTNOTE_CPUID_GNU)
    std::array<std::uint32_t, 12> words{};
#if defined(GHOSTNOTE_CPUID_MSVC)
    std::array<int, 4> info{};
    __cpuid(info.data(), static_cast<int>(0x80000000U));
    if (static_cast<std::uint32_t>(info[0]) >= 0x80000004U) {
        for (std::uint32_t leaf = 0; leaf < 3; ++leaf) {
            __cpuidex(info.data(), static_cast<int>(0x80000002U + leaf), 0);
            for (std::size_t i = 0; i < 4; ++i) {
                words[(leaf * 4) + i] = static_cast<std::uint32_t>(info[i]);
            }
        }
    }
#else
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::uint32_t c = 0;
    std::uint32_t d = 0;
    if (__get_cpuid(0x80000000U, &a, &b, &c, &d) != 0 && a >= 0x80000004U) {
        for (std::uint32_t leaf = 0; leaf < 3; ++leaf) {
            __get_cpuid(0x80000002U + leaf, &words[leaf * 4], &words[(leaf * 4) + 1],
                        &words[(leaf * 4) + 2], &words[(leaf * 4) + 3]);
        }
    }
#endif
    std::array<char, 49> text{};
    std::memcpy(text.data(), words.data(), 48);
    brand = text.data();
#elif defined(__APPLE__)
    std::array<char, 128> text{};
    std::size_t size = text.size();
    if (sysctlbyname("machdep.cpu.brand_string", text.data(), &size, nullptr, 0) == 0) {
        brand = text.data();
    }
#endif
    if (brand.empty()) {
        brand = QSysInfo::currentCpuArchitecture().toStdString();
    }
    // One space between the words, none at the ends: the brand string is
    // padded.
    std::string out;
    for (const char letter : brand) {
        if (letter == ' ' && (out.empty() || out.back() == ' ')) {
            continue;
        }
        out += letter;
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::unique_ptr<QSettings> openSettings(const QString& file) {
    return file.isEmpty() ? std::make_unique<QSettings>()
                          : std::make_unique<QSettings>(file, QSettings::IniFormat);
}

bool hasRigs(const core::Song* song) {
    if (song == nullptr) {
        return false;
    }
    for (std::size_t track = 0; track < song->trackCount(); ++track) {
        if (!song->track(track).rigs().empty()) {
            return true;
        }
    }
    return false;
}

} // namespace

std::string machineIdentity() {
#ifdef NDEBUG
    const char* kind = "optimised";
#else
    const char* kind = "debug";
#endif
    return cpuBrand() + " | " + std::to_string(QThread::idealThreadCount()) + " threads | " +
           QCoreApplication::applicationVersion().toStdString() + " " + kind + " " +
           QSysInfo::buildAbi().toStdString();
}

void RigTimings::allow() noexcept {
    gAllowed.store(true);
}

RigTimings::RigTimings(Environment environment, QObject* parent)
    : QObject(parent), env_(std::move(environment)),
      store_(std::make_shared<const audio::MemoryCostStore>()),
      lane_(this, [this] { emit measuringChanged(); }, &pool_) {
    env_.enabled = env_.enabled.value_or(gAllowed.load());
    if (!env_.clock) {
        env_.clock = [] {
            return std::chrono::steady_clock::now();
        };
    }
    if (!env_.probe && *env_.enabled) {
        env_.probe = [captures = audio::namCaptures()](const core::RigBlock& block, double rate,
                                                       audio::CaptureSize size,
                                                       const std::atomic<bool>& stop) {
            return audio::measureBlock(block, rate, captures.get(), size, &stop);
        };
    }
    pool_.setMaxThreadCount(1);
    pool_.setThreadPriority(QThread::LowestPriority);
    input_ = now();
    timer_.setInterval(env_.poll);
    connect(&timer_, &QTimer::timeout, this, &RigTimings::tick);
    if (*env_.enabled) {
        if (env_.machine.empty()) {
            env_.machine = machineIdentity();
        }
        read();
    }
}

RigTimings::~RigTimings() {
    if (stop_) {
        stop_->store(true);
    }
    lane_.drop();
    pool_.waitForDone();
}

std::chrono::steady_clock::time_point RigTimings::now() const {
    return env_.clock();
}

RigTimings::Cost RigTimings::predictedCost(const core::Rig& rig,
                                           std::span<const audio::CaptureSize> sizes) const {
    const audio::RigCost cost = audio::predictedCost(rig, sampleRate(), *store_, sizes);
    return {.share = cost.share, .untimed = cost.unmeasured > 0};
}

std::shared_ptr<const audio::CostStore> RigTimings::store() const {
    return store_;
}

double RigTimings::sampleRate() const noexcept {
    return rate_ > 0.0 ? rate_ : static_cast<double>(audio::kDefaultSampleRate);
}

std::size_t RigTimings::known() const noexcept {
    return store_->entries().size();
}

bool RigTimings::wanted() const {
    return *env_.enabled && rate_ > 0.0 && !settled_ && hasRigs(song_.get());
}

void RigTimings::setSong(std::shared_ptr<const core::Song> song) {
    if (song == song_) {
        return;
    }
    song_ = std::move(song);
    ++plan_;
    settled_ = false;
    look();
}

void RigTimings::setSampleRate(double rate) {
    if (rate == rate_) {
        return;
    }
    rate_ = rate;
    ++plan_;
    settled_ = false;
    look();
    if (*env_.enabled) {
        emit changed(); // what was predicted for another rate is predicted again
    }
}

void RigTimings::setBusy(bool busy) {
    if (busy) {
        busy_ = true;
        input_ = now();
        if (stop_) {
            stop_->store(true); // a block timed while the song plays is not timed in earnest
        }
    } else if (busy_) {
        busy_ = false;
        input_ = now(); // the quiet is counted from here
    }
}

void RigTimings::noteInput() {
    input_ = now();
}

bool RigTimings::eventFilter(QObject* /*watched*/, QEvent* event) {
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
    case QEvent::TabletPress:
        input_ = now();
        break;
    default:
        break;
    }
    return false;
}

// Looks, at a pace of its own, whether a block can be timed, and listens for
// input, only while there is something to time.
void RigTimings::look() {
    const bool want = wanted();
    if (want && !timer_.isActive()) {
        timer_.start();
    } else if (!want && timer_.isActive()) {
        timer_.stop();
    }
    QCoreApplication* app = QCoreApplication::instance();
    if (app == nullptr || !env_.watchInput) {
        return;
    }
    if (want && !watching_) {
        app->installEventFilter(this);
        watching_ = true;
    } else if (!want && watching_) {
        app->removeEventFilter(this);
        watching_ = false;
    }
}

void RigTimings::tick() {
    if (!wanted()) {
        look();
        return;
    }
    if (busy_) {
        input_ = now();
        return;
    }
    if (lane_.busy() || now() - input_ < env_.quiet) {
        return;
    }
    start();
}

// The first block of the song's rigs whose cost is not known, timed; or that
// none is left. One block, a quarter of a second three times over, which the
// probe gives up at once when `stop` is set.
void RigTimings::start() {
    stop_ = std::make_shared<std::atomic<bool>>(false);
    lane_.request(
        [song = song_, rate = rate_, timed = store_, failed = failed_, probe = env_.probe,
         stop = stop_, plan = plan_]() {
            Measured out;
            out.plan = plan;
            for (std::size_t track = 0; track < song->trackCount(); ++track) {
                for (const core::Rig& rig : song->track(track).rigs()) {
                    for (const core::RigBlock& block : rig.blocks) {
                        const bool capture = block.effect.kind == core::EffectKind::Capture;
                        for (const audio::CaptureSize size :
                             {audio::CaptureSize::Light, audio::CaptureSize::Full}) {
                            if (size == audio::CaptureSize::Full && !capture) {
                                continue;
                            }
                            std::string key = audio::costKey(block, rate, size);
                            if (key.empty() || timed->get(key) || failed.contains(key)) {
                                continue;
                            }
                            if (stop->load()) {
                                out.stopped = true;
                                return out;
                            }
                            const std::optional<double> share = probe(block, rate, size, *stop);
                            out.stopped = stop->load();
                            out.key = std::move(key);
                            out.share = out.stopped ? std::nullopt : share;
                            return out;
                        }
                    }
                }
            }
            out.nothingLeft = true;
            return out;
        },
        [this](const Measured& found) { finished(found); });
}

void RigTimings::finished(const Measured& found) {
    if (found.stopped) {
        return; // playback began: nothing is timed until the quiet comes back
    }
    if (found.nothingLeft) {
        if (found.plan == plan_) {
            settled_ = true;
            look();
        }
        return;
    }
    if (found.share && std::isfinite(*found.share) && *found.share >= 0.0) {
        ++measured_;
        put(found.key, *found.share);
        save();
        emit changed();
    } else {
        failed_.insert(found.key); // it cannot be played: not asked again this run
    }
    // The next block at once, while the quiet lasts.
    QMetaObject::invokeMethod(this, &RigTimings::tick, Qt::QueuedConnection);
}

void RigTimings::put(const std::string& key, double share) {
    auto next = std::make_shared<audio::MemoryCostStore>(*store_);
    if (next->entries().size() >= kMostKnown) {
        next = std::make_shared<audio::MemoryCostStore>(); // too many: start again
    }
    next->put(key, share);
    store_ = std::move(next);
}

// What an earlier run kept, if it was of this machine and reads as timings.
void RigTimings::read() {
    const std::unique_ptr<QSettings> settings = openSettings(env_.settingsFile);
    if (!settings->contains(kMachineKey) && !settings->contains(kCostsKey)) {
        return;
    }
    const QVariant text = settings->value(kCostsKey);
    const bool ours = settings->value(kMachineKey).toString().toStdString() == env_.machine;
    if (!ours || text.metaType().id() != QMetaType::QString ||
        text.toString().size() > kMostBytes) {
        settings->remove(kGroup); // another machine's, or damaged
        return;
    }
    audio::MemoryCostStore stored;
    stored.read(text.toString().toStdString());
    auto kept = std::make_shared<audio::MemoryCostStore>();
    for (const auto& [key, share] : stored.entries()) {
        if (kept->entries().size() < kMostKnown && key.size() <= kMostKeyBytes &&
            std::isfinite(share) && share <= kMostShare) {
            kept->put(key, share);
        }
    }
    store_ = std::move(kept);
}

void RigTimings::save() const {
    if (!*env_.enabled) {
        return;
    }
    const std::unique_ptr<QSettings> settings = openSettings(env_.settingsFile);
    settings->setValue(kMachineKey, QString::fromStdString(env_.machine));
    settings->setValue(kCostsKey, QString::fromStdString(store_->text()));
}

} // namespace ghostnote::app

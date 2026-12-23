// SPDX-License-Identifier: AGPL-3.0-or-later
#include "asset_loader.hpp"

#include <ghostnote/audio/cabinet_curve.hpp>
#include <ghostnote/audio/nam_captures.hpp>

#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QRunnable>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <exception>
#include <span>
#include <utility>

namespace ghostnote::app {

namespace {

constexpr double kCurveRate = 48000.0;

using Clock = std::chrono::steady_clock;

std::int64_t microsSince(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
}

QString nameOfFile(const QString& path) {
    const QString name = QFileInfo(path).fileName();
    return name.isEmpty() ? path : name;
}

std::string cut(const std::string& text) {
    return std::string(core::assetText(text));
}

// What a response's bytes hold, described: its header, and its own curve, which
// finds out that it holds sound.
FileFacts describeResponse(const core::AssetRef& file) {
    FileFacts facts;
    facts.kind = core::AssetKind::ImpulseResponse;
    const auto bytes = std::as_bytes(file->bytes());
    const auto info = audio::wavInfo(bytes);
    if (!info) {
        facts.problem = AssetLoader::tr("%1 could not be used: %2.")
                            .arg(QString::fromStdString(file->about().name),
                                 QString::fromStdString(info.error()));
        return facts;
    }
    facts.wav = *info;
    const std::array<core::AssetRef, 1> one{file};
    auto curve = audio::cabinetCurve(one, 0.0, kCurveRate);
    if (!curve) {
        facts.problem = AssetLoader::tr("The response could not be used: %1.")
                            .arg(QString::fromStdString(curve.error()));
        return facts;
    }
    facts.curve = std::move(curve->decibels);
    facts.read = true;
    return facts;
}

FileFacts describeCaptureFile(const core::AssetRef& file) {
    FileFacts facts;
    facts.kind = core::AssetKind::Capture;
    const auto about = audio::describeCapture(file->bytes());
    if (!about) {
        facts.problem = AssetLoader::tr("%1 could not be used: %2.")
                            .arg(QString::fromStdString(file->about().name),
                                 QString::fromStdString(about.error()));
        return facts;
    }
    facts.capture = *about;
    facts.read = true;
    return facts;
}

FileReading refused(const QString& path, QString problem) {
    FileReading reading;
    reading.path = path;
    reading.problem = std::move(problem);
    return reading;
}

} // namespace

FileFacts describeAsset(const core::AssetRef& file) {
    try {
        if (file->missing()) {
            FileFacts facts;
            facts.kind = file->kind();
            return facts;
        }
        return file->kind() == core::AssetKind::Capture ? describeCaptureFile(file)
                                                        : describeResponse(file);
    } catch (const std::exception& failed) {
        FileFacts facts;
        facts.kind = file->kind();
        facts.problem = QString::fromUtf8(failed.what());
        return facts;
    } catch (...) {
        FileFacts facts;
        facts.kind = file->kind();
        facts.problem = AssetLoader::tr("The file could not be read.");
        return facts;
    }
}

BlockReading describeAssets(std::span<const core::AssetRef> files, double blend,
                            double sampleRate) {
    const auto start = Clock::now();
    BlockReading reading;
    try {
        for (const core::AssetRef& file : files) {
            reading.files.push_back(describeAsset(file));
        }
        const bool responses =
            !files.empty() && files.front()->kind() == core::AssetKind::ImpulseResponse;
        const auto played =
            std::ranges::count_if(reading.files, [](const FileFacts& facts) { return facts.read; });
        if (responses && played > 0) {
            if (auto curve = audio::cabinetCurve(files, blend, sampleRate)) {
                reading.mix = std::move(curve->decibels);
            }
        }
    } catch (...) {
        reading.mix.clear();
    }
    reading.micros = microsSince(start);
    return reading;
}

FileReading readAssetFile(const QString& path, std::optional<core::AssetKind> kind) {
    const auto start = Clock::now();
    const QString shown = nameOfFile(path);
    FileReading reading;
    try {
        const QFileInfo info(path);
        if (info.isDir()) {
            return refused(path, AssetLoader::tr("%1 is a folder, not a file.").arg(shown));
        }
        const QString extension = info.suffix().toLower();
        if (!kind) {
            if (extension == QLatin1String("nam")) {
                kind = core::AssetKind::Capture;
            } else if (extension == QLatin1String("wav")) {
                kind = core::AssetKind::ImpulseResponse;
            } else {
                return refused(path, AssetLoader::tr("%1 is neither a capture (.nam) nor a "
                                                     "cabinet's response (.wav).")
                                         .arg(shown));
            }
        }
        const bool capture = *kind == core::AssetKind::Capture;
        if (extension != (capture ? QLatin1String("nam") : QLatin1String("wav"))) {
            return refused(path, capture ? AssetLoader::tr("%1 is not a capture: a capture's "
                                                           "file ends in .nam.")
                                               .arg(shown)
                                         : AssetLoader::tr("%1 is not a cabinet's response: a "
                                                           "cabinet plays .wav files.")
                                               .arg(shown));
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return refused(
                path,
                AssetLoader::tr("%1 could not be opened: %2.").arg(shown, file.errorString()));
        }
        const qint64 size = file.size();
        if (size <= 0) {
            return refused(path, AssetLoader::tr("%1 is empty.").arg(shown));
        }
        if (static_cast<std::uint64_t>(size) > core::kMaxAssetBytes) {
            return refused(path, AssetLoader::tr("%1 is %2 MiB; a file may be %3 MiB at most.")
                                     .arg(shown)
                                     .arg(static_cast<double>(size) / 1048576.0, 0, 'f', 1)
                                     .arg(core::kMaxAssetBytes >> 20U));
        }
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        const qint64 got = file.read(reinterpret_cast<char*>(bytes.data()), size);
        if (got != size) {
            return refused(
                path, AssetLoader::tr("%1 could not be read: %2.").arg(shown, file.errorString()));
        }
        core::AssetAbout about{.kind = *kind,
                               .extension = capture ? "nam" : "wav",
                               .name = cut(info.completeBaseName().toStdString()),
                               .author = {},
                               .licence = {}};
        // Checked to be what it says before it is made one: its facts name it.
        auto made = core::Asset::make(std::move(bytes), about);
        FileFacts facts = describeAsset(core::AssetRef(made));
        if (!facts.read) {
            return refused(path, facts.problem);
        }
        if (capture) {
            // The name and the author come from the file where it says them.
            if (!facts.capture.name.empty()) {
                about.name = cut(facts.capture.name);
            }
            about.author = cut(facts.capture.modeledBy);
            made = made->withAbout(std::move(about));
        }
        reading.path = path;
        reading.asset = std::move(made);
        reading.facts = std::move(facts);
    } catch (const std::exception& failed) {
        return refused(path, AssetLoader::tr("%1 could not be used: %2.")
                                 .arg(shown, QString::fromUtf8(failed.what())));
    } catch (...) {
        return refused(path, AssetLoader::tr("%1 could not be used.").arg(shown));
    }
    reading.micros = microsSince(start);
    return reading;
}

AssetLoader::AssetLoader(QObject* parent) : QObject(parent) {
    pool_.setMaxThreadCount(1);
    pool_.setExpiryTimeout(1500);
    qRegisterMetaType<ghostnote::app::FileReading>();
    qRegisterMetaType<ghostnote::app::BlockReading>();
}

AssetLoader::~AssetLoader() {
    {
        const std::scoped_lock lock(mutex_);
        load_.reset();
        describe_.reset();
    }
    loadGeneration_.fetch_add(1);
    describeGeneration_.fetch_add(1);
    pool_.waitForDone();
}

bool AssetLoader::busy() const {
    const std::scoped_lock lock(mutex_);
    return unanswered_ > 0;
}

std::uint64_t AssetLoader::load(const QString& path, std::optional<core::AssetKind> kind) {
    const std::scoped_lock lock(mutex_);
    if (!load_) {
        ++unanswered_;
    }
    load_ = LoadJob{.request = ++next_, .path = path, .kind = kind};
    start();
    return load_->request;
}

std::uint64_t AssetLoader::describe(std::vector<core::AssetRef> files, double blend,
                                    double sampleRate) {
    const std::scoped_lock lock(mutex_);
    if (!describe_) {
        ++unanswered_;
    }
    describe_ = DescribeJob{
        .request = ++next_, .files = std::move(files), .blend = blend, .sampleRate = sampleRate};
    start();
    return describe_->request;
}

void AssetLoader::forgetLoads() {
    const std::scoped_lock lock(mutex_);
    unanswered_ -= load_ ? 1 : 0;
    load_.reset();
    loadGeneration_.fetch_add(1);
}

void AssetLoader::forgetDescriptions() {
    const std::scoped_lock lock(mutex_);
    unanswered_ -= describe_ ? 1 : 0;
    describe_.reset();
    describeGeneration_.fetch_add(1);
}

void AssetLoader::forget() {
    forgetLoads();
    forgetDescriptions();
}

// Called with the mutex held.
void AssetLoader::start() {
    if (running_) {
        return;
    }
    running_ = true;
    pool_.start(QRunnable::create([this] { run(); }));
}

void AssetLoader::run() {
    for (;;) {
        std::optional<LoadJob> load;
        std::optional<DescribeJob> describe;
        std::uint64_t generation = 0;
        {
            const std::scoped_lock lock(mutex_);
            if (load_) {
                generation = loadGeneration_.load();
                load = std::move(load_);
                load_.reset();
            } else if (describe_) {
                generation = describeGeneration_.load();
                describe = std::move(describe_);
                describe_.reset();
            } else {
                running_ = false;
                return;
            }
        }
        const std::atomic<std::uint64_t>* current = load ? &loadGeneration_ : &describeGeneration_;
        const auto answered = [this, generation, current](auto&& say) {
            QMetaObject::invokeMethod(
                this,
                [this, generation, current, say = std::forward<decltype(say)>(say)]() mutable {
                    {
                        const std::scoped_lock lock(mutex_);
                        --unanswered_;
                    }
                    if (generation == current->load()) {
                        say();
                    }
                },
                Qt::QueuedConnection);
        };
        if (load) {
            FileReading reading = readAssetFile(load->path, load->kind);
            reading.request = load->request;
            answered([this, reading = std::move(reading)] { emit read(reading); });
        } else if (describe) {
            BlockReading reading =
                describeAssets(describe->files, describe->blend, describe->sampleRate);
            reading.request = describe->request;
            answered([this, reading = std::move(reading)] { emit described(reading); });
        }
    }
}

} // namespace ghostnote::app

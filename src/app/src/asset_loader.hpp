// SPDX-License-Identifier: AGPL-3.0-or-later
// Reading a capture or an impulse response the player gives, and what the
// window shows of the files a rig carries, off the interface's thread
// (ADR-0441, section 7): the file is read, hashed, checked to be what it says
// and described on one worker; the interface's thread only receives a ready
// core::Asset and makes the edit.
#pragma once

#include <ghostnote/audio/capture.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/core/asset.hpp>

#include <QObject>
#include <QString>
#include <QThreadPool>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

/// What a file says of itself, read from its bytes.
struct FileFacts {
    core::AssetKind kind = core::AssetKind::ImpulseResponse;
    /// Whether the bytes were read: false for a file that is missing, or one
    /// that is not what it says (`problem` says why).
    bool read = false;
    QString problem;
    /// A capture's, when `kind` is Capture.
    audio::CaptureAbout capture;
    /// A response's header, and its curve alone (audio::CabinetCurve), when
    /// `kind` is ImpulseResponse.
    audio::WavInfo wav;
    std::vector<double> curve;
};

/// A file the player gave, read, or why it was refused.
struct FileReading {
    std::uint64_t request = 0;
    QString path;
    /// The asset made of it, named after the file or what it says, and what
    /// it is: null when it was refused, with `problem` in the player's words.
    std::shared_ptr<const core::Asset> asset;
    FileFacts facts;
    QString problem;
    /// How long the worker took, in microseconds.
    std::int64_t micros = 0;
};

/// What the open block's files are, described: each one's facts, and the
/// curve of the one response the cabinet makes of them (`blend` of the second).
struct BlockReading {
    std::uint64_t request = 0;
    std::vector<FileFacts> files;
    std::vector<double> mix;
    std::int64_t micros = 0;
};

/// Reads the file at `path` as `kind` (by its extension when none is given)
/// on the calling thread, hashing it and checking it: at most
/// core::kMaxAssetBytes, a `.nam` a capture Ghostnote can play or a `.wav`
/// that holds sound. Never throws.
[[nodiscard]] FileReading readAssetFile(const QString& path, std::optional<core::AssetKind> kind);

/// What `file` is, read from its bytes on the calling thread; a file that is
/// missing says so and nothing else. Never throws.
[[nodiscard]] FileFacts describeAsset(const core::AssetRef& file);

/// `files` described, with the curve of what a cabinet makes of them at
/// `sampleRate`. On the calling thread; never throws.
[[nodiscard]] BlockReading describeAssets(std::span<const core::AssetRef> files, double blend,
                                          double sampleRate);

/// The one worker of the files: at most one file waits for it and one block
/// to describe, a newer one of each replacing the one that waits; what runs
/// finishes, and its answer is dropped if forget() came meanwhile. The thread
/// exists only while there is something to do. Interface thread.
class AssetLoader : public QObject {
    Q_OBJECT

public:
    explicit AssetLoader(QObject* parent = nullptr);
    ~AssetLoader() override;

    /// Asks for the file at `path`, as `kind` (by its extension when none is
    /// given); a file that waits is dropped for it. Returns the request's
    /// number, that read() carries.
    std::uint64_t load(const QString& path, std::optional<core::AssetKind> kind);

    /// Asks for `files` to be described (describeAssets()); a block that
    /// waits is dropped for it.
    std::uint64_t describe(std::vector<core::AssetRef> files, double blend, double sampleRate);

    /// What waits is dropped, and what runs is not answered: of the files
    /// asked for, of the blocks to describe, or of both.
    void forgetLoads();
    void forgetDescriptions();
    void forget();

    /// Whether something waits or runs.
    [[nodiscard]] bool busy() const;

signals:
    void read(const ghostnote::app::FileReading& reading);
    void described(const ghostnote::app::BlockReading& reading);

private:
    struct LoadJob {
        std::uint64_t request = 0;
        QString path;
        std::optional<core::AssetKind> kind;
    };
    struct DescribeJob {
        std::uint64_t request = 0;
        std::vector<core::AssetRef> files;
        double blend = 0.0;
        double sampleRate = 48000.0;
    };

    void start();
    void run();

    QThreadPool pool_;
    mutable std::mutex mutex_;
    std::optional<LoadJob> load_;         // guarded
    std::optional<DescribeJob> describe_; // guarded
    bool running_ = false;                // guarded: a task is queued or running
    std::atomic<std::uint64_t> loadGeneration_{1};
    std::atomic<std::uint64_t> describeGeneration_{1};
    int unanswered_ = 0; // guarded: jobs that wait or run and are not answered yet
    std::uint64_t next_ = 0;
};

} // namespace ghostnote::app

Q_DECLARE_METATYPE(ghostnote::app::FileReading)
Q_DECLARE_METATYPE(ghostnote::app::BlockReading)

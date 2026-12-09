// SPDX-License-Identifier: AGPL-3.0-or-later
// Export as audio (ADR-0210).
#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/loudness.hpp>
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <format>
#include <fstream>
#include <ios>
#include <limits>
#include <mutex>
#include <optional>
#include <semaphore>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <process.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <cerrno>
#endif

namespace ghostnote::audio {

namespace {

// Writes the blocks handed to it on a thread of its own, one at a time, while
// the next block renders: an encoder (FLAC, MP3, Vorbis) costs about as much
// as the render of every track does on every core (ADR-0251). The block
// handed over is read by that thread until the next write() returns.
class BlockWriter {
public:
    explicit BlockWriter(AudioSink& sink) : sink_(sink), thread_([this] { run(); }) {}
    BlockWriter(const BlockWriter&) = delete;
    BlockWriter& operator=(const BlockWriter&) = delete;
    BlockWriter(BlockWriter&&) = delete;
    BlockWriter& operator=(BlockWriter&&) = delete;
    ~BlockWriter() { stop(); }

    // Waits until the block before is written, then hands `samples` over: the
    // error of a block before, if one could not be written.
    [[nodiscard]] std::expected<void, std::string> write(std::span<const float> samples) {
        written_.acquire();
        if (failure_) {
            written_.release();
            std::rethrow_exception(failure_);
        }
        if (!result_) {
            written_.release();
            return result_;
        }
        samples_ = samples;
        handed_.release();
        return {};
    }

    // Waits until the last block is written and lets the thread go.
    [[nodiscard]] std::expected<void, std::string> close() {
        stop();
        if (failure_) {
            std::rethrow_exception(failure_);
        }
        return result_;
    }

private:
    void stop() noexcept {
        if (thread_.joinable()) {
            written_.acquire();
            stopping_ = true;
            handed_.release();
            thread_.join();
        }
    }

    void run() noexcept {
        for (;;) {
            handed_.acquire();
            if (stopping_) {
                return;
            }
            try {
                result_ = sink_.write(samples_);
            } catch (...) {
                failure_ = std::current_exception();
            }
            written_.release();
        }
    }

    AudioSink& sink_;
    std::binary_semaphore handed_{0};  // a block to write, or the stop
    std::binary_semaphore written_{1}; // the block before is written
    std::span<const float> samples_;
    std::expected<void, std::string> result_;
    std::exception_ptr failure_;
    bool stopping_ = false;
    std::thread thread_; // last: started once the rest is made
};

// Measures the loudness and the true peak of what goes through it on its way
// to `next`, when there is one: on renderInto()'s writer thread, beside the
// render (ADR-0252, ADR-0348).
class MeasuringSink final : public AudioSink {
public:
    MeasuringSink(double sampleRate, AudioSink* next) : meter_(sampleRate), next_(next) {}
    std::expected<void, std::string> write(std::span<const float> interleaved) override {
        meter_.add(interleaved);
        truePeak_.add(interleaved);
        if (next_ == nullptr) {
            return {};
        }
        return next_->write(interleaved);
    }
    std::expected<void, std::string> finish() override {
        if (next_ == nullptr) {
            return {};
        }
        return next_->finish();
    }
    [[nodiscard]] double loudness() const { return meter_.integrated(); }
    [[nodiscard]] float truePeak() const noexcept { return truePeak_.peak(); }

private:
    LoudnessMeter meter_;
    TruePeakMeter truePeak_;
    AudioSink* next_;
};

// The render held for a moment as raw floats, to be read back once measured.
class ScratchSink final : public AudioSink {
public:
    explicit ScratchSink(std::filesystem::path path)
        : path_(std::move(path)), file_(path_, std::ios::binary | std::ios::trunc) {}
    [[nodiscard]] bool isOpen() const { return file_.is_open(); }
    std::expected<void, std::string> write(std::span<const float> interleaved) override {
        file_.write(reinterpret_cast<const char*>(interleaved.data()),
                    static_cast<std::streamsize>(interleaved.size_bytes()));
        if (!file_) {
            return std::unexpected("cannot write " + path_.string());
        }
        return {};
    }
    std::expected<void, std::string> finish() override {
        file_.close();
        if (file_.fail()) {
            return std::unexpected("cannot write " + path_.string());
        }
        return {};
    }

private:
    std::filesystem::path path_;
    std::ofstream file_;
};

// `path` with `suffix` added to its name.
std::filesystem::path withSuffix(std::filesystem::path path, std::string_view suffix) {
    path += suffix;
    return path;
}

std::uint64_t processId() noexcept {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(_getpid());
#else
    return static_cast<std::uint64_t>(::getpid());
#endif
}

// A tag unique to one temporary file in this export, across threads in this
// process and across concurrent processes.
std::string nextTemporaryTag() {
    static std::atomic<std::uint64_t> next{1};
    const std::uint64_t id = next.fetch_add(1, std::memory_order_relaxed);
    return std::format(".{}-{}", processId(), id);
}

struct TemporaryPaths {
    std::filesystem::path part;
    std::filesystem::path scratch;
};

// Renames `from` over `to`. On Windows a file being replaced, or open
// without leave to be deleted (another export renaming onto it at the same
// moment, a virus scanner, a player), refuses the rename for a moment: it is
// tried again for up to kRenameWait before giving up.
std::error_code renameOver(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    std::filesystem::rename(from, to, error);
#if defined(_WIN32)
    constexpr auto kRenameWait = std::chrono::seconds(2);
    constexpr auto kLookAgain = std::chrono::milliseconds(10);
    const auto until = std::chrono::steady_clock::now() + kRenameWait;
    while (error == std::errc::permission_denied && std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(kLookAgain);
        error.clear();
        std::filesystem::rename(from, to, error);
    }
#endif
    return error;
}

void removeQuietly(const std::filesystem::path& path) {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

// Only publication is serialized. Encoders can spend minutes working in
// parallel, even when their destinations overlap.
class PublicationLock {
public:
    PublicationLock() {
        using namespace std::chrono_literals;
#if defined(_WIN32)
        mutex_ = CreateMutexW(nullptr, FALSE, L"Local\\GhostnoteAudioPublication");
        if (mutex_ == nullptr) {
            error_ = {static_cast<int>(GetLastError()), std::system_category()};
            return;
        }
        const DWORD wait = WaitForSingleObject(mutex_, 5000);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
            error_ = wait == WAIT_TIMEOUT ? std::make_error_code(std::errc::timed_out)
                                          : std::error_code(static_cast<int>(GetLastError()),
                                                            std::system_category());
        }
#else
        // A per-user name in the system temporary directory stays common to
        // app and CLI exports aimed at different or overlapping directories.
        const std::string name =
            "/tmp/ghostnote-audio-publication-" + std::to_string(::getuid()) + ".lock";
        file_ = ::open(name.c_str(), O_CREAT | O_RDONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (file_ < 0) {
            error_ = {errno, std::generic_category()};
            return;
        }
        const auto until = std::chrono::steady_clock::now() + 5s;
        while (::flock(file_, LOCK_EX | LOCK_NB) != 0) {
            if (errno != EWOULDBLOCK && errno != EINTR) {
                error_ = {errno, std::generic_category()};
                return;
            }
            if (std::chrono::steady_clock::now() >= until) {
                error_ = std::make_error_code(std::errc::timed_out);
                return;
            }
            std::this_thread::sleep_for(10ms);
        }
#endif
    }

    PublicationLock(const PublicationLock&) = delete;
    PublicationLock& operator=(const PublicationLock&) = delete;
    ~PublicationLock() {
#if defined(_WIN32)
        if (mutex_ != nullptr) {
            if (!error_) {
                ReleaseMutex(mutex_);
            }
            CloseHandle(mutex_);
        }
#else
        if (file_ >= 0) {
            ::close(file_);
        }
#endif
    }

    [[nodiscard]] std::error_code error() const noexcept { return error_; }

private:
#if defined(_WIN32)
    HANDLE mutex_ = nullptr;
#else
    int file_ = -1;
#endif
    std::error_code error_;
};

std::expected<bool, std::string> publishFiles(std::span<const ExportFile> files,
                                              std::span<const TemporaryPaths> temporaries,
                                              ExportProgress& progress) {
    const auto named = [](const ExportFile& file) {
        return !file.path.empty();
    };
    const auto count = std::ranges::count_if(files, named);
    if (count == 0) {
        return progress.beginPublication();
    }
    const PublicationLock lock;
    if (progress.stopRequested()) {
        return false;
    }
    if (lock.error()) {
        return std::unexpected("cannot reserve audio destinations: " + lock.error().message());
    }
    const auto couldNotWrite = [](const std::filesystem::path& path, std::error_code error) {
        return std::unexpected("cannot write " + path.string() + ": " + error.message());
    };
    if (count == 1) {
        if (!progress.beginPublication()) {
            return false;
        }
        const auto at =
            static_cast<std::size_t>(std::ranges::find_if(files, named) - files.begin());
        if (const auto error = renameOver(temporaries[at].part, files[at].path)) {
            return couldNotWrite(files[at].path, error);
        }
        return true;
    }

    struct Publication {
        std::filesystem::path previous;
        bool backedUp = false;
        bool installed = false;
    };
    std::vector<Publication> entries(files.size());
    // Allocate names before changing any destination. Backups are renames,
    // so keeping an existing export costs no copy of its samples.
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (named(files[i])) {
            entries[i].previous = temporaries[i].part;
            entries[i].previous.replace_extension(".previous");
        }
    }

    if (!progress.beginPublication()) {
        return false;
    }
    std::error_code error;
    std::size_t i = 0;
    for (; i < entries.size(); ++i) {
        const auto& target = files[i].path;
        if (target.empty()) {
            continue;
        }
        Publication& entry = entries[i];
        const auto status = std::filesystem::symlink_status(target, error);
        if (error == std::errc::no_such_file_or_directory) {
            error.clear();
        }
        if (error) {
            break;
        }
        if (std::filesystem::is_directory(status)) {
            error = std::make_error_code(std::errc::is_a_directory);
            break;
        }
        if (std::filesystem::exists(status)) {
            error = renameOver(target, entry.previous);
            if (error) {
                break;
            }
            entry.backedUp = true;
        }
        error = renameOver(temporaries[i].part, target);
        if (error) {
            break;
        }
        entry.installed = true;
    }
    if (!error) {
        for (const Publication& entry : entries) {
            if (entry.backedUp) {
                removeQuietly(entry.previous);
            }
        }
        return true;
    }

    auto blocked = entries.size();
    std::error_code restoreError;
    for (std::size_t end = i + 1; end > 0; --end) {
        const std::size_t at = end - 1;
        const Publication& entry = entries[at];
        std::error_code failure;
        if (entry.backedUp) {
            failure = renameOver(entry.previous, files[at].path);
        } else if (entry.installed) {
            std::filesystem::remove(files[at].path, failure);
        }
        if (failure && !restoreError) {
            blocked = at;
            restoreError = failure;
        }
    }
    auto failure = couldNotWrite(files[i].path, error);
    if (restoreError) {
        failure.error() +=
            "; could not restore " + files[blocked].path.string() + ": " + restoreError.message();
        if (entries[blocked].backedUp) {
            failure.error() += " (previous file: " + entries[blocked].previous.string() + ")";
        }
    }
    return failure;
}

// Reads the floats of `scratch` back a block at a time, scales them by `gain`
// and writes them into `sink`, on a thread of its own as renderInto() does;
// `keepGoing(frames)` is asked after each block with the frames written.
std::expected<std::int64_t, std::string>
writeScaled(const std::filesystem::path& scratch, AudioSink& sink, double gain,
            std::size_t blockFrames, const std::function<bool(std::int64_t)>& keepGoing) {
    std::ifstream file(scratch, std::ios::binary);
    if (!file) {
        return std::unexpected("cannot read " + scratch.string());
    }
    const std::size_t samples = 2 * std::max<std::size_t>(blockFrames, 1);
    std::vector<float> block(samples);
    std::vector<float> other(samples);
    const auto factor = static_cast<float>(gain);
    std::int64_t frames = 0;
    BlockWriter background(sink);
    for (;;) {
        file.read(reinterpret_cast<char*>(block.data()),
                  static_cast<std::streamsize>(samples * sizeof(float)));
        const std::size_t count = static_cast<std::size_t>(file.gcount()) / sizeof(float);
        if (count == 0) {
            break;
        }
        for (std::size_t i = 0; i < count; ++i) {
            block[i] *= factor;
        }
        if (auto handed = background.write(std::span<const float>(block.data(), count)); !handed) {
            return std::unexpected(handed.error());
        }
        std::swap(block, other);
        frames += static_cast<std::int64_t>(count / 2);
        if (keepGoing && !keepGoing(frames)) {
            break;
        }
    }
    if (auto closed = background.close(); !closed) {
        return std::unexpected(closed.error());
    }
    return frames;
}

// The temporary files of an export: removed unless it kept them.
class MadeFiles {
public:
    MadeFiles() = default;
    MadeFiles(const MadeFiles&) = delete;
    MadeFiles& operator=(const MadeFiles&) = delete;
    MadeFiles(MadeFiles&&) = delete;
    MadeFiles& operator=(MadeFiles&&) = delete;
    ~MadeFiles() {
        for (const auto& path : paths_) {
            removeQuietly(path);
        }
    }
    const std::filesystem::path& add(std::filesystem::path path) {
        return paths_.emplace_back(std::move(path));
    }

private:
    std::vector<std::filesystem::path> paths_;
};

} // namespace

std::expected<RenderedAudio, std::string>
renderInto(OfflineRenderer& renderer, AudioSink* writer, std::size_t blockFrames,
           const std::function<bool(std::int64_t)>& keepGoing) {
    const std::size_t samples = 2 * std::max<std::size_t>(blockFrames, 1);
    // Two blocks when written: one rendered while the other is written.
    std::vector<float> block(samples);
    std::vector<float> other(writer != nullptr ? samples : 0);
    std::optional<BlockWriter> background;
    if (writer != nullptr) {
        background.emplace(*writer);
    }
    if (const auto& error = renderer.recordingError()) {
        return std::unexpected(*error);
    }
    RenderedAudio rendered;
    double sumOfSquares = 0.0;
    while (const std::size_t frames = renderer.render(block)) {
        if (const auto& error = renderer.recordingError()) {
            return std::unexpected(*error);
        }
        const std::span<const float> made(block.data(), 2 * frames);
        for (const float sample : made) {
            rendered.peak = std::max(rendered.peak, std::abs(sample));
            sumOfSquares += static_cast<double>(sample) * static_cast<double>(sample);
        }
        rendered.frames += static_cast<std::int64_t>(frames);
        if (background) {
            if (auto handed = background->write(made); !handed) {
                return std::unexpected(handed.error());
            }
            // The block before is written: the next renders into it.
            std::swap(block, other);
        }
        if (keepGoing && !keepGoing(renderer.position())) {
            break;
        }
    }
    if (background) {
        if (auto closed = background->close(); !closed) {
            return std::unexpected(closed.error());
        }
    }
    if (rendered.frames > 0) {
        rendered.rms = std::sqrt(sumOfSquares / (2.0 * static_cast<double>(rendered.frames)));
    }
    return rendered;
}

std::filesystem::path stemPath(const std::filesystem::path& mix, std::size_t number,
                               std::string_view name) {
    std::string safe;
    for (const char c : name) {
        const bool control = static_cast<unsigned char>(c) < 0x20;
        safe += control || std::string_view(R"(<>:"/\|?*)").contains(c) ? '_' : c;
    }
    // Track names are UTF-8, whatever the system's code page.
    const std::string added =
        "-" + std::to_string(number) + (safe.empty() ? std::string() : "-" + safe);
    std::filesystem::path stem = mix.stem();
    stem += std::filesystem::path(std::u8string(added.begin(), added.end()));
    stem += mix.extension();
    // In the mix's folder, written as the mix's path writes it.
    std::filesystem::path path = mix;
    return path.replace_filename(stem);
}

double normalisationGain(const Normalisation& normalisation,
                         const RenderedAudio& rendered) noexcept {
    switch (normalisation.kind) {
    case Normalisation::Kind::Off:
        return 1.0;
    case Normalisation::Kind::Peak:
        return peakGain(rendered.peak, normalisation.target);
    case Normalisation::Kind::Loudness:
        return loudnessGain(rendered.loudness.value_or(-std::numeric_limits<double>::infinity()),
                            std::max(rendered.peak, rendered.truePeak), normalisation.target,
                            normalisation.ceiling);
    }
    return 1.0;
}

std::vector<ExportFile> exportFiles(const core::Song& song, const Sequence& sequence,
                                    const std::filesystem::path& mix, bool stems) {
    std::vector<ExportFile> files;
    if (!stems) {
        files.push_back({.path = mix});
        return files;
    }
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        if (song.audible(t)) {
            const std::string& name = song.track(t).name();
            files.push_back({.path = stemPath(mix, t + 1, name), .track = t, .name = name});
        }
    }
    if (sequence.metronome()) {
        const std::size_t t = sequence.metronomeTrack();
        files.push_back(
            {.path = stemPath(mix, t + 1, "Metronome"), .track = t, .name = "Metronome"});
    }
    return files;
}

bool ExportProgress::requestStop() noexcept {
    Phase expected = Phase::Rendering;
    return phase_.compare_exchange_strong(expected, Phase::Stopped);
}

bool ExportProgress::stopRequested() const noexcept {
    return phase_.load(std::memory_order_relaxed) == Phase::Stopped;
}

bool ExportProgress::canStop() const noexcept {
    return phase_.load(std::memory_order_relaxed) == Phase::Rendering;
}

bool ExportProgress::beginPublication() noexcept {
    Phase expected = Phase::Rendering;
    return phase_.compare_exchange_strong(expected, Phase::Publishing);
}

double ExportProgress::fraction() const noexcept {
    const std::int64_t frames = total.load(std::memory_order_relaxed);
    if (frames <= 0) {
        return 0.0;
    }
    return std::clamp(static_cast<double>(done.load(std::memory_order_relaxed)) /
                          static_cast<double>(frames),
                      0.0, 1.0);
}

namespace {

// Stems normalised take the mix's gain: the mix renders too, measured only.
bool measuresMix(const Normalisation& normalisation, std::span<const ExportFile> files) {
    return normalisation.kind != Normalisation::Kind::Off &&
           std::ranges::any_of(files, [](const ExportFile& f) { return f.track.has_value(); });
}

// exportAudio() but its report: true when written, false when stopped. The
// mix measured beside stems normalised goes to `mix`, scaled as they are.
std::expected<bool, std::string> writeFiles(const core::Song& song, const Sequence& sequence,
                                            const RenderOptions& options,
                                            const Normalisation& normalisation,
                                            std::span<ExportFile> files, const SinkMaker& makeSink,
                                            ExportProgress& progress, RenderedAudio& mix) {
    if (progress.stopRequested()) {
        return false;
    }
    const bool normalised = normalisation.kind != Normalisation::Kind::Off;
    const bool measureMix = measuresMix(normalisation, files);
    const auto blockFrames = static_cast<std::size_t>(std::max(1.0, options.sampleRate));
    const std::int64_t length = renderedLength(sequence, options);
    const std::size_t passes =
        files.size() + (measureMix ? 1U : 0U) + (normalised ? files.size() : 0);
    progress.total.store(length * static_cast<std::int64_t>(passes), std::memory_order_relaxed);
    // Several files render side by side (ADR-0253), each its own track on
    // one thread, as many at once as there are cores; one file renders its
    // tracks on every core instead.
    const unsigned sideBySide =
        files.size() > 1 ? core::threadsFor(options.threads, files.size(), 2, files.size()) : 1U;
    const unsigned threadsEach = sideBySide > 1 ? 1U : options.threads;
    // Every temporary name, unique to this export and known before any file is
    // made, so that files rendered side by side never add to the list at once
    // and concurrent exports to one destination never share paths.
    MadeFiles made;
    std::vector<TemporaryPaths> temporaries(files.size());
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (!files[i].path.empty()) {
            const std::string tag = nextTemporaryTag();
            temporaries[i].part = made.add(withSuffix(files[i].path, tag + ".part"));
            if (normalised) {
                temporaries[i].scratch = made.add(withSuffix(temporaries[i].part, ".f32"));
            }
        }
    }
    // A file that failed stops the others too.
    std::atomic<bool> abandoned{false};
    // Counts what each block did and says whether to go on.
    const auto counting = [&progress, &abandoned](std::int64_t& last) {
        return [&progress, &abandoned, &last](std::int64_t position) {
            progress.done.fetch_add(position - last, std::memory_order_relaxed);
            last = position;
            return !progress.stopRequested() && !abandoned.load(std::memory_order_relaxed);
        };
    };
    // Encoders are opened one at a time: some keep tables of their own,
    // filled the first time one is opened.
    std::mutex opening;
    const auto open = [&](const std::filesystem::path& path) {
        const std::scoped_lock lock(opening);
        return makeSink(path, static_cast<std::uint64_t>(length));
    };
    // Renders the mix or a stem: into the file's sink when not normalised,
    // into a scratch file of floats when it is, measured. False when stopped.
    const auto render = [&](ExportFile* file, const TemporaryPaths* temp, RenderedAudio& rendered,
                            const std::optional<std::size_t>& track,
                            unsigned threads) -> std::expected<bool, std::string> {
        RenderOptions fileOptions = options;
        fileOptions.track = track;
        fileOptions.threads = threads;
        OfflineRenderer renderer(song, sequence, fileOptions);
        if (const auto& error = renderer.recordingError()) {
            return std::unexpected(*error);
        }
        std::unique_ptr<AudioSink> sink;
        if (file != nullptr && !file->path.empty()) {
            if (normalised) {
                auto scratch = std::make_unique<ScratchSink>(temp->scratch);
                if (!scratch->isOpen()) {
                    return std::unexpected("cannot write " + temp->scratch.string());
                }
                sink = std::move(scratch);
            } else {
                auto opened = open(temp->part);
                if (!opened) {
                    return std::unexpected(opened.error());
                }
                sink = std::move(*opened);
            }
        }
        // Every file measured as it is written (ADR-0348).
        MeasuringSink measuring(options.sampleRate, sink.get());
        AudioSink* into = &measuring;
        std::int64_t last = renderer.start();
        auto done = renderInto(renderer, into, blockFrames, counting(last));
        if (!done) {
            return std::unexpected(done.error());
        }
        if (done->frames < renderer.length()) {
            return false;
        }
        if (auto finished = into->finish(); !finished) {
            return std::unexpected(finished.error());
        }
        rendered = *done;
        rendered.loudness = measuring.loudness();
        rendered.truePeak = measuring.truePeak();
        if (file != nullptr) {
            file->eventCount = renderer.eventCount();
            file->log = renderer.log();
            file->sounds = renderer.sounds();
            file->timbres = renderer.timbres();
        }
        return true;
    };
    // Reads a file's scratch back, scaled by `gain`, into its sink.
    const auto scale = [&](const TemporaryPaths& temp,
                           double gain) -> std::expected<bool, std::string> {
        auto sink = open(temp.part);
        if (!sink) {
            return std::unexpected(sink.error());
        }
        std::int64_t last = 0;
        auto written = writeScaled(temp.scratch, **sink, gain, blockFrames, counting(last));
        if (!written) {
            return std::unexpected(written.error());
        }
        if (*written < length) {
            return false;
        }
        if (auto finished = (*sink)->finish(); !finished) {
            return std::unexpected(finished.error());
        }
        sink->reset();
        removeQuietly(temp.scratch); // the disk back at once; MadeFiles forgets it later
        return true;
    };
    // Runs `job` for every file side by side; the first error, else false
    // when one stopped, else true.
    const auto eachFile = [&](const auto& job) -> std::expected<bool, std::string> {
        std::vector<std::expected<bool, std::string>> results(files.size(), true);
        core::forEachIndex(0, files.size(), sideBySide, [&](std::size_t i) {
            try {
                results[i] = job(i);
            } catch (const std::exception& error) {
                results[i] = std::unexpected(std::string(error.what()));
            }
            if (!results[i] || !*results[i]) {
                abandoned.store(true, std::memory_order_relaxed);
            }
        });
        if (const auto failed = std::ranges::find_if(
                results, [](const std::expected<bool, std::string>& r) { return !r; });
            failed != results.end()) {
            return *failed;
        }
        return std::ranges::all_of(results,
                                   [](const std::expected<bool, std::string>& r) { return *r; });
    };
    try {
        if (measureMix) {
            // Its tracks on every core, before the stems take the cores.
            auto rendered = render(nullptr, nullptr, mix, std::nullopt, options.threads);
            if (!rendered || !*rendered) {
                return rendered;
            }
        }
        if (auto rendered = eachFile([&](std::size_t i) {
                return render(&files[i], &temporaries[i], files[i].rendered, files[i].track,
                              threadsEach);
            });
            !rendered || !*rendered) {
            return rendered;
        }
        if (normalised) {
            // One gain for every file: the mix's, measured alongside the
            // stems or as the one file written.
            const double gain =
                normalisationGain(normalisation, measureMix ? mix : files[0].rendered);
            if (auto scaled = eachFile([&](std::size_t i) -> std::expected<bool, std::string> {
                    if (files[i].path.empty()) {
                        return true;
                    }
                    return scale(temporaries[i], gain);
                });
                !scaled || !*scaled) {
                return scaled;
            }
            const auto measuredAfter = [gain](RenderedAudio& rendered) {
                rendered.peak = static_cast<float>(static_cast<double>(rendered.peak) * gain);
                rendered.truePeak =
                    static_cast<float>(static_cast<double>(rendered.truePeak) * gain);
                rendered.rms *= gain;
                if (rendered.loudness) {
                    rendered.loudness = *rendered.loudness + (20.0 * std::log10(gain));
                }
                rendered.gain = gain;
            };
            for (ExportFile& file : files) {
                measuredAfter(file.rendered);
            }
            if (measureMix) {
                measuredAfter(mix);
            }
        }
        return publishFiles(files, temporaries, progress);
    } catch (const std::exception& error) {
        return std::unexpected(std::string(error.what()));
    } catch (...) {
        return std::unexpected("audio export failed with an unknown exception");
    }
}

} // namespace

std::expected<ExportReport, std::string>
exportAudio(const core::Song& song, const Sequence& sequence, const RenderOptions& options,
            const Normalisation& normalisation, std::span<ExportFile> files,
            const SinkMaker& makeSink, ExportProgress& progress) {
    RenderedAudio measured;
    const auto written =
        writeFiles(song, sequence, options, normalisation, files, makeSink, progress, measured);
    if (!written) {
        return std::unexpected(written.error());
    }
    ExportReport report{.whole = *written};
    if (report.whole) {
        if (measuresMix(normalisation, files)) {
            report.mix = measured;
        } else if (const auto mix = std::ranges::find_if(
                       files, [](const ExportFile& f) { return !f.track.has_value(); });
                   mix != files.end()) {
            report.mix = mix->rendered;
        }
    }
    return report;
}

} // namespace ghostnote::audio

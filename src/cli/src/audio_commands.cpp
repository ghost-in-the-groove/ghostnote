// SPDX-License-Identifier: AGPL-3.0-or-later
// Audio subcommands: sequence, render-audio, play, trainer, soundfont, sfz, render-tone, devices,
// tone, tune, listen.
#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/bank_loader.hpp>
#include <ghostnote/audio/export_request.hpp>
#include <ghostnote/audio/flac_reader.hpp>
#include <ghostnote/audio/gp_bank.hpp>
#include <ghostnote/audio/gp_resolver.hpp>
#include <ghostnote/audio/library_scan.hpp>
#include <ghostnote/audio/microphone_input.hpp>
#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/pitch_detector.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/recording_playback.hpp>
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/audio/sound_font.hpp>
#include <ghostnote/audio/speed_trainer.hpp>
#include <ghostnote/audio/system_audio.hpp>
#include <ghostnote/audio/tone_generator.hpp>
#include <ghostnote/audio/trainer_session.hpp>
#include <ghostnote/audio/tuner.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/song_with_rig.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/gp_recording.hpp>
#include <ghostnote/io/native_format.hpp>

#include "common.hpp"
#include "play_report.hpp"
#include <CLI/CLI.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace ghostnote::cli {

namespace {

struct ToneOptions {
    double frequencyHz = 440.0;
    double seconds = 1.0;
};

void addToneOptions(CLI::App& command, ToneOptions& options) {
    command.add_option("--frequency", options.frequencyHz, "Frequency in Hz")
        ->check(CLI::Range(20.0, 20000.0))
        ->capture_default_str();
    command.add_option("--seconds", options.seconds, "Duration in seconds")
        ->check(CLI::Range(0.01, 60.0))
        ->capture_default_str();
}

struct RenderOptions {
    ToneOptions tone;
    std::string out;
    bool force = false;
    std::uint32_t sampleRate = audio::kDefaultSampleRate;
};

int runRenderTone(bool json, const RenderOptions& options) {
    if (const auto refused = refusedOutput(files::pathFromUtf8(options.out), options.force)) {
        return fail(*refused);
    }
    const auto& tone = options.tone;
    const auto samples = audio::renderTone(
        tone.frequencyHz, static_cast<double>(options.sampleRate), tone.seconds, 0.2f);
    if (auto written = audio::writeWavPcm16(options.out, samples,
                                            {.sampleRate = options.sampleRate, .channels = 1});
        !written) {
        return fail(written.error());
    }
    const auto peak = audio::peakLevel(samples);
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("path", options.out)
            .field("frames", samples.size())
            .field("sampleRate", options.sampleRate)
            .field("channels", 1)
            .field("peak", peak)
            .endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << std::format("wrote {} ({} frames @ {} Hz, peak {:.4f})\n", options.out,
                                 samples.size(), options.sampleRate, peak);
    }
    return kExitOk;
}

// One line per device.
template <typename Device>
std::string devicesText(const std::vector<Device>& devices) {
    std::string text;
    for (const auto& device : devices) {
        text +=
            std::format("  {} {} / {}\n", device.isDefault ? '*' : ' ', device.type, device.name);
    }
    return text;
}

// A JSON array of devices.
template <typename Device>
void writeDevices(JsonWriter& json, const std::vector<Device>& devices) {
    json.beginArray();
    for (const auto& device : devices) {
        json.beginObject()
            .field("type", device.type)
            .field("name", device.name)
            .field("default", device.isDefault)
            .endObject();
    }
    json.endArray();
}

int runDevices(bool json) {
    const auto outputs = audio::listOutputDevices();
    const auto inputs = audio::listInputDevices();
    if (json) {
        JsonWriter out;
        out.beginObject().key("outputs");
        writeDevices(out, outputs);
        out.key("inputs");
        writeDevices(out, inputs);
        out.endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << "outputs:\n" << devicesText(outputs) << "inputs:\n" << devicesText(inputs);
    }
    return kExitOk;
}

constexpr const char* kDeviceHelp =
    "Output device, as `devices` lists it: \"TYPE / NAME\" or NAME (default: the system's)";

constexpr const char* kBufferHelp =
    "Samples the device asks for at a time: fewer answer sooner (default: the driver's)";

// The output device named, asked for `buffer` samples at a time.
audio::OutputDeviceChoice deviceChoice(const std::string& device, int buffer) {
    audio::OutputDeviceChoice choice = audio::parseOutputDeviceChoice(device);
    choice.bufferFrames = buffer;
    return choice;
}

struct DeviceToneOptions {
    ToneOptions tone;
    std::string device;
    int buffer = 0;
};

int runTone(bool json, const DeviceToneOptions& options) {
    const auto& tone = options.tone;
    audio::SystemAudio system;
    if (auto opened = system.open(deviceChoice(options.device, options.buffer)); !opened) {
        return fail(opened.error());
    }
    system.playTone(tone.frequencyHz, tone.seconds);
    using namespace std::chrono_literals;
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::duration<double>(tone.seconds) + 2s;
    while (system.isPlaying() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(20ms);
    }
    const bool finished = !system.isPlaying();
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("device", system.deviceDescription())
            .field("frequency", tone.frequencyHz)
            .field("seconds", tone.seconds)
            .field("finished", finished)
            .endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << std::format("played {} Hz for {} s on {}\n", tone.frequencyHz, tone.seconds,
                                 system.deviceDescription());
    }
    return finished ? kExitOk : fail("tone did not finish; the audio callback may not be running");
}

// How the playback commands play a song for practice (ADR-0024).
struct PracticeOptions {
    int speed = 100; // percent of the written tempo
    bool metronome = false;

    [[nodiscard]] audio::SequenceOptions sequence() const {
        return {.speed = speed / 100.0, .metronome = metronome};
    }
};

void addPracticeOptions(CLI::App& command, PracticeOptions& options) {
    command.add_option("--speed", options.speed, "Play at this percentage of the written tempo")
        ->check(CLI::Range(25, 200))
        ->capture_default_str();
    command.add_flag("--metronome", options.metronome,
                     "Click every beat, on a track after the song's last");
}

struct RecordingCliOptions {
    std::string file;
    bool none = false;
    std::optional<double> volume;
    bool mute = false;
    std::optional<double> a4Hz;
    std::vector<std::string> syncPoints;
};

void addRecordingOptions(CLI::App& command, RecordingCliOptions& options) {
    auto* rec = command.add_option("--recording", options.file,
                                   "External audio recording (WAV, FLAC, MP3, Ogg)");
    command
        .add_flag("--no-recording", options.none, "Ignore a recording associated with the score")
        ->excludes(rec);
    command
        .add_option("--recording-volume", options.volume,
                    "Recording level (0.0 to 2.0; default: saved level or 0.8)")
        ->check(CLI::Range(0.0, 2.0));
    command.add_flag("--recording-mute", options.mute, "Mute the recording");
    command.add_option("--recording-a4", options.a4Hz, "Recording A4 tuning reference in Hz")
        ->check(CLI::Range(audio::kMinReferenceA4Hz, audio::kMaxReferenceA4Hz));
    command
        .add_option("--sync-point", options.syncPoints,
                    "Sync point MEASURE=SECONDS (1-based measure, repeatable)")
        ->type_name("MEASURE=SECONDS");
}

class TempRecordingDir {
public:
    TempRecordingDir() = default;
    TempRecordingDir(const TempRecordingDir&) = delete;
    TempRecordingDir& operator=(const TempRecordingDir&) = delete;
    TempRecordingDir(TempRecordingDir&& other) noexcept : dir_(std::move(other.dir_)) {
        other.dir_.clear();
    }
    TempRecordingDir& operator=(TempRecordingDir&& other) noexcept {
        if (this != &other) {
            cleanup();
            dir_ = std::move(other.dir_);
            other.dir_.clear();
        }
        return *this;
    }
    ~TempRecordingDir() { cleanup(); }

    [[nodiscard]] static std::expected<TempRecordingDir, std::string> create() {
        static std::atomic<std::uint64_t> counter{1};
        const std::uint64_t id = counter.fetch_add(1, std::memory_order_relaxed);
#if defined(_WIN32)
        const auto pid = static_cast<std::uint64_t>(_getpid());
#else
        const auto pid = static_cast<std::uint64_t>(::getpid());
#endif
        std::error_code ec;
        const std::filesystem::path base = std::filesystem::temp_directory_path(ec);
        if (ec) {
            return std::unexpected("cannot locate temporary directory: " + ec.message());
        }
        const std::filesystem::path dir = base / std::format("ghostnote-rec-{}-{}", pid, id);
        if (!std::filesystem::create_directories(dir, ec) && ec) {
            return std::unexpected("cannot create temporary directory: " + ec.message());
        }
        TempRecordingDir result;
        result.dir_ = dir;
        return result;
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return dir_; }

private:
    void cleanup() noexcept {
        if (!dir_.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(dir_, ignored);
            dir_.clear();
        }
    }

    std::filesystem::path dir_{};
};

struct ResolvedRecording {
    TempRecordingDir tempDir{};
    std::filesystem::path path{};
    std::string displayPath{};
    std::vector<audio::RecordingSyncPoint> syncPoints{};
    double volume = 0.8;
    bool muted = false;
    bool solo = false;
    double referenceA4Hz = 440.0;
};

struct RecordingResolveFailure {
    int exitCode = kExitError;
    Failure failure{};
};

std::string_view crossPlatformBasename(std::string_view rawPath) noexcept {
    const std::size_t sep = rawPath.find_last_of("/\\");
    if (sep != std::string_view::npos) {
        return rawPath.substr(sep + 1);
    }
    if (rawPath.size() >= 2 && std::isalpha(static_cast<unsigned char>(rawPath[0])) != 0 &&
        rawPath[1] == ':') {
        return rawPath.substr(2);
    }
    return rawPath;
}

bool isGp7Archive(const std::filesystem::path& path) {
    const std::u8string ext = path.extension().u8string();
    std::string lower(ext.begin(), ext.end());
    std::ranges::transform(lower, lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower == ".gp";
}

std::expected<audio::RecordingSyncPoint, RecordingResolveFailure>
parseSyncPointArg(std::string_view raw, std::size_t measureCount) {
    const std::size_t eq = raw.find('=');
    if (eq == std::string_view::npos || eq == 0 || eq + 1 >= raw.size()) {
        return std::unexpected(RecordingResolveFailure{
            .exitCode = kExitUsage,
            .failure = Failure{
                .message = std::format("--sync-point: \"{}\" must be MEASURE=SECONDS", raw)}});
    }
    const std::string_view measureText = raw.substr(0, eq);
    const std::string_view secText = raw.substr(eq + 1);
    std::size_t measure = 0;
    const auto [ptr, ec] =
        std::from_chars(measureText.data(), measureText.data() + measureText.size(), measure);
    if (ec != std::errc{} || ptr != measureText.data() + measureText.size()) {
        return std::unexpected(RecordingResolveFailure{
            .exitCode = kExitUsage,
            .failure = Failure{
                .message = std::format("--sync-point: \"{}\" needs a whole measure number", raw)}});
    }
    if (measure < 1) {
        return std::unexpected(RecordingResolveFailure{
            .exitCode = kExitUsage,
            .failure = Failure{.message = "--sync-point: measure is 1-based (>= 1)"}});
    }
    if (measure - 1 > measureCount) {
        return std::unexpected(RecordingResolveFailure{
            .exitCode = kExitError,
            .failure = Failure{
                .message = std::format("--sync-point: measure {} exceeds the song's {} measure(s)",
                                       measure, measureCount)}});
    }
    if (secText.starts_with("0x") || secText.starts_with("0X") || secText.starts_with("+0x") ||
        secText.starts_with("+0X") || secText.starts_with("-0x") || secText.starts_with("-0X") ||
        std::isspace(static_cast<unsigned char>(secText.front()))) {
        return std::unexpected(RecordingResolveFailure{
            .exitCode = kExitUsage,
            .failure = Failure{
                .message = std::format("--sync-point: \"{}\" needs non-negative seconds", raw)}});
    }
    const std::string secCopy(secText);
    char* end = nullptr;
    const double seconds = std::strtod(secCopy.c_str(), &end);
    if (end != secCopy.c_str() + secCopy.size() || !std::isfinite(seconds) || seconds < 0.0) {
        return std::unexpected(RecordingResolveFailure{
            .exitCode = kExitUsage,
            .failure = Failure{
                .message = std::format("--sync-point: \"{}\" needs non-negative seconds", raw)}});
    }
    return audio::RecordingSyncPoint{.measure = measure - 1,
                                     .recordingSeconds = seconds == 0.0 ? 0.0 : seconds};
}

std::vector<audio::RecordingSyncPoint> extractGpSyncPoints(const io::GpRecordingInfo& info,
                                                           std::size_t measureCount) {
    audio::RecordingSettings settings;
    for (const io::GpSyncPoint& pt : info.syncPoints) {
        const bool inside =
            pt.measure < measureCount || (pt.measure == measureCount && pt.position == 0.0);
        if (inside) {
            settings.syncPoints.push_back({.measure = pt.measure,
                                           .recordingSeconds = pt.recordingSeconds,
                                           .position = pt.position});
        }
    }
    if (settings.syncPoints.empty() && std::isfinite(info.framePaddingSeconds) &&
        info.framePaddingSeconds > 0.0) {
        settings.syncPoints.push_back({.measure = 0, .recordingSeconds = info.framePaddingSeconds});
    }
    settings.normalizeSyncPoints();
    return std::move(settings.syncPoints);
}

std::expected<std::optional<ResolvedRecording>, RecordingResolveFailure>
resolveNativeRecording(const std::filesystem::path& scorePath,
                       const core::RecordingAttachment& saved, const RecordingCliOptions& cliOpts,
                       std::vector<audio::RecordingSyncPoint> syncPoints) {
    const auto folder = std::filesystem::absolute(scorePath).parent_path();
    const auto savedPath = folder / files::pathFromUtf8(saved.path);
    const bool archive = isGp7Archive(savedPath);
    const std::array searchDirs{folder};
    const std::array<std::uint8_t, 32> noHash{};
    const auto source =
        audio::findRecordingFile(savedPath, archive ? noHash : saved.sha256, searchDirs);
    if (!source) {
        return std::unexpected(RecordingResolveFailure{
            .exitCode = kExitError,
            .failure =
                Failure{.message = std::format("{}: recording file not found", saved.path)}});
    }

    ResolvedRecording resolved;
    resolved.path = *source;
    resolved.displayPath = files::utf8(*source);
    if (archive) {
        const auto info = io::importGpRecordingFile(*source);
        if (!info || !*info || (*info)->embeddedAudioBytes.empty()) {
            return std::unexpected(RecordingResolveFailure{
                .exitCode = kExitError,
                .failure = Failure{
                    .message = std::format("{}: {}", resolved.displayPath,
                                           info ? "Guitar Pro file has no embedded recording"
                                                : info.error().message)}});
        }
        auto directory = TempRecordingDir::create();
        if (!directory) {
            return std::unexpected(RecordingResolveFailure{
                .exitCode = kExitError, .failure = Failure{.message = directory.error()}});
        }
        auto written = io::writeGpRecordingAudioFile(**info, directory->path());
        if (!written) {
            return std::unexpected(RecordingResolveFailure{
                .exitCode = kExitError, .failure = Failure{.message = written.error().message}});
        }
        if (saved.sha256 != noHash) {
            const auto actual = audio::recordingFileSha256(*written);
            if (!actual || *actual != saved.sha256) {
                return std::unexpected(RecordingResolveFailure{
                    .exitCode = kExitError,
                    .failure =
                        Failure{.message = std::format("{}: {}", resolved.displayPath,
                                                       actual ? "embedded recording has changed"
                                                              : actual.error())}});
            }
        }
        resolved.tempDir = std::move(*directory);
        resolved.path = std::move(*written);
    }
    const auto probe = audio::openRecordingStream(resolved.path);
    if (!probe) {
        return std::unexpected(RecordingResolveFailure{
            .exitCode = kExitError,
            .failure =
                Failure{.message = std::format("{}: {}", resolved.displayPath, probe.error())}});
    }

    resolved.volume = cliOpts.volume.value_or(saved.volume);
    resolved.muted = cliOpts.mute || saved.muted;
    resolved.referenceA4Hz = cliOpts.a4Hz.value_or(saved.referenceA4Hz);
    resolved.syncPoints = std::move(syncPoints);
    if (resolved.syncPoints.empty()) {
        resolved.syncPoints.reserve(saved.syncPoints.size());
        for (const auto& point : saved.syncPoints) {
            resolved.syncPoints.push_back(
                {.measure = point.measure, .recordingSeconds = point.recordingSeconds});
        }
    }
    return resolved;
}

std::expected<std::optional<ResolvedRecording>, RecordingResolveFailure>
resolveRecording(const std::string& songFile, const core::Song& song,
                 const RecordingCliOptions& cliOpts, bool useNativeAttachment = true) {
    audio::RecordingSettings cliSync;
    for (const std::string& raw : cliOpts.syncPoints) {
        auto parsed = parseSyncPointArg(raw, song.measureCount());
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        cliSync.syncPoints.push_back(*parsed);
    }
    cliSync.normalizeSyncPoints();

    if (cliOpts.none) {
        return std::optional<ResolvedRecording>{};
    }

    const std::filesystem::path songPath = files::pathFromUtf8(songFile);
    if (useNativeAttachment && cliOpts.file.empty() && !isGp7Archive(songPath) &&
        song.recording()) {
        return resolveNativeRecording(songPath, *song.recording(), cliOpts,
                                      std::move(cliSync.syncPoints));
    }
    std::optional<io::GpRecordingInfo> gpInfo;
    if (isGp7Archive(songPath)) {
        const io::GpRecordingOptions gpOpts{.loadEmbeddedAudio = cliOpts.file.empty()};
        const auto imported = io::importGpRecordingFile(songPath, gpOpts);
        if (!imported) {
            std::cerr << std::format("warning: {}: {}\n", songFile, imported.error().message);
        } else if (*imported) {
            for (const io::Loss& warning : (*imported)->warnings) {
                std::cerr << std::format("warning: {}: {}\n", songFile, toString(warning));
            }
            gpInfo = std::move(**imported);
        }
    }

    ResolvedRecording resolved;
    if (!cliOpts.file.empty()) {
        const std::filesystem::path recPath = files::pathFromUtf8(cliOpts.file);
        std::error_code ec;
        if (!std::filesystem::exists(recPath, ec) ||
            !std::filesystem::is_regular_file(recPath, ec)) {
            return std::unexpected(RecordingResolveFailure{
                .exitCode = kExitError,
                .failure =
                    Failure{.message = std::format("{}: no such recording file", cliOpts.file)}});
        }
        auto probe = audio::openRecordingStream(recPath);
        if (!probe) {
            return std::unexpected(RecordingResolveFailure{
                .exitCode = kExitError,
                .failure = Failure{.message = std::format("{}: {}", cliOpts.file, probe.error())}});
        }
        resolved.path = recPath;
        resolved.displayPath = cliOpts.file;
        const bool gpActive = gpInfo && gpInfo->enabled;
        resolved.volume = cliOpts.volume.value_or(gpActive ? gpInfo->volume : 0.8);
        resolved.muted = cliOpts.mute || (gpActive && gpInfo->muted);
        resolved.solo = gpActive && gpInfo->solo && !resolved.muted;
        resolved.referenceA4Hz = cliOpts.a4Hz.value_or(core::kDefaultRecordingReferenceA4Hz);
        resolved.syncPoints = !cliSync.syncPoints.empty()
                                  ? std::move(cliSync.syncPoints)
                                  : (gpInfo ? extractGpSyncPoints(*gpInfo, song.measureCount())
                                            : std::vector<audio::RecordingSyncPoint>{});
        return resolved;
    }

    if (!gpInfo || !gpInfo->enabled) {
        return std::optional<ResolvedRecording>{};
    }

    if (!gpInfo->embeddedAudioBytes.empty()) {
        auto dir = TempRecordingDir::create();
        if (!dir) {
            return std::unexpected(RecordingResolveFailure{
                .exitCode = kExitError, .failure = Failure{.message = dir.error()}});
        }
        auto written = io::writeGpRecordingAudioFile(*gpInfo, dir->path());
        if (!written) {
            return std::unexpected(RecordingResolveFailure{
                .exitCode = kExitError,
                .failure =
                    Failure{.message = std::format("{}: {}", songFile, written.error().message)}});
        }
        auto probe = audio::openRecordingStream(*written);
        if (!probe) {
            return std::unexpected(RecordingResolveFailure{
                .exitCode = kExitError,
                .failure = Failure{.message = std::format("{}: {}", songFile, probe.error())}});
        }
        resolved.tempDir = std::move(*dir);
        resolved.path = *written;
        resolved.displayPath = !gpInfo->embeddedArchivePath.empty() ? gpInfo->embeddedArchivePath
                                                                    : gpInfo->suggestedFilename;
    } else if (!gpInfo->originalFilePath.empty()) {
        std::vector<std::filesystem::path> searchDirs;
        if (songPath.has_parent_path()) {
            searchDirs.push_back(songPath.parent_path());
        }
        const std::array<std::uint8_t, 32> noSha256{};
        std::string portablePath = gpInfo->originalFilePath;
        std::ranges::replace(portablePath, '\\', '/');
        const std::filesystem::path savedPath = files::pathFromUtf8(portablePath);
        const bool drivePath = portablePath.size() >= 2 && portablePath[1] == ':' &&
                               std::isalpha(static_cast<unsigned char>(portablePath.front())) != 0;
        const bool relative = !savedPath.has_root_path() && !drivePath;
        const bool explicitFolder = relative && savedPath.has_parent_path();
        const auto candidate = relative ? songPath.parent_path() / savedPath : savedPath;
        std::optional<std::filesystem::path> found =
            audio::findRecordingFile(candidate, noSha256, {});
        if (!found && !explicitFolder) {
            // A relocated take can still be found beside the score by its basename.
            const std::string_view basename = crossPlatformBasename(gpInfo->originalFilePath);
            if (!basename.empty() && basename != "." && basename != "..") {
                const std::filesystem::path basePath = files::pathFromUtf8(basename);
                if (basePath != savedPath) {
                    found = audio::findRecordingFile(basePath, noSha256, searchDirs);
                }
            }
        }
        if (!found && !explicitFolder && !gpInfo->suggestedFilename.empty() &&
            gpInfo->suggestedFilename != "recording.audio") {
            const std::filesystem::path suggestedPath =
                files::pathFromUtf8(gpInfo->suggestedFilename);
            if (suggestedPath != savedPath) {
                found = audio::findRecordingFile(suggestedPath, noSha256, searchDirs);
            }
        }
        if (!found) {
            std::cerr << std::format("warning: {}: recording file not found: {}\n", songFile,
                                     gpInfo->originalFilePath);
            return std::optional<ResolvedRecording>{};
        }
        auto probe = audio::openRecordingStream(*found);
        if (!probe) {
            return std::unexpected(RecordingResolveFailure{
                .exitCode = kExitError,
                .failure =
                    Failure{.message = std::format("{}: {}", files::utf8(*found), probe.error())}});
        }
        resolved.path = *found;
        resolved.displayPath = files::utf8(*found);
    } else {
        return std::optional<ResolvedRecording>{};
    }

    resolved.volume = cliOpts.volume.value_or(gpInfo->volume);
    resolved.muted = cliOpts.mute || gpInfo->muted;
    resolved.solo = gpInfo->solo && !resolved.muted;
    resolved.referenceA4Hz = cliOpts.a4Hz.value_or(core::kDefaultRecordingReferenceA4Hz);
    resolved.syncPoints = !cliSync.syncPoints.empty()
                              ? std::move(cliSync.syncPoints)
                              : extractGpSyncPoints(*gpInfo, song.measureCount());
    return resolved;
}

void writeRecordingJson(JsonWriter& out, const ResolvedRecording& rec) {
    out.key("recording")
        .beginObject()
        .field("path", rec.displayPath)
        .field("volume", rec.volume)
        .field("muted", rec.muted)
        .field("referenceA4Hz", rec.referenceA4Hz)
        .field("syncPoints", rec.syncPoints.size())
        .endObject();
}

int failResolve(const RecordingResolveFailure& error) {
    return printFailure(error.failure, error.exitCode);
}

// `"speed":0.5,"metronome":true`
void writePractice(JsonWriter& json, const audio::Sequence& sequence) {
    json.field("speed", sequence.speed()).field("metronome", sequence.metronome());
}

// `{"clicks":4,"interval":0.5}`
void writeCountIn(JsonWriter& json, const audio::CountIn& countIn) {
    json.beginObject()
        .field("clicks", countIn.clicks)
        .field("interval", countIn.interval)
        .endObject();
}

struct SequenceOptions {
    std::string file;
    bool notes = false;
    bool events = false;
    PracticeOptions practice;
    std::optional<double> countInAt;
};

std::string_view kindName(audio::EventKind kind) {
    switch (kind) {
    case audio::EventKind::NoteOn:
        return "on";
    case audio::EventKind::NoteOff:
        return "off";
    case audio::EventKind::Legato:
        return "legato";
    case audio::EventKind::Pitch:
        return "pitch";
    case audio::EventKind::Program:
        return "program";
    }
    return "off";
}

// How a note is struck (ADR-0022), written only when it is not normal.
void writeTouch(JsonWriter& json, audio::Touch touch) {
    if (touch != audio::Touch::Normal) {
        json.field("touch", audio::touchName(touch));
    }
}

std::string touchText(audio::Touch touch) {
    return touch == audio::Touch::Normal ? std::string()
                                         : std::format("  {}", audio::touchName(touch));
}

// What strikes a string (ADR-0495): what is written, else what the track's
// playing style gives; "" where nothing says it or nothing is struck.
std::string_view strokeName(const audio::PlayedNote& note) {
    if (!note.struck) {
        return {};
    }
    if (note.bass != core::BassTechnique::None) {
        return core::nameOf(note.bass);
    }
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"", "down", "up", "finger", "middle", "slap", "pop", "tap", "harmonic"});
    return kNames.at(static_cast<std::size_t>(note.pick));
}

// Where a played note is written (ADR-0211), counted from 0 as the model
// counts: its measure, its beat, its grace when it is a grace note, its note
// and, on a fretted staff, its string and what strikes it.
void writeWritten(JsonWriter& json, const audio::PlayedNote& note) {
    json.field("measure", note.measure).field("beat", note.beat);
    if (note.grace != 0) {
        json.field("grace", note.grace - 1);
    }
    json.field("note", note.note);
    if (note.string != 0) {
        json.field("string", static_cast<int>(note.string));
    }
    if (const std::string_view stroke = strokeName(note); !stroke.empty()) {
        json.field("stroke", stroke);
    }
}

// The same counted from 1, as measures and beats are named to a player.
std::string writtenText(const audio::PlayedNote& note) {
    const std::string_view stroke = strokeName(note);
    return std::format(
        "measure {} beat {}{} note {}{}{}{}", note.measure + 1, note.beat + 1,
        note.grace != 0 ? std::format(" grace {}", note.grace) : std::string(), note.note + 1,
        note.string != 0 ? std::format(" string {}", static_cast<int>(note.string)) : std::string(),
        stroke.empty() ? "" : " ", stroke);
}

// The tracks that sound one key on two strings at once (ADR-0486), whose
// events say the string they are about: the key does not tell them apart.
std::vector<bool> unisonTracks(const audio::Sequence& sequence) {
    std::vector<bool> unisons(sequence.metronomeTrack() + 1);
    for (std::size_t t = 0; t < unisons.size(); ++t) {
        std::array<int, 256> held{}; // by key
        for (const audio::NoteEvent& event : sequence.trackEvents(t)) {
            if (event.kind == audio::EventKind::NoteOff) {
                --held[static_cast<std::uint8_t>(event.note.key)];
            } else if (event.kind == audio::EventKind::NoteOn &&
                       ++held[static_cast<std::uint8_t>(event.note.key)] > 1) {
                unisons[t] = true;
                break;
            }
        }
    }
    return unisons;
}

template <typename Event>
bool tellsString(const std::vector<bool>& unisons, const Event& event) {
    return event.track < unisons.size() && unisons[event.track] && event.note.string > 0;
}

// The key an event is about, and its string where the key says too little.
template <typename Event>
void writeEventKey(JsonWriter& json, const std::vector<bool>& unisons, const Event& event) {
    json.field("key", int{event.note.key});
    if (tellsString(unisons, event)) {
        json.field("string", int{event.note.string});
    }
}

// What an event does after its key: the velocity it strikes or releases
// with, the offset a pitch event moves to and how long it takes, or the
// offset and velocity of a note joined to the key.
template <typename Event>
void writeEvent(JsonWriter& json, const Event& event) {
    if (event.kind == audio::EventKind::Pitch) {
        json.field("cents", event.cents).field("glide", event.glide);
    } else if (event.kind == audio::EventKind::Legato) {
        json.field("cents", event.cents).field("velocity", event.note.velocity);
    } else {
        json.field("velocity", int{event.note.velocity});
        writeTouch(json, event.note.touch);
    }
}

template <typename Event>
std::string eventText(const Event& event) {
    if (event.kind == audio::EventKind::Pitch) {
        return std::format("cents {:5} glide {:.3f}", event.cents, event.glide);
    }
    if (event.kind == audio::EventKind::Legato) {
        return std::format("cents {:5} velocity {:3}", event.cents, event.note.velocity);
    }
    return std::format("velocity {:3}{}", event.note.velocity, touchText(event.note.touch));
}

// The rest of an event's line, after its key: its string where the key says
// too little, written only then, and what it does.
template <typename Event>
void printAfterKey(const std::vector<bool>& unisons, const Event& event) {
    if (tellsString(unisons, event)) {
        std::cout << " string " << int{event.note.string};
    }
    std::cout << ' ' << eventText(event) << '\n';
}

std::string sequenceJson(const audio::Sequence& sequence, const SequenceOptions& options) {
    JsonWriter json;
    json.beginObject().field("file", options.file).field("duration", sequence.duration());
    writePractice(json, sequence);
    if (options.countInAt) {
        json.key("countIn");
        writeCountIn(json, sequence.countInAt(*options.countInAt));
    }
    json.key("measures").beginArray();
    for (const audio::PlayedMeasure& measure : sequence.measures()) {
        json.beginObject()
            .field("measure", measure.measure)
            .field("start", measure.start)
            .field("end", measure.end)
            .endObject();
    }
    json.endArray()
        .field("noteCount", sequence.notes().size())
        .field("eventCount", sequence.eventCount());
    if (options.notes) {
        json.key("notes").beginArray();
        for (const audio::PlayedNote& note : sequence.notes()) {
            json.beginObject()
                .field("track", note.track)
                .field("staff", note.staff)
                .field("voice", note.voice)
                .field("pass", note.pass);
            writeWritten(json, note);
            json.field("start", note.start)
                .field("end", note.end)
                .field("key", note.key)
                .field("velocity", note.velocity);
            if (note.velocityOverride.isCustom()) {
                json.field("velocityMode", core::nameOf(note.velocityOverride.mode))
                    .field("velocityValue", static_cast<int>(note.velocityOverride.value));
            }
            if (note.timingOverride.hasStartOffset()) {
                json.field("startOffset", static_cast<int>(note.timingOverride.startOffset));
            }
            if (note.timingOverride.hasPlayedLength()) {
                json.field("playedLength", static_cast<int>(note.timingOverride.playedLength));
            }
            writeTouch(json, note.touch);
            if (!note.struck) {
                json.field("struck", false);
            }
            json.endObject();
        }
        json.endArray();
    }
    if (options.events) {
        const std::vector<bool> unisons = unisonTracks(sequence);
        json.key("events").beginArray();
        for (const audio::NoteEvent& event : sequence.events()) {
            json.beginObject()
                .field("time", event.time)
                .field("kind", kindName(event.kind))
                .field("track", event.track);
            writeEventKey(json, unisons, event);
            writeEvent(json, event);
            json.endObject();
        }
        json.endArray();
    }
    // How the tracks' volume and pan change as they play (ADR-0191), when any does.
    bool changes = false;
    for (std::size_t t = 0; t < sequence.metronomeTrack(); ++t) {
        for (const core::MixParameter parameter : core::enumValues<core::MixParameter>()) {
            for (const audio::MixPoint& point : sequence.mixPoints(t, parameter)) {
                if (!changes) {
                    json.key("mixPoints").beginArray();
                    changes = true;
                }
                json.beginObject()
                    .field("track", t)
                    .field("parameter", core::nameOf(parameter))
                    .field("time", point.time)
                    .field("value", point.value);
                if (point.gradual) {
                    json.field("gradual", true);
                }
                json.endObject();
            }
        }
    }
    if (changes) {
        json.endArray();
    }
    json.endObject();
    return json.text();
}

int runSequence(bool json, const SequenceOptions& options) {
    const auto song = openSong(options.file);
    if (!song) {
        return fail(song.error());
    }
    const audio::Sequence sequence(*song, options.practice.sequence());
    if (json) {
        std::cout << sequenceJson(sequence, options) << '\n';
        return kExitOk;
    }
    std::string order;
    for (const audio::PlayedMeasure& measure : sequence.measures()) {
        order += std::format(" {}", measure.measure + 1);
    }
    std::cout << std::format("played measures:{}\n{} measures, {} notes, {} events in {:.3f} s\n",
                             order, sequence.measures().size(), sequence.notes().size(),
                             sequence.eventCount(), sequence.duration());
    if (options.practice.speed != 100 || sequence.metronome()) {
        std::cout << std::format(
            "at {} % speed{}\n", options.practice.speed,
            sequence.metronome() ? std::format(", metronome on track {}", sequence.metronomeTrack())
                                 : std::string());
    }
    if (options.countInAt) {
        const audio::CountIn countIn = sequence.countInAt(*options.countInAt);
        std::cout << std::format("count-in at {:.3f} s: {} clicks {:.3f} s apart\n",
                                 *options.countInAt, countIn.clicks, countIn.interval);
    }
    if (options.notes) {
        for (const audio::PlayedNote& note : sequence.notes()) {
            std::string overrideText;
            if (note.velocityOverride.isCustom()) {
                overrideText =
                    note.velocityOverride.mode == core::VelocityMode::Offset
                        ? std::format(" (offset {:+})",
                                      static_cast<int>(note.velocityOverride.value))
                        : std::format(" (value {})", static_cast<int>(note.velocityOverride.value));
            }
            std::string timingText;
            if (note.timingOverride.isCustom()) {
                timingText = " (";
                if (note.timingOverride.hasStartOffset()) {
                    timingText += std::format("start {:+}",
                                              static_cast<int>(note.timingOverride.startOffset));
                    if (note.timingOverride.hasPlayedLength()) {
                        timingText += ' ';
                    }
                }
                if (note.timingOverride.hasPlayedLength()) {
                    timingText +=
                        std::format("len {}", static_cast<int>(note.timingOverride.playedLength));
                }
                timingText += ')';
            }
            std::cout << std::format(
                "{:9.3f} {:9.3f}  track {} staff {} voice {}  {}  key {:3} velocity "
                "{:3}{}{}{}{}\n",
                note.start, note.end, note.track, note.staff, note.voice, writtenText(note),
                note.key, note.velocity, overrideText, timingText, touchText(note.touch),
                note.struck ? "" : "  legato");
        }
    }
    if (options.events) {
        const std::vector<bool> unisons = unisonTracks(sequence);
        for (const audio::NoteEvent& event : sequence.events()) {
            std::cout << std::format("{:9.3f} {:3}  track {}  key {:3}", event.time,
                                     kindName(event.kind), event.track, event.note.key);
            printAfterKey(unisons, event);
        }
    }
    return kExitOk;
}

// An SFZ instrument of --sfz and the tracks it plays.
struct SfzChoice {
    audio::SfzTracks tracks = audio::SfzTracks::Pitched;
    std::string file;
};

// The values of --sfz, each "[pitched=|guitars=|basses=]FILE".
std::expected<std::vector<SfzChoice>, std::string>
sfzChoices(const std::vector<std::string>& values) {
    std::vector<SfzChoice> choices;
    for (const std::string& value : values) {
        const auto equals = value.find('=');
        const std::string_view family(value.data(), equals == std::string::npos ? 0 : equals);
        if (family.empty() ||
            !std::ranges::all_of(family, [](char c) { return c >= 'a' && c <= 'z'; })) {
            choices.push_back({.file = value});
            continue;
        }
        const auto tracks = audio::sfzTracksFromName(family);
        if (!tracks) {
            return std::unexpected(
                std::format("--sfz plays pitched, guitars or basses tracks, not {}", family));
        }
        choices.push_back({.tracks = *tracks, .file = value.substr(equals + 1)});
    }
    return choices;
}

// The instruments of --sfz as a JSON list of their files and tracks.
void writeSfz(JsonWriter& json, const std::vector<SfzChoice>& choices) {
    json.beginArray();
    for (const SfzChoice& choice : choices) {
        json.beginObject()
            .field("file", choice.file)
            .field("tracks", audio::sfzTracksName(choice.tracks))
            .endObject();
    }
    json.endArray();
}

// The sound bank of --soundfont and --sfz: the built-in synthesizer when both
// are empty, then any SoundFont, then each SFZ instrument stacked through one
// chain rule, opened by `loader`. The samples an instrument lacks are told as
// warnings.
std::expected<std::shared_ptr<const audio::SoundBank>, std::string>
soundBankFrom(audio::BankLoader& loader, const std::string& soundFont,
              const std::vector<SfzChoice>& sfz = {}) {
    std::shared_ptr<const audio::SoundBank> bank = audio::builtinBank();
    if (!soundFont.empty()) {
        auto opened = audio::SoundFont::open(soundFont);
        if (!opened) {
            return std::unexpected(opened.error());
        }
        bank = *std::move(opened);
    }
    std::vector<audio::SfzLayerSpec> layers;
    layers.reserve(sfz.size());
    for (const SfzChoice& choice : sfz) {
        layers.push_back({.path = files::pathFromUtf8(choice.file), .tracks = choice.tracks});
    }
    std::set<const audio::SfzBank*> told;
    return audio::openSoundBankChain(
        std::move(bank), layers, [&](const std::filesystem::path& path) {
            auto opened = audio::openSampleBank(path, loader);
            if (opened && told.insert(opened->get()).second) {
                for (const std::string& missing : (*opened)->missingSamples()) {
                    std::cerr << std::format("warning: {}: sample not read: {}\n",
                                             files::utf8(path), missing);
                }
            }
            return opened;
        });
}

// Why a track does not sound as its bank would have it, for a person: that
// another sound than its own plays it, or that samples of it are missing.
std::string soundNote(const audio::SoundChoice& sound) {
    std::string note;
    if (sound.reason == audio::SoundReason::Nearest) {
        note = std::format(" (the nearest in {})", sound.library);
    } else if (sound.reason == audio::SoundReason::Unavailable) {
        note = std::format(" (its instrument did not open: {})", sound.detail);
    }
    if (sound.missingSamples > 0) {
        note += std::format(" (samples not read: {})", sound.missingSamples);
    }
    return note;
}

// A path as a JSON string, or null when it is empty.
void writePath(JsonWriter& json, std::string_view name, const std::string& path) {
    json.key(name);
    if (path.empty()) {
        json.null();
    } else {
        json.string(path);
    }
}

constexpr const char* kSfzHelp =
    "Local SFZ or licensed .gp7bank for pitched tracks, guitars= or basses=. Repeatable, last wins";

struct RenderAudioOptions {
    std::string file;
    std::string out;
    bool force = false;
    std::uint32_t sampleRate = audio::kDefaultSampleRate;
    double tail = 2.0;
    bool events = false;
    std::string soundFont;
    bool autoGp = false;
    std::vector<std::string> sfz;
    PracticeOptions practice;
    std::string format;            // empty: from --out's extension, else wav16
    std::optional<double> quality; // mp3 and ogg, 0 to 1
    bool noDither = false;
    std::vector<std::size_t> measures; // first, last, from 1
    std::string loopNamed;             // or a loop of the song's, by name
    bool stems = false;
    bool noMaster = false;             // without the master's chain (ADR-0252)
    std::string normalize;             // empty, "peak" or "loudness"
    std::optional<double> target;      // dBFS or LUFS
    std::optional<double> ceiling;     // dBTP, for loudness (ADR-0348)
    std::vector<std::string> audition; // a track, from 0, and the rig it plays (ADR-0441)
    std::optional<unsigned> auditionSnapshot;
    RecordingCliOptions recording;
};

// The rig an audition plays (ADR-0441): `builtin:<name>`, one that comes with
// the program, or a rig file's (ADR-0414), the sound going past the files that
// could not be read (ADR-0447), as when loading it.
std::expected<core::Rig, Failure> auditionedRig(const std::string& named) {
    constexpr std::string_view kBuiltin = "builtin:";
    if (named.starts_with(kBuiltin)) {
        const std::string_view name = std::string_view(named).substr(kBuiltin.size());
        const std::optional<std::size_t> found = core::findBuiltinRig(name);
        if (!found) {
            Failure failure{.message = std::format("not a built-in rig: {}", name)};
            for (const core::BuiltinRig& each : core::builtinRigs()) {
                failure.valid.emplace_back(each.name);
            }
            return std::unexpected(std::move(failure));
        }
        return core::builtinRigs()[*found].rig;
    }
    const std::filesystem::path path = files::pathFromUtf8(named);
    auto read = io::openRigFile(path);
    if (!read) {
        return std::unexpected(
            Failure{.message = std::format("{}: {}", files::utf8(path), read.error().message)});
    }
    for (const io::Loss& warning : read->warnings) {
        std::cerr << std::format("warning: {}: {}\n", files::utf8(path), toString(warning));
    }
    return std::move(read->rig);
}

// --audition: the song as it sounds with that rig on that track throughout
// (core::songWithRig()), which is what the app's audition plays; the same
// render as the song edited so (rig-replace, or rig-load for a track with no rig).
std::optional<Failure> auditionOn(core::Song& song, const RenderAudioOptions& options) {
    std::size_t track = 0;
    const std::string& text = options.audition[0];
    const auto [stop, parsed] = std::from_chars(text.data(), text.data() + text.size(), track);
    if (parsed != std::errc{} || stop != text.data() + text.size() || track >= song.trackCount()) {
        return Failure{.message = std::format("--audition: no track {} (the song has {}, from 0)",
                                              text, song.trackCount())};
    }
    auto rig = auditionedRig(options.audition[1]);
    if (!rig) {
        return rig.error();
    }
    std::optional<std::uint8_t> snapshot;
    if (options.auditionSnapshot) {
        snapshot = static_cast<std::uint8_t>(std::min(*options.auditionSnapshot, 255U));
    }
    try {
        song = core::songWithRig(song, track, std::move(*rig), snapshot);
    } catch (const std::exception& problem) {
        return Failure{.message = std::format("--audition: {}", problem.what())};
    }
    return std::nullopt;
}

// A --loop-named the song has no loop of: the names of those it has
// (ADR-0230).
Failure noLoopNamed(const core::Song& song, std::string_view name) {
    Failure failure{.message = std::format("the song has no loop named \"{}\"", name)};
    for (const core::NamedLoop& loop : song.loops()) {
        failure.valid.push_back(loop.name);
    }
    if (failure.valid.empty()) {
        failure.hint = "the song has no named loops: the edit step loop names one";
    }
    return failure;
}

// What --normalize brings the audio to by default (ADR-0252): a peak a
// decibel under full scale, the loudness most streaming services play at.
constexpr double kPeakTarget = -1.0;
constexpr double kLoudnessTarget = -14.0;
// Where a loudness's gain stops: the true peak streaming services ask for
// (ADR-0348).
constexpr double kTruePeakCeiling = -1.0;

// An export the audio module refused or could not write, as the command line
// says it (ADR-0401): the flags that named the format and its quality, a
// loop the song has not with the names of those it has.
int failExport(const core::Song& song, const audio::ExportFailure& failure) {
    using Kind = audio::ExportFailure::Kind;
    switch (failure.kind) {
    case Kind::FormatConflict:
        return usageError("--" + failure.message);
    case Kind::QualityUnused:
        return usageError("--quality is for --format mp3 or ogg");
    case Kind::UnknownLoop:
        return fail(noLoopNamed(song, failure.subject));
    case Kind::NeverPlayed:
    case Kind::NoAudibleTracks:
    case Kind::Failed:
        break;
    }
    return fail(failure.message);
}

int runRenderAudio(bool json, const RenderAudioOptions& options) {
    if (options.stems && options.out.empty()) {
        return usageError("--stems needs --out, the stems being written beside it");
    }
    auto song = openSong(options.file);
    if (!song) {
        return fail(song.error());
    }
    const auto sfz = sfzChoices(options.sfz);
    if (!sfz) {
        return usageError(sfz.error());
    }
    audio::BankLoader loader;
    auto bank = soundBankFrom(loader, options.soundFont, *sfz);
    if (!bank) {
        return fail(bank.error());
    }
    audio::GpResolution gp;
    if (options.autoGp) {
        gp = audio::resolveGpSounds(*song, audio::scanLibraries(audio::libraryRoots()), *bank,
                                    loader);
        *bank = gp.bank;
    }
    auto resolvedRecording =
        resolveRecording(options.file, *song, options.recording, !options.stems);
    if (!resolvedRecording) {
        return failResolve(resolvedRecording.error());
    }
    std::optional<ResolvedRecording> recording = std::move(*resolvedRecording);
    if (recording && recording->solo && !options.stems) {
        for (std::size_t t = 0; t < song->trackCount(); ++t) {
            core::Track& track = song->track(t);
            core::TrackMix mix = track.mix();
            mix.mute = true;
            track.setMix(mix);
        }
    }
    if (!options.audition.empty()) {
        if (const auto failure = auditionOn(*song, options)) {
            return fail(*failure);
        }
    } else if (options.auditionSnapshot) {
        return usageError("--audition-snapshot needs --audition");
    }
    const audio::Sequence sequence(*song, options.practice.sequence());

    if (options.target && options.normalize.empty()) {
        return usageError("--target needs --normalize");
    }
    if (options.ceiling && options.normalize != "loudness") {
        return usageError("--ceiling needs --normalize loudness");
    }
    audio::Normalisation normalisation;
    if (options.normalize == "peak") {
        normalisation = {.kind = audio::Normalisation::Kind::Peak,
                         .target = options.target.value_or(kPeakTarget)};
    } else if (options.normalize == "loudness") {
        normalisation = {.kind = audio::Normalisation::Kind::Loudness,
                         .target = options.target.value_or(kLoudnessTarget),
                         .ceiling = options.ceiling.value_or(kTruePeakCeiling)};
    }

    // The request is the audio module's to resolve and run (ADR-0401): the
    // format, the range, the recording's part, each file rendered and written
    // a second at a time so memory stays the same however long the song
    // (ADR-0210), normalised from a scratch file measured as it was rendered
    // (ADR-0252).
    audio::ExportRequest request{.out = files::pathFromUtf8(options.out),
                                 .format = options.format,
                                 .strict = true,
                                 .quality = options.quality,
                                 .dither = !options.noDither,
                                 .sampleRate = options.sampleRate,
                                 .tail = options.tail,
                                 .logEvents = options.events,
                                 .bank = *bank,
                                 .captures = audio::namCaptures(),
                                 .stems = options.stems,
                                 .master = !options.noMaster,
                                 .normalisation = normalisation};
    if (!options.loopNamed.empty()) {
        request.range = audio::LoopNamed{options.loopNamed};
    } else if (options.measures.size() == 2) {
        if (options.measures[0] < 1 || options.measures[1] < options.measures[0] ||
            options.measures[1] > song->measureCount()) {
            return fail(Failure{.message = std::format("--measures needs 1 <= FIRST <= LAST <= {}",
                                                       song->measureCount())});
        }
        request.range = audio::WrittenMeasures{options.measures[0] - 1, options.measures[1] - 1};
    }
    if (recording) {
        request.recording = audio::ExportRecording{.path = recording->path,
                                                   .syncPoints = recording->syncPoints,
                                                   .volume = recording->volume,
                                                   .muted = recording->muted,
                                                   .referenceA4Hz = recording->referenceA4Hz};
    }
    // Every file the export would write, the stems included.
    if (!options.out.empty()) {
        const std::filesystem::path source = files::pathFromUtf8(options.file);
        for (const audio::ExportFile& file :
             audio::exportFiles(*song, sequence, request.out, options.stems)) {
            auto refused = refusedOutput(file.path, options.force, source);
            // The recording the song plays is read too.
            if (!refused && recording) {
                refused = refusedOutput(file.path, true, recording->path);
            }
            if (refused) {
                return fail(*refused);
            }
        }
    }
    audio::ExportProgress progress;
    auto exported = audio::runExport(*song, sequence, request, progress);
    if (!exported) {
        return failExport(*song, exported.error());
    }
    const audio::ExportResult& written = *exported;
    const auto& range = written.range;
    const std::string& format = written.format.name;
    const bool lossy = written.format.lossy;
    const audio::WavEncoding encoding = written.format.encoding;
    const bool dithered = written.dithered;
    const std::vector<audio::ExportFile>& files = written.files;
    const std::vector<std::string> sounds = files.back().sounds;
    const std::vector<audio::Timbre> timbres = files.back().timbres;
    std::vector<audio::LoggedEvent> log;
    std::size_t eventCount = 0;
    for (const audio::ExportFile& file : files) {
        eventCount += file.eventCount;
        log.insert(log.end(), file.log.begin(), file.log.end());
    }
    // What the rigs of each track clipped, summed: a stem and the mix render a
    // rig alike, so the most of them. `rigs --clips` tells them by block.
    struct Clipped {
        std::uint64_t input = 0;
        std::uint64_t blocks = 0;
        std::uint64_t captures = 0;
    };
    std::map<std::size_t, Clipped> clips;
    for (const audio::ExportFile& file : files) {
        std::map<std::size_t, Clipped> ofFile;
        for (const audio::RigClips& each : file.rigClips) {
            Clipped& sum = ofFile[each.track];
            sum.input += each.input;
            sum.blocks += each.over();
            sum.captures += each.captured();
        }
        for (const auto& [track, each] : ofFile) {
            Clipped& kept = clips[track];
            kept.input = std::max(kept.input, each.input);
            kept.blocks = std::max(kept.blocks, each.blocks);
            kept.captures = std::max(kept.captures, each.captures);
        }
    }
    const std::int64_t frames = files.back().rendered.frames;
    // Each stem's events in track order, then by frame: as the mix logs them.
    std::ranges::stable_sort(log, {}, &audio::LoggedEvent::frame);

    const double seconds = static_cast<double>(frames) / options.sampleRate;
    float peak = 0.0f;
    float truePeak = 0.0f;
    double rms = 0.0;
    for (const audio::ExportFile& file : files) {
        peak = std::max(peak, file.rendered.peak);
        truePeak = std::max(truePeak, file.rendered.truePeak);
        rms = std::max(rms, file.rendered.rms);
    }
    // The mix's loudness (ADR-0348): the one file's, or the mix measured
    // beside stems normalised; none for stems alone.
    const std::optional<double> loudness =
        written.report.mix ? written.report.mix->loudness : std::optional<double>();

    if (json) {
        JsonWriter out;
        out.beginObject().field("file", options.file);
        writePath(out, "out", options.out);
        if (options.autoGp) {
            out.field("gpSampleBytes", gp.sampleBytes).key("gpRoutes").beginArray();
            for (const auto& route : gp.routes) {
                out.beginObject()
                    .field("track", route.track + 1)
                    .field("program", route.program)
                    .field("bank", route.choice.id)
                    .field("method", route.choice.method)
                    .field("pickup", route.choice.voice.pickup)
                    .field("error", route.error)
                    .endObject();
            }
            out.endArray();
        }
        // What was written (ADR-0210), before what was there already.
        out.field("format", format).key("bits");
        if (lossy) {
            out.null();
        } else {
            out.value(audio::bitsPerSample(encoding));
        }
        out.field("dither", dithered).key("quality");
        if (lossy) {
            out.value(options.quality.value_or(written.format.file == audio::AudioFileFormat::Mp3
                                                   ? audio::kMp3Quality
                                                   : audio::kVorbisQuality));
        } else {
            out.null();
        }
        out.field("master", !options.noMaster).key("normalize");
        if (normalisation.kind == audio::Normalisation::Kind::Off) {
            out.null().key("target").null();
        } else {
            out.value(options.normalize).field("target", normalisation.target);
        }
        out.key("ceiling");
        if (normalisation.kind == audio::Normalisation::Kind::Loudness) {
            out.value(normalisation.ceiling);
        } else {
            out.null();
        }
        out.key("range");
        if (range) {
            out.beginObject().field("from", range->first).field("to", range->second).endObject();
        } else {
            out.null();
        }
        out.key("files").beginArray();
        for (const audio::ExportFile& file : files) {
            if (file.path.empty()) {
                continue;
            }
            out.beginObject().field("path", files::utf8(file.path)).key("track");
            if (file.track) {
                out.value(*file.track);
            } else {
                out.null();
            }
            out.field("name", file.name)
                .field("frames", file.rendered.frames)
                .field("peak", file.rendered.peak)
                .field("rms", file.rendered.rms)
                .key("loudness");
            if (file.rendered.loudness) {
                out.value(*file.rendered.loudness);
            } else {
                out.null();
            }
            out.field("truePeak", file.rendered.truePeak)
                .field("gain", file.rendered.gain)
                .endObject();
        }
        out.endArray();
        writePath(out, "soundFont", options.soundFont);
        out.key("sfz");
        writeSfz(out, *sfz);
        out.field("sampleRate", options.sampleRate)
            .field("channels", 2)
            .field("frames", frames)
            .field("seconds", seconds)
            .field("peak", peak)
            .field("rms", rms)
            .key("loudness");
        if (loudness) {
            out.value(*loudness);
        } else {
            out.null();
        }
        out.field("truePeak", truePeak).key("tracks").beginArray();
        for (std::size_t t = 0; t < timbres.size(); ++t) {
            out.beginObject()
                .field("track", t)
                .field("name", song->track(t).name())
                .field("timbre", audio::timbreName(timbres[t]))
                .field("sound", sounds[t]);
            // Only what is not as it should be.
            const audio::SoundChoice sound = (*bank)->choose(song->track(t).instrument());
            if (sound.reason != audio::SoundReason::Own) {
                out.field("reason", audio::soundReasonName(sound.reason));
            }
            if (!sound.detail.empty()) {
                out.field("detail", sound.detail);
            }
            if (sound.missingSamples > 0) {
                out.field("missingSamples", sound.missingSamples);
            }
            if (const auto found = clips.find(t); found != clips.end()) {
                out.key("rigClips")
                    .beginObject()
                    .field("input", found->second.input)
                    .field("blocks", found->second.blocks)
                    .field("captures", found->second.captures)
                    .endObject();
            }
            out.endObject();
        }
        out.endArray().field("eventCount", eventCount);
        if (options.events) {
            const std::vector<bool> unisons = unisonTracks(sequence);
            out.key("events").beginArray();
            for (const audio::LoggedEvent& event : log) {
                out.beginObject()
                    .field("frame", event.frame)
                    .field("kind", kindName(event.kind))
                    .field("track", event.track);
                writeEventKey(out, unisons, event);
                writeEvent(out, event);
                out.endObject();
            }
            out.endArray();
        }
        writePractice(out, sequence);
        if (recording) {
            writeRecordingJson(out, *recording);
        }
        out.endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    std::cout << std::format("rendered {:.3f} s ({} frames @ {} Hz, stereo), peak {:.4f}, "
                             "rms {:.4f}, {} events\n",
                             seconds, frames, options.sampleRate, peak, rms, eventCount);
    for (std::size_t t = 0; t < sounds.size(); ++t) {
        std::cout << std::format("  track {} {}: {}{}\n", t + 1, song->track(t).name(), sounds[t],
                                 soundNote((*bank)->choose(song->track(t).instrument())));
        if (const auto found = clips.find(t); found != clips.end()) {
            std::cout << std::format("    rig clips: {} at its input, {} before its captures\n",
                                     found->second.input, found->second.captures);
        }
    }
    if (range) {
        std::cout << std::format("  from {:.3f} s to {:.3f} s\n", range->first, range->second);
    }
    if (options.noMaster) {
        std::cout << "  without the master's chain\n";
    }
    if (loudness && std::isfinite(*loudness) && truePeak > 0.0f) {
        // As written, after any gain (ADR-0348).
        std::cout << std::format("  loudness {:.1f} LUFS, true peak {:.1f} dBTP\n", *loudness,
                                 20.0 * std::log10(static_cast<double>(truePeak)));
    }
    if (normalisation.kind != audio::Normalisation::Kind::Off && written.report.mix) {
        // The mix's, which the stems take their gain from.
        const audio::RenderedAudio& normalised = *written.report.mix;
        std::cout << std::format("  normalized to {} {:.1f} {}: gain {:+.2f} dB", options.normalize,
                                 normalisation.target,
                                 normalisation.kind == audio::Normalisation::Kind::Peak ? "dBFS"
                                                                                        : "LUFS",
                                 20.0 * std::log10(normalised.gain));
        if (normalised.loudness) {
            std::cout << std::format(", {:.1f} LUFS", *normalised.loudness);
        }
        std::cout << '\n';
    }
    if (options.practice.speed != 100) {
        std::cout << std::format("  at {} % speed\n", options.practice.speed);
    }
    if (sequence.metronome()) {
        std::cout << std::format("  metronome on track {}\n", sequence.metronomeTrack() + 1);
    }
    if (recording) {
        std::cout << std::format("  recording: {} (volume {:.2f}, A4 {:.1f} Hz{})\n",
                                 recording->displayPath, recording->volume,
                                 recording->referenceA4Hz, recording->muted ? ", muted" : "");
    }
    for (const audio::ExportFile& file : files) {
        if (!file.path.empty()) {
            std::cout << std::format("wrote {}\n", files::utf8(file.path));
        }
    }
    if (options.events) {
        const std::vector<bool> unisons = unisonTracks(sequence);
        for (const audio::LoggedEvent& event : log) {
            std::cout << std::format("{:10} {:3}  track {}  key {:3}", event.frame,
                                     kindName(event.kind), event.track, event.note.key);
            printAfterKey(unisons, event);
        }
    }
    return kExitOk;
}

// The loop playback goes round: --loop FROM TO as given, or the song's loop
// named by --loop-named, where `sequence` plays it (ADR-0197); none without
// either.
using LoopSpan = std::optional<std::pair<double, double>>;
std::expected<LoopSpan, Failure> chosenLoop(const core::Song& song, const audio::Sequence& sequence,
                                            const std::vector<double>& seconds,
                                            const std::string& name) {
    if (name.empty()) {
        return seconds.size() == 2 ? LoopSpan(std::pair{seconds[0], seconds[1]}) : LoopSpan();
    }
    const std::vector<core::NamedLoop>& loops = song.loops();
    const auto found = std::ranges::find(loops, name, &core::NamedLoop::name);
    if (found == loops.end()) {
        return std::unexpected(noLoopNamed(song, name));
    }
    const auto span = sequence.passage(found->first, found->last);
    if (!span) {
        return std::unexpected(
            Failure{.message = std::format("the loop \"{}\" is never played", name)});
    }
    return LoopSpan(*span);
}

struct PlayOptions {
    std::string file;
    double from = 0.0;
    double seconds = 0.0; // 0: to the end, or twice round the loop
    PracticeOptions practice;
    bool countIn = false;
    std::vector<double> loop; // from, to
    std::string loopNamed;    // a loop of the song's, by name
    std::string soundFont;
    bool autoGp = false;
    std::vector<std::string> sfz;
    std::string device;
    RecordingCliOptions recording;
};

int runPlay(bool json, const PlayOptions& options) {
    if (options.loop.size() == 2 && options.loop[1] <= options.loop[0]) {
        return usageError("--loop needs its start before its end");
    }
    const auto song = openSong(options.file);
    if (!song) {
        return fail(song.error());
    }
    const auto sfz = sfzChoices(options.sfz);
    if (!sfz) {
        return usageError(sfz.error());
    }
    audio::BankLoader loader;
    auto bank = soundBankFrom(loader, options.soundFont, *sfz);
    if (!bank) {
        return fail(bank.error());
    }
    const audio::Sequence sequence(*song, options.practice.sequence());
    const auto loop = chosenLoop(*song, sequence, options.loop, options.loopNamed);
    if (!loop) {
        return fail(loop.error());
    }
    const bool looping = loop->has_value();
    if (options.autoGp) {
        *bank = audio::resolveGpSounds(*song, audio::scanLibraries(audio::libraryRoots()), *bank,
                                       loader)
                    .bank;
    }
    auto resolvedRecording = resolveRecording(options.file, *song, options.recording);
    if (!resolvedRecording) {
        return failResolve(resolvedRecording.error());
    }
    std::optional<ResolvedRecording> recording = std::move(*resolvedRecording);
    audio::SystemAudio system;
    if (auto opened = system.open(audio::parseOutputDeviceChoice(options.device)); !opened) {
        return fail(opened.error());
    }
    std::shared_ptr<audio::RecordingStream> recordingStream;
    if (recording) {
        auto reader = audio::openRecordingStream(recording->path);
        if (!reader) {
            return fail(reader.error());
        }
        recordingStream = std::make_shared<audio::RecordingStream>(std::move(*reader));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        while (!recordingStream->ready() && !recordingStream->hasError() &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (recordingStream->hasError()) {
            return fail(recordingStream->error().value_or("recording stream failed"));
        }
    }
    audio::Player player(system.sampleRate());
    player.setSoundBank(*bank);
    player.setCaptureSource(audio::namCaptures());
    player.load(*song, sequence);
    if (recording && recordingStream) {
        audio::RecordingSyncMap syncMap(*song, recording->syncPoints, recording->referenceA4Hz);
        player.setRecording(recordingStream, std::move(syncMap), recording->volume,
                            recording->muted, recording->referenceA4Hz);
    }
    player.seek(options.from);
    const double from = player.position();
    if (looping) {
        player.setLoop((*loop)->first, (*loop)->second);
    }
    const audio::CountIn countIn = options.countIn ? sequence.countInAt(from) : audio::CountIn{};
    system.markPlayRequested();
    player.play(countIn);
    system.setSource(&player);

    // Without --seconds: to the end, or into the loop and twice round it.
    using namespace std::chrono_literals;
    const double loopFrom = looping ? std::clamp((*loop)->first, 0.0, sequence.duration()) : 0.0;
    const double loopTo = looping ? std::clamp((*loop)->second, 0.0, sequence.duration()) : 0.0;
    const bool inLoop = looping && from < loopTo;
    const double length = options.seconds > 0.0 ? options.seconds
                          : inLoop ? std::max(0.0, loopFrom - from) + (2.0 * (loopTo - loopFrom))
                                   : sequence.duration() - from;
    const double counting = countIn.clicks * countIn.interval;
    const auto started = std::chrono::steady_clock::now();
    const auto elapsed = [&] {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    };
    bool moved = false;
    while (player.isPlaying() && elapsed() < counting + length + 2.0) {
        moved = moved || player.position() != from;
        if (inLoop ? elapsed() >= counting + length : player.position() >= from + length) {
            break;
        }
        std::this_thread::sleep_for(20ms);
    }
    const bool finished = inLoop ? moved && elapsed() >= counting + length
                                 : player.position() >= from + length - 0.05;
    player.pause();
    if (recordingStream && recordingStream->hasError()) {
        return fail(recordingStream->error().value_or("recording stream failed"));
    }
    std::this_thread::sleep_for(500ms); // let the last notes ring out
    const double to = player.position();
    system.setSource(nullptr);

    const PlayReport report{
        .file = options.file,
        .device = system.deviceDescription(),
        .from = from,
        .to = to,
        .finished = finished,
        .speed = sequence.speed(),
        .metronome = sequence.metronome(),
        .countIn = countIn,
        .loop = looping ? std::optional{std::pair{loopFrom, loopTo}} : std::nullopt,
        .blocks = system.blockTiming(),
        .firstSample = system.firstSampleTiming(),
        .recording = recording ? std::optional{RecordingReport{
                                     .path = recording->displayPath,
                                     .volume = recording->volume,
                                     .muted = recording->muted,
                                     .referenceA4Hz = recording->referenceA4Hz,
                                     .syncPoints = recording->syncPoints.size(),
                                 }}
                               : std::nullopt,
    };
    if (recordingStream && recordingStream->hasError()) {
        return fail(recordingStream->error().value_or("recording stream failed"));
    }
    std::cout << (json ? playReportJson(report) + '\n' : playReportText(report));
    return finished ? kExitOk
                    : fail("playback did not finish; the audio callback may not be running");
}

struct TrainerOptions {
    std::string file;
    std::vector<double> loop;         // from, to: seconds at the first pass's speed
    std::string loopNamed;            // or a loop of the song's, by name
    std::vector<int> speeds{50, 100}; // from, to: percent
    int step = 5;                     // percent
    int every = 1;                    // passes at each speed
    std::uint64_t passes = 0;         // 0: up to the first pass at the last speed, that one too
    bool metronome = false;
    RecordingCliOptions recording;
};

// A pass of the loop as the trainer played it.
struct TrainerPass {
    int speed = 100;   // percent
    double from = 0.0; // the loop, in seconds of the song played at that speed
    double to = 0.0;
    bool handedOver = false; // it started in a song handed over for it
    double played = 0.0;     // seconds rendered from its start to its end
    float peak = 0.0f;
};

// The speed trainer (ADR-0195) on a player rendered block by block as an
// audio device would, with no device: the song of each pass at another speed
// is handed over while the pass before plays, by the same TrainerSession the
// app drives (ADR-0404), and the player takes it as playback goes back to A.
int runTrainer(bool json, const TrainerOptions& options) {
    if (options.loop.empty() == options.loopNamed.empty()) {
        return usageError("trainer needs --loop or --loop-named");
    }
    if (options.loop.size() == 2 && options.loop[1] <= options.loop[0]) {
        return usageError("--loop needs its start before its end");
    }
    const audio::SpeedTrainer trainer{.from = options.speeds[0],
                                      .to = options.speeds[1],
                                      .step = options.step,
                                      .every = options.every};
    auto opened = openSong(options.file);
    if (!opened) {
        return fail(opened.error());
    }
    const auto songPtr = std::make_shared<const core::Song>(std::move(*opened));
    const core::Song& song = *songPtr;
    const std::uint64_t passes =
        options.passes > 0 ? options.passes : audio::trainerLength(trainer) + 1;
    constexpr double kRate = audio::kDefaultSampleRate;
    constexpr std::size_t kBlock = 512;
    const auto sequenceAt = [&](int percent) {
        return std::make_shared<const audio::Sequence>(
            song, audio::SequenceOptions{.speed = percent / 100.0, .metronome = options.metronome});
    };

    TrainerPass pass{.speed = audio::trainerSpeed(trainer, 0)};
    auto sequence = sequenceAt(pass.speed);
    const auto loop = chosenLoop(song, *sequence, options.loop, options.loopNamed);
    if (!loop) {
        return fail(loop.error());
    }
    pass.from = std::clamp((*loop)->first, 0.0, sequence->duration());
    pass.to = std::clamp((*loop)->second, 0.0, sequence->duration());
    if (pass.to - pass.from < 0.1) {
        return usageError("--loop must hold a tenth of a second of the song at least");
    }
    auto resolvedRecording = resolveRecording(options.file, song, options.recording);
    if (!resolvedRecording) {
        return failResolve(resolvedRecording.error());
    }
    std::optional<ResolvedRecording> recording = std::move(*resolvedRecording);
    std::shared_ptr<audio::RecordingStream> recordingStream;
    const auto waitRecordingReady = [&] {
        if (!recordingStream) {
            return;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!recordingStream->ready() && !recordingStream->hasError() &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    if (recording) {
        auto reader = audio::openRecordingStream(recording->path);
        if (!reader) {
            return fail(reader.error());
        }
        recordingStream = std::make_shared<audio::RecordingStream>(std::move(*reader));
        waitRecordingReady();
        if (recordingStream->hasError()) {
            return fail(recordingStream->error().value_or("recording stream failed"));
        }
    }
    audio::Player player(kRate, kBlock);
    player.load(song, *sequence);
    if (recording && recordingStream) {
        audio::RecordingSyncMap syncMap(song, recording->syncPoints, recording->referenceA4Hz);
        player.setRecording(recordingStream, std::move(syncMap), recording->volume,
                            recording->muted, recording->referenceA4Hz);
    }
    player.setLoop(pass.from, pass.to);
    player.seek(pass.from);
    player.play();

    // The session hands the next pass's song over when it plays at another
    // speed, its loop the same place in the music. Made inline here, as soon
    // as it is asked for.
    const auto source = [&] {
        return audio::TrainerSession::Source{
            .loaded = sequence, .song = songPtr, .from = pass.from, .to = pass.to};
    };
    audio::TrainerSession session(
        player, trainer,
        [&session](audio::TrainerSession::Request request) {
            session.prepared(request.make(), request.source);
        },
        [] {});
    const auto handOver = [&] {
        player.tidy();
        session.prepareNext(source());
    };

    std::vector<TrainerPass> played;
    played.reserve(static_cast<std::size_t>(std::min<std::uint64_t>(passes, 4096)));
    std::vector<float> left(kBlock);
    std::vector<float> right(kBlock);
    std::uint64_t ended = player.loopPasses(); // the passes ended before this one
    // The first block takes the song and the seek: the pass starts at A. The
    // recording's stream serves the seeks blocks post (the start, each loop
    // wrap) on its own; rendering faster than a device, this waits for it.
    player.render(left, right);
    waitRecordingReady();
    double position = player.position();
    pass.played = position - pass.from;
    pass.peak = audio::peakLevel(left);
    handOver();
    while (player.isPlaying()) {
        player.render(left, right);
        waitRecordingReady();
        const double now = player.position();
        if (player.loopPasses() == ended) {
            pass.played += now - position;
            pass.peak = std::max(pass.peak, audio::peakLevel(left));
            position = now;
            continue;
        }
        // The pass ended inside this block; the next one started there.
        const auto split = std::min(kBlock, static_cast<std::size_t>(std::max(
                                                0.0, std::round((pass.to - position) * kRate))));
        pass.played += pass.to - position;
        pass.peak = std::max(pass.peak, audio::peakLevel(std::span(left).first(split)));
        played.push_back(pass);
        if (played.size() == passes) {
            break;
        }
        if (const auto taken = session.takeHandedOver()) {
            sequence = taken->sequence;
            pass = {
                .speed = taken->speed, .from = taken->from, .to = taken->to, .handedOver = true};
        } else {
            pass.handedOver = false;
        }
        pass.played = now - pass.from;
        pass.peak = audio::peakLevel(std::span(left).subspan(split));
        position = now;
        handOver();
        ended = player.loopPasses();
    }
    player.pause();
    if (recordingStream && recordingStream->hasError()) {
        return fail(recordingStream->error().value_or("recording stream failed"));
    }

    float peak = 0.0f;
    double seconds = 0.0;
    for (const TrainerPass& done : played) {
        peak = std::max(peak, done.peak);
        seconds += done.played;
    }
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("file", options.file)
            .key("trainer")
            .beginObject()
            .field("from", trainer.from)
            .field("to", trainer.to)
            .field("step", trainer.step)
            .field("every", trainer.every)
            .field("length", audio::trainerLength(trainer))
            .endObject()
            .field("metronome", options.metronome)
            .field("sampleRate", kRate)
            .field("seconds", seconds)
            .field("peak", peak);
        if (recording) {
            writeRecordingJson(out, *recording);
        }
        out.key("passes").beginArray();
        for (std::size_t i = 0; i < played.size(); ++i) {
            const TrainerPass& done = played[i];
            out.beginObject()
                .field("pass", i + 1)
                .field("speed", done.speed)
                .field("from", done.from)
                .field("to", done.to)
                .field("handedOver", done.handedOver)
                .field("played", done.played)
                .field("peak", done.peak)
                .endObject();
        }
        out.endArray().endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    std::cout << std::format(
        "trainer {} % to {} %, {} % every {} pass(es), {} passes in {:.3f} s\n", trainer.from,
        trainer.to, trainer.step, trainer.every, played.size(), seconds);
    if (recording) {
        std::cout << std::format("  recording: {} (volume {:.2f}, A4 {:.1f} Hz{})\n",
                                 recording->displayPath, recording->volume,
                                 recording->referenceA4Hz, recording->muted ? ", muted" : "");
    }
    for (std::size_t i = 0; i < played.size(); ++i) {
        const TrainerPass& done = played[i];
        std::cout << std::format("pass {:3}  {:3} %  loop {:.3f} to {:.3f} s, played {:.3f} s{}\n",
                                 i + 1, done.speed, done.from, done.to, done.played,
                                 done.handedOver ? ", handed over" : "");
    }
    return kExitOk;
}

struct SoundFontOptions {
    std::string file;
};

struct LibraryOptions {
    bool only = false;
    std::vector<std::string> folders;
};

int runLibraries(bool json, const LibraryOptions& options) {
    auto roots = options.only ? std::vector<std::filesystem::path>{} : audio::libraryRoots();
    for (const auto& folder : options.folders) {
        roots.push_back(files::pathFromUtf8(folder));
    }
    const auto scan = audio::scanLibraries(roots);
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("unavailable", scan.unavailable)
            .field("truncated", scan.truncated)
            .key("sets")
            .beginArray();
        for (const auto& set : scan.sets) {
            out.value(files::utf8(set));
        }
        out.endArray().key("entries").beginArray();
        for (const auto& entry : scan.entries) {
            out.beginObject()
                .field("format", entry.format)
                .field("file", files::utf8(entry.path))
                .field("discoveryOnly", false)
                .field("sameName", entry.sameName)
                .field("installedVersion", entry.version)
                .endObject();
        }
        out.endArray().endObject();
        std::cout << out.text() << '\n';
    } else {
        for (const auto& entry : scan.entries) {
            std::cout << entry.format << '\t' << files::utf8(entry.path) << '\n';
        }
        std::cout << std::format("{} candidates, {} sets, {} unavailable{}\n", scan.entries.size(),
                                 scan.sets.size(), scan.unavailable,
                                 scan.truncated ? " (partial scan)" : "");
    }
    return kExitOk;
}

int runSoundFont(bool json, const SoundFontOptions& options) {
    const auto font = audio::SoundFont::open(options.file);
    if (!font) {
        return fail(font.error());
    }
    const auto& presets = (*font)->presets();
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("file", options.file)
            .field("presetCount", presets.size())
            .key("presets")
            .beginArray();
        for (const audio::SoundFontPreset& preset : presets) {
            out.beginObject()
                .field("bank", preset.bank)
                .field("program", preset.program)
                .field("name", preset.name)
                .endObject();
        }
        out.endArray().endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    std::cout << std::format("{}: {} presets\n", options.file, presets.size());
    for (const audio::SoundFontPreset& preset : presets) {
        std::cout << std::format("  {:3}:{:3}  {}\n", preset.bank, preset.program, preset.name);
    }
    return kExitOk;
}

struct SfzOptions {
    std::string file;
    bool noSamples = false; ///< the text only: regions and opcodes, no sample read
};

// A JSON array of strings.
void writeStrings(JsonWriter& json, std::string_view name, const std::vector<std::string>& values) {
    json.key(name).beginArray();
    for (const std::string& value : values) {
        json.value(value);
    }
    json.endArray();
}

// How much of an instrument plays as written (ADR-0473): its regions, those
// played whole, each opcode not played with the regions it reaches, and each
// left out on purpose with why.
void writeCounts(JsonWriter& json, std::string_view key,
                 const std::vector<audio::SfzOpcodeCount>& counts) {
    json.key(key).beginArray();
    for (const audio::SfzOpcodeCount& opcode : counts) {
        json.beginObject()
            .field("opcode", opcode.opcode)
            .field("regions", opcode.regions)
            .endObject();
    }
    json.endArray();
}

void writeCoverage(JsonWriter& json, const audio::SfzCoverage& coverage) {
    json.beginObject()
        .field("regions", coverage.regions)
        .field("playedWhole", coverage.playedWhole);
    writeCounts(json, "notPlayed", coverage.notPlayed);
    writeCounts(json, "idle", coverage.idle);
    json.key("ignored").beginArray();
    for (const audio::SfzIgnoredOpcode& opcode : coverage.ignored) {
        json.beginObject().field("opcode", opcode.opcode).field("why", opcode.why).endObject();
    }
    json.endArray().endObject();
}

// One line of opcode kinds with the regions each reaches, when there are any.
void printCounts(std::string_view label, const std::vector<audio::SfzOpcodeCount>& counts) {
    if (counts.empty()) {
        return;
    }
    std::cout << "  " << label << " (regions):";
    for (const audio::SfzOpcodeCount& opcode : counts) {
        std::cout << std::format(" {} ({})", opcode.opcode, opcode.regions);
    }
    std::cout << '\n';
}

// The techniques an SFZ library can play itself, and its legato, with its
// control for each.
std::vector<std::pair<std::string_view, const audio::SfzTechnique*>>
techniquesOf(const audio::SfzBank& bank) {
    const audio::SfzTechniques& techniques = bank.techniques();
    std::vector<std::pair<std::string_view, const audio::SfzTechnique*>> named;
    for (std::size_t i = 0; i < core::kTechniqueCount; ++i) {
        const auto technique = static_cast<core::Technique>(i);
        named.emplace_back(core::nameOf(technique), &techniques.of(technique));
    }
    named.emplace_back("legato", &techniques.legato);
    return named;
}

// {"plain": {"keyswitch" or "cc": N, "label": ...} or null, ...}
void writeTechniques(JsonWriter& json, const audio::SfzBank& bank) {
    json.beginObject();
    for (const auto& [name, technique] : techniquesOf(bank)) {
        json.key(name);
        if (!technique->found()) {
            json.null();
        } else if (technique->keyswitch >= 0) {
            json.beginObject()
                .field("keyswitch", technique->keyswitch)
                .field("label", technique->label)
                .endObject();
        } else {
            json.beginObject()
                .field("cc", technique->cc)
                .field("label", technique->label)
                .endObject();
        }
    }
    json.endObject();
}

// An instrument's text without its samples: what it writes and how much of it
// Ghostnote plays (ADR-0473), quick enough to sweep a folder of libraries.
int runSfzText(bool json, const SfzOptions& options) {
    const std::filesystem::path path = files::pathFromUtf8(options.file);
    const auto program = audio::readSfz(path);
    if (!program) {
        return fail(program.error());
    }
    const std::string name = files::utf8(path.stem());
    const audio::SfzCoverage& coverage = program->coverage;
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("file", options.file)
            .field("name", name)
            .field("regions", program->regions.size())
            .key("asWritten");
        writeCoverage(out, coverage);
        writeStrings(out, "skippedHeaders", program->skippedHeaders);
        out.endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    std::cout << std::format("{}: {} of {} regions played as written\n", name, coverage.playedWhole,
                             coverage.regions);
    printCounts("opcodes not played", coverage.notPlayed);
    printCounts("idle at the standing controller values", coverage.idle);
    return kExitOk;
}

int runSfz(bool json, const SfzOptions& options) {
    if (options.noSamples) {
        return runSfzText(json, options);
    }
    audio::BankLoader loader;
    const auto started = std::chrono::steady_clock::now();
    const auto bank = audio::openSampleBank(files::pathFromUtf8(options.file), loader);
    if (!bank) {
        return fail(bank.error());
    }
    const double loadSeconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    const audio::SfzProgram& program = (*bank)->program();
    int lowest = core::kMidiMax;
    int highest = 0;
    for (const audio::SfzRegion& region : program.regions) {
        lowest = std::min(lowest, region.loKey);
        highest = std::max(highest, region.hiKey);
    }
    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("file", options.file)
            .field("name", (*bank)->name())
            .field("regions", program.regions.size())
            .field("samples", (*bank)->sampleCount())
            .field("sampleBytes", (*bank)->sampleBytes())
            .field("lowestKey", lowest)
            .field("highestKey", highest);
        if (audio::isGpBank(files::pathFromUtf8(options.file))) {
            static constexpr std::string_view names[] = {
                "ordinary", "down", "up", "finger", "middle", "slap", "pop", "tap", "harmonic"};
            out.key("attacks").beginArray();
            for (std::size_t n = 0; n < std::size(names); ++n) {
                if (std::ranges::any_of(program.regions, [n](const auto& r) {
                        return static_cast<std::size_t>(r.attack) == n;
                    })) {
                    out.value(names[n]);
                }
            }
            out.endArray();
        }
        writeStrings(out, "missingSamples", (*bank)->missingSamples());
        out.key("asWritten");
        writeCoverage(out, program.coverage);
        writeStrings(out, "skippedHeaders", program.skippedHeaders);
        out.key("techniques");
        writeTechniques(out, **bank);
        out.field("loadSeconds", loadSeconds).endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    std::cout << std::format("{}: {} regions over keys {} to {}, {} samples ({:.1f} MB) read in "
                             "{:.2f} s\n",
                             (*bank)->name(), program.regions.size(), lowest, highest,
                             (*bank)->sampleCount(),
                             static_cast<double>((*bank)->sampleBytes()) / 1e6, loadSeconds);
    for (const std::string& missing : (*bank)->missingSamples()) {
        std::cout << std::format("  missing sample: {}\n", missing);
    }
    const audio::SfzCoverage& coverage = program.coverage;
    std::cout << std::format("  {} of {} regions played as written\n", coverage.playedWhole,
                             coverage.regions);
    printCounts("opcodes not played", coverage.notPlayed);
    printCounts("idle at the standing controller values", coverage.idle);
    if (!coverage.ignored.empty()) {
        std::cout << "  left out on purpose:";
        for (const audio::SfzIgnoredOpcode& opcode : coverage.ignored) {
            std::cout << ' ' << opcode.opcode;
        }
        std::cout << '\n';
    }
    for (const auto& [name, technique] : techniquesOf(**bank)) {
        if (technique->keyswitch >= 0) {
            std::cout << std::format("  {}: keyswitch {} \"{}\"\n", name, technique->keyswitch,
                                     technique->label);
        } else if (technique->cc >= 0) {
            std::cout << std::format("  {}: controller {} \"{}\"\n", name, technique->cc,
                                     technique->label);
        }
    }
    return kExitOk;
}

struct TuneOptions {
    std::string file;
    double a4Hz = 440.0;
    std::string tuning;
};

// Cents with a sign and one decimal, never "-0.0".
std::string signedCents(double cents) {
    const double rounded = std::round(cents * 10.0) / 10.0;
    return std::format("{:+.1f}", rounded == 0.0 ? 0.0 : rounded);
}

// The tuner's reading of a recording: the median pitch of the windows, half a
// window apart, where the detector hears one clearly.
// The tuner's --tuning: none when empty.
std::expected<std::optional<core::Tuning>, Failure> tunerTuning(const std::string& text) {
    if (text.empty()) {
        return std::nullopt;
    }
    return readTuning(text);
}

int runTune(bool json, const TuneOptions& options) {
    const auto chosen = tunerTuning(options.tuning);
    if (!chosen) {
        return usageError(chosen.error());
    }
    const std::optional<core::Tuning>& tuning = *chosen;
    const auto wav = audio::readAudioFile(options.file);
    if (!wav) {
        return fail(std::format("{}: {}", options.file, wav.error()));
    }
    const double rate = wav->format.sampleRate;
    if (rate <= 2.0 * audio::PitchDetector::kMaxFrequency) {
        return fail(std::format("{}: a sample rate of {} Hz is too low for the tuner", options.file,
                                wav->format.sampleRate));
    }
    const std::vector<float> samples = wav->mono();
    audio::PitchDetector detector(rate);
    const std::size_t window = detector.frameSize();
    std::size_t windows = 0;
    std::vector<audio::PitchEstimate> heard;
    for (std::size_t at = 0; at + window <= samples.size(); at += window / 2) {
        ++windows;
        if (const auto estimate = detector.detect(std::span(samples).subspan(at, window))) {
            heard.push_back(*estimate);
        }
    }
    if (heard.empty()) {
        return fail(std::format("{}: no clear pitch", options.file));
    }
    std::ranges::sort(heard, {}, &audio::PitchEstimate::frequency);
    const std::size_t middle = heard.size() / 2;
    const double frequency = heard.size() % 2 == 1
                                 ? heard[middle].frequency
                                 : (heard[middle - 1].frequency + heard[middle].frequency) / 2.0;
    double clarity = 0.0;
    for (const audio::PitchEstimate& estimate : heard) {
        clarity += estimate.clarity;
    }
    clarity /= static_cast<double>(heard.size());
    const auto reading = audio::tunerReading(frequency, options.a4Hz, tuning);
    if (!reading) {
        return fail(std::format("{}: {} Hz has no note", options.file, frequency));
    }

    if (json) {
        JsonWriter out;
        out.beginObject()
            .field("file", options.file)
            .field("sampleRate", wav->format.sampleRate)
            .field("windows", windows)
            .field("pitched", heard.size())
            .field("a4", options.a4Hz)
            .field("frequency", frequency)
            .field("note", reading->note.toString())
            .field("cents", reading->cents)
            .field("clarity", clarity);
        if (tuning) {
            out.field("tuning", tuning->toString())
                .field("string", reading->string)
                .field("stringPitch", tuning->openString(reading->string).toString())
                .field("stringCents", reading->stringCents);
        }
        out.endObject();
        std::cout << out.text() << '\n';
        return kExitOk;
    }
    std::cout << std::format("{} {} cents ({:.2f} Hz, clarity {:.2f}, {} of {} windows)\n",
                             reading->note.toString(), signedCents(reading->cents), frequency,
                             clarity, heard.size(), windows);
    if (tuning) {
        std::cout << std::format("string {} ({}) {} cents\n", reading->string,
                                 tuning->openString(reading->string).toString(),
                                 signedCents(reading->stringCents));
    }
    return kExitOk;
}

struct ListenOptions {
    double seconds = 5.0;
    double a4Hz = 440.0;
    std::string tuning;
};

// One reading of `listen`: what the tuner shows from `time` seconds on.
void writeReading(JsonWriter& json, double time, const std::optional<audio::TunerReading>& reading,
                  const std::optional<core::Tuning>& tuning) {
    json.beginObject().field("time", time).key("note");
    if (!reading) {
        json.null().endObject();
        return;
    }
    json.string(reading->note.toString())
        .field("cents", reading->cents)
        .field("frequency", reading->frequency);
    if (tuning) {
        json.field("string", reading->string).field("stringCents", reading->stringCents);
    }
    json.endObject();
}

// Listens to the default input for a while and reports each change of the
// tuner's reading as it happens.
int runListen(bool json, const ListenOptions& options) {
    const auto chosen = tunerTuning(options.tuning);
    if (!chosen) {
        return usageError(chosen.error());
    }
    const std::optional<core::Tuning>& tuning = *chosen;
    audio::MicrophoneInput input;
    if (auto opened = input.open(); !opened) {
        return fail(opened.error());
    }
    if (input.sampleRate() <= 2.0 * audio::PitchDetector::kMaxFrequency) {
        return fail(
            std::format("a sample rate of {} Hz is too low for the tuner", input.sampleRate()));
    }
    audio::Tuner tuner(input.sampleRate(), {.a4 = options.a4Hz, .tuning = tuning});
    if (!json) {
        std::cout << std::format("listening on {} for {} s\n", input.deviceDescription(),
                                 options.seconds);
    }
    using namespace std::chrono_literals;
    const auto start = std::chrono::steady_clock::now();
    std::vector<float> block(8192);
    JsonWriter readings;
    readings.beginArray();
    float peak = 0.0f;
    for (;;) {
        std::this_thread::sleep_for(20ms);
        const double time =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        for (std::size_t got = input.read(block); got > 0; got = input.read(block)) {
            if (!tuner.push(std::span(block).first(got))) {
                continue;
            }
            const auto& reading = tuner.reading();
            if (json) {
                writeReading(readings, time, reading, tuning);
            } else if (!reading) {
                std::cout << std::format("{:7.2f} s  -\n", time) << std::flush;
            } else {
                std::cout << std::format("{:7.2f} s  {} {} cents ({:.2f} Hz){}\n", time,
                                         reading->note.toString(), signedCents(reading->cents),
                                         reading->frequency,
                                         tuning
                                             ? std::format(", string {} {} cents", reading->string,
                                                           signedCents(reading->stringCents))
                                             : std::string())
                          << std::flush;
            }
        }
        peak = std::max(peak, input.takePeak());
        if (time >= options.seconds) {
            break;
        }
    }
    if (json) {
        readings.endArray();
        JsonWriter out;
        out.beginObject()
            .field("device", input.deviceDescription())
            .field("sampleRate", input.sampleRate())
            .field("seconds", options.seconds)
            .field("peak", peak)
            .field("dropped", input.dropped())
            .key("readings")
            .raw(readings.text())
            .endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << std::format("peak level {:.3f}\n", peak);
    }
    return kExitOk;
}

} // namespace

void addAudioCommands(CLI::App& app, Context& context) {
    auto sequenced = std::make_shared<SequenceOptions>();
    auto* sequence = app.add_subcommand(
        "sequence", "Play a song through the sequencer without sound: the measures in play order "
                    "(repeats unrolled), its notes and note events, in seconds");
    declareWhenCalled(*sequence, [sequence, sequenced] {
        addSongFile(*sequence, sequenced->file);
        sequence->add_flag("--notes", sequenced->notes,
                           "List the notes as played, with where each is written");
        sequence->add_flag("--events", sequenced->events, "List the note events for a synthesizer");
        addPracticeOptions(*sequence, sequenced->practice);
        sequence->add_option("--count-in-at", sequenced->countInAt,
                             "Show the count-in for playback from this many seconds");
    });
    sequence->callback(
        [&context, sequenced] { context.exitCode = runSequence(context.json, *sequenced); });

    auto rendering = std::make_shared<RenderAudioOptions>();
    auto* renderAudio = app.add_subcommand(
        "render-audio", "Measure a song offline or render a mix or stems to audio files");
    declareWhenCalled(*renderAudio, [renderAudio, rendering] {
        renderAudio->add_option("file", rendering->file, "A .ghost file or any file import reads")
            ->required();
        renderAudio->add_option(
            "--out", rendering->out,
            "Output file: WAV, FLAC, MP3 or Ogg Vorbis, as --format says or its "
            "extension (.wav, .flac, .mp3, .ogg) names");
        renderAudio->add_flag("--force", rendering->force, "Replace the files if they exist");
        renderAudio->add_option("--sample-rate", rendering->sampleRate, "Sample rate in Hz")
            ->check(CLI::IsMember({44100, 48000, 88200, 96000}))
            ->capture_default_str();
        renderAudio
            ->add_option("--tail", rendering->tail, "Seconds rendered after the last measure")
            ->check(CLI::Range(0.0, 30.0))
            ->capture_default_str();
        renderAudio->add_option("--soundfont", rendering->soundFont,
                                "Play the tracks with this SoundFont (SF2 or SF3)");
        renderAudio->add_flag("--gp-auto", rendering->autoGp,
                              "Match tracks to permitted local GP banks");
        renderAudio->add_option("--sfz,--gp-bank", rendering->sfz, kSfzHelp)
            ->type_name("[TRACKS=]FILE");
        renderAudio->add_flag("--events", rendering->events,
                              "List the note events dispatched, with their sample frames");
        renderAudio
            ->add_option("--format", rendering->format,
                         "wav16, wav24 (integers, dithered), wav32f (floats), flac16, flac24 "
                         "(lossless, dithered), mp3 or ogg (Vorbis); default: --out's "
                         "extension, else wav16")
            ->check(CLI::IsMember({"wav16", "wav24", "wav32f", "flac16", "flac24", "mp3", "ogg"}));
        renderAudio
            ->add_option("--quality", rendering->quality,
                         "mp3 and ogg: 0 (smallest) to 1 (best); 0.8 for MP3, 0.6 for Vorbis "
                         "by default")
            ->check(CLI::Range(0.0, 1.0));
        renderAudio->add_flag("--no-dither", rendering->noDither,
                              "Round without dither: the same samples always make the same "
                              "file");
        auto* renderMeasures =
            renderAudio
                ->add_option("--measures", rendering->measures,
                             "Only written measures FIRST to LAST (from 1), as they play the "
                             "first time")
                ->expected(2)
                ->type_name("FIRST LAST");
        renderAudio
            ->add_option("--loop-named", rendering->loopNamed,
                         "Only the song's loop of this name, as it plays once")
            ->excludes(renderMeasures);
        renderAudio->add_flag("--stems", rendering->stems,
                              "One file per track heard (mute and solo), named after --out and "
                              "the track");
        renderAudio->add_flag("--no-master", rendering->noMaster,
                              "Leave out the master's chain, the soft limiter: the tracks "
                              "summed and nothing else");
        renderAudio
            ->add_option("--normalize", rendering->normalize,
                         "peak: the largest sample at --target dBFS (-1 by default); loudness: "
                         "--target LUFS (-14 by default), the true peak kept at --ceiling dBTP at "
                         "most. Stems take the mix's gain")
            ->check(CLI::IsMember({"peak", "loudness"}));
        renderAudio
            ->add_option("--target", rendering->target,
                         "The peak in dBFS or loudness in LUFS --normalize aims at")
            ->check(CLI::Range(-70.0, 0.0));
        renderAudio
            ->add_option("--ceiling", rendering->ceiling,
                         "With --normalize loudness: the true peak ceiling in dBTP (-1 by "
                         "default)")
            ->check(CLI::Range(-24.0, 0.0));
        renderAudio
            ->add_option("--audition", rendering->audition,
                         "A rig on a track throughout, as the window hears it: the track "
                         "from 0, and builtin:NAME or a rig file")
            ->expected(2)
            ->type_name("TRACK RIG");
        renderAudio->add_option("--audition-snapshot", rendering->auditionSnapshot,
                                "With --audition: the rig's snapshot slot");
        addPracticeOptions(*renderAudio, rendering->practice);
        addRecordingOptions(*renderAudio, rendering->recording);
    });
    renderAudio->callback(
        [&context, rendering] { context.exitCode = runRenderAudio(context.json, *rendering); });

    auto playing = std::make_shared<PlayOptions>();
    auto* playCommand = app.add_subcommand(
        "play", "Play a song through the built-in synthesizer or a SoundFont on an output device");
    declareWhenCalled(*playCommand, [playCommand, playing] {
        addSongFile(*playCommand, playing->file);
        playCommand->add_option("--from", playing->from, "Start this many seconds into the song")
            ->check(CLI::NonNegativeNumber)
            ->capture_default_str();
        playCommand->add_option("--seconds", playing->seconds, "Stop after this many seconds")
            ->check(CLI::NonNegativeNumber);
        addPracticeOptions(*playCommand, playing->practice);
        playCommand->add_flag("--count-in", playing->countIn,
                              "Click one measure of beats before playback starts");
        playCommand->add_option("--soundfont", playing->soundFont,
                                "Play the tracks with this SoundFont (SF2 or SF3)");
        playCommand->add_flag("--gp-auto", playing->autoGp,
                              "Match tracks to permitted local GP banks");
        playCommand->add_option("--sfz,--gp-bank", playing->sfz, kSfzHelp)
            ->type_name("[TRACKS=]FILE");
        auto* playLoop =
            playCommand->add_option("--loop", playing->loop, "Loop from FROM to TO seconds")
                ->expected(2)
                ->type_name("FROM TO");
        playCommand
            ->add_option("--loop-named", playing->loopNamed,
                         "Loop the song's loop of this name, from the first time it plays")
            ->excludes(playLoop);
        playCommand->add_option("--device", playing->device, kDeviceHelp);
        addRecordingOptions(*playCommand, playing->recording);
    });
    playCommand->callback(
        [&context, playing] { context.exitCode = runPlay(context.json, *playing); });

    auto training = std::make_shared<TrainerOptions>();
    auto* trainerCommand = app.add_subcommand(
        "trainer", "Play a loop pass after pass with the speed trainer, with no device: each "
                   "pass at the speed the trainer gives it, and what each pass played");
    declareWhenCalled(*trainerCommand, [trainerCommand, training] {
        addSongFile(*trainerCommand, training->file);
        auto* trainerLoop =
            trainerCommand
                ->add_option("--loop", training->loop,
                             "Loop from FROM to TO seconds of the song at the first pass's speed")
                ->expected(2)
                ->type_name("FROM TO");
        trainerCommand
            ->add_option("--loop-named", training->loopNamed,
                         "Or loop the song's loop of this name, from the first time it plays")
            ->excludes(trainerLoop);
        trainerCommand
            ->add_option(
                "--speeds", training->speeds,
                "The speed of the first pass and the one the trainer steps towards, in percent")
            ->expected(2)
            ->type_name("FROM TO")
            ->check(CLI::Range(25, 200))
            ->capture_default_str();
        trainerCommand->add_option("--step", training->step, "How far each change goes, in percent")
            ->check(CLI::Range(1, 175))
            ->capture_default_str();
        trainerCommand->add_option("--every", training->every, "Passes played at each speed")
            ->check(CLI::Range(1, 100))
            ->capture_default_str();
        trainerCommand
            ->add_option(
                "--passes", training->passes,
                "Passes to play (default: up to the first at the last speed, that one too)")
            ->check(CLI::Range(1, 1000));
        trainerCommand->add_flag("--metronome", training->metronome,
                                 "Click every beat, on a track after the song's last");
        addRecordingOptions(*trainerCommand, training->recording);
    });
    trainerCommand->callback(
        [&context, training] { context.exitCode = runTrainer(context.json, *training); });

    auto libraries = std::make_shared<LibraryOptions>();
    auto* scan = app.add_subcommand("sound-libraries", "Find local sound banks");
    declareWhenCalled(*scan, [scan, libraries] {
        scan->add_flag("--only", libraries->only, "Skip default installation folders");
        scan->add_option("folders", libraries->folders, "Additional library folders");
    });
    scan->callback(
        [&context, libraries] { context.exitCode = runLibraries(context.json, *libraries); });

    auto font = std::make_shared<SoundFontOptions>();
    auto* soundFont =
        app.add_subcommand("soundfont", "List the presets of a SoundFont (SF2 or SF3)");
    declareWhenCalled(*soundFont, [soundFont, font] {
        soundFont->add_option("file", font->file, "An .sf2 or .sf3 file")->required();
    });
    soundFont->callback([&context, font] { context.exitCode = runSoundFont(context.json, *font); });

    auto sfz = std::make_shared<SfzOptions>();
    auto* sfzCommand = app.add_subcommand("sfz", "Read a local SFZ or GP bank");
    declareWhenCalled(*sfzCommand, [sfzCommand, sfz] {
        sfzCommand->add_option("file", sfz->file, "An .sfz or licensed .gp7bank file")->required();
        sfzCommand->add_flag("--no-samples", sfz->noSamples,
                             "Read the text only: its regions and what of it plays, no sample");
    });
    sfzCommand->callback([&context, sfz] { context.exitCode = runSfz(context.json, *sfz); });

    auto render = std::make_shared<RenderOptions>();
    auto* renderTone =
        app.add_subcommand("render-tone", "Render a sine test tone to a 16-bit PCM WAV file");
    declareWhenCalled(*renderTone, [renderTone, render] {
        addToneOptions(*renderTone, render->tone);
        renderTone->add_option("--out", render->out, "Output WAV path")->required();
        renderTone->add_flag("--force", render->force, "Replace the file if it exists");
        renderTone->add_option("--sample-rate", render->sampleRate, "Sample rate in Hz")
            ->check(CLI::IsMember({44100, 48000, 96000}))
            ->capture_default_str();
    });
    renderTone->callback(
        [&context, render] { context.exitCode = runRenderTone(context.json, *render); });

    app.add_subcommand("devices", "List audio output and input devices")->callback([&context] {
        context.exitCode = runDevices(context.json);
    });

    auto play = std::make_shared<DeviceToneOptions>();
    auto* tone = app.add_subcommand("tone", "Play a sine test tone on an output device");
    declareWhenCalled(*tone, [tone, play] {
        addToneOptions(*tone, play->tone);
        tone->add_option("--device", play->device, kDeviceHelp);
        tone->add_option("--buffer", play->buffer, kBufferHelp)->check(CLI::Range(0, 8192));
    });
    tone->callback([&context, play] { context.exitCode = runTone(context.json, *play); });

    auto tuned = std::make_shared<TuneOptions>();
    auto* tune = app.add_subcommand(
        "tune",
        "Detect the pitch of a WAV or FLAC recording, as a tuner would: the nearest note, how many "
        "cents off, and with --tuning the nearest open string");
    declareWhenCalled(*tune, [tune, tuned] {
        tune->add_option("file", tuned->file, "A WAV (PCM or float) or FLAC file, any channels")
            ->required();
        tune->add_option("--a4", tuned->a4Hz, "Reference frequency of A4 in Hz")
            ->check(CLI::Range(400.0, 480.0))
            ->capture_default_str();
        tune->add_option("--tuning", tuned->tuning,
                         "Name the nearest open string of a preset (\"guitar\", \"bass-5\") or of "
                         "open strings (\"D2 A2 D3 G3 B3 E4\")");
    });
    tune->callback([&context, tuned] { context.exitCode = runTune(context.json, *tuned); });

    auto listening = std::make_shared<ListenOptions>();
    auto* listen = app.add_subcommand(
        "listen", "Tune from the default audio input: print each change of the tuner's reading "
                  "(note, cents, and with --tuning the nearest open string) while listening");
    declareWhenCalled(*listen, [listen, listening] {
        listen->add_option("--seconds", listening->seconds, "How long to listen")
            ->check(CLI::Range(0.1, 3600.0))
            ->capture_default_str();
        listen->add_option("--a4", listening->a4Hz, "Reference frequency of A4 in Hz")
            ->check(CLI::Range(400.0, 480.0))
            ->capture_default_str();
        listen->add_option("--tuning", listening->tuning,
                           "Name the nearest open string of a preset or of open strings");
    });
    listen->callback(
        [&context, listening] { context.exitCode = runListen(context.json, *listening); });
}

} // namespace ghostnote::cli

// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/system_audio.hpp>
#include <ghostnote/audio/tone_generator.hpp>

#include "com_apartment.hpp"
#include "tone_request.hpp"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

constexpr float kToneAmplitude = 0.2f;
constexpr double kFadeSeconds = 0.005;
static_assert(std::chrono::steady_clock::is_steady);

/// Audio-thread voice and the source it plays. The callback never allocates,
/// locks or blocks. Device identity is checked before streaming starts.
class ToneCallback final : public juce::AudioIODeviceCallback {
public:
    void request(double frequencyHz, double seconds) noexcept {
        firstSample_.markPlayRequested();
        tone_.request(frequencyHz, seconds);
    }

    void stop() noexcept { stop_.store(true, std::memory_order_release); }

    [[nodiscard]] bool isPlaying() const noexcept { return tone_.isPlaying(); }

    void choose(OutputDeviceChoice choice) {
        const std::scoped_lock lock(deviceMutex_);
        choice_ = std::move(choice);
    }

    [[nodiscard]] double activeRate() const noexcept {
        return activeRate_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] std::string description() const {
        const std::scoped_lock lock(deviceMutex_);
        return activeRate() > 0.0 ? description_ : std::string();
    }

    // Only while the callback is removed from the device.
    void setSource(AudioSource* source) noexcept { source_ = source; }

    void setFormat(double sampleRate, std::size_t blockSize) noexcept {
        timing_.setFormat(sampleRate, blockSize);
    }

    [[nodiscard]] BlockTiming blockTiming() const { return timing_.snapshot(); }
    void resetTiming() noexcept {
        timing_.reset();
        firstSample_.reset();
    }
    void markPlayRequested() noexcept { firstSample_.markPlayRequested(); }
    [[nodiscard]] FirstSampleTiming firstSampleTiming() const { return firstSample_.snapshot(); }

    void
    audioDeviceIOCallbackWithContext(const float* const* /*inputs*/, int /*numInputs*/,
                                     float* const* outputs, int numOutputs, int numSamples,
                                     const juce::AudioIODeviceCallbackContext& /*ctx*/) override {
        if (activeRate() <= 0.0) {
            for (int channel = 0; channel < numOutputs; ++channel) {
                if (outputs[channel] != nullptr) {
                    std::fill_n(outputs[channel], numSamples, 0.0f);
                }
            }
            return;
        }
        const auto started = std::chrono::steady_clock::now();
        const bool waitingForFirstSample = firstSample_.isWaiting();
        bool sawNonZero = false;
        std::size_t firstNonZeroFrame = 0;
        if (const auto request = tone_.take()) {
            generator_ = ToneGenerator(request->frequencyHz, sampleRate_, kToneAmplitude);
            totalFrames_ = std::llround(request->seconds * sampleRate_);
            position_ = 0;
        }
        if (stop_.exchange(false, std::memory_order_acq_rel)) {
            totalFrames_ = std::min(totalFrames_, position_ + fadeFrames_);
        }

        for (int start = 0; start < numSamples;) {
            const int count = std::min(numSamples - start, static_cast<int>(left_.size()));
            renderSource(static_cast<std::size_t>(count));
            for (int i = 0; i < count; ++i) {
                float tone = 0.0f;
                if (position_ < totalFrames_) {
                    tone = generator_.next() * fadeGain(position_, totalFrames_, fadeFrames_);
                    ++position_;
                }
                const auto frame = static_cast<std::size_t>(i);
                const float left = left_[frame] + tone;
                const float right = right_[frame] + tone;
                for (int channel = 0; channel < numOutputs; ++channel) {
                    if (outputs[channel] != nullptr) {
                        const float sample = numOutputs == 1    ? 0.5f * (left + right)
                                             : channel % 2 == 0 ? left
                                                                : right;
                        outputs[channel][start + i] = sample;
                        if (waitingForFirstSample && !sawNonZero && sample != 0.0f) {
                            sawNonZero = true;
                            firstNonZeroFrame = static_cast<std::size_t>(start + i);
                        }
                    }
                }
            }
            start += count;
        }

        if (position_ >= totalFrames_) {
            tone_.finish();
        }
        const bool activeBlock = source_ != nullptr && numSamples > 0 && source_->wasActive();
        if (activeBlock || sawNonZero) {
            const auto finished = std::chrono::steady_clock::now();
            if (sawNonZero) {
                firstSample_.recordFirstSample(firstNonZeroFrame, sampleRate_,
                                               outputLatencyFrames_.load(std::memory_order_relaxed),
                                               finished);
            }
            if (activeBlock) {
                const auto elapsed = finished - started;
                timing_.record(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed),
                               sampleRate_, static_cast<std::size_t>(numSamples));
            }
        } else if (waitingForFirstSample && numSamples > 0) {
            firstSample_.recordSilentBlock(static_cast<std::size_t>(numSamples));
        }
    }

    void audioDeviceAboutToStart(juce::AudioIODevice* device) override {
        const auto type = device->getTypeName().toStdString();
        const auto name = device->getName().toStdString();
        const std::scoped_lock lock(deviceMutex_);
        if (!choice_.accepts(type, name)) {
            // JUCE can choose another route during a hotplug notification.
            // Keep that route silent if a named output was selected.
            audioDeviceStopped();
            return;
        }
        sampleRate_ = device->getCurrentSampleRate();
        outputLatencyFrames_.store(
            static_cast<std::size_t>(std::max(device->getOutputLatencyInSamples(), 0)),
            std::memory_order_relaxed);
        position_ = totalFrames_ = 0;
        timing_.setFormat(sampleRate_, static_cast<std::size_t>(
                                           std::max(device->getCurrentBufferSizeSamples(), 0)));
        fadeFrames_ = std::max<std::int64_t>(1, std::llround(kFadeSeconds * sampleRate_));
        // Before the callbacks start, so the callback itself never allocates.
        const auto frames =
            static_cast<std::size_t>(std::max(device->getCurrentBufferSizeSamples(), 256));
        left_.assign(frames, 0.0f);
        right_.assign(frames, 0.0f);
        description_ = std::format("{} / {} @ {:.0f} Hz, {} samples", type, name, sampleRate_,
                                   device->getCurrentBufferSizeSamples());
        activeRate_.store(sampleRate_, std::memory_order_relaxed);
    }

    void audioDeviceStopped() override {
        activeRate_.store(0.0, std::memory_order_relaxed);
        tone_.deviceStopped();
    }

    void audioDeviceError(const juce::String& /*message*/) override { audioDeviceStopped(); }

private:
    void renderSource(std::size_t frames) noexcept {
        const std::span<float> left(left_.data(), frames);
        const std::span<float> right(right_.data(), frames);
        if (source_ != nullptr) {
            source_->render(left, right);
        } else {
            std::ranges::fill(left, 0.0f);
            std::ranges::fill(right, 0.0f);
        }
    }

    detail::ToneRequest tone_;
    std::atomic<bool> stop_{false};
    std::atomic<double> activeRate_{0.0};
    mutable std::mutex deviceMutex_;
    OutputDeviceChoice choice_;
    std::string description_;

    // Audio-thread state (written in audioDeviceAboutToStart before callbacks start).
    double sampleRate_ = kDefaultSampleRate;
    std::int64_t fadeFrames_ = 240;
    ToneGenerator generator_;
    std::int64_t totalFrames_ = 0;
    std::int64_t position_ = 0;
    AudioSource* source_ = nullptr;
    BlockTimer timing_;
    FirstSampleTracker firstSample_;
    std::atomic<std::size_t> outputLatencyFrames_{0};
    std::vector<float> left_ = std::vector<float>(512, 0.0f);
    std::vector<float> right_ = std::vector<float>(512, 0.0f);
};

// Every output device of every type `types` holds, scanned again so that a
// device plugged in since shows up.
std::vector<OutputDeviceInfo> outputsOf(const juce::OwnedArray<juce::AudioIODeviceType>& types) {
    std::vector<OutputDeviceInfo> devices;
    for (auto* type : types) {
        type->scanForDevices();
        const auto names = type->getDeviceNames(false);
        const auto defaultIndex = type->getDefaultDeviceIndex(false);
        for (int i = 0; i < names.size(); ++i) {
            devices.push_back({.type = type->getTypeName().toStdString(),
                               .name = names[i].toStdString(),
                               .isDefault = i == defaultIndex});
        }
    }
    return devices;
}

std::string describe(const OutputDeviceChoice& device) {
    return device.type.empty() ? device.name : std::format("{} / {}", device.type, device.name);
}

// The type and the name of the device `device` stands for among `types`: the
// first type's default device for the default.
std::optional<std::pair<juce::String, juce::String>>
findOutput(const juce::OwnedArray<juce::AudioIODeviceType>& types,
           const OutputDeviceChoice& device) {
    for (auto* type : types) {
        const auto names = type->getDeviceNames(false);
        if (device.isDefault()) {
            if (!names.isEmpty()) {
                return std::pair{type->getTypeName(),
                                 names[std::max(0, type->getDefaultDeviceIndex(false))]};
            }
        } else if ((device.type.empty() || type->getTypeName() == juce::String(device.type)) &&
                   names.contains(juce::String(device.name))) {
            return std::pair{type->getTypeName(), juce::String(device.name)};
        }
    }
    return std::nullopt;
}

// Windows shares a device at one size of buffer, of 10 ms: a smaller one is
// had through JUCE's low latency type, when the device is there too.
juce::String typeFor(const juce::OwnedArray<juce::AudioIODeviceType>& types,
                     const std::pair<juce::String, juce::String>& found, int bufferFrames) {
    if (bufferFrames <= 0 || bufferFrames > 441 || found.first != "Windows Audio") {
        return found.first;
    }
    for (auto* type : types) {
        if (type->getTypeName() == "Windows Audio (Low Latency Mode)" &&
            type->getDeviceNames(false).contains(found.second)) {
            return type->getTypeName();
        }
    }
    return found.first;
}

} // namespace

std::vector<OutputDeviceInfo> listOutputDevices() {
    const juce::ScopedJuceInitialiser_GUI juceInit;
    juce::AudioDeviceManager manager;
    juce::OwnedArray<juce::AudioIODeviceType> types;
    manager.createAudioDeviceTypes(types);
    return outputsOf(types);
}

struct SystemAudio::Impl {
    // Declaration order is destruction order in reverse: the JUCE runtime must
    // outlive the device manager, and the callback must outlive both.
    juce::ScopedJuceInitialiser_GUI juceInit;
    ToneCallback callback;
    juce::AudioDeviceManager deviceManager;
    OutputDeviceChoice device; // the one open
    bool isOpen = false;
    bool hasCallback = false; // added on the first open, kept across devices
};

SystemAudio::SystemAudio() : impl_(std::make_unique<Impl>()) {}

SystemAudio::~SystemAudio() {
    if (impl_->hasCallback) {
        impl_->deviceManager.removeAudioCallback(&impl_->callback);
    }
    impl_->deviceManager.closeAudioDevice();
}

std::expected<void, std::string> SystemAudio::open(const OutputDeviceChoice& device) {
    if (impl_->isOpen && impl_->device == device && sampleRate() > 0.0) {
        return {};
    }
    detail::letOtherThreadsUseCom();
    auto& manager = impl_->deviceManager;
    impl_->isOpen = false;
    impl_->callback.resetTiming();
    manager.closeAudioDevice();
    const auto& types = manager.getAvailableDeviceTypes();
    auto found = findOutput(types, device);
    if (!found) {
        outputsOf(types); // plugged in since the last scan?
        found = findOutput(types, device);
    }
    if (!found) {
        return std::unexpected(device.isDefault()
                                   ? std::string("no audio output device is available")
                                   : std::format("no output device \"{}\"", describe(device)));
    }
    found->first = typeFor(types, *found, device.bufferFrames);
    // A saved setup names the type and the device; without falling back to
    // the default, a device that does not open leaves none open.
    impl_->callback.choose(device.isDefault() ? OutputDeviceChoice{}
                                              : OutputDeviceChoice{found->first.toStdString(),
                                                                   found->second.toStdString()});
    juce::XmlElement setup("DEVICESETUP");
    setup.setAttribute("deviceType", found->first);
    setup.setAttribute("audioOutputDeviceName", found->second);
    if (device.bufferFrames > 0) {
        setup.setAttribute("audioDeviceBufferSize", device.bufferFrames);
    }
    if (const auto error = manager.initialise(0, 2, &setup, false); error.isNotEmpty()) {
        return std::unexpected(error.toStdString());
    }
    if (manager.getCurrentAudioDevice() == nullptr) {
        return std::unexpected(std::format("the output device \"{} / {}\" did not open",
                                           found->first.toStdString(),
                                           found->second.toStdString()));
    }
    if (!impl_->hasCallback) {
        manager.addAudioCallback(&impl_->callback);
        impl_->hasCallback = true;
    }
    if (sampleRate() <= 0.0) {
        return std::unexpected(std::format("the output device \"{} / {}\" did not start",
                                           found->first.toStdString(),
                                           found->second.toStdString()));
    }
    impl_->device = device;
    impl_->isOpen = true;
    return {};
}

std::vector<OutputDeviceInfo> SystemAudio::outputDevices() {
    detail::letOtherThreadsUseCom();
    return outputsOf(impl_->deviceManager.getAvailableDeviceTypes());
}

std::string SystemAudio::deviceDescription() const {
    return impl_->callback.description();
}

double SystemAudio::sampleRate() const {
    return impl_->callback.activeRate();
}

void SystemAudio::setSource(AudioSource* source) {
    if (impl_->hasCallback) {
        // removeAudioCallback() waits for a callback in progress to finish.
        impl_->deviceManager.removeAudioCallback(&impl_->callback);
    }
    impl_->callback.setSource(source);
    if (impl_->hasCallback) {
        impl_->deviceManager.addAudioCallback(&impl_->callback);
    }
}

void SystemAudio::playTone(double frequencyHz, double seconds) noexcept {
    impl_->callback.request(frequencyHz, seconds);
}

void SystemAudio::stop() noexcept {
    impl_->callback.stop();
}

bool SystemAudio::isPlaying() const noexcept {
    return impl_->callback.isPlaying();
}

BlockTiming SystemAudio::blockTiming() const {
    return impl_->callback.blockTiming();
}

void SystemAudio::resetBlockTiming() noexcept {
    impl_->callback.resetTiming();
    if (auto* device = impl_->deviceManager.getCurrentAudioDevice(); device != nullptr) {
        impl_->callback.setFormat(
            device->getCurrentSampleRate(),
            static_cast<std::size_t>(std::max(device->getCurrentBufferSizeSamples(), 0)));
    }
}

void SystemAudio::markPlayRequested() noexcept {
    impl_->callback.markPlayRequested();
}

FirstSampleTiming SystemAudio::firstSampleTiming() const {
    return impl_->callback.firstSampleTiming();
}

} // namespace ghostnote::audio

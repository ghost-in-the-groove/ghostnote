// SPDX-License-Identifier: AGPL-3.0-or-later
#include "fuzz_harnesses.hpp"

#include <ghostnote/audio/flac_reader.hpp>
#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/chat/acp.hpp>
#include <ghostnote/chat/mcp.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/text_tab.hpp>

#include <algorithm>
#include <expected>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace ghostnote::fuzz {
namespace {

constexpr std::uint8_t kEmptyByte = 0;

[[nodiscard]] std::string_view asText(std::span<const std::uint8_t> bytes) noexcept {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

[[nodiscard]] bool startsWith(std::span<const std::uint8_t> bytes,
                              std::string_view prefix) noexcept {
    return bytes.size() >= prefix.size() &&
           std::equal(prefix.begin(), prefix.end(), bytes.begin(),
                      [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; });
}

[[nodiscard]] bool looksLikeZip(std::span<const std::uint8_t> bytes) noexcept {
    return bytes.size() >= 4 && bytes[0] == 'P' && bytes[1] == 'K' && bytes[2] == 3 &&
           bytes[3] == 4;
}

[[nodiscard]] bool looksLikeGpx(std::span<const std::uint8_t> bytes) noexcept {
    return startsWith(bytes, "BCFZ") || startsWith(bytes, "BCFS");
}

template <typename Fn>
int runGuarded(Fn&& fn) noexcept {
    try {
        fn();
    } catch (const io::FormatError&) {
    } catch (const std::runtime_error&) {
    }
    return 0;
}

} // namespace

std::span<const std::uint8_t> safeSpan(const std::uint8_t* data, std::size_t size) noexcept {
    if (size == 0 || data == nullptr) {
        return {&kEmptyByte, 0};
    }
    return {data, size};
}

std::expected<std::string, std::string> sfzInclude(std::string_view name) {
    if (name == "defs.sfzh") {
        return std::string("#define $KEY c4\n");
    }
    if (name == "region.sfzh") {
        return std::string("<region> sample=*sine key=$KEY\n");
    }
    if (name == "cycle.sfz") {
        return std::string("#include \"cycle.sfz\"\n");
    }
    return std::unexpected(std::string("not found"));
}

int gp35(std::span<const std::uint8_t> bytes) noexcept {
    if (looksLikeZip(bytes) || looksLikeGpx(bytes)) {
        return 0;
    }
    return runGuarded([&] { (void)io::importGuitarPro(bytes, {.threads = 1}); });
}

int gpx(std::span<const std::uint8_t> bytes) noexcept {
    if (!looksLikeGpx(bytes)) {
        return 0;
    }
    return runGuarded([&] { (void)io::importGuitarPro(bytes, {.threads = 1}); });
}

int gp68(std::span<const std::uint8_t> bytes) noexcept {
    if (looksLikeGpx(bytes)) {
        return 0;
    }
    return runGuarded([&] {
        if (looksLikeZip(bytes)) {
            (void)io::importGuitarPro(bytes, {.threads = 1});
        } else {
            (void)io::importGpif(asText(bytes), {.threads = 1});
        }
    });
}

int musicxml(std::span<const std::uint8_t> bytes) noexcept {
    return runGuarded([&] { (void)io::importMusicXmlBytes(bytes, {.threads = 1}); });
}

int midi(std::span<const std::uint8_t> bytes) noexcept {
    return runGuarded([&] { (void)io::importMidi(bytes, {.threads = 1}); });
}

int textTab(std::span<const std::uint8_t> bytes) noexcept {
    return runGuarded([&] { (void)io::importTextTab(asText(bytes)); });
}

int ghost(std::span<const std::uint8_t> bytes) noexcept {
    return runGuarded([&] {
        if (looksLikeZip(bytes)) {
            (void)io::readNative(bytes);
            (void)io::readRigFile(bytes);
        } else {
            (void)io::readSongJson(asText(bytes));
        }
    });
}

int sfz(std::span<const std::uint8_t> bytes) noexcept {
    return runGuarded([&] { (void)audio::parseSfz(asText(bytes), sfzInclude); });
}

int wav(std::span<const std::uint8_t> bytes) noexcept {
    return runGuarded([&] {
        // Described from its header alone, as a cabinet's file is.
        (void)audio::wavInfo(std::as_bytes(bytes));
        if (auto audio = audio::decodeWav(std::as_bytes(bytes))) {
            (void)std::move(*audio).intoMono();
        }
    });
}

int nam(std::span<const std::uint8_t> bytes) noexcept {
    return runGuarded([&] { (void)audio::describeCapture(bytes); });
}

int flac(std::span<const std::uint8_t> bytes) noexcept {
    return runGuarded([&] {
        if (auto audio = audio::decodeFlac(std::as_bytes(bytes))) {
            (void)std::move(*audio).intoMono();
        }
    });
}

int acp(std::span<const std::uint8_t> bytes) noexcept {
    return runGuarded([&] {
        chat::AcpClient client({});
        (void)client.start();
        auto input = asText(bytes);
        while (!input.empty()) {
            auto end = std::min(input.find('\n'), input.size());
            auto batch = client.receive(input.substr(0, end));
            for (const auto& event : batch.events) {
                if (event.kind == "ready") {
                    (void)client.prompt("", "Play");
                } else if (event.kind == "permission") {
                    (void)client.answer(event.id, false);
                }
            }
            input.remove_prefix(std::min(end + 1, input.size()));
        }
    });
}

int mcp(std::span<const std::uint8_t> bytes) noexcept {
    return runGuarded([&] {
        struct Score final : chat::Host {
            core::Song empty;
            const core::Song& song() const override { return empty; }
            void apply(std::unique_ptr<core::Command>,
                       std::span<const steps::MeasureSpan>) override {}
        } score;
        chat::McpServer server(score);
        auto input = asText(bytes);
        while (!input.empty()) {
            auto end = std::min(input.find('\n'), input.size());
            (void)server.receive(input.substr(0, end));
            input.remove_prefix(std::min(end + 1, input.size()));
        }
    });
}

} // namespace ghostnote::fuzz

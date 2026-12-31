// SPDX-License-Identifier: AGPL-3.0-or-later
// Explicit local instrument loads only (ADR-0471).
#include <ghostnote/audio/gp_bank.hpp>
#include <ghostnote/files/file_name.hpp>

#include <pugixml.hpp>
#include <sndfile.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::audio {
namespace {
namespace fs = std::filesystem;
constexpr std::size_t kMaxEntries = 4096;
constexpr std::size_t kMaxFrames = 64U * 1024U * 1024U;
constexpr int kStringCc = 71;

struct Entry {
    std::uint64_t offset;
    std::uint64_t length;
};

// Only direct, non-overlapping byte ranges in the already-open file.
// A member name never goes to the filesystem or to a decoder as a path.
std::uint64_t little(std::string_view bytes, std::size_t first, std::size_t count) {
    std::uint64_t result = 0;
    for (std::size_t i = count; i > 0; --i) {
        result = (result << 8U) | static_cast<unsigned char>(bytes[first + i - 1]);
    }
    return result;
}

class Archive {
public:
    bool open(const fs::path& path) {
        std::error_code error;
        if (!fs::is_regular_file(fs::symlink_status(path, error))) {
            return false;
        }
        stream_.open(path, std::ios::binary | std::ios::ate);
        const auto size = static_cast<std::streamoff>(stream_.tellg());
        if (size < 25 || size > 512 * 1024 * 1024) {
            return false;
        }
        const auto header = read({0, 25});
        if (header.size() != 25 || !header.starts_with("AMARCHIVE") || little(header, 9, 4) != 1 ||
            little(header, 21, 4) != 25) {
            return false;
        }
        const auto count = little(header, 13, 4);
        const auto length = little(header, 17, 4);
        if (count < 2 || count > kMaxEntries || length > 1024 * 1024) {
            return false;
        }
        const auto index = read({25, length});
        if (index.size() != length) {
            return false;
        }
        std::size_t at = 0;
        std::uint64_t end = 25 + length;
        for (std::size_t i = 0; i < count; ++i) {
            if (index.size() - at < 13) {
                return false;
            }
            Entry entry{little(index, at, 8), little(index, at + 8, 4)};
            at += 12;
            const auto term = index.find('\0', at);
            if (term == std::string::npos || term == at || term - at > 255 || entry.offset < end ||
                entry.offset > static_cast<std::uint64_t>(size) || entry.length == 0 ||
                entry.length > 8 * 1024 * 1024 ||
                entry.length > static_cast<std::uint64_t>(size) - entry.offset) {
                return false;
            }
            end = entry.offset + entry.length;
            const auto key = index.substr(at, term - at);
            if (key.find_first_of("/\\:") != std::string::npos ||
                !members_.emplace(key, entry).second) {
                return false;
            }
            at = term + 1;
        }
        return at == index.size();
    }

    std::string member(const std::string& name) {
        const auto it = members_.find(name);
        return it == members_.end() ? std::string{} : read(it->second);
    }

private:
    std::string read(Entry entry) {
        std::string data(static_cast<std::size_t>(entry.length), '\0');
        if (!stream_.seekg(static_cast<std::streamoff>(entry.offset)) ||
            !stream_.read(data.data(), static_cast<std::streamsize>(data.size()))) {
            return {};
        }
        return data;
    }
    std::ifstream stream_;
    std::map<std::string, Entry> members_;
};

// Read-only libsndfile stream limited to a single member.
struct Stream {
    std::string_view bytes;
    sf_count_t position = 0;
    static sf_count_t length(void* source) {
        return static_cast<sf_count_t>(static_cast<Stream*>(source)->bytes.size());
    }
    static sf_count_t seek(sf_count_t offset, int whence, void* source) {
        auto& stream = *static_cast<Stream*>(source);
        sf_count_t base = 0;
        if (whence == SEEK_CUR) {
            base = stream.position;
        } else if (whence == SEEK_END) {
            base = length(source);
        } else if (whence != SEEK_SET) {
            return -1;
        }
        if (offset < -base || offset > length(source) - base) {
            return -1;
        }
        stream.position = base + offset;
        return stream.position;
    }
    static sf_count_t read(void* output, sf_count_t count, void* source) {
        auto& stream = *static_cast<Stream*>(source);
        const auto take = std::min(count, length(source) - stream.position);
        if (take <= 0) {
            return 0;
        }
        std::memcpy(output, stream.bytes.data() + stream.position, static_cast<std::size_t>(take));
        stream.position += take;
        return take;
    }
    static sf_count_t tell(void* source) { return static_cast<Stream*>(source)->position; }
};

bool decode(std::string_view bytes, MonoRecording& sample, std::size_t& remaining) {
    if (!bytes.starts_with("OggS")) {
        return false;
    }
    Stream stream{bytes};
    SF_VIRTUAL_IO io{Stream::length, Stream::seek, Stream::read, nullptr, Stream::tell};
    SF_INFO info{};
    const std::unique_ptr<SNDFILE, decltype(&sf_close)> file(
        sf_open_virtual(&io, SFM_READ, &info, &stream), sf_close);
    if (!file || (info.format & SF_FORMAT_TYPEMASK) != SF_FORMAT_OGG ||
        (info.format & SF_FORMAT_SUBMASK) != SF_FORMAT_VORBIS || info.channels < 1 ||
        info.channels > 2 || info.samplerate < 8000 || info.samplerate > 192000 ||
        info.frames < 1 || info.frames > static_cast<sf_count_t>(remaining) ||
        info.frames > 30 * info.samplerate) {
        return false;
    }
    sample.rate = info.samplerate;
    sample.frames.resize(static_cast<std::size_t>(info.frames));
    remaining -= sample.frames.size();
    std::array<float, 4096> buffer{};
    std::size_t start = 0;
    while (start < sample.frames.size()) {
        const auto n = std::min<std::size_t>(2048, sample.frames.size() - start);
        if (sf_readf_float(file.get(), buffer.data(), static_cast<sf_count_t>(n)) !=
            static_cast<sf_count_t>(n)) {
            return false;
        }
        for (std::size_t i = 0; i < n; ++i) {
            const float value =
                info.channels == 1 ? buffer[i] : 0.5f * (buffer[2 * i] + buffer[2 * i + 1]);
            if (!std::isfinite(value)) {
                return false;
            }
            sample.frames[start + i] = value;
        }
        start += n;
    }
    return true;
}

struct Take {
    std::string file;
    int preference = 0;
    double gain = 0;
    double cents = 0;
    bool oneShot = false;
};
using Dynamics = std::map<int, Take>;
using Pitches = std::map<int, Dynamics>;
using Strings = std::map<int, Pitches>;

int velocity(std::string_view marking) {
    constexpr std::array<std::string_view, 10> kMarks{"pppp", "ppp", "pp", "p",   "mp",
                                                      "mf",   "f",   "ff", "fff", "ffff"};
    constexpr std::array<int, 10> kVelocity{8, 16, 32, 48, 64, 80, 96, 112, 120, 127};
    const auto it = std::ranges::find(kMarks, marking);
    return it == kMarks.end() ? 80 : kVelocity[static_cast<std::size_t>(it - kMarks.begin())];
}

struct Layers {
    std::map<Attack, Strings> notes;
    std::map<std::string, Strings> hits;
    const GpVoice& voice;
    std::size_t remaining = kMaxEntries;
    bool kit;
};
bool collect(pugi::xml_node parent, Layers& layers, int count, int priority, int depth,
             Attack attack, std::string_view kindHere) {
    if (depth > 8) {
        return false;
    }
    for (const auto list : parent.children("Samples")) {
        for (const auto sample : list.children("Sample")) {
            if (layers.remaining == 0) {
                return false;
            }
            --layers.remaining;
            const int midi = sample.attribute("midi").as_int(-2);
            const int number = sample.attribute("string").as_int(-1);
            if (midi < -1 || midi > 127 || number > count) {
                return false;
            }
            const int string = number > 0 ? count - number + 1 : 0;
            const int key = midi < 0 ? 60 : midi;
            const int v = velocity(sample.attribute("dynamic").value());
            const std::string_view option = sample.attribute("option").value();
            for (const auto wave : sample.children("Wave")) {
                const std::string_view pickup = wave.attribute("pickup").value();
                const int rank = priority +
                                 (!pickup.empty() && pickup == layers.voice.pickup ? 5 : 0) +
                                 (pickup == "bridge" ? 3
                                  : pickup == "neck" ? 2
                                                     : 1) +
                                 (option == "none" ? 4 : 0);
                const std::string_view file = wave.attribute("file").value();
                const double gain = wave.attribute("gain").as_double();
                const double pitch = wave.attribute("repitch").as_double();
                if (file.size() > 255 || !file.ends_with(".ogg") ||
                    file.find_first_of("/\\:") != std::string_view::npos || !std::isfinite(gain) ||
                    !std::isfinite(pitch)) {
                    return false;
                }
                const auto offer = [&](int lane) {
                    auto& strings =
                        layers.kit ? layers.hits[std::string(kindHere)] : layers.notes[attack];
                    auto& take = strings[lane][key][v];
                    if (take.file.empty() || rank > take.preference) {
                        take = {std::string(file), rank, std::clamp(gain, -60.0, 12.0),
                                std::clamp(pitch, -100.0, 100.0), midi < 0};
                    }
                };
                offer(string);
                if (string != 0) {
                    offer(0);
                }
            }
        }
    }
    for (const auto child : parent.children("Node")) {
        const std::string_view kind = child.attribute("class").value();
        if (kind.size() > 64) {
            return false;
        }
        Attack next = attack;
        if (!layers.kit) {
            if (kind == "pick" || kind == "down") {
                next = Attack::Down;
            }
            if (kind == "up") {
                next = Attack::Up;
            }
            if (kind == "finger") {
                next = Attack::Finger;
            }
            if (kind == "middle") {
                next = Attack::Middle;
            }
            if (kind == "harmonic") {
                next = Attack::Harmonic;
            }
            if (kind == "slap") {
                next = Attack::Slap;
            }
            if (kind == "pop") {
                next = Attack::Pop;
            }
        }
        int score = priority;
        if (kind == (layers.voice.brushes ? "brush" : "stick")) {
            score += 100;
        }
        if (kind == "index" || kind == "closed" || kind == "novibrato" || kind == "hit") {
            score += 10;
        }
        if (!collect(child, layers, count, score, depth + 1, next, kind)) {
            return false;
        }
    }
    return true;
}

SfzProgram makeProgram(const Strings& strings) {
    SfzProgram program;
    const bool fretted = strings.size() > 1;
    if (fretted) {
        program.ccLabels[kStringCc] = "StringNumber";
    }
    for (const auto& [string, pitches] : strings) {
        int lowKey = 0;
        for (auto pitch = pitches.begin(); pitch != pitches.end(); ++pitch) {
            const auto next = std::next(pitch);
            const int highKey = next == pitches.end() ? 127 : (pitch->first + next->first) / 2;
            int lowVel = 1;
            const auto& layers = pitch->second;
            for (auto layer = layers.begin(); layer != layers.end(); ++layer) {
                const auto louder = std::next(layer);
                const auto& take = layer->second;
                SfzRegion region;
                region.sample = take.file;
                region.keyCenter = pitch->first;
                region.loKey = lowKey;
                region.hiKey = highKey;
                region.loVel = lowVel;
                region.hiVel = louder == layers.end() ? 127 : (layer->first + louder->first) / 2;
                lowVel = region.hiVel + 1;
                region.volume = take.gain;
                region.tune = take.cents;
                region.ampegRelease = 0.25;
                if (take.oneShot) {
                    region.loopMode = SfzLoopMode::OneShot;
                    region.loopModeSet = true;
                    region.pitchKeytrack = 0;
                }
                if (fretted) {
                    region.ccRanges.push_back({kStringCc, string, string});
                }
                program.regions.push_back(std::move(region));
            }
            lowKey = highKey + 1;
        }
    }
    return program;
}

using Recordings = std::map<std::string, MonoRecording>;
struct InstrumentBuilder {
    const LoadLimits& limits;
    SfzProgram program{};
    Recordings samples{};
    std::size_t frames = kMaxFrames;
    std::expected<void, std::string> add(const fs::path& path, const GpVoice& voice,
                                         std::span<const GpHit> hits) {
        const auto name = files::utf8(path);
        if (!isGpBank(path) || name.starts_with("//") || name.starts_with(R"(\\)")) {
            return std::unexpected("Guitar Pro: select a local instrument");
        }
        Archive archive;
        if (!archive.open(path)) {
            return std::unexpected("Guitar Pro: unsupported or unreadable local archive");
        }
        auto xml = archive.member("Samples.xml");
        pugi::xml_document document;
        if (xml.empty() || xml.size() > 2 * 1024 * 1024 ||
            xml.find("<!DOCTYPE") != std::string::npos ||
            !document.load_buffer_inplace(xml.data(), xml.size(), pugi::parse_default,
                                          pugi::encoding_utf8)) {
            return std::unexpected("Guitar Pro: missing or invalid sample map");
        }
        const auto bank = document.child("SoundBank");
        const std::string_view type = bank.attribute("type").value();
        const std::string_view tuning = bank.attribute("tuning").value();
        int count = 0;
        bool space = true;
        for (char c : tuning) {
            const bool blank = std::isspace(static_cast<unsigned char>(c)) != 0;
            if (!blank && space) {
                ++count;
            }
            space = blank;
        }
        Layers layers{.notes = {}, .hits = {}, .voice = voice, .kit = !hits.empty()};
        if (count > 16 ||
            !collect(bank.child("SamplesTree"), layers, count, 0, 0, Attack::Auto, "hit")) {
            return std::unexpected("Guitar Pro: unsupported sample layout");
        }

        // Add complete layers only. If an optional layer exceeds the remaining
        // budget, discard its new recordings and keep the playable layers.
        const auto append = [&](const Strings& strings, Attack attack, int key) {
            auto part = makeProgram(strings);
            const auto before = frames;
            std::vector<Recordings::iterator> inserted;
            for (auto& region : part.regions) {
                if (key >= 0) {
                    region.sample = files::utf8(path.stem()) + ":" + region.sample;
                    region.loKey = region.hiKey = key;
                    region.pitchKeytrack = 0;
                    region.group = (key == 42 || key == 44 || key == 46 || key == 92) ? 1 : 0;
                    region.offBy = region.group;
                }
                region.attack = attack;
                auto [it, fresh] = samples.try_emplace(region.sample);
                if (!fresh) {
                    continue;
                }
                inserted.push_back(it);
                const auto member =
                    key >= 0 ? region.sample.substr(region.sample.find(':') + 1) : region.sample;
                if (limits.stop() || !decode(archive.member(member), it->second, frames)) {
                    for (auto added : inserted) {
                        samples.erase(added);
                    }
                    frames = before;
                    return false;
                }
            }
            if (!part.ccLabels[kStringCc].empty()) {
                program.ccLabels[kStringCc] = "StringNumber";
            }
            for (auto& region : part.regions) {
                program.regions.push_back(std::move(region));
            }
            return true;
        };
        if (layers.kit) {
            if (layers.hits.empty()) {
                return std::unexpected("Guitar Pro: no drum hits");
            }
            for (const auto& hit : hits) {
                auto found = layers.hits.find(hit.articulation);
                if (found == layers.hits.end()) {
                    found = layers.hits.find("hit");
                }
                if (found == layers.hits.end()) {
                    found = layers.hits.begin();
                }
                if (!append(found->second, Attack::Auto, hit.key)) {
                    return std::unexpected("Guitar Pro: drum recording unavailable");
                }
            }
            return {};
        }
        const auto& notes = layers.notes;
        if (notes.empty()) {
            return std::unexpected("Guitar Pro: unsupported sample layout");
        }
        Attack primary =
            (type.ends_with("Bass") || type == "nylonGuitar") ? Attack::Finger : Attack::Down;
        if (voice.attack != Attack::Auto && notes.contains(voice.attack)) {
            primary = voice.attack;
        }
        if (!notes.contains(primary)) {
            primary = notes.begin()->first;
        }
        program.defaultAttack = primary;
        if (!append(notes.at(primary), primary, -1)) {
            return std::unexpected("Guitar Pro: invalid recording or bank exceeds memory limit");
        }
        for (const auto attack : {Attack::Harmonic, Attack::Slap, Attack::Pop, Attack::Down,
                                  Attack::Up, Attack::Finger, Attack::Middle}) {
            if (attack != primary && notes.contains(attack)) {
                append(notes.at(attack), attack, -1);
            }
        }
        if (limits.stop()) { // rather than the instrument without its last layers
            return std::unexpected("no longer wanted");
        }
        return {};
    }
};
} // namespace

OpenedBank openGpInstrument(const fs::path& path, const GpVoice& voice, BankLoader& loader,
                            const StopFlag& stop) {
    return loader.open(
        std::format("{}{}|{}", fileKey(path), voice.pickup, static_cast<int>(voice.attack)),
        [&](const LoadLimits& limits) -> OpenedBank {
            InstrumentBuilder builder{.limits = limits};
            if (auto result = builder.add(path, voice, {}); !result) {
                return std::unexpected(result.error());
            }
            return SfzBank::fromSamples(std::move(builder.program), std::move(builder.samples),
                                        files::utf8(path.stem()), limits);
        },
        stop);
}

OpenedBank openGpKit(const GpPieces& pieces, const std::string& name, bool brushes,
                     BankLoader& loader, const StopFlag& stop) {
    if (pieces.empty() || pieces.size() > 64) {
        return std::unexpected("Guitar Pro: invalid kit");
    }
    std::string key = std::format("kit {}|{}|", name, brushes);
    for (const auto& [path, hits] : pieces) {
        key += fileKey(path);
        for (const GpHit& hit : hits) {
            key += std::format("{}:{},", hit.key, hit.articulation);
        }
    }
    return loader.open(
        key,
        [&](const LoadLimits& limits) -> OpenedBank {
            InstrumentBuilder builder{.limits = limits};
            builder.program.percussion = true;
            for (const auto& [path, hits] : pieces) {
                if (hits.empty() || hits.size() > 128) {
                    return std::unexpected("Guitar Pro: invalid key map");
                }
                if (auto result = builder.add(path, {.brushes = brushes}, hits); !result) {
                    return std::unexpected(result.error());
                }
            }
            return SfzBank::fromSamples(std::move(builder.program), std::move(builder.samples),
                                        name, limits);
        },
        stop);
}

OpenedBank openSampleBank(const fs::path& path, BankLoader& loader, const StopFlag& stop,
                          bool asPlayed) {
    return isGpBank(path) ? openGpInstrument(path, {}, loader, stop)
                          : loader.openSfz(path, stop, asPlayed);
}
} // namespace ghostnote::audio

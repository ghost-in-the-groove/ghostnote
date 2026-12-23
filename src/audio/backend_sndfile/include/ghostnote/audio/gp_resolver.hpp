// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/audio/gp_bank.hpp>
#include <ghostnote/core/song.hpp>

namespace ghostnote::audio {
struct GpChoice {
    std::string id{};
    std::string method{"fallback"};
    GpVoice voice{};
    bool kit = false;
};
/// Built exclusively from a user-authorised scan, never from score paths.
class GpCatalog {
public:
    explicit GpCatalog(const LibraryScan& scan);
    [[nodiscard]] GpChoice choose(const core::Instrument& instrument) const;
    [[nodiscard]] OpenedBank open(const GpChoice& choice, BankLoader& loader,
                                  const StopFlag& stop = {}) const;

private:
    struct Set {
        std::string id;
        std::vector<std::pair<std::string, std::string>> pieces;
    };
    std::map<std::string, std::filesystem::path> banks_;
    std::map<std::string, Set> sets_;
    std::map<std::string, std::vector<std::string>> aliases_;
};
struct GpRoute {
    std::size_t track;
    int program;
    GpChoice choice;
    std::string error{};
};
struct GpResolution {
    std::shared_ptr<const SoundBank> bank;
    std::vector<GpRoute> routes;
    /// The instruments the routes play, each once: what to keep for the song
    /// while it is not the one playing (BankLoader::keep()).
    std::vector<std::shared_ptr<const SfzBank>> instruments{};
    std::size_t sampleBytes = 0;
    /// When an instrument did not fit in the memory all share, what was in it
    /// (BankLoader::held()): it may fit once any of that expires. Empty when all
    /// fitted, or when it does not fit by itself.
    std::vector<std::weak_ptr<const void>> crowdedBy{};
};
/// Prepare immutable routes on the loading worker. A missing resource keeps
/// the caller's ordinary bank for just the affected part, and so does every
/// one not open yet once `stop` is raised.
[[nodiscard]] GpResolution resolveGpSounds(const core::Song& song, const LibraryScan& scan,
                                           std::shared_ptr<const SoundBank> fallback,
                                           BankLoader& loader, const StopFlag& stop = {});
} // namespace ghostnote::audio

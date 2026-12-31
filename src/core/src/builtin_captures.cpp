// SPDX-License-Identifier: AGPL-3.0-or-later
// The captures that come with Ghostnote (ADR-0521). Where each file was taken
// from is in assets/captures/sources.json, its licence in THIRD_PARTY_NOTICES.md.
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_captures.hpp>

#include <array>
#include <fstream>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::core {
namespace {

// How each sounds was measured, not heard: how much louder it gets when what
// it is given does (ADR-0521).
constexpr std::string_view kChorusCombo =
    "A transistor combo that stays clean however hard it is played. Put a cabinet after it.";
constexpr std::string_view kBoutiqueAmp = "A boutique amplifier: clean when played softly, "
                                          "breaking up when played hard. Put a cabinet after it.";
constexpr std::string_view kBoutiqueDrive = "A boutique amplifier at the edge of breakup, smooth "
                                            "and touch sensitive. Put a cabinet after it.";
constexpr std::string_view kAmericanCombo =
    "A small American combo turned up until it growls. Put a cabinet after it.";
constexpr std::string_view kChimeCombo =
    "A small British combo driven hard, bright and ringing. Put a cabinet after it.";
constexpr std::string_view kVintageCrunch =
    "A loud British head of the seventies, thick and fuzzy; more gain with each number. Put a "
    "cabinet after it.";
constexpr std::string_view kBritishStack =
    "A 100-watt British head of the seventies; more gain with each number. Put a cabinet after it.";
constexpr std::string_view kBritishLead =
    "A British head of the eighties with its gain up. Put a cabinet after it.";
constexpr std::string_view kLeadStack = "A 100-watt lead head, from nearly clean to singing; more "
                                        "gain with each number. Put a cabinet after it.";
constexpr std::string_view kModernMetal =
    "A modern German head, tight and heavy; more gain with each number. Put a cabinet after it.";
constexpr std::string_view kModernHighGain =
    "A modern high gain head with a boost in front. Put a cabinet after it.";
constexpr std::string_view kBassValveHead = "A clean valve head for bass. Put a cabinet after it.";
constexpr std::string_view kBassRigClean =
    "A clean, compressed bass rig with its cabinet in it: put no other after it.";
constexpr std::string_view kBassRigDriven =
    "A driven bass rig with its cabinet in it: put no other after it.";
constexpr std::string_view kClearDrive =
    "A clear overdrive pedal used as a clean boost, to push the amplifier after it.";
constexpr std::string_view kBritishDrive =
    "An overdrive pedal that sounds like a British amplifier; more gain with each number.";
constexpr std::string_view kVintageFuzz = "A thick, vintage fuzz pedal.";

// From the cleanest amplifier to the one with the most gain, then the bass ones
// and the pedals.
constexpr std::array kCaptures = {
    BuiltinCapture{.name = "chorus-combo",
                   .title = "Chorus Combo",
                   .description = kChorusCombo,
                   .author = "TONE3000",
                   .licence = "MIT",
                   .hash = "7df7cf05849dd4bb7652813b9d39de67de45e0e1a22f540069e109af8dafbb2b"},
    BuiltinCapture{.name = "boutique-amp-1",
                   .title = "Boutique Amp 1",
                   .description = kBoutiqueAmp,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "b39c9dcccf49b7154b3911ab4aa3c00e5771cf1c8619f2d3739695a4a2df7297"},
    BuiltinCapture{.name = "boutique-amp-2",
                   .title = "Boutique Amp 2",
                   .description = kBoutiqueAmp,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "db19b2b34fdbdeab6ab232bbebfd1c6084f1eb0d4b14cc08b7bcd16b2f0f8fcd"},
    BuiltinCapture{.name = "boutique-drive",
                   .title = "Boutique Drive",
                   .description = kBoutiqueDrive,
                   .author = "TONE3000",
                   .licence = "MIT",
                   .hash = "365c41bca03fb3f480dba2503d540d95a29bb31a2c153ffc4fc317e3645e1dcb"},
    BuiltinCapture{.name = "american-combo",
                   .title = "American Combo",
                   .description = kAmericanCombo,
                   .author = "TONE3000",
                   .licence = "MIT",
                   .hash = "0ed18bf86d79a132c3d8682d96261dd7f78b7d8613412d3d623e9949c98bd8da"},
    BuiltinCapture{.name = "chime-combo",
                   .title = "Chime Combo",
                   .description = kChimeCombo,
                   .author = "TONE3000",
                   .licence = "MIT",
                   .hash = "76cc07f56dbc1cc8c81034a37da11556b1ac006c721eb2011445d87376e184a1"},
    BuiltinCapture{.name = "vintage-crunch-1",
                   .title = "Vintage Crunch 1",
                   .description = kVintageCrunch,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "721dac0beee6920e5091a2a8283ec04eccf02986e007e75911724638a7835c4d"},
    BuiltinCapture{.name = "vintage-crunch-2",
                   .title = "Vintage Crunch 2",
                   .description = kVintageCrunch,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "b3c806441077ace638dc803c621783b82a1bec9c6b0abbbfaac8e363ba2107fe"},
    BuiltinCapture{.name = "vintage-crunch-3",
                   .title = "Vintage Crunch 3",
                   .description = kVintageCrunch,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "24a73e142df005e2128f810b14f331a3415a8da12fbd769bbf59d73bb548f85f"},
    BuiltinCapture{.name = "vintage-crunch-4",
                   .title = "Vintage Crunch 4",
                   .description = kVintageCrunch,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "a23c1a8f4a38d89d0ae87f55fa7d93c9d96d8842e6dd623084f8b05a9dfbcfce"},
    BuiltinCapture{.name = "vintage-crunch-5",
                   .title = "Vintage Crunch 5",
                   .description = kVintageCrunch,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "84b61c0bac92eaac7b56f0ebe5099e9f5634493e1749a3e36719698847a54aca"},
    BuiltinCapture{.name = "british-stack-1",
                   .title = "British Stack 1",
                   .description = kBritishStack,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "9f7d4f72588808226fd4c716a7d0b52a6c25f68c68bad9bc01aceed21e7c200b"},
    BuiltinCapture{.name = "british-stack-2",
                   .title = "British Stack 2",
                   .description = kBritishStack,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "6bd3b63218bdc770ab40ea4a614177c1a2b8fcc3e359df9d5256ab7cc6a58aaf"},
    BuiltinCapture{.name = "british-stack-3",
                   .title = "British Stack 3",
                   .description = kBritishStack,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "b79d0c784311f2b15f8ed356ed1a4a2c61369c1a9f06681d73872a7519236ad1"},
    BuiltinCapture{.name = "british-stack-4",
                   .title = "British Stack 4",
                   .description = kBritishStack,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "a883fd2c7adff655d4689899e6ad38f87ddad0381a957db4ac5cdcdb0d33f4c3"},
    BuiltinCapture{.name = "british-stack-5",
                   .title = "British Stack 5",
                   .description = kBritishStack,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "e6bae2d84a92002a099303f3a775dd7969012a0f9707d970caf35eeae4c5813a"},
    BuiltinCapture{.name = "british-stack-6",
                   .title = "British Stack 6",
                   .description = kBritishStack,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "0aa0f16c12b977e8ac543357fc2ce23253e9289898ecc4e3ca5a3a0b2e7d2485"},
    BuiltinCapture{.name = "british-lead",
                   .title = "British Lead",
                   .description = kBritishLead,
                   .author = "TONE3000",
                   .licence = "MIT",
                   .hash = "3b2f7abf8963f73bf9518b942707fffc5fdea8b54f1091b1c92e12419a7a10bf"},
    BuiltinCapture{.name = "lead-stack-1",
                   .title = "Lead Stack 1",
                   .description = kLeadStack,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "0e314de6ef03e10cfae51f138e16514e514d32ace78305d3db04e70172a52c5e"},
    BuiltinCapture{.name = "lead-stack-2",
                   .title = "Lead Stack 2",
                   .description = kLeadStack,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "1c9fe4551fe439059d36aa9b0bdcc49b66d028dda098bc03097a2e71914ee8b2"},
    BuiltinCapture{.name = "lead-stack-3",
                   .title = "Lead Stack 3",
                   .description = kLeadStack,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "8d3750869a929356620d252240cdc59360d98e74623ef4f57e99c4add0e89f09"},
    BuiltinCapture{.name = "modern-metal-1",
                   .title = "Modern Metal 1",
                   .description = kModernMetal,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "e7374be0d0aaf2f9047e8ea5a5f04145238803ac8d576a137188404bfda699dd"},
    BuiltinCapture{.name = "modern-metal-2",
                   .title = "Modern Metal 2",
                   .description = kModernMetal,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "11f922578c6122e6d39e7e316fd8d2e59eb5a9db69092c1e5024f6289ec428be"},
    BuiltinCapture{.name = "modern-metal-3",
                   .title = "Modern Metal 3",
                   .description = kModernMetal,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "77eefcedf98e1985de5332d66494b45207b2ec494167776b8ffeff78f01d020f"},
    BuiltinCapture{.name = "modern-metal-4",
                   .title = "Modern Metal 4",
                   .description = kModernMetal,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "cb5c16b8ebb21efd778fba39eb231e27d40646048af105806772903453ff8f4b"},
    BuiltinCapture{.name = "modern-high-gain",
                   .title = "Modern High Gain",
                   .description = kModernHighGain,
                   .author = "pippress (TONE3000)",
                   .licence = "MIT",
                   .hash = "d8f4fcde724e33a6eef2a54d69d81ba6af2996ff7395a4dc26e8425cb0f73e98"},
    BuiltinCapture{.name = "bass-valve-head",
                   .title = "Bass Valve Head",
                   .description = kBassValveHead,
                   .author = "TONE3000",
                   .licence = "MIT",
                   .hash = "e3a450c68f2e29b18864f0b4856382fec34cd246167d0a79119a1c9f4abb473d"},
    BuiltinCapture{.name = "bass-rig-clean",
                   .title = "Bass Rig Clean",
                   .description = kBassRigClean,
                   .author = "Matt Hartman (RiffSmith)",
                   .licence = "MIT",
                   .hash = "af11453ec552c93acc9cf2de76de56b730a3cad4c18bffba9a71b9b84ca7eff6"},
    BuiltinCapture{.name = "bass-rig-driven",
                   .title = "Bass Rig Driven",
                   .description = kBassRigDriven,
                   .author = "Matt Hartman (RiffSmith)",
                   .licence = "MIT",
                   .hash = "88e43dad1b88d423857b2c45e34241af74dc56e8ab5526efa327523a70d7b58e"},
    BuiltinCapture{.name = "pedal-clear-drive",
                   .title = "Clear Drive Pedal",
                   .description = kClearDrive,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "6883e6fc2715b740fe8efa4a613871e2cd9801767be7b83d3e11a3cbfda314d9",
                   .pedal = true},
    BuiltinCapture{.name = "pedal-british-drive-1",
                   .title = "British Drive Pedal 1",
                   .description = kBritishDrive,
                   .author = "Thad Brown",
                   .licence = "MIT",
                   .hash = "dc4fe462598a85081fa10a45c1f8e6e72a8f3a3c9cb5448a59fb0af78b802ed9",
                   .pedal = true},
    BuiltinCapture{.name = "pedal-british-drive-2",
                   .title = "British Drive Pedal 2",
                   .description = kBritishDrive,
                   .author = "Thad Brown",
                   .licence = "MIT",
                   .hash = "ab07a35d5eda60280d43d7d0d3ff4afd0acae6969987558e278ee3e9543d5154",
                   .pedal = true},
    BuiltinCapture{.name = "pedal-british-drive-3",
                   .title = "British Drive Pedal 3",
                   .description = kBritishDrive,
                   .author = "Thad Brown",
                   .licence = "MIT",
                   .hash = "536e94d0524b272ce2d58ef6e58160c3f31a1302801f660dacfac553b876af0c",
                   .pedal = true},
    BuiltinCapture{.name = "pedal-vintage-fuzz",
                   .title = "Vintage Fuzz Pedal",
                   .description = kVintageFuzz,
                   .author = "Lum (VoLum)",
                   .licence = "MIT",
                   .hash = "4bef79339c0d2d76d5ae3afc7dfe94b6c385a83ea1886a3ddbc4c57996bea01a",
                   .pedal = true},
};

std::mutex lock;              // guards what follows
std::filesystem::path folder; // empty until said
std::array<std::weak_ptr<const Asset>, kCaptures.size()> held;

AssetAbout aboutOf(const BuiltinCapture& capture) {
    return {.kind = AssetKind::Capture,
            .extension = "nam",
            .name = std::string(capture.title),
            .author = std::string(capture.author),
            .licence = std::string(capture.licence)};
}

} // namespace

std::span<const BuiltinCapture> builtinCaptures() noexcept {
    return kCaptures;
}

void setBuiltinCaptureFolder(std::filesystem::path where) {
    const std::scoped_lock guard(lock);
    folder = std::move(where);
}

std::shared_ptr<const Asset> builtinCaptureAsset(std::size_t index) {
    if (index >= kCaptures.size()) {
        throw std::out_of_range("no such built-in capture");
    }
    const BuiltinCapture& capture = kCaptures[index];
    const Sha256 hash = *sha256OfHex(capture.hash);
    const std::scoped_lock guard(lock);
    if (std::shared_ptr<const Asset> asset = held[index].lock()) {
        return asset;
    }
    if (!folder.empty()) {
        std::ifstream file(folder / (std::string(capture.name) + ".nam"), std::ios::binary);
        std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
        if (std::shared_ptr<const Asset> asset =
                Asset::ofHash(hash, std::move(bytes), aboutOf(capture))) {
            held[index] = asset;
            return asset;
        }
    }
    return Asset::withoutBytes(hash, aboutOf(capture));
}

std::shared_ptr<const Asset> builtinFile(std::string_view name) {
    if (const std::optional<std::size_t> cabinet = findBuiltinCabinet(name)) {
        return builtinCabinetAsset(*cabinet);
    }
    for (std::size_t i = 0; i < kCaptures.size(); ++i) {
        if (kCaptures[i].name == name) {
            return builtinCaptureAsset(i);
        }
    }
    return nullptr;
}

std::shared_ptr<const Asset> builtinFileWithHash(const Sha256& hash) {
    const std::string hex = hexOf(hash);
    for (std::size_t i = 0; i < kCaptures.size(); ++i) {
        if (kCaptures[i].hash == hex) {
            std::shared_ptr<const Asset> asset = builtinCaptureAsset(i);
            return asset->missing() ? nullptr : asset;
        }
    }
    return builtinCabinetWithHash(hash);
}

const BuiltinCapture* builtinCaptureOf(const Asset& asset) {
    const std::string hex = hexOf(asset.hash());
    for (const BuiltinCapture& capture : kCaptures) {
        if (capture.hash == hex) {
            return asset.about() == aboutOf(capture) ? &capture : nullptr;
        }
    }
    return nullptr;
}

std::string_view builtinNameOf(const Asset& asset) {
    if (const BuiltinCapture* capture = builtinCaptureOf(asset)) {
        return capture->name;
    }
    const std::optional<std::size_t> cabinet = builtinCabinetOf(asset);
    return cabinet ? builtinCabinets()[*cabinet].name : std::string_view();
}

} // namespace ghostnote::core

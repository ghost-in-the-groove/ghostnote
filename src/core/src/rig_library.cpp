// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/rig_library.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <unordered_map>
#include <unordered_set>

namespace ghostnote::core {

namespace {

char lowerAscii(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string lowered(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        c = lowerAscii(c);
    }
    return out;
}

bool isReservedOnWindows(std::string_view stem) {
    // The part before the first dot decides ("CON.x" is the console too).
    const std::string head = lowered(stem.substr(0, stem.find('.')));
    static constexpr std::array<std::string_view, 4> kPlain{"con", "prn", "aux", "nul"};
    if (std::ranges::find(kPlain, head) != kPlain.end()) {
        return true;
    }
    return head.size() == 4 && (head.starts_with("com") || head.starts_with("lpt")) &&
           head[3] >= '0' && head[3] <= '9';
}

bool isContinuation(char c) noexcept {
    return (static_cast<unsigned char>(c) & 0xC0U) == 0x80U;
}

// The stem of a file name for `name`: what no file system takes replaced,
// nothing it dislikes at the ends, cut at a character.
std::string stemFor(std::string_view name, std::size_t maxBytes, std::string_view fallback) {
    std::string stem;
    stem.reserve(name.size());
    for (const char c : name) {
        const auto byte = static_cast<unsigned char>(c);
        const bool bad = byte < 0x20U || byte == 0x7FU || c == '<' || c == '>' || c == ':' ||
                         c == '"' || c == '/' || c == '\\' || c == '|' || c == '?' || c == '*';
        stem.push_back(bad ? '_' : c);
    }
    if (stem.size() > maxBytes) {
        std::size_t cut = maxBytes;
        while (cut > 0 && isContinuation(stem[cut])) {
            --cut;
        }
        stem.resize(cut);
    }
    while (!stem.empty() && (stem.back() == '.' || stem.back() == ' ')) {
        stem.pop_back();
    }
    const std::size_t first = stem.find_first_not_of(' ');
    stem.erase(0, first == std::string::npos ? stem.size() : first);
    if (stem.empty()) {
        stem = fallback;
    }
    if (isReservedOnWindows(stem)) {
        // Windows reads "CON.x" as the console: break the part before the dot.
        stem.insert(std::min(stem.find('.'), stem.size()), 1, '_');
    }
    return stem;
}

std::string stemOfFile(std::string_view file) {
    if (file.size() > kRigFileExtension.size() &&
        lowered(file.substr(file.size() - kRigFileExtension.size())) == kRigFileExtension) {
        file.remove_suffix(kRigFileExtension.size());
    }
    return std::string(file);
}

} // namespace

bool rigFileBefore(std::string_view a, std::string_view b) {
    // By name without the extension, so that "Crunch.ghostrig" comes before
    // "Crunch 2.ghostrig"; ASCII case ignored, then exactly.
    const std::string la = lowered(stemOfFile(a));
    const std::string lb = lowered(stemOfFile(b));
    if (la != lb) {
        return la < lb;
    }
    return a < b;
}

RigTags tagsOf(const BuiltinRig& rig) noexcept {
    return {.style = rig.style, .gain = rig.gain};
}

RigLibraryPlan reconcileRigLibrary(const RigLibraryIndex& previous,
                                   std::vector<RigFileStat> found) {
    std::ranges::sort(found, [](const RigFileStat& a, const RigFileStat& b) {
        return rigFileBefore(a.file, b.file);
    });
    std::unordered_map<std::string_view, const RigLibraryEntry*> known;
    known.reserve(previous.entries.size());
    for (const RigLibraryEntry& entry : previous.entries) {
        known.emplace(entry.file, &entry);
    }
    RigLibraryPlan plan;
    plan.index.lastRecent = previous.lastRecent;
    plan.index.entries.reserve(found.size());
    for (RigFileStat& file : found) {
        const auto it = known.find(file.file);
        if (it != known.end() && it->second->size == file.size &&
            it->second->modified == file.modified) {
            plan.index.entries.push_back(*it->second);
            continue;
        }
        RigLibraryEntry entry;
        if (it != known.end()) {
            entry.favourite = it->second->favourite;
            entry.recent = it->second->recent;
        }
        entry.file = std::move(file.file);
        entry.size = file.size;
        entry.modified = file.modified;
        plan.toRead.push_back(plan.index.entries.size());
        plan.index.entries.push_back(std::move(entry));
    }
    return plan;
}

std::string libraryFileNameFor(std::string_view name, std::string_view extension,
                               std::string_view fallback,
                               const std::function<bool(std::string_view)>& taken) {
    const std::size_t room = kMaxRigFileName - extension.size() - 8; // " 99999"
    const std::string stem = stemFor(name, room, fallback);
    std::string file = stem + std::string(extension);
    for (int n = 2; taken && taken(file); ++n) {
        file = std::format("{} {}{}", stem, n, extension);
    }
    return file;
}

std::string rigFileNameFor(std::string_view name,
                           const std::function<bool(std::string_view)>& taken) {
    return libraryFileNameFor(name, kRigFileExtension, "rig", taken);
}

std::vector<std::string> rigLibraryLabels(const RigLibraryIndex& index) {
    std::vector<std::string> labels;
    labels.reserve(index.entries.size());
    std::unordered_set<std::string> used;
    used.reserve(index.entries.size());
    // A name written plainly keeps its label however many follow it, so first
    // reserve every base, then number the repeats.
    std::vector<std::string> bases;
    bases.reserve(index.entries.size());
    for (const RigLibraryEntry& entry : index.entries) {
        bases.push_back(entry.name.empty() ? stemOfFile(entry.file) : entry.name);
        used.insert(bases.back());
    }
    std::unordered_map<std::string, int> next; // the number the next repeat tries
    next.reserve(index.entries.size());
    std::unordered_set<std::string> placed;
    placed.reserve(index.entries.size());
    for (const std::string& base : bases) {
        if (placed.insert(base).second) {
            labels.push_back(base);
            continue;
        }
        int& number = next.try_emplace(base, 2).first->second;
        std::string label;
        do {
            label = std::format("{} ({})", base, number);
            ++number;
        } while (used.contains(label));
        used.insert(label);
        labels.push_back(std::move(label));
    }
    return labels;
}

std::vector<std::size_t> filterRigLibrary(const RigLibraryIndex& index,
                                          const std::vector<std::string>& labels,
                                          const RigLibraryFilter& filter) {
    std::vector<std::string> words;
    {
        const std::string text = lowered(filter.text);
        std::size_t at = 0;
        while (at < text.size()) {
            const std::size_t start = text.find_first_not_of(' ', at);
            if (start == std::string::npos) {
                break;
            }
            const std::size_t end = std::min(text.find(' ', start), text.size());
            words.push_back(text.substr(start, end - start));
            at = end;
        }
    }
    std::vector<std::size_t> kept;
    for (std::size_t i = 0; i < index.entries.size(); ++i) {
        const RigLibraryEntry& entry = index.entries[i];
        if ((filter.style && entry.tags.style != filter.style) ||
            (filter.gain && entry.tags.gain != filter.gain) ||
            (filter.favouritesOnly && !entry.favourite) ||
            (filter.recentOnly && entry.recent == 0)) {
            continue;
        }
        if (!words.empty()) {
            const std::string haystack = lowered(labels[i]) + '\n' + lowered(entry.file);
            if (!std::ranges::all_of(words, [&](const std::string& word) {
                    return haystack.find(word) != std::string::npos;
                })) {
                continue;
            }
        }
        kept.push_back(i);
    }
    if (filter.recentOnly) {
        std::ranges::sort(kept, [&](std::size_t a, std::size_t b) {
            return index.entries[a].recent > index.entries[b].recent;
        });
    } else {
        std::ranges::sort(kept, [&](std::size_t a, std::size_t b) {
            const std::string la = lowered(labels[a]);
            const std::string lb = lowered(labels[b]);
            return la != lb ? la < lb : rigFileBefore(index.entries[a].file, index.entries[b].file);
        });
    }
    return kept;
}

} // namespace ghostnote::core

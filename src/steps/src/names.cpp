// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/steps/names.hpp>

#include <algorithm>
#include <cctype>
#include <utility>

namespace ghostnote::steps {

namespace {

std::string lowercase(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// The edits (a letter added, dropped, changed, or two swapped) that turn `a`
// into `b`.
std::size_t editDistance(std::string_view a, std::string_view b) {
    std::vector<std::size_t> before(b.size() + 1);
    std::vector<std::size_t> previous(b.size() + 1);
    std::vector<std::size_t> current(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) {
        previous[j] = j;
    }
    for (std::size_t i = 1; i <= a.size(); ++i) {
        current[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const std::size_t change = a[i - 1] == b[j - 1] ? 0 : 1;
            current[j] = std::min({previous[j] + 1, current[j - 1] + 1, previous[j - 1] + change});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                current[j] = std::min(current[j], before[j - 2] + 1);
            }
        }
        before.swap(previous);
        previous.swap(current);
    }
    return previous[b.size()];
}

// Whether one of the two holds the other, the shorter having three letters at
// least, so that "up" is not near every name with "up" in it.
bool holds(std::string_view a, std::string_view b) {
    const std::string_view shorter = a.size() < b.size() ? a : b;
    const std::string_view longer = a.size() < b.size() ? b : a;
    return shorter.size() >= 3 && longer.contains(shorter);
}

template <typename Name>
std::vector<std::string> nearest(std::string_view word, std::span<const Name> names,
                                 std::size_t most) {
    const std::string wanted = lowercase(word);
    // (rank, the name's place): holding first, then the fewer edits.
    std::vector<std::pair<std::size_t, std::size_t>> found;
    const std::size_t allowed = std::max<std::size_t>(1, wanted.size() / 3);
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (names[i] == word) { // the word itself is not another name
            continue;
        }
        const std::string name = lowercase(names[i]);
        if (holds(wanted, name) || name == wanted) {
            found.emplace_back(0, i);
        } else if (const std::size_t edits = editDistance(wanted, name); edits <= allowed) {
            found.emplace_back(edits, i);
        }
    }
    std::ranges::stable_sort(found, {}, &std::pair<std::size_t, std::size_t>::first);
    std::vector<std::string> out;
    for (const auto& [rank, i] : found) {
        if (out.size() == most) {
            break;
        }
        out.emplace_back(names[i]);
    }
    return out;
}

} // namespace

std::vector<std::string> instrumentPresetIds() {
    std::vector<std::string> ids;
    for (const core::InstrumentPreset& preset : core::instrumentPresets()) {
        ids.emplace_back(preset.id);
    }
    return ids;
}

std::vector<std::string> tuningPresetIds() {
    std::vector<std::string> names;
    for (const std::string_view name : core::Tuning::presetNames()) {
        names.emplace_back(name);
    }
    return names;
}

std::vector<std::string> keyNames() {
    std::vector<std::string> names;
    for (const core::KeyMode mode : {core::KeyMode::Major, core::KeyMode::Minor}) {
        for (int fifths = -core::KeySignature::kMaxFifths; fifths <= core::KeySignature::kMaxFifths;
             ++fifths) {
            names.push_back(core::KeySignature(fifths, mode).toString());
        }
    }
    return names;
}

std::vector<std::string> nearestNames(std::string_view word,
                                      std::span<const std::string_view> names, std::size_t most) {
    return nearest(word, names, most);
}

std::vector<std::string> nearestNames(std::string_view word, std::span<const std::string> names,
                                      std::size_t most) {
    return nearest(word, names, most);
}

} // namespace ghostnote::steps

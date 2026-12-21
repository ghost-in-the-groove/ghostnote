// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/symbol_drawings.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ghostnote::notation {

namespace {

// Calls `use` with the member that holds the choice of kSymbolChoices[index].
template <class Drawings, class Use>
void withChoice(Drawings& drawings, std::size_t index, Use use) {
    switch (index) {
    case 0:
        use(drawings.vibrato);
        break;
    case 1:
        use(drawings.bend);
        break;
    case 2:
        use(drawings.legato);
        break;
    case 3:
        use(drawings.slide);
        break;
    case 4:
        use(drawings.tie);
        break;
    case 5:
        use(drawings.ornament);
        break;
    case 6:
        use(drawings.palmMute);
        break;
    case 7:
        use(drawings.letRing);
        break;
    default:
        use(drawings.stroke);
        break;
    }
}
static_assert(kSymbolChoices.size() == 9);

std::size_t indexOf(std::string_view symbol) noexcept {
    return static_cast<std::size_t>(
        std::ranges::find(kSymbolChoices, symbol, &SymbolChoice::symbol) - kSymbolChoices.begin());
}

std::size_t valueAt(const SymbolDrawings& drawings, std::size_t index) noexcept {
    std::size_t value = 0;
    withChoice(drawings, index, [&](auto choice) { value = static_cast<std::size_t>(choice); });
    return value;
}

} // namespace

bool SymbolDrawings::choose(std::string_view symbol, std::string_view drawing) noexcept {
    const std::size_t index = indexOf(symbol);
    if (index == kSymbolChoices.size()) {
        return false;
    }
    const auto names = kSymbolChoices.at(index).drawings();
    const auto found = std::ranges::find(names, drawing);
    if (found == names.end()) {
        return false;
    }
    withChoice(*this, index, [&]<class Choice>(Choice& choice) {
        choice = static_cast<Choice>(found - names.begin());
    });
    return true;
}

std::string_view SymbolDrawings::chosen(std::string_view symbol) const noexcept {
    const std::size_t index = indexOf(symbol);
    return index == kSymbolChoices.size()
               ? std::string_view()
               : kSymbolChoices.at(index).names.at(valueAt(*this, index));
}

std::string SymbolDrawings::toString() const {
    std::string text;
    for (std::size_t i = 0; i < kSymbolChoices.size(); ++i) {
        if (const std::size_t value = valueAt(*this, i); value != 0) {
            text += text.empty() ? "" : ",";
            text += kSymbolChoices.at(i).symbol;
            text += '=';
            text += kSymbolChoices.at(i).names.at(value);
        }
    }
    return text;
}

std::optional<SymbolDrawings> SymbolDrawings::parse(std::string_view text) {
    SymbolDrawings drawings;
    while (!text.empty()) {
        const std::string_view choice = text.substr(0, text.find(','));
        text.remove_prefix(std::min(text.size(), choice.size() + 1));
        const std::size_t equals = choice.find('=');
        if (equals == std::string_view::npos ||
            !drawings.choose(choice.substr(0, equals), choice.substr(equals + 1))) {
            return std::nullopt;
        }
    }
    return drawings;
}

} // namespace ghostnote::notation

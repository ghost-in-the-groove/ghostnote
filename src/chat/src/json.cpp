// SPDX-License-Identifier: AGPL-3.0-or-later
#include "json.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace ghostnote::chat::json {
namespace {
bool valid(yyjson_val* value, unsigned depth) {
    if (!yyjson_is_ctn(value)) {
        return true;
    }
    if (depth == 64) {
        return false;
    }
    if (yyjson_is_arr(value)) {
        auto it = yyjson_arr_iter_with(value);
        while (auto* child = yyjson_arr_iter_next(&it)) {
            if (!valid(child, depth + 1)) {
                return false;
            }
        }
        return true;
    }
    std::vector<std::string_view> keys;
    keys.reserve(yyjson_obj_size(value));
    auto it = yyjson_obj_iter_with(value);
    while (auto* key = yyjson_obj_iter_next(&it)) {
        keys.push_back(text(key));
        if (!valid(yyjson_obj_iter_get_val(key), depth + 1)) {
            return false;
        }
    }
    std::ranges::sort(keys);
    return std::ranges::adjacent_find(keys) == keys.end();
}

std::string take(char* data) {
    std::unique_ptr<char, decltype(&std::free)> bytes(data, &std::free);
    if (!bytes) {
        throw std::runtime_error("Cannot encode JSON");
    }
    return bytes.get();
}
} // namespace

Document parse(std::string_view input) {
    // yyjson parses iteratively. Bound allocation by the frame size first,
    // then limit nodes and depth before any consumer can traverse the tree.
    Document doc(nullptr, &yyjson_doc_free);
    if (!input.empty() && input.size() <= kMaxBytes) {
        doc.reset(yyjson_read(input.data(), input.size(), YYJSON_READ_NOFLAG));
        if (doc && (yyjson_doc_get_val_count(doc.get()) > 65536 ||
                    !valid(yyjson_doc_get_root(doc.get()), 0))) {
            doc.reset();
        }
    }
    return doc;
}

yyjson_val* member(yyjson_val* object, std::string_view key) {
    return yyjson_obj_getn(object, key.data(), key.size());
}

std::string_view text(yyjson_val* value) {
    return yyjson_is_str(value) ? std::string_view(yyjson_get_str(value), yyjson_get_len(value))
                                : std::string_view{};
}

std::string quote(std::string_view value) {
    yyjson_mut_val string{};
    yyjson_mut_set_strn(&string, value.empty() ? "" : value.data(), value.size());
    return take(yyjson_mut_val_write(&string, YYJSON_WRITE_NOFLAG, nullptr));
}

std::string write(yyjson_val* value) {
    return take(yyjson_val_write(value, YYJSON_WRITE_NOFLAG, nullptr));
}
} // namespace ghostnote::chat::json

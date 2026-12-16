// SPDX-License-Identifier: AGPL-3.0-or-later
#include "nam_about.hpp"

#include <ghostnote/audio/nam_captures.hpp>

#include "json.hpp"

#include <cmath>
#include <exception>
#include <format>
#include <string>
#include <utility>

namespace ghostnote::audio {

namespace {

using Json = nlohmann::json;

// Takes what a capture's file says of itself as the parser goes through it,
// keeping nothing else: the weights, nearly all of a file, are passed over.
// Stops at the first thing that makes it a file that is not played.
class AboutReader final : public nlohmann::json_sax<Json> {
public:
    [[nodiscard]] std::expected<CaptureAbout, std::string> take(bool parsed) {
        if (!refusal_.empty()) {
            return std::unexpected(std::move(refusal_));
        }
        if (!parsed) {
            return std::unexpected(std::string("is not JSON"));
        }
        if (about_.architecture.empty() || !version_ || !config_ || !weights_) {
            return std::unexpected(std::string("holds no network"));
        }
        about_.twoSizes = about_.architecture == "SlimmableContainer" && submodels_ > 1;
        return std::move(about_);
    }

    bool null() override { return true; }
    bool boolean(bool) override { return true; }
    bool number_integer(number_integer_t value) override {
        return number(static_cast<double>(value));
    }
    bool number_unsigned(number_unsigned_t value) override {
        return number(static_cast<double>(value));
    }
    bool number_float(number_float_t value, const string_t&) override { return number(value); }
    bool string(string_t& value) override {
        if (key_ == "version" && value.size() > detail::kMaxVersionText) {
            return refuse(detail::kVersionRefusal);
        }
        if (depth_ == 1) {
            if (key_ == "architecture") {
                about_.architecture = core::assetText(value);
            } else if (key_ == "version") {
                version_ = true;
            }
        } else if (depth_ == 2 && rootKey_ == "metadata") {
            for (const auto& [name, text] :
                 {std::pair{"name", &about_.name}, std::pair{"modeled_by", &about_.modeledBy},
                  std::pair{"gear_make", &about_.gearMake},
                  std::pair{"gear_model", &about_.gearModel},
                  std::pair{"gear_type", &about_.gearType},
                  std::pair{"tone_type", &about_.toneType}}) {
                if (key_ == name) {
                    *text = core::assetText(value);
                }
            }
        }
        return true;
    }
    bool binary(binary_t&) override { return true; }
    bool key(string_t& name) override {
        // Only short names are looked for, so a long one is not kept.
        key_.assign(name, 0, 64);
        if (depth_ == 1) {
            rootKey_ = key_;
        } else if (depth_ == 2) {
            secondKey_ = key_;
        }
        return true;
    }
    bool start_object(std::size_t) override {
        if (key_ == "slimmable") {
            return refuse(detail::kSlimmableRefusal);
        }
        if (depth_ == 1 && rootKey_ == "config") {
            config_ = true;
        }
        if (depth_ == 3 && rootKey_ == "config" && secondKey_ == "submodels") {
            ++submodels_;
        }
        return open();
    }
    bool end_object() override { return close(); }
    bool start_array(std::size_t) override {
        if (depth_ == 0) {
            return refuse("holds no network");
        }
        if (depth_ == 1 && rootKey_ == "weights") {
            weights_ = true;
        }
        return open();
    }
    bool end_array() override { return close(); }
    bool parse_error(std::size_t, const std::string&, const Json::exception&) override {
        return false;
    }

private:
    bool refuse(std::string_view why) {
        refusal_ = why;
        return false;
    }
    bool number(double value) {
        if (depth_ == 1 && rootKey_ == "sample_rate" && value > 0.0 && std::isfinite(value)) {
            about_.rate = value;
        }
        return true;
    }
    bool open() {
        if (++depth_ > kMaxCaptureDepth) {
            return refuse(detail::kDeepRefusal);
        }
        // What is inside is not the value of the key before it.
        key_.clear();
        if (depth_ == 2) {
            secondKey_.clear();
        }
        return true;
    }
    bool close() {
        --depth_;
        key_.clear();
        return true;
    }

    CaptureAbout about_{};
    std::string refusal_;
    int depth_ = 0;
    std::string key_;       // the last key, until its value
    std::string rootKey_;   // of the value of the file being read
    std::string secondKey_; // and of the value inside it
    std::size_t submodels_ = 0;
    bool version_ = false;
    bool config_ = false;
    bool weights_ = false;
};

} // namespace

namespace detail {

bool nestsDeeperThan(std::span<const std::uint8_t> bytes, int most) noexcept {
    int depth = 0;
    bool text = false;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const std::uint8_t byte = bytes[i];
        if (text) {
            if (byte == '\\') {
                ++i; // the character after it ends no string
            } else if (byte == '"') {
                text = false;
            }
        } else if (byte == '"') {
            text = true;
        } else if (byte == '[' || byte == '{') {
            if (++depth > most) {
                return true;
            }
        } else if (byte == ']' || byte == '}') {
            --depth;
        }
    }
    return false;
}

} // namespace detail

std::expected<CaptureAbout, std::string> describeCapture(std::span<const std::uint8_t> bytes) {
    try {
        AboutReader reader;
        const bool parsed = Json::sax_parse(bytes.begin(), bytes.end(), &reader);
        return reader.take(parsed);
    } catch (const std::exception& error) {
        return std::unexpected(std::format("cannot be read: {}", error.what()));
    }
}

} // namespace ghostnote::audio

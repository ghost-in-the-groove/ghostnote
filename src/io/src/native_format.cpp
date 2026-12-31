// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_captures.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/mix_parameter_facts.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/rig_library.hpp>
#include <ghostnote/core/version.hpp>
#include <ghostnote/core/well_formed.hpp>
#include <ghostnote/io/native_format.hpp>

#include "archive.hpp"
#include "chord_pool.hpp"
#include "import_budget.hpp"
#include "import_finish.hpp"
#include "utf8.hpp"
#include <yyjson.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace ghostnote::io {

namespace {

using namespace core;

constexpr std::string_view kFormatName = "ghostnote";
// A rig file's rig.json says it is one (ADR-0414).
constexpr std::string_view kRigFormatName = "ghostnote-rig";
// A preset file says it is one (ADR-0457).
constexpr std::string_view kPresetFormatName = "ghostnote-preset";
// "generator" is this name and the version: "Ghostnote 0.1.0".
constexpr std::string_view kGeneratorName = "Ghostnote ";

// Enumerations are written by their names in the model (core::EnumNames), so
// renaming one there changes the format.

[[nodiscard]] constexpr std::optional<unsigned> parseHexNibble(char ch) noexcept {
    if (ch >= '0' && ch <= '9') {
        return static_cast<unsigned>(ch - '0');
    }
    if (ch >= 'a' && ch <= 'f') {
        return static_cast<unsigned>(ch - 'a' + 10);
    }
    if (ch >= 'A' && ch <= 'F') {
        return static_cast<unsigned>(ch - 'A' + 10);
    }
    return std::nullopt;
}

// ============================================================================
// Writing
// ============================================================================

// song.json in yyjson's compact form, written while the song is walked: the
// text grows a value at a time, with no tree of values before it (on a large
// song the tree took four times the text, and yyjson reserved the text at
// three times its size).
class JsonOut {
public:
    [[nodiscard]] std::string take() && { return std::move(text_); }

    void beginObject() {
        separate();
        text_ += '{';
        first_ = true;
    }
    void endObject() {
        text_ += '}';
        first_ = false;
    }
    void beginArray() {
        separate();
        text_ += '[';
        first_ = true;
    }
    void endArray() {
        text_ += ']';
        first_ = false;
    }

    /// An object's key, which the next value goes with.
    void key(std::string_view name) {
        separate();
        quoted(name);
        text_ += ':';
        first_ = true;
    }
    void string(std::string_view value) {
        separate();
        quoted(value);
    }
    void integer(std::int64_t value) {
        separate();
        std::array<char, 24> digits{};
        const char* end = std::to_chars(digits.data(), digits.data() + digits.size(), value).ptr;
        text_.append(digits.data(), static_cast<std::size_t>(end - digits.data()));
    }
    /// As yyjson writes a number: the shortest text that reads back the same.
    /// Infinities and NaN are not JSON, and cannot be written.
    void real(double value) {
        if (!std::isfinite(value)) {
            throw std::runtime_error("cannot write song.json: a number that is not finite");
        }
        separate();
        yyjson_val number{};
        yyjson_set_real(&number, value);
        std::array<char, 48> digits{};
        const char* end = yyjson_write_number(&number, digits.data());
        if (end == nullptr) {
            throw std::runtime_error("cannot write song.json");
        }
        text_.append(digits.data(), static_cast<std::size_t>(end - digits.data()));
    }
    void boolean(bool value) {
        separate();
        text_ += value ? "true" : "false";
    }

private:
    void separate() {
        if (!first_) {
            text_ += ',';
        }
        first_ = false;
    }

    // Escapes what yyjson escapes: quotes, backslashes and control
    // characters; the rest of the UTF-8 text is copied. Text that is not
    // UTF-8 cannot be written, as with yyjson.
    void quoted(std::string_view value) {
        static constexpr std::string_view kHex = "0123456789ABCDEF";
        text_ += '"';
        std::size_t copied = 0; // value[copied, i) still to append
        for (std::size_t i = 0; i < value.size();) {
            const auto byte = static_cast<unsigned char>(value[i]);
            if (byte >= 0x80U) {
                const std::size_t length = detail::utf8SequenceLength(value, i);
                if (length == 0) {
                    throw std::runtime_error("cannot write song.json: text that is not UTF-8");
                }
                i += length;
                continue;
            }
            if (byte >= 0x20U && byte != '"' && byte != '\\') {
                ++i;
                continue;
            }
            text_.append(value.substr(copied, i - copied));
            switch (byte) {
            case '"':
                text_ += "\\\"";
                break;
            case '\\':
                text_ += "\\\\";
                break;
            case '\b':
                text_ += "\\b";
                break;
            case '\t':
                text_ += "\\t";
                break;
            case '\n':
                text_ += "\\n";
                break;
            case '\f':
                text_ += "\\f";
                break;
            case '\r':
                text_ += "\\r";
                break;
            default:
                text_ += "\\u00";
                text_ += kHex[byte >> 4U];
                text_ += kHex[byte & 0x0FU];
                break;
            }
            copied = ++i;
        }
        text_.append(value.substr(copied));
        text_ += '"';
    }

    std::string text_;
    bool first_ = true;
};

class Writer {
public:
    std::string write(const Song& song) {
        out_.beginObject();
        text("format", kFormatName);
        integer("formatVersion", kNativeFormatVersion);
        text("generator", std::format("{}{}", kGeneratorName, version()));
        info(song.info());
        out_.key("tempo");
        out_.beginObject();
        tempoFields(song.startTempo());
        out_.endObject();
        layoutSettings(song.layoutSettings());

        out_.key("measures");
        out_.beginArray();
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            header(song.measureHeader(m));
        }
        out_.endArray();
        layouts(song.measureLayouts(LayoutScope::song()));
        loops(song.loops());
        buses(song);
        recording(song.recording());

        out_.key("tracks");
        out_.beginArray();
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            track(song.track(t));
        }
        out_.endArray();
        assetList();
        out_.endObject();
        return std::move(out_).take();
    }

    // A rig file's rig.json (ADR-0414): one rig as song.json writes it, and
    // the assets it plays.
    std::string writeRig(const Rig& value, const RigTags& tags) {
        out_.beginObject();
        text("format", kRigFormatName);
        integer("formatVersion", kNativeFormatVersion);
        text("generator", std::format("{}{}", kGeneratorName, version()));
        if (tags.style || tags.gain) {
            // The player's tags travel with the file (ADR-0441, section 4).
            out_.key("tags");
            out_.beginObject();
            if (tags.style) {
                text("style", nameOf(*tags.style));
            }
            if (tags.gain) {
                text("gain", nameOf(*tags.gain));
            }
            out_.endObject();
        }
        out_.key("rig");
        rig(value, false);
        assetList();
        out_.endObject();
        return std::move(out_).take();
    }

    // A preset file (ADR-0457): its name, its tags, and its one effect or its
    // chain written as a song's chain writes them, with no identifier and no
    // changes during the song.
    std::string writePreset(const PresetFile& preset) {
        out_.beginObject();
        text("format", kPresetFormatName);
        integer("formatVersion", kNativeFormatVersion);
        text("generator", std::format("{}{}", kGeneratorName, version()));
        text("name", preset.name);
        if (!preset.tags.empty()) {
            out_.key("tags");
            out_.beginArray();
            for (const std::string& tag : preset.tags) {
                out_.string(tag);
            }
            out_.endArray();
        }
        if (preset.chain) {
            out_.key("chain");
            out_.beginArray();
            for (const Effect& effect : preset.effects) {
                out_.beginObject();
                effectFields(effect);
                out_.endObject();
            }
            out_.endArray();
        } else {
            out_.key("effect");
            out_.beginObject();
            effectFields(preset.effects.front());
            out_.endObject();
        }
        out_.endObject();
        return std::move(out_).take();
    }

    /// The assets the blocks written play, each once, in the order first
    /// played: the archive's entries beside song.json. But not those that come
    /// with the program (ADR-0436), which are named there and not carried, nor
    /// those missing, which are only described there (ADR-0447).
    [[nodiscard]] std::vector<AssetRef> assets() const {
        std::vector<AssetRef> carried;
        for (const AssetRef& asset : assets_) {
            if (!asset->missing() && builtinNameOf(*asset).empty()) {
                carried.push_back(asset);
            }
        }
        return carried;
    }

private:
    void text(std::string_view key, std::string_view value) {
        out_.key(key);
        out_.string(value);
    }
    void textIfAny(std::string_view key, std::string_view value) {
        if (!value.empty()) {
            text(key, value);
        }
    }
    void integer(std::string_view key, std::int64_t value) {
        out_.key(key);
        out_.integer(value);
    }
    void flag(std::string_view key, bool value) {
        if (value) {
            out_.key(key);
            out_.boolean(true);
        }
    }
    // Whole numbers are written without a fraction ("120", not "120.0").
    void number(std::string_view key, double value) {
        if (std::trunc(value) == value && std::abs(value) < 1e15) {
            integer(key, static_cast<std::int64_t>(value));
        } else {
            out_.key(key);
            out_.real(value);
        }
    }
    template <NamedEnum Enum>
    void enumIfNot(std::string_view key, Enum value, Enum skip) {
        if (value != skip) {
            text(key, nameOf(value));
        }
    }

    void info(const SongInfo& info) {
        out_.key("info");
        out_.beginObject();
        textIfAny("title", info.title);
        textIfAny("subtitle", info.subtitle);
        textIfAny("artist", info.artist);
        textIfAny("album", info.album);
        textIfAny("words", info.words);
        textIfAny("music", info.music);
        textIfAny("copyright", info.copyright);
        textIfAny("transcriber", info.transcriber);
        textIfAny("notes", info.notes);
        out_.endObject();
    }

    // The measures of a scope whose layout is not the default (ADR-0152), as
    // "layout"; nothing for a scope that holds none.
    // How the track's volume, pan and sends change during the song (ADR-0191,
    // ADR-0456): each
    // change names its parameter by the key that holds its value. Its program
    // changes (ADR-0208) go under "programChanges", so that a reader that does
    // not know them opens the song without them.
    void mixChanges(const std::vector<MixChange>& changes) {
        const auto programs =
            std::ranges::count(changes, MixParameter::Program, &MixChange::parameter);
        changeList("mixChanges", changes, false, std::ssize(changes) - programs);
        changeList("programChanges", changes, true, programs);
    }

    // The `count` changes of `changes` that are program changes, or that are
    // not, as `key`; nothing when there are none.
    void changeList(std::string_view key, const std::vector<MixChange>& changes, bool programs,
                    std::ptrdiff_t count) {
        if (count == 0) {
            return;
        }
        out_.key(key);
        out_.beginArray();
        for (const MixChange& change : changes) {
            if ((change.parameter == MixParameter::Program) != programs) {
                continue;
            }
            out_.beginObject();
            integer("measure", static_cast<std::int64_t>(change.measure));
            if (!change.offset.isZero()) {
                text("offset", change.offset.toString());
            }
            if (programs) {
                integer("program", static_cast<std::int64_t>(change.value));
            } else {
                number(nameOf(change.parameter), change.value);
                flag("gradual", change.gradual);
            }
            out_.endObject();
        }
        out_.endArray();
    }

    // A chain of effects (ADR-0340) as `key`; nothing when it is empty. Each
    // effect names its kind, says when it is bypassed and gives only the
    // parameters away from their default, by name; a choice by the name of
    // what it chooses (ADR-0341); and how they change during the song as
    // "changes" (ADR-0342), only when they do. Its "id" (ADR-0415) comes
    // first, only when it is not its place in the chain plus one: what a
    // reader gives an effect without one.
    void effects(std::string_view key, const std::vector<Effect>& chain) {
        if (chain.empty()) {
            return;
        }
        out_.key(key);
        out_.beginArray();
        for (std::size_t e = 0; e < chain.size(); ++e) {
            const Effect& effect = chain[e];
            out_.beginObject();
            if (effect.id != e + 1) {
                integer("id", effect.id);
            }
            effectFields(effect);
            effectChanges(effect.changes, effectParameters(effect.kind));
            out_.endObject();
        }
        out_.endArray();
    }

    // An effect's kind, "bypassed" when it is and its parameters away from
    // their defaults, by name, into the object being written.
    void effectFields(const Effect& effect) {
        text("kind", nameOf(effect.kind));
        flag("bypassed", effect.bypassed);
        const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            if (effect.values[p] != parameters[p].initial) {
                parameterValue(parameters[p].name, parameters[p], effect.values[p]);
            }
        }
    }

    // Where a track changes rig (ADR-0410, section 5) as "rigChanges":
    // each its "measure", "offset" when not 0, the "rig" by its identifier
    // and a "snapshot" slot when it names one; nothing when it has none.
    void rigChanges(const std::vector<RigChange>& changes) {
        if (changes.empty()) {
            return;
        }
        out_.key("rigChanges");
        out_.beginArray();
        for (const RigChange& change : changes) {
            out_.beginObject();
            integer("measure", static_cast<std::int64_t>(change.measure));
            if (!change.offset.isZero()) {
                text("offset", change.offset.toString());
            }
            integer("rig", static_cast<std::int64_t>(change.rig));
            if (change.snapshot) {
                integer("snapshot", static_cast<std::int64_t>(*change.snapshot));
            }
            out_.endObject();
        }
        out_.endArray();
    }

    // A track's rigs (ADR-0410) as "rigs"; nothing when it has none. A rig
    // gives its "id", "name", its "trim" in dB when not 0, its "blocks" when
    // it has some, and "nextId"
    // only when a block removed would otherwise give its identifier again.
    // A block is written as an effect is, with its "id", "from" only where
    // a cable is written and "at" only when the player put it on the board.
    void rigs(const std::vector<Rig>& value) {
        if (value.empty()) {
            return;
        }
        out_.key("rigs");
        out_.beginArray();
        for (const Rig& each : value) {
            rig(each, true);
        }
        out_.endArray();
    }

    // A rig as song.json holds it. Its lanes (the changes of its blocks and
    // macros during the song, ADR-0342) are measures of a song: a rig file,
    // written with `lanes` false, holds none.
    void rig(const Rig& value, bool lanes) {
        out_.beginObject();
        integer("id", value.id);
        text("name", value.name);
        if (value.trim != 0.0) {
            number("trim", value.trim);
        }
        RigBlockId highest = 0;
        if (!value.blocks.empty()) {
            out_.key("blocks");
            out_.beginArray();
            for (const RigBlock& block : value.blocks) {
                highest = std::max(highest, block.id);
                rigBlock(block, lanes);
            }
            out_.endArray();
        }
        if (value.nextBlock != highest + 1) {
            integer("nextId", value.nextBlock);
        }
        rigMacros(value, lanes);
        rigSnapshots(value);
        out_.endObject();
    }

    // A rig's macros (ADR-0410, section 2) as "macros", only the slots in use.
    void rigMacros(const Rig& value, bool lanes) {
        if (value.macros.empty()) {
            return;
        }
        out_.key("macros");
        out_.beginArray();
        for (const RigMacro& macro : value.macros) {
            out_.beginObject();
            integer("slot", macro.slot);
            text("name", macro.name);
            number("value", macro.value);
            if (!macro.targets.empty()) {
                out_.key("targets");
                out_.beginArray();
                for (const MacroTarget& target : macro.targets) {
                    const RigBlock* block = value.find(target.block);
                    const EffectParameter& parameter =
                        effectParameters(block->effect.kind)[target.parameter];
                    out_.beginObject();
                    integer("block", target.block);
                    text("parameter", parameter.name);
                    number("from", target.from);
                    number("to", target.to);
                    out_.endObject();
                }
                out_.endArray();
            }
            if (lanes && !macro.changes.empty()) {
                out_.key("changes");
                out_.beginArray();
                for (const EffectChange& change : macro.changes) {
                    out_.beginObject();
                    integer("measure", static_cast<std::int64_t>(change.measure));
                    if (!change.offset.isZero()) {
                        text("offset", change.offset.toString());
                    }
                    number("value", change.value);
                    flag("gradual", change.gradual);
                    out_.endObject();
                }
                out_.endArray();
            }
            out_.endObject();
        }
        out_.endArray();
    }

    // A rig's snapshots as "snapshots": each its slot and name and only what
    // it changes.
    void rigSnapshots(const Rig& value) {
        if (value.snapshots.empty()) {
            return;
        }
        out_.key("snapshots");
        out_.beginArray();
        for (const RigSnapshot& snapshot : value.snapshots) {
            out_.beginObject();
            integer("slot", snapshot.slot);
            text("name", snapshot.name);
            if (!snapshot.values.empty()) {
                out_.key("values");
                out_.beginArray();
                for (const SnapshotValue& held : snapshot.values) {
                    const RigBlock* block = value.find(held.block);
                    const EffectParameter& parameter =
                        effectParameters(block->effect.kind)[held.parameter];
                    out_.beginObject();
                    integer("block", held.block);
                    text("parameter", parameter.name);
                    parameterValue("value", parameter, held.value);
                    out_.endObject();
                }
                out_.endArray();
            }
            if (!snapshot.macros.empty()) {
                out_.key("macros");
                out_.beginArray();
                for (const SnapshotMacro& held : snapshot.macros) {
                    out_.beginObject();
                    integer("macro", held.macro);
                    number("value", held.value);
                    out_.endObject();
                }
                out_.endArray();
            }
            if (!snapshot.switches.empty()) {
                out_.key("switches");
                out_.beginArray();
                for (const SnapshotSwitch& held : snapshot.switches) {
                    out_.beginObject();
                    integer("block", held.block);
                    out_.key("bypassed");
                    out_.boolean(held.bypassed);
                    out_.endObject();
                }
                out_.endArray();
            }
            out_.endObject();
        }
        out_.endArray();
    }

    // The song's assets (ADR-0414) as "assets", each by its hash with its
    // kind, its file's type, and its name, author and licence when it has
    // them; nothing when no block plays one. Two assets of one hash are one
    // entry: the first written says what it is. A missing file is listed as
    // any other: that the archive has no entry for it is what says so.
    void assetList() {
        if (assets_.empty()) {
            return;
        }
        out_.key("assets");
        out_.beginArray();
        for (const AssetRef& asset : assets_) {
            const AssetAbout& about = asset->about();
            out_.beginObject();
            text("hash", hexOf(asset->hash()));
            // One that comes with the program is named, not carried (ADR-0436).
            textIfAny("builtin", builtinNameOf(*asset));
            text("kind", nameOf(about.kind));
            text("type", about.extension);
            textIfAny("name", about.name);
            textIfAny("author", about.author);
            textIfAny("licence", about.licence);
            out_.endObject();
        }
        out_.endArray();
    }

    void rigBlock(const RigBlock& block, bool lanes) {
        out_.beginObject();
        integer("id", block.id);
        effectFields(block.effect);
        if (lanes) {
            effectChanges(block.effect.changes, effectParameters(block.effect.kind));
        }
        if (!block.from.empty()) {
            // A block by its identifier, the rig's input as "input"; a cable
            // to or from another port than the first as an object.
            out_.key("from");
            out_.beginArray();
            for (const RigCable& cable : block.from) {
                if (cable.fromPort == 0 && cable.toPort == 0) {
                    if (cable.from) {
                        out_.integer(*cable.from);
                    } else {
                        out_.string("input");
                    }
                    continue;
                }
                out_.beginObject();
                if (cable.from) {
                    integer("block", *cable.from);
                }
                if (cable.fromPort != 0) {
                    integer("port", cable.fromPort);
                }
                if (cable.toPort != 0) {
                    integer("into", cable.toPort);
                }
                out_.endObject();
            }
            out_.endArray();
        }
        if (block.at) {
            out_.key("at");
            out_.beginArray();
            out_.integer(block.at->x);
            out_.integer(block.at->y);
            out_.endArray();
        }
        if (block.circuit) {
            text("circuit", effectPresets(block.effect.kind)[*block.circuit].name);
        }
        if (!block.follows.empty()) {
            // The parameters that follow a score lane (ADR-0427), each by name.
            out_.key("follows");
            out_.beginArray();
            const std::span<const EffectParameter> parameters = effectParameters(block.effect.kind);
            for (const RigFollow& follow : block.follows) {
                out_.beginObject();
                text("parameter", parameters[follow.parameter].name);
                text("lane", nameOf(follow.source));
                out_.endObject();
            }
            out_.endArray();
        }
        if (!block.files.empty()) {
            // Its files by their hashes, listed in the song's "assets".
            out_.key("assets");
            out_.beginArray();
            for (const AssetRef& file : block.files) {
                out_.string(hexOf(file->hash()));
                const auto listed = std::ranges::find_if(
                    assets_, [&](const AssetRef& one) { return one->hash() == file->hash(); });
                if (listed == assets_.end()) {
                    assets_.push_back(file);
                } else if ((*listed)->missing() && !file->missing()) {
                    // One block misses what another has: the archive has it.
                    *listed = file->withAbout((*listed)->about());
                }
            }
            out_.endArray();
        }
        out_.endObject();
    }

    // `value` of `parameter` as `key`: a choice by the name of what it
    // chooses, any other value as a number.
    void parameterValue(std::string_view key, const EffectParameter& parameter, double value) {
        if (parameter.unit == ParameterUnit::Choice) {
            text(key, parameter.choices[static_cast<std::size_t>(value)]);
        } else if (std::isinf(value)) {
            // A ratio of infinity (ADR-0343): JSON has no number for it.
            text(key, "inf");
        } else {
            number(key, value);
        }
    }

    // An effect's changes during the song (ADR-0342) as "changes"; nothing
    // when it has none. Each names its parameter, as a mix change names its
    // place and says when it is gradual.
    void effectChanges(const std::vector<EffectChange>& changes,
                       std::span<const EffectParameter> parameters) {
        if (changes.empty()) {
            return;
        }
        out_.key("changes");
        out_.beginArray();
        for (const EffectChange& change : changes) {
            const EffectParameter& parameter = parameters[change.parameter];
            out_.beginObject();
            integer("measure", static_cast<std::int64_t>(change.measure));
            if (!change.offset.isZero()) {
                text("offset", change.offset.toString());
            }
            text("parameter", parameter.name);
            parameterValue("value", parameter, change.value);
            flag("gradual", change.gradual);
            out_.endObject();
        }
        out_.endArray();
    }

    // The chains of the reverb and delay buses and the master's (ADR-0340), as
    // "buses"; nothing when none holds an effect.
    void buses(const Song& song) {
        const auto values = enumValues<Bus>();
        const auto empty = [&](Bus bus) {
            return song.effects(ChainPlace::ofBus(bus)).empty();
        };
        if (std::ranges::all_of(values, empty)) {
            return;
        }
        out_.key("buses");
        out_.beginObject();
        for (const Bus bus : values) {
            effects(nameOf(bus), song.effects(ChainPlace::ofBus(bus)));
        }
        out_.endObject();
    }

    // How much of a track goes to each bus (ADR-0340), as "sends": only the
    // sends above 0, nothing when there are none.
    void sends(const TrackSends& value) {
        if (value == TrackSends{}) {
            return;
        }
        out_.key("sends");
        out_.beginObject();
        if (value.reverb != 0.0) {
            number("reverb", value.reverb);
        }
        if (value.delay != 0.0) {
            number("delay", value.delay);
        }
        out_.endObject();
    }

    // The passages saved to practise (ADR-0197), as "loops"; nothing when
    // there are none.
    void loops(const std::vector<NamedLoop>& loops) {
        if (loops.empty()) {
            return;
        }
        out_.key("loops");
        out_.beginArray();
        for (const NamedLoop& loop : loops) {
            out_.beginObject();
            text("name", loop.name);
            integer("first", static_cast<std::int64_t>(loop.first));
            integer("last", static_cast<std::int64_t>(loop.last));
            out_.endObject();
        }
        out_.endArray();
    }

    // The external audio recording attached to the song, if any; omitted
    // completely when none is attached so existing files stay unchanged.
    void recording(const std::optional<RecordingAttachment>& value) {
        if (!value) {
            return;
        }
        const RecordingAttachment& rec = *value;
        out_.key("recording");
        out_.beginObject();
        text("path", rec.path);
        if (std::ranges::any_of(rec.sha256, [](std::uint8_t byte) { return byte != 0; })) {
            static constexpr std::string_view kHex = "0123456789abcdef";
            std::array<char, 64> hex{};
            for (std::size_t i = 0; i < rec.sha256.size(); ++i) {
                const std::uint8_t byte = rec.sha256[i];
                hex[i * std::size_t{2}] = kHex[static_cast<std::size_t>(byte >> 4U)];
                hex[(i * std::size_t{2}) + 1] = kHex[static_cast<std::size_t>(byte & 0x0FU)];
            }
            text("sha256", std::string_view(hex.data(), hex.size()));
        }
        number("volume", rec.volume);
        out_.key("muted");
        out_.boolean(rec.muted);
        number("referenceA4Hz", rec.referenceA4Hz);
        if (rec.followsPlayOrder) {
            out_.key("followsPlayOrder");
            out_.boolean(true);
        }
        if (!rec.syncPoints.empty()) {
            out_.key("syncPoints");
            out_.beginArray();
            for (const RecordingSyncAnchor& point : rec.syncPoints) {
                out_.beginObject();
                integer("measure", static_cast<std::int64_t>(point.measure));
                if (point.occurrence != 0) {
                    integer("occurrence", static_cast<std::int64_t>(point.occurrence));
                }
                if (point.position != 0.0) {
                    number("position", point.position);
                }
                number("seconds", point.recordingSeconds);
                out_.endObject();
            }
            out_.endArray();
        }
        out_.endObject();
    }

    // The song's layout settings that are not the default (ADR-0153), as
    // "layoutSettings"; nothing when none is.
    void layoutSettings(const LayoutSettings& value) {
        const LayoutSettings defaults;
        if (value == defaults) {
            return;
        }
        out_.key("layoutSettings");
        out_.beginObject();
        const auto numberIfNot = [&](std::string_view key, double set, double otherwise) {
            if (set != otherwise) {
                number(key, set);
            }
        };
        numberIfNot("paperWidth", value.paperWidth, defaults.paperWidth);
        numberIfNot("paperHeight", value.paperHeight, defaults.paperHeight);
        numberIfNot("staffSpace", value.staffSpace, defaults.staffSpace);
        numberIfNot("margin", value.margin, defaults.margin);
        if (value.density) {
            integer("density", *value.density);
        }
        numberIfNot("staffDistance", value.staffDistance, defaults.staffDistance);
        numberIfNot("staffInkGap", value.staffInkGap, defaults.staffInkGap);
        numberIfNot("systemDistance", value.systemDistance, defaults.systemDistance);
        numberIfNot("systemInkGap", value.systemInkGap, defaults.systemInkGap);
        numberIfNot("lastSystemFill", value.lastSystemFill, defaults.lastSystemFill);
        out_.endObject();
    }

    void layouts(const MeasureLayouts& value) {
        if (!value) {
            return;
        }
        out_.key("layout");
        out_.beginArray();
        for (std::size_t m = 0; m < value->size(); ++m) {
            const MeasureLayout& layout = (*value)[m];
            if (layout.isDefault()) {
                continue;
            }
            out_.beginObject();
            integer("measure", static_cast<std::int64_t>(m));
            enumIfNot("break", layout.breakBefore, Break::Auto);
            if (layout.spacing != MeasureLayout::kDefaultSpacing) {
                integer("spacing", layout.spacing);
            }
            out_.endObject();
        }
        out_.endArray();
    }

    // A tempo's fields, in an object its caller opens.
    void tempoFields(const Tempo& value) {
        number("bpm", value.bpm());
        if (value.beatUnit() != Duration{}) {
            text("beatUnit", value.beatUnit().toString());
        }
    }

    void header(const MeasureHeader& value) {
        out_.beginObject();
        if (value.timeSignature != TimeSignature{}) {
            text("timeSignature", value.timeSignature.toString());
        }
        if (value.keySignature != KeySignature{}) {
            text("keySignature", value.keySignature.toString());
        }
        if (!value.tempoChanges.empty()) {
            out_.key("tempoChanges");
            out_.beginArray();
            for (const auto& change : value.tempoChanges) {
                out_.beginObject();
                tempoFields(change.tempo);
                if (!change.offset.isZero()) {
                    text("offset", change.offset.toString());
                }
                flag("gradual", change.gradual);
                out_.endObject();
            }
            out_.endArray();
        }
        flag("repeatStart", value.repeatStart);
        if (value.repeatEnd()) {
            integer("repeatTimes", value.repeatTimes);
        }
        if (value.alternateEndings != 0) {
            out_.key("alternateEndings");
            out_.beginArray();
            for (int time = 1; time <= MeasureHeader::kMaxEnding; ++time) {
                if (value.playedOnTime(time)) {
                    out_.integer(time);
                }
            }
            out_.endArray();
        }
        flag("doubleBar", value.doubleBar);
        enumIfNot("tripletFeel", value.tripletFeel, TripletFeel::None);
        // Each sign as the flag MeasureHeader names it ("segnoSegno").
        for (const NavigationSign sign : enumValues<NavigationSign>()) {
            flag(signField(sign), value.*signFlag(sign));
        }
        enumIfNot("jump", value.jump, JumpTo::None);
        if (value.jump != JumpTo::None) {
            enumIfNot("jumpThen", value.jumpThen, JumpThen::End);
        }
        textIfAny("section", value.section);
        out_.endObject();
    }

    void drumKit(const DrumKit& kit) {
        out_.key("drumKit");
        out_.beginObject();
        flag("brushes", kit.brushes);
        out_.key("sources");
        out_.beginArray();
        for (const auto& item : kit.sources) {
            out_.beginObject();
            text("piece", item.piece);
            text("technique", item.technique);
            integer("midi", item.midi);
            integer("line", item.line);
            integer("id", item.id);
            out_.endObject();
        }
        out_.endArray();
        out_.key("levels");
        out_.beginArray();
        for (std::size_t i = 0; i < kit.levels.size(); ++i) {
            const auto& level = kit.levels[i];
            if (level == DrumLevel{}) {
                continue;
            }
            out_.beginObject();
            integer("group", static_cast<int>(i));
            integer("volume", level.volume);
            integer("pan", level.pan);
            flag("mute", level.mute);
            flag("solo", level.solo);
            out_.endObject();
        }
        out_.endArray();
        if (!kit.microphones.empty()) {
            out_.key("microphones");
            out_.beginArray();
            for (const auto& microphone : kit.microphones) {
                out_.beginObject();
                integer("controller", microphone.controller);
                integer("level", microphone.level);
                out_.endObject();
            }
            out_.endArray();
        }
        out_.endObject();
    }
    void track(const Track& value) {
        out_.beginObject();
        text("name", value.name());
        textIfAny("shortName", value.shortName());
        textIfAny("icon", value.icon());
        text("colour", value.colour().hex()); // ADR-0419
        if (value.playingStyle() != PlayingStyle::Auto) {
            text("playingStyle", nameOf(value.playingStyle())); // ADR-0495
        }
        flag("steadyTakes", !value.variedTakes());              // ADR-0495
        flag("doubled", value.doubled());                       // ADR-0495
        flag("humanTouch", value.humanTouch());                 // ADR-0513
        flag("smartArticulations", value.smartArticulations()); // ADR-0514
        const Instrument& instrument = value.instrument();
        out_.key("instrument");
        out_.beginObject();
        textIfAny("name", instrument.name);
        text("kind", nameOf(instrument.kind));
        if (instrument.kit) {
            drumKit(*instrument.kit);
        }
        if (instrument.gpSounds) {
            out_.key("gpSounds");
            out_.beginArray();
            for (const auto& ref : *instrument.gpSounds) {
                out_.beginObject();
                integer("program", ref.program);
                textIfAny("patch", ref.patch);
                textIfAny("name", ref.name);
                out_.endObject();
            }
            out_.endArray();
        }
        if (instrument.midiProgram != 0) {
            integer("midiProgram", instrument.midiProgram);
        }
        if (instrument.writtenOffset != 0) {
            integer("writtenOffset", instrument.writtenOffset);
        }
        out_.endObject();

        if (const TrackMix& mix = value.mix(); mix != TrackMix{}) {
            out_.key("mix");
            out_.beginObject();
            if (mix.volume != TrackMix::kDefaultVolume) {
                number("volume", mix.volume);
            }
            if (mix.pan != 0.0) {
                number("pan", mix.pan);
            }
            flag("mute", mix.mute);
            flag("solo", mix.solo);
            flag("mono", mix.mono);
            out_.endObject();
        }
        mixChanges(value.mixChanges());
        rigs(value.rigs());
        rigChanges(value.rigChanges());
        effects("effects", value.effects());
        sends(value.sends());
        layouts(value.measureLayouts());

        out_.key("staves");
        out_.beginArray();
        for (std::size_t s = 0; s < value.staffCount(); ++s) {
            staff(value.staff(s));
        }
        out_.endArray();
        out_.endObject();
    }

    void staff(const Staff& value) {
        out_.beginObject();
        text("clef", nameOf(value.clef()));
        if (value.tuning()) {
            text("tuning", value.tuning()->toString());
        }
        if (value.capo() != 0) {
            integer("capo", value.capo());
        }
        // The measures that change the clef (ADR-0087), apart from their
        // content: a change can stand on an empty measure at the end.
        bool clefs = false;
        for (std::size_t m = 0; m < value.measureCount(); ++m) {
            if (const std::optional<Clef>& clef = value.measure(m).clef) {
                if (!clefs) {
                    out_.key("clefs");
                    out_.beginArray();
                    clefs = true;
                }
                out_.beginObject();
                integer("measure", static_cast<std::int64_t>(m));
                text("clef", nameOf(*clef));
                out_.endObject();
            }
        }
        if (clefs) {
            out_.endArray();
        }
        // The measures that retune the strings (ADR-0201).
        bool tunings = false;
        for (std::size_t m = 0; value.tuning() && m < value.measureCount(); ++m) {
            if (const SharedOptional<Tuning>& tuning = value.measure(m).tuning) {
                if (!tunings) {
                    out_.key("tunings");
                    out_.beginArray();
                    tunings = true;
                }
                out_.beginObject();
                integer("measure", static_cast<std::int64_t>(m));
                text("tuning", tuning->toString());
                out_.endObject();
            }
        }
        if (tunings) {
            out_.endArray();
        }
        // The measure repeats (ADR-0102), which stand on empty measures.
        bool repeats = false;
        for (std::size_t m = 0; m < value.measureCount(); ++m) {
            if (const MeasureRepeat repeat = value.measure(m).repeat;
                repeat != MeasureRepeat::None) {
                if (!repeats) {
                    out_.key("repeats");
                    out_.beginArray();
                    repeats = true;
                }
                out_.beginObject();
                integer("measure", static_cast<std::int64_t>(m));
                text("repeat", nameOf(repeat));
                out_.endObject();
            }
        }
        if (repeats) {
            out_.endArray();
        }
        std::size_t used = value.measureCount(); // trailing empty measures are omitted
        while (used > 0 && value.measure(used - 1).isEmpty()) {
            --used;
        }
        out_.key("measures");
        out_.beginArray();
        for (std::size_t m = 0; m < used; ++m) {
            measure(value.measure(m));
        }
        out_.endArray();
        out_.endObject();
    }

    void measure(const Measure& value) {
        std::size_t used = Measure::kMaxVoices; // trailing empty voices are omitted
        while (used > 0 && value.voices[used - 1].isEmpty()) {
            --used;
        }
        out_.beginArray();
        for (std::size_t v = 0; v < used; ++v) {
            out_.beginArray();
            for (const Beat& b : value.voices[v].beats) {
                beat(b);
            }
            out_.endArray();
        }
        out_.endArray();
    }

    void beat(const Beat& value) {
        out_.beginObject();
        text("duration", value.duration.toString());
        if (value.room != 0) { // ADR-0152: in staff spaces
            number("room", value.room / 4.0);
        }
        if (value.chord) {
            out_.key("chord");
            chord(*value.chord);
        }
        if (value.text) {
            text("text", *value.text);
        }
        // ADR-0084: "be-" joins the next syllable, "low_" is held; a line break
        // after them ends the line (ADR-0480).
        if (value.lyrics) {
            out_.key("lyrics");
            out_.beginArray();
            for (const Syllable& syllable : *value.lyrics) {
                std::string written = syllable.text;
                if (syllable.hyphen) {
                    written += '-';
                }
                if (syllable.extend) {
                    written += '_';
                }
                if (syllable.lineEnd) {
                    written += '\n';
                }
                out_.string(written);
            }
            out_.endArray();
        }
        if (!value.graces.empty()) {
            out_.key("graces");
            out_.beginArray();
            for (const Grace& g : value.graces) {
                grace(g);
            }
            out_.endArray();
        }
        if (!value.notes.empty()) {
            out_.key("notes");
            out_.beginArray();
            for (const Note& n : value.notes) {
                note(n);
            }
            out_.endArray();
        }
        if (value.effects != BeatEffects{}) {
            out_.key("effects");
            beatEffects(value.effects);
        }
        out_.endObject();
    }

    void chord(const ChordSymbol& value) {
        out_.beginObject();
        textIfAny("name", value.name);
        if (value.diagram) {
            out_.key("diagram");
            out_.beginObject();
            integer("firstFret", value.diagram->firstFret);
            out_.key("frets");
            out_.beginArray();
            for (const std::int8_t fret : value.diagram->frets) {
                out_.integer(fret);
            }
            out_.endArray();
            out_.endObject();
        }
        out_.endObject();
    }

    void grace(const Grace& value) {
        out_.beginObject();
        text("duration", value.duration.toString());
        if (!value.notes.empty()) {
            out_.key("notes");
            out_.beginArray();
            for (const Note& n : value.notes) {
                note(n);
            }
            out_.endArray();
        }
        flag("onBeat", value.onBeat);
        out_.endObject();
    }

    void note(const Note& value) {
        out_.beginObject();
        text("pitch", value.pitch.toString());
        if (value.drumArticulation) {
            integer("drumArticulation", value.drumArticulation);
        }
        if (value.drumSource) {
            integer("drumSource", value.drumSource);
        }
        if (value.position) {
            integer("string", value.position->string);
            integer("fret", value.position->fret);
        }
        if (value.effects != NoteEffects{}) {
            out_.key("effects");
            noteEffects(value.effects);
        }
        out_.endObject();
    }

    void curve(const BendCurve& value) {
        out_.beginArray();
        for (const BendPoint& point : value.points()) {
            out_.beginArray();
            out_.integer(point.position);
            out_.integer(point.cents);
            out_.endArray();
        }
        out_.endArray();
    }

    void noteEffects(const NoteEffects& fx) {
        out_.beginObject();
        if (!fx.bend.isEmpty()) {
            out_.key("bend");
            curve(fx.bend);
        }
        if (fx.harmonic != Harmonic{}) {
            out_.key("harmonic");
            out_.beginObject();
            text("kind", nameOf(fx.harmonic.kind));
            if (fx.harmonic.fretTenths != 0) {
                number("fret", fx.harmonic.fretTenths / 10.0);
            }
            out_.endObject();
        }
        if (fx.trill.isTrill()) {
            out_.key("trill");
            out_.beginObject();
            integer("semitones", fx.trill.semitones);
            text("speed", Duration(fx.trill.speed).toString());
            out_.endObject();
        }
        flag("tiedFromPrevious", fx.tiedFromPrevious);
        flag("legatoFromPrevious", fx.legatoFromPrevious);
        enumIfNot("slideIn", fx.slideIn, SlideIn::None);
        enumIfNot("slideOut", fx.slideOut, SlideOut::None);
        enumIfNot("vibrato", fx.vibrato, Vibrato::None);
        flag("palmMute", fx.palmMute);
        if (fx.palmMute.partial()) {
            integer("palmMutePercent", fx.palmMute.percent);
        }
        flag("deadNote", fx.deadNote);
        flag("ghost", fx.ghost);
        flag("letRing", fx.letRing);
        flag("staccato", fx.staccato);
        flag("staccatissimo", fx.staccatissimo);
        flag("tenuto", fx.tenuto);
        enumIfNot("accent", fx.accent, Accent::None);
        enumIfNot("ornament", fx.ornament, Ornament::None);
        enumIfNot("fingering", fx.fingering, Finger::None);
        enumIfNot("pluck", fx.pluck, Finger::None);
        enumIfNot("sticking", fx.sticking, Sticking::None);
        if (fx.hatPedal.isSet()) {
            integer("hatPedal", fx.hatPedal.value);
            if (fx.hatPedal.moves()) {
                integer("hatPedalTo", fx.hatPedal.to);
            }
        }
        enumIfNot("dynamic", fx.dynamic, Dynamic::MF);
        if (fx.velocity.isCustom()) {
            out_.key("velocity");
            out_.beginObject();
            text("mode", nameOf(fx.velocity.mode));
            integer("value", fx.velocity.value);
            out_.endObject();
        }
        if (fx.timing.isCustom()) {
            out_.key("timing");
            out_.beginObject();
            if (fx.timing.hasStartOffset()) {
                integer("startOffset", fx.timing.startOffset);
            }
            if (fx.timing.hasPlayedLength()) {
                integer("playedLength", fx.timing.playedLength);
            }
            out_.endObject();
        }
        out_.endObject();
    }

    void beatEffects(const BeatEffects& fx) {
        out_.beginObject();
        if (!fx.whammyBar.isEmpty()) {
            out_.key("whammyBar");
            curve(fx.whammyBar);
        }
        enumIfNot("pickStroke", fx.pickStroke, PickStroke::None);
        enumIfNot("strum", fx.strum, Strum::None);
        enumIfNot("strumStyle", fx.strumStyle, StrumStyle::Brush);
        if (fx.strumTiming != StrumTiming{}) {
            out_.key("strumTiming");
            out_.beginObject();
            integer("ticks", fx.strumTiming.ticks);
            if (fx.strumTiming.before != 0) {
                integer("before", fx.strumTiming.before);
            }
            out_.endObject();
        }
        enumIfNot("pickScrape", fx.pickScrape, PickScrape::None);
        if (fx.tremoloPicking) {
            text("tremoloPicking", Duration(*fx.tremoloPicking).toString());
        }
        enumIfNot("bassTechnique", fx.bassTechnique, BassTechnique::None);
        enumIfNot("barVibrato", fx.barVibrato, Vibrato::None);
        enumIfNot("pizzicato", fx.pizzicato, Pizzicato::None);
        flag("golpe", fx.golpe);
        flag("buzzRoll", fx.buzzRoll);
        enumIfNot("fade", fx.fade, Fade::None);
        enumIfNot("stress", fx.stress, Stress::None);
        enumIfNot("hairpin", fx.hairpin, Hairpin::None);
        enumIfNot("fermata", fx.fermata, Fermata::None);
        flag("slur", fx.slur);
        enumIfNot("ottava", fx.ottava, Ottava::None);
        enumIfNot("pedal", fx.pedal, Pedal::None);
        enumIfNot("breath", fx.breath, Breath::None);
        enumIfNot("wah", fx.wah, Wah::None);
        out_.endObject();
    }

    JsonOut out_;
    std::vector<AssetRef> assets_;
};

// ============================================================================
// Reading
// ============================================================================

// Where the reader is, kept as segments and only turned into text on error.
class JsonPath {
public:
    struct Segment {
        const char* key = nullptr; // nullptr: an array index
        std::size_t index = 0;
    };

    void push(Segment segment) { segments_.push_back(segment); }
    void pop() { segments_.pop_back(); }

    [[nodiscard]] std::string toString() const {
        std::string text;
        for (const auto& segment : segments_) {
            if (segment.key != nullptr) {
                if (!text.empty()) {
                    text += '.';
                }
                text += segment.key;
            } else {
                text += std::format("[{}]", segment.index);
            }
        }
        return text;
    }

private:
    std::vector<Segment> segments_;
};

// The keys of an effect in a chain that are not its parameters, and of a
// block of a rig (ADR-0410).
constexpr auto kEffectKeys = std::to_array<std::string_view>({"kind", "bypassed", "changes", "id"});
// The keys of an effect of a preset that are not its parameters (ADR-0457).
constexpr auto kPresetEffectKeys = std::to_array<std::string_view>({"kind", "bypassed"});
constexpr auto kBlockKeys = std::to_array<std::string_view>(
    {"kind", "bypassed", "changes", "id", "from", "at", "circuit", "follows", "assets"});
// The highest identifier of a rig or a block song.json holds.
constexpr std::int64_t kMaxRigIdentifier = std::numeric_limits<std::int32_t>::max();
// The most problems of the list of files told one by one.
constexpr std::size_t kMostListWarnings = 8;

// The archive's entries a reader takes assets from, by their names: nothing
// for one missing; throws FormatError for one damaged or too large.
using AssetEntries = std::function<std::optional<std::string>(const std::string& name)>;

class Reader {
public:
    explicit Reader(const AssetEntries* entries = nullptr,
                    const detail::ImportBudget& budget = detail::kDefaultImportBudget)
        : budget_(budget, "Ghostnote"), entries_(entries) {}

    // A rig file's rig.json (ADR-0414): its one rig, as song.json holds one,
    // with the assets it plays.
    Rig readRigFile(yyjson_val* root, RigTags* tags = nullptr) {
        if (!yyjson_is_obj(root)) {
            fail("the document is not a JSON object");
        }
        if (optionalText(root, "format") != kRigFormatName) {
            fail("not a Ghostnote rig (missing \"format\": \"ghostnote-rig\")");
        }
        checkFormatVersion(root);
        readAssetList(root);
        yyjson_val* entry = optionalObject(root, "rig");
        if (entry == nullptr) {
            fail("missing \"rig\"");
        }
        Rig rig;
        {
            Scope scope(*this, "rig");
            rig = readRig(entry, nullptr);
            guarded([&] { checkRig(rig); });
        }
        readGenerator(root);
        if (tags != nullptr) {
            *tags = readRigTags(root);
        }
        return rig;
    }

    // The name and tags a rig file's rig.json holds, with nothing of the rig's
    // blocks read: what the library's index keeps (ADR-0441, section 4).
    RigFileSummary readRigSummary(yyjson_val* root) {
        if (!yyjson_is_obj(root)) {
            fail("the document is not a JSON object");
        }
        if (optionalText(root, "format") != kRigFormatName) {
            fail("not a Ghostnote rig (missing \"format\": \"ghostnote-rig\")");
        }
        checkFormatVersion(root);
        yyjson_val* entry = optionalObject(root, "rig");
        if (entry == nullptr) {
            fail("missing \"rig\"");
        }
        RigFileSummary summary;
        {
            Scope scope(*this, "rig");
            summary.name = std::string(optionalText(entry, "name").value_or(""));
        }
        summary.tags = readRigTags(root);
        return summary;
    }

    RigTags readRigTags(yyjson_val* root) {
        RigTags tags;
        if (yyjson_val* object = optionalObject(root, "tags")) {
            Scope scope(*this, "tags");
            if (yyjson_val* value = yyjson_obj_get(object, "style")) {
                tags.style = enumValueOf<RigStyle>(value, "style");
            }
            if (yyjson_val* value = yyjson_obj_get(object, "gain")) {
                tags.gain = enumValueOf<RigGain>(value, "gain");
            }
        }
        return tags;
    }

    // A preset file (ADR-0457): its name, its tags and its effect or chain.
    // An effect of a kind this Ghostnote does not know is left out of a chain
    // with a warning; a preset of one such effect cannot be read.
    PresetFile readPreset(yyjson_val* root) {
        if (!yyjson_is_obj(root)) {
            fail("the document is not a JSON object");
        }
        if (optionalText(root, "format") != kPresetFormatName) {
            fail("not a Ghostnote preset (missing \"format\": \"ghostnote-preset\")");
        }
        checkFormatVersion(root);
        PresetFile preset;
        preset.name = std::string(requiredText(root, "name"));
        if (yyjson_val* tags = optionalArray(root, "tags")) {
            Scope scope(*this, "tags");
            std::string joined;
            forEach(tags, [&](std::size_t, yyjson_val* tag) {
                if (!yyjson_is_str(tag)) {
                    fail("expected a tag as text");
                }
                joined += keyOf(tag);
                joined += ',';
            });
            preset.tags = presetTags(joined);
        }
        yyjson_val* effect = optionalObject(root, "effect");
        yyjson_val* chain = optionalArray(root, "chain");
        if ((effect == nullptr) == (chain == nullptr)) {
            fail("a preset holds an \"effect\" or a \"chain\"");
        }
        if (effect != nullptr) {
            Scope scope(*this, "effect");
            std::optional<Effect> read = readEffect(effect, kPresetEffectKeys);
            if (!read) {
                fail(std::format("an effect this Ghostnote does not know: {}",
                                 requiredText(effect, "kind")));
            }
            read->bypassed = false;
            preset.effects.push_back(std::move(*read));
        } else {
            Scope scope(*this, "chain");
            if (yyjson_arr_size(chain) > kMaxEffects) {
                fail(std::format("a chain holds at most {} effects", kMaxEffects));
            }
            preset.chain = true;
            forEach(chain, [&](std::size_t, yyjson_val* entry) {
                if (std::optional<Effect> read = readEffect(entry, kPresetEffectKeys)) {
                    preset.effects.push_back(std::move(*read));
                }
            });
        }
        guarded([&] { checkPresetFile(preset); });
        readGenerator(root);
        return preset;
    }

    Song read(yyjson_val* root) {
        if (!yyjson_is_obj(root)) {
            fail("the document is not a JSON object");
        }
        const auto format = optionalText(root, "format");
        if (format != kFormatName) {
            fail("not a Ghostnote song (missing \"format\": \"ghostnote\")");
        }
        checkFormatVersion(root);
        readAssetList(root);

        Song song;
        if (yyjson_val* info = optionalObject(root, "info")) {
            Scope scope(*this, "info");
            readInfo(info, song.info());
        }
        if (yyjson_val* tempo = optionalObject(root, "tempo")) {
            Scope scope(*this, "tempo");
            song.setStartTempo(readTempo(tempo));
        }
        if (yyjson_val* settings = optionalObject(root, "layoutSettings")) {
            Scope scope(*this, "layoutSettings");
            readLayoutSettings(settings, song);
        }
        if (yyjson_val* measures = optionalArray(root, "measures")) {
            Scope scope(*this, "measures");
            const std::size_t measureCount = yyjson_arr_size(measures);
            budget_.checkMeasures(measureCount);
            song.appendMeasures(measureCount);
            forEach(measures, [&](std::size_t m, yyjson_val* header) {
                song.measureHeader(m) = readHeader(header);
            });
        }
        readLayouts(root, song, LayoutScope::song());
        readLoops(root, song);
        readRecording(root, song);
        if (yyjson_val* buses = optionalObject(root, "buses")) {
            Scope scope(*this, "buses");
            for (const Bus bus : enumValues<Bus>()) {
                readEffects(buses, nameOf(bus), song, ChainPlace::ofBus(bus));
            }
        }
        if (yyjson_val* tracks = optionalArray(root, "tracks")) {
            Scope scope(*this, "tracks");
            budget_.checkTracks(yyjson_arr_size(tracks));
            forEach(tracks, [&](std::size_t, yyjson_val* track) { readTrack(track, song); });
        }
        readGenerator(root);
        return song;
    }

    void checkFormatVersion(yyjson_val* root) {
        const std::int64_t formatVersion =
            integer(root, "formatVersion", 1, std::numeric_limits<int>::max());
        if (formatVersion > kNativeFormatVersion) {
            throw FormatError{
                std::format("made by a newer version of Ghostnote (format {}; this version reads "
                            "format {})",
                            formatVersion, kNativeFormatVersion),
                FormatProblem::Newer};
        }
    }

    // Who wrote the file says nothing about the song: anything but text is
    // left alone, as an unknown key would be.
    void readGenerator(yyjson_val* root) {
        if (yyjson_val* generator = yyjson_obj_get(root, "generator"); yyjson_is_str(generator)) {
            generator_.assign(yyjson_get_str(generator), yyjson_get_len(generator));
        }
    }

    /// The "generator" of the song last read ("Ghostnote 0.1.0"), or nothing.
    [[nodiscard]] const std::string& generator() const { return generator_; }

    /// What the song last read held that this Ghostnote leaves out.
    [[nodiscard]] std::vector<Loss>& warnings() { return warnings_; }
    // Whether a warning says something that writing it again would lose.
    [[nodiscard]] bool leftOut() const noexcept { return warnings_.size() > kept_; }

private:
    class Scope {
    public:
        Scope(Reader& reader, const char* key) : reader_(reader) {
            reader_.path_.push({.key = key, .index = 0});
        }
        Scope(Reader& reader, std::size_t index) : reader_(reader) {
            reader_.path_.push({.key = nullptr, .index = index});
        }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
        Scope(Scope&&) = delete;
        Scope& operator=(Scope&&) = delete;
        ~Scope() { reader_.path_.pop(); }

    private:
        Reader& reader_;
    };

    [[noreturn]] void fail(std::string_view message) const {
        const std::string where = path_.toString();
        throw FormatError{where.empty() ? std::string(message)
                                        : std::format("{}: {}", where, message)};
    }

    // Runs `body` and turns the model's own validation errors into located ones.
    template <typename Body>
    auto guarded(Body body) const -> decltype(body()) {
        try {
            return body();
        } catch (const std::invalid_argument& error) {
            fail(error.what());
        } catch (const std::out_of_range& error) {
            fail(error.what());
        }
    }

    template <typename Body>
    void forEach(yyjson_val* array, Body body) {
        yyjson_arr_iter iter = yyjson_arr_iter_with(array);
        std::size_t index = 0;
        while (yyjson_val* item = yyjson_arr_iter_next(&iter)) {
            Scope scope(*this, index);
            body(index, item);
            ++index;
        }
    }

    // ---- Typed access -------------------------------------------------------

    template <typename Is>
    yyjson_val* optionalOf(yyjson_val* object, const char* key, Is is, const char* what) {
        yyjson_val* value = yyjson_obj_get(object, key);
        if (value != nullptr && !is(value)) {
            Scope scope(*this, key);
            fail(std::format("expected {}", what));
        }
        return value;
    }

    yyjson_val* optionalObject(yyjson_val* object, const char* key) {
        return optionalOf(object, key, yyjson_is_obj, "an object");
    }
    yyjson_val* optionalArray(yyjson_val* object, const char* key) {
        return optionalOf(object, key, yyjson_is_arr, "an array");
    }
    yyjson_val* requiredArray(yyjson_val* object, const char* key) {
        yyjson_val* value = optionalArray(object, key);
        if (value == nullptr) {
            fail(std::format("missing \"{}\"", key));
        }
        return value;
    }

    std::optional<std::string_view> optionalText(yyjson_val* object, const char* key) {
        yyjson_val* value = optionalOf(object, key, yyjson_is_str, "a string");
        if (value == nullptr) {
            return std::nullopt;
        }
        return std::string_view(yyjson_get_str(value), yyjson_get_len(value));
    }
    std::string_view requiredText(yyjson_val* object, const char* key) {
        const auto value = optionalText(object, key);
        if (!value) {
            fail(std::format("missing \"{}\"", key));
        }
        return *value;
    }

    std::optional<double> optionalNumber(yyjson_val* object, const char* key) {
        yyjson_val* value = optionalOf(object, key, yyjson_is_num, "a number");
        return value == nullptr ? std::nullopt : std::optional(yyjson_get_num(value));
    }

    double requiredNumber(yyjson_val* object, const char* key) {
        const auto value = optionalNumber(object, key);
        if (!value) {
            fail(std::format("missing \"{}\"", key));
        }
        return *value;
    }

    std::optional<double> optionalNumberIn(yyjson_val* object, const char* key, double min,
                                           double max) {
        const auto value = optionalNumber(object, key);
        if (value && !(*value >= min && *value <= max)) {
            Scope scope(*this, key);
            fail(std::format("{} is outside {}..{}", *value, min, max));
        }
        return value;
    }

    std::optional<std::int64_t> optionalInteger(yyjson_val* object, const char* key,
                                                std::int64_t min, std::int64_t max) {
        yyjson_val* value = yyjson_obj_get(object, key);
        if (value == nullptr) {
            return std::nullopt;
        }
        Scope scope(*this, key);
        return integerValue(value, min, max);
    }
    std::int64_t integer(yyjson_val* object, const char* key, std::int64_t min, std::int64_t max) {
        const auto value = optionalInteger(object, key, min, max);
        if (!value) {
            fail(std::format("missing \"{}\"", key));
        }
        return *value;
    }
    std::int64_t integerValue(yyjson_val* value, std::int64_t min, std::int64_t max) const {
        std::optional<std::int64_t> number;
        if (yyjson_is_sint(value)) {
            number = yyjson_get_sint(value);
        } else if (yyjson_is_uint(value) &&
                   yyjson_get_uint(value) <=
                       static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            number = static_cast<std::int64_t>(yyjson_get_uint(value));
        }
        if (!number) {
            fail("expected an integer");
        }
        if (*number < min || *number > max) {
            fail(std::format("{} is outside {}..{}", *number, min, max));
        }
        return *number;
    }

    [[nodiscard]] static std::string_view keyOf(yyjson_val* keyVal) noexcept {
        return {yyjson_get_str(keyVal), yyjson_get_len(keyVal)};
    }

    bool boolValue(yyjson_val* value, const char* key) {
        if (!yyjson_is_bool(value)) {
            Scope scope(*this, key);
            fail("expected true or false");
        }
        return yyjson_get_bool(value);
    }

    bool flag(yyjson_val* object, const char* key) {
        yyjson_val* value = yyjson_obj_get(object, key);
        return value != nullptr && boolValue(value, key);
    }

    template <NamedEnum Enum>
    Enum enumValueOf(yyjson_val* value, const char* key) {
        if (!yyjson_is_str(value)) {
            Scope scope(*this, key);
            fail("expected a string");
        }
        const std::string_view text(yyjson_get_str(value), yyjson_get_len(value));
        const auto valueParsed = parseName<Enum>(text);
        if (!valueParsed) {
            Scope scope(*this, key);
            fail(std::format("unknown value: {}", text));
        }
        return *valueParsed;
    }

    template <NamedEnum Enum>
    Enum enumValue(yyjson_val* object, const char* key, Enum fallback) {
        yyjson_val* value = yyjson_obj_get(object, key);
        return value == nullptr ? fallback : enumValueOf<Enum>(value, key);
    }

    // Parses a text field with one of the model's parse() functions.
    template <typename T, typename Parse>
    T parsedValue(yyjson_val* value, const char* key, Parse parse, const char* what) {
        if (!yyjson_is_str(value)) {
            Scope scope(*this, key);
            fail("expected a string");
        }
        const std::string_view text(yyjson_get_str(value), yyjson_get_len(value));
        const std::optional<T> result = parse(text);
        if (!result) {
            Scope scope(*this, key);
            fail(std::format("not {}: {}", what, text));
        }
        return *result;
    }

    template <typename T, typename Parse>
    T parsed(yyjson_val* object, const char* key, Parse parse, const char* what) {
        yyjson_val* value = yyjson_obj_get(object, key);
        if (value == nullptr) {
            fail(std::format("missing \"{}\"", key));
        }
        return parsedValue<T>(value, key, parse, what);
    }

    Duration durationValue(yyjson_val* value, const char* key) {
        return parsedValue<Duration>(value, key, Duration::parse, "a duration");
    }

    Duration duration(yyjson_val* object, const char* key) {
        return parsed<Duration>(object, key, Duration::parse, "a duration");
    }

    // ---- Song parts -----------------------------------------------------------

    void readInfo(yyjson_val* object, SongInfo& info) {
        const auto text = [&](const char* key, std::string& field) {
            if (const auto value = optionalText(object, key)) {
                field = std::string(*value);
            }
        };
        text("title", info.title);
        text("subtitle", info.subtitle);
        text("artist", info.artist);
        text("album", info.album);
        text("words", info.words);
        text("music", info.music);
        text("copyright", info.copyright);
        text("transcriber", info.transcriber);
        text("notes", info.notes);
    }

    Tempo readTempo(yyjson_val* object) {
        const auto bpm = optionalNumber(object, "bpm");
        if (!bpm) {
            fail("missing \"bpm\"");
        }
        const Duration unit = yyjson_obj_get(object, "beatUnit") != nullptr
                                  ? duration(object, "beatUnit")
                                  : Duration{};
        return guarded([&] { return Tempo(*bpm, unit); });
    }

    Fraction offset(yyjson_val* object) {
        const auto text = optionalText(object, "offset");
        if (!text) {
            return Fraction(0);
        }
        const auto slash = text->find('/');
        const auto number = [](std::string_view part) -> std::optional<std::int64_t> {
            std::int64_t value = 0;
            const auto* end = part.data() + part.size();
            const auto [ptr, error] = std::from_chars(part.data(), end, value);
            if (part.empty() || error != std::errc{} || ptr != end) {
                return std::nullopt;
            }
            return value;
        };
        const auto num = number(text->substr(0, slash));
        const auto den = slash == std::string_view::npos ? std::optional<std::int64_t>(1)
                                                         : number(text->substr(slash + 1));
        if (!num || !den || *den <= 0 || *den > core::kMaxOffsetDenominator || *num < 0) {
            Scope scope(*this, "offset");
            fail(std::format("not a position: {}", *text));
        }
        return *num == 0 ? Fraction() : Fraction(*num, *den);
    }

    MeasureHeader readHeader(yyjson_val* object) {
        if (!yyjson_is_obj(object)) {
            fail("expected an object");
        }
        MeasureHeader header;
        if (yyjson_obj_get(object, "timeSignature") != nullptr) {
            header.timeSignature = parsed<TimeSignature>(object, "timeSignature",
                                                         TimeSignature::parse, "a time signature");
        }
        if (yyjson_obj_get(object, "keySignature") != nullptr) {
            header.keySignature =
                parsed<KeySignature>(object, "keySignature", KeySignature::parse, "a key");
        }
        if (yyjson_val* changes = optionalArray(object, "tempoChanges")) {
            Scope scope(*this, "tempoChanges");
            forEach(changes, [&](std::size_t, yyjson_val* change) {
                if (!yyjson_is_obj(change)) {
                    fail("expected an object");
                }
                const Fraction at = offset(change);
                const bool ascending =
                    header.tempoChanges.empty() || header.tempoChanges.back().offset < at;
                if (at >= header.timeSignature.measureLength() || !ascending) {
                    fail("tempo changes must be in ascending order inside the measure");
                }
                header.tempoChanges.push_back(TempoChange{
                    .offset = at, .tempo = readTempo(change), .gradual = flag(change, "gradual")});
            });
        }
        header.repeatStart = flag(object, "repeatStart");
        header.repeatTimes =
            static_cast<std::uint8_t>(optionalInteger(object, "repeatTimes", 2, 255).value_or(0));
        if (yyjson_val* endings = optionalArray(object, "alternateEndings")) {
            Scope scope(*this, "alternateEndings");
            int last = 0;
            forEach(endings, [&](std::size_t, yyjson_val* ending) {
                const auto time =
                    static_cast<int>(integerValue(ending, 1, MeasureHeader::kMaxEnding));
                if (time <= last) {
                    fail("alternate endings must be in ascending order");
                }
                last = time;
                header.alternateEndings =
                    static_cast<std::uint8_t>(header.alternateEndings | (1U << (time - 1)));
            });
        }
        header.doubleBar = flag(object, "doubleBar");
        header.tripletFeel = enumValue(object, "tripletFeel", TripletFeel::None);
        for (const NavigationSign sign : enumValues<NavigationSign>()) {
            header.*signFlag(sign) = flag(object, signField(sign).data());
        }
        header.jump = enumValue(object, "jump", JumpTo::None);
        if (header.jump != JumpTo::None) {
            header.jumpThen = enumValue(object, "jumpThen", JumpThen::End);
        }
        if (const auto section = optionalText(object, "section")) {
            header.section = std::string(*section);
        }
        return header;
    }

    DrumKit readDrumKit(yyjson_val* object) {
        DrumKit kit;
        kit.brushes = flag(object, "brushes");
        if (auto* sources = optionalArray(object, "sources")) {
            if (yyjson_arr_size(sources) > 255) {
                fail("too many percussion sources");
            }
            forEach(sources, [&](std::size_t, yyjson_val* item) {
                if (!yyjson_is_obj(item)) {
                    fail("expected a percussion source");
                }
                kit.sources.push_back(
                    {.piece = std::string(optionalText(item, "piece").value_or("")),
                     .technique = std::string(optionalText(item, "technique").value_or("")),
                     .midi = static_cast<int>(integer(item, "midi", 0, 127)),
                     .line = static_cast<int>(integer(item, "line", -128, 127)),
                     .id = static_cast<int>(integer(item, "id", 0, 127))});
            });
        }
        if (auto* levels = optionalArray(object, "levels")) {
            std::array<bool, kDrumGroups> seen{};
            if (yyjson_arr_size(levels) > seen.size()) {
                fail("too many percussion levels");
            }
            forEach(levels, [&](std::size_t, yyjson_val* item) {
                if (!yyjson_is_obj(item)) {
                    fail("expected a percussion level");
                }
                const auto i = static_cast<std::size_t>(
                    integer(item, "group", 0, static_cast<int>(kDrumGroups) - 1));
                if (seen[i]) {
                    fail("duplicate percussion group");
                }
                seen[i] = true;
                kit.levels[i] = {.volume = static_cast<int>(integer(item, "volume", 0, 100)),
                                 .pan = static_cast<int>(integer(item, "pan", -100, 100)),
                                 .mute = flag(item, "mute"),
                                 .solo = flag(item, "solo")};
            });
        }
        if (auto* microphones = optionalArray(object, "microphones")) {
            forEach(microphones, [&](std::size_t, yyjson_val* item) {
                if (!yyjson_is_obj(item)) {
                    fail("expected a kit's microphones");
                }
                const core::DrumMicrophone read{
                    .controller = static_cast<int>(integer(item, "controller", 0, 127)),
                    .level = static_cast<int>(integer(item, "level", 0, 127))};
                if (!kit.microphones.empty() &&
                    kit.microphones.back().controller >= read.controller) {
                    fail("a kit's microphones out of order");
                }
                kit.microphones.push_back(read);
            });
        }
        return kit;
    }
    void readTrack(yyjson_val* object, Song& song) {
        if (!yyjson_is_obj(object)) {
            fail("expected an object");
        }
        Instrument instrument;
        if (yyjson_val* inst = optionalObject(object, "instrument")) {
            Scope scope(*this, "instrument");
            instrument.name = std::string(optionalText(inst, "name").value_or(""));
            instrument.kind = enumValue(inst, "kind", InstrumentKind::Pitched);
            if (auto* list = optionalArray(inst, "gpSounds")) {
                core::GpSounds refs;
                forEach(list, [&](std::size_t, yyjson_val* ref) {
                    if (!yyjson_is_obj(ref) || refs.size() >= core::kMaxRigs) {
                        fail("invalid GP sound list");
                    }
                    const auto patch = optionalText(ref, "patch").value_or("");
                    const auto name = optionalText(ref, "name").value_or("");
                    if (patch.size() > 512 || name.size() > 256) {
                        fail("GP sound label too long");
                    }
                    refs.push_back(
                        {static_cast<int>(optionalInteger(ref, "program", 0, 127).value_or(0)),
                         std::string(patch), std::string(name)});
                });
                if (!refs.empty()) {
                    instrument.gpSounds = SharedOptional<core::GpSounds>(std::move(refs));
                }
            }
            if (auto* kit = optionalObject(inst, "drumKit")) {
                if (instrument.kind != InstrumentKind::Percussion) {
                    fail("drum kit on a melodic instrument");
                }
                instrument.kit = SharedOptional<DrumKit>(readDrumKit(kit));
            }
            instrument.midiProgram = static_cast<int>(
                optionalInteger(inst, "midiProgram", 0, core::kMidiMax).value_or(0));
            instrument.writtenOffset = static_cast<int>(
                optionalInteger(inst, "writtenOffset", -core::kMidiMax, core::kMidiMax)
                    .value_or(0));
        }
        TrackMix mix;
        if (yyjson_val* mixJson = optionalObject(object, "mix")) {
            Scope scope(*this, "mix");
            mix.volume = optionalNumberIn(mixJson, "volume", 0.0, 1.0).value_or(mix.volume);
            mix.pan = optionalNumberIn(mixJson, "pan", -1.0, 1.0).value_or(mix.pan);
            mix.mute = flag(mixJson, "mute");
            mix.solo = flag(mixJson, "solo");
            mix.mono = flag(mixJson, "mono");
        }

        yyjson_val* stavesJson = requiredArray(object, "staves");
        const std::size_t staffCount = yyjson_arr_size(stavesJson);
        budget_.checkStavesPerTrack(staffCount);
        budget_.addStaves(staffCount, song.measureCount());
        std::vector<Staff> staves;
        {
            Scope scope(*this, "staves");
            staves.reserve(staffCount);
            forEach(stavesJson, [&](std::size_t, yyjson_val* staff) {
                if (!yyjson_is_obj(staff)) {
                    fail("expected an object");
                }
                const Clef clef = enumValue(staff, "clef", Clef::Treble);
                std::optional<Tuning> tuning;
                if (yyjson_obj_get(staff, "tuning") != nullptr) {
                    tuning = parsed<Tuning>(staff, "tuning", Tuning::parse, "a tuning");
                }
                const auto capo = optionalInteger(staff, "capo", 0, Tuning::kMaxFret).value_or(0);
                staves.push_back(
                    guarded([&] { return Staff(clef, tuning, static_cast<int>(capo)); }));
            });
        }
        const std::string name(optionalText(object, "name").value_or(""));
        // Without one, the track takes the next of the added tracks' colours.
        std::optional<core::Colour> colour;
        if (yyjson_obj_get(object, "colour") != nullptr) {
            colour = parsed<core::Colour>(object, "colour", core::Colour::parse, "a colour");
        }
        const std::size_t index = guarded([&] {
            Track track(name, std::move(instrument), std::move(staves));
            if (const auto label = optionalText(object, "shortName")) {
                track.setShortName(std::string(*label));
            }
            if (const auto key = optionalText(object, "icon")) {
                track.setIcon(std::string(*key));
            }
            if (colour) {
                track.setColour(*colour);
            }
            // Trial builds saved the human touch of drums as the style "drummer".
            const bool drummer = optionalText(object, "playingStyle") == "drummer";
            track.setPlayingStyle(drummer ? PlayingStyle::Auto
                                          : enumValue(object, "playingStyle", PlayingStyle::Auto));
            track.setVariedTakes(!flag(object, "steadyTakes"));
            track.setDoubled(flag(object, "doubled"));
            track.setHumanTouch(drummer || flag(object, "humanTouch"));
            track.setSmartArticulations(flag(object, "smartArticulations"));
            return song.addTrack(std::move(track));
        });

        Track& track = song.track(index);
        track.setMix(mix);
        readMixChanges(object, song, index);
        readRigs(object, song, index);
        readRigChanges(object, song, index);
        readEffects(object, "effects", song, ChainPlace::ofTrack(index));
        if (yyjson_val* sendsJson = optionalObject(object, "sends")) {
            Scope scope(*this, "sends");
            TrackSends sends;
            sends.reverb = optionalNumberIn(sendsJson, "reverb", 0.0, 1.0).value_or(0.0);
            sends.delay = optionalNumberIn(sendsJson, "delay", 0.0, 1.0).value_or(0.0);
            track.setSends(sends);
        }
        readLayouts(object, song, LayoutScope::ofTrack(index));
        Scope stavesScope(*this, "staves");
        forEach(stavesJson, [&](std::size_t s, yyjson_val* staffJson) {
            readMeasures(staffJson, track.staff(s), song.measureCount());
            readClefs(staffJson, track.staff(s), song.measureCount());
            readTunings(staffJson, track.staff(s), song.measureCount());
            readRepeats(staffJson, track.staff(s), song.measureCount());
        });
    }

    // A track's rigs (ADR-0410) from "rigs". A block of a kind this
    // Ghostnote does not know is left out with a warning and the cables
    // through it joined, so the rest of the rig plays (ADR-0139).
    void readRigs(yyjson_val* object, Song& song, std::size_t track) {
        yyjson_val* entries = optionalArray(object, "rigs");
        if (entries == nullptr) {
            return;
        }
        Scope where(*this, "rigs");
        if (yyjson_arr_size(entries) > kMaxRigs) {
            fail(std::format("a track holds at most {} rigs", kMaxRigs));
        }
        std::vector<Rig> rigs;
        rigs.reserve(yyjson_arr_size(entries));
        forEach(entries, [&](std::size_t, yyjson_val* entry) {
            if (!yyjson_is_obj(entry)) {
                fail("expected an object");
            }
            rigs.push_back(readRig(entry, &song));
        });
        guarded([&] { song.setRigs(track, std::move(rigs)); });
    }

    // Where track `track` changes rig (ADR-0410, section 5), from
    // "rigChanges", once its rigs are read.
    void readRigChanges(yyjson_val* object, Song& song, std::size_t track) {
        yyjson_val* entries = optionalArray(object, "rigChanges");
        if (entries == nullptr) {
            return;
        }
        Scope where(*this, "rigChanges");
        const auto last = static_cast<std::int64_t>(song.measureCount()) - 1;
        std::vector<RigChange> changes;
        changes.reserve(yyjson_arr_size(entries));
        forEach(entries, [&](std::size_t, yyjson_val* entry) {
            if (!yyjson_is_obj(entry)) {
                fail("expected an object");
            }
            RigChange change{
                .measure = static_cast<std::size_t>(integer(entry, "measure", 0, last)),
                .offset = offset(entry),
                .rig = static_cast<RigId>(integer(entry, "rig", 1, kMaxRigIdentifier))};
            if (const std::optional<std::int64_t> slot = optionalInteger(
                    entry, "snapshot", 0, static_cast<std::int64_t>(kMaxSnapshots) - 1)) {
                change.snapshot = static_cast<std::uint8_t>(*slot);
            }
            changes.push_back(change);
        });
        guarded([&] { song.setRigChanges(track, std::move(changes)); });
    }

    // A rig from `entry`: its lanes (ADR-0342) in the measures of `song`; a rig
    // file has no song, so no lanes.
    Rig readRig(yyjson_val* entry, const Song* song) {
        Rig rig;
        rig.id = static_cast<RigId>(integer(entry, "id", 1, kMaxRigIdentifier));
        rig.name = std::string(requiredText(entry, "name"));
        rig.trim = optionalNumberIn(entry, "trim", -kMaxRigTrim, kMaxRigTrim).value_or(0.0);
        RigBlockId highest = 0;
        std::vector<std::size_t> unknown;
        if (yyjson_val* blocks = optionalArray(entry, "blocks")) {
            Scope scope(*this, "blocks");
            if (yyjson_arr_size(blocks) > kMaxRigBlocks) {
                fail(std::format("a rig holds at most {} blocks", kMaxRigBlocks));
            }
            rig.blocks.reserve(yyjson_arr_size(blocks));
            forEach(blocks, [&](std::size_t, yyjson_val* blockJson) {
                if (!yyjson_is_obj(blockJson)) {
                    fail("expected an object");
                }
                RigBlock block;
                block.id = static_cast<RigBlockId>(integer(blockJson, "id", 1, kMaxRigIdentifier));
                highest = std::max(highest, block.id);
                std::optional<Effect> effect = readEffect(blockJson, kBlockKeys, true);
                block.from = readCables(blockJson);
                block.at = readBoardCell(blockJson);
                if (effect) {
                    block.effect = std::move(*effect);
                    if (song != nullptr) {
                        readEffectChanges(blockJson, nameOf(block.effect.kind), *song,
                                          block.effect);
                    } else if (yyjson_obj_get(blockJson, "changes") != nullptr) {
                        warnings_.push_back(lossOf("a block's changes during the song left out"));
                    }
                    block.follows = readFollows(blockJson, block.effect.kind);
                    block.files = readBlockFiles(blockJson, block.effect.kind);
                    // Only how it looks: with a name not known here, the nearest.
                    if (const auto circuit = optionalText(blockJson, "circuit");
                        circuit && block.effect.kind == EffectKind::Amp) {
                        if (const auto known = findPreset(EffectKind::Amp, *circuit)) {
                            block.circuit = static_cast<std::uint8_t>(*known);
                        }
                    }
                } else {
                    unknown.push_back(rig.blocks.size());
                }
                rig.blocks.push_back(std::move(block));
            });
        }
        rig.nextBlock = static_cast<RigBlockId>(
            optionalInteger(entry, "nextId", highest + 1, kMaxRigIdentifier + 1)
                .value_or(highest + 1));
        // The blocks it does not know out, the last first, the cables
        // through them joined.
        for (auto at = unknown.rbegin(); at != unknown.rend(); ++at) {
            takeOutRigBlock(rig, *at);
        }
        readRigMacros(entry, rig, song);
        readRigSnapshots(entry, rig);
        return rig;
    }

    // `rig`'s macros (ADR-0410, section 2) from "macros". A target of a block
    // or a parameter this Ghostnote does not know is left out with a warning.
    void readRigMacros(yyjson_val* entry, Rig& rig, const Song* song) {
        yyjson_val* entries = optionalArray(entry, "macros");
        if (entries == nullptr) {
            return;
        }
        Scope scope(*this, "macros");
        if (yyjson_arr_size(entries) > kMaxMacros) {
            fail(std::format("a rig holds at most {} macros", kMaxMacros));
        }
        forEach(entries, [&](std::size_t, yyjson_val* json) {
            if (!yyjson_is_obj(json)) {
                fail("expected an object");
            }
            RigMacro macro;
            macro.slot = static_cast<std::uint8_t>(
                integer(json, "slot", 0, static_cast<std::int64_t>(kMaxMacros) - 1));
            macro.name = std::string(requiredText(json, "name"));
            macro.value = optionalNumberIn(json, "value", 0.0, 1.0).value_or(0.0);
            if (yyjson_val* targets = optionalArray(json, "targets")) {
                Scope inTargets(*this, "targets");
                if (yyjson_arr_size(targets) > kMaxMacroTargets) {
                    fail(std::format("a macro drives at most {} parameters", kMaxMacroTargets));
                }
                forEach(targets, [&](std::size_t, yyjson_val* targetJson) {
                    if (!yyjson_is_obj(targetJson)) {
                        fail("expected an object");
                    }
                    const auto block =
                        static_cast<RigBlockId>(integer(targetJson, "block", 1, kMaxRigIdentifier));
                    const std::string_view name = requiredText(targetJson, "parameter");
                    const RigBlock* held = rig.find(block);
                    const std::optional<std::size_t> parameter =
                        held != nullptr ? parameterIndex(held->effect.kind, name) : std::nullopt;
                    if (!parameter) {
                        warnings_.push_back(lossOf(
                            "a macro's target this Ghostnote does not know left out: block {} {}",
                            {std::to_string(block), std::string(name)}));
                        return;
                    }
                    macro.targets.push_back({.block = block,
                                             .parameter = *parameter,
                                             .from = requiredNumber(targetJson, "from"),
                                             .to = requiredNumber(targetJson, "to")});
                });
            }
            if (yyjson_val* changes = optionalArray(json, "changes")) {
                if (song == nullptr) {
                    warnings_.push_back(lossOf("a macro's changes during the song left out"));
                } else {
                    Scope inChanges(*this, "changes");
                    const auto last = static_cast<std::int64_t>(song->measureCount()) - 1;
                    forEach(changes, [&](std::size_t, yyjson_val* changeJson) {
                        if (!yyjson_is_obj(changeJson)) {
                            fail("expected an object");
                        }
                        macro.changes.push_back(EffectChange{
                            .measure =
                                static_cast<std::size_t>(integer(changeJson, "measure", 0, last)),
                            .offset = offset(changeJson),
                            .parameter = 0,
                            .value = requiredNumber(changeJson, "value"),
                            .gradual = flag(changeJson, "gradual")});
                    });
                    std::ranges::stable_sort(macro.changes, effectChangeBefore);
                }
            }
            rig.macros.push_back(std::move(macro));
        });
    }

    // `rig`'s snapshots from "snapshots": what a parameter or a block this
    // Ghostnote does not know holds is left out with a warning.
    void readRigSnapshots(yyjson_val* entry, Rig& rig) {
        yyjson_val* entries = optionalArray(entry, "snapshots");
        if (entries == nullptr) {
            return;
        }
        Scope scope(*this, "snapshots");
        if (yyjson_arr_size(entries) > kMaxSnapshots) {
            fail(std::format("a rig holds at most {} snapshots", kMaxSnapshots));
        }
        forEach(entries, [&](std::size_t, yyjson_val* json) {
            if (!yyjson_is_obj(json)) {
                fail("expected an object");
            }
            RigSnapshot snapshot;
            snapshot.slot = static_cast<std::uint8_t>(
                integer(json, "slot", 0, static_cast<std::int64_t>(kMaxSnapshots) - 1));
            snapshot.name = std::string(requiredText(json, "name"));
            if (yyjson_val* values = optionalArray(json, "values")) {
                Scope inValues(*this, "values");
                forEach(values, [&](std::size_t, yyjson_val* valueJson) {
                    if (!yyjson_is_obj(valueJson)) {
                        fail("expected an object");
                    }
                    const auto block =
                        static_cast<RigBlockId>(integer(valueJson, "block", 1, kMaxRigIdentifier));
                    const std::string_view name = requiredText(valueJson, "parameter");
                    const RigBlock* held = rig.find(block);
                    const std::optional<std::size_t> parameter =
                        held != nullptr ? parameterIndex(held->effect.kind, name) : std::nullopt;
                    if (!parameter) {
                        warnings_.push_back(lossOf(
                            "a snapshot's value this Ghostnote does not know left out: block {} {}",
                            {std::to_string(block), std::string(name)}));
                        return;
                    }
                    const EffectParameter& described =
                        effectParameters(held->effect.kind)[*parameter];
                    const std::optional<double> value = readParameterValue(
                        valueJson, "value", nameOf(held->effect.kind), described);
                    if (value) {
                        snapshot.values.push_back(
                            {.block = block, .parameter = *parameter, .value = *value});
                    }
                });
            }
            if (yyjson_val* macros = optionalArray(json, "macros")) {
                Scope inMacros(*this, "macros");
                forEach(macros, [&](std::size_t, yyjson_val* macroJson) {
                    if (!yyjson_is_obj(macroJson)) {
                        fail("expected an object");
                    }
                    snapshot.macros.push_back(
                        {.macro = static_cast<std::uint8_t>(integer(
                             macroJson, "macro", 0, static_cast<std::int64_t>(kMaxMacros) - 1)),
                         .value = requiredNumber(macroJson, "value")});
                });
            }
            if (yyjson_val* switches = optionalArray(json, "switches")) {
                Scope inSwitches(*this, "switches");
                forEach(switches, [&](std::size_t, yyjson_val* switchJson) {
                    if (!yyjson_is_obj(switchJson)) {
                        fail("expected an object");
                    }
                    const auto block =
                        static_cast<RigBlockId>(integer(switchJson, "block", 1, kMaxRigIdentifier));
                    if (rig.find(block) == nullptr) {
                        warnings_.push_back(lossOf("a snapshot's switch of a block this Ghostnote "
                                                   "does not know left out: {}",
                                                   {std::to_string(block)}));
                        return;
                    }
                    snapshot.switches.push_back(
                        {.block = block, .bypassed = flag(switchJson, "bypassed")});
                });
            }
            rig.snapshots.push_back(std::move(snapshot));
        });
    }

    // The value of `parameter` under `key` in `holder`: a choice by its name,
    // a ratio of infinity as "inf", any other as a number it allows. A choice
    // this Ghostnote does not know gives none, with a warning.
    std::optional<double> readParameterValue(yyjson_val* holder, const char* key,
                                             std::string_view kindName,
                                             const EffectParameter& parameter) {
        yyjson_val* value = yyjson_obj_get(holder, key);
        if (parameter.unit == ParameterUnit::Choice) {
            if (!yyjson_is_str(value)) {
                fail("expected a name as \"value\"");
            }
            const std::string_view chosen = keyOf(value);
            const auto found = std::ranges::find(parameter.choices, chosen);
            if (found == parameter.choices.end()) {
                warnings_.push_back(lossOf(
                    "a choice this Ghostnote does not know left out: {} {} {}",
                    {std::string(kindName), std::string(parameter.name), std::string(chosen)}));
                return std::nullopt;
            }
            return static_cast<double>(found - parameter.choices.begin());
        }
        if (yyjson_is_str(value) && keyOf(value) == "inf" && std::isinf(parameter.max)) {
            return parameter.max;
        }
        if (!yyjson_is_num(value)) {
            fail("expected a number as \"value\"");
        }
        const double number = yyjson_get_num(value);
        if (!parameter.allows(number)) {
            fail(std::format("{} {} is outside {}..{}", parameter.name, number, parameter.min,
                             parameter.max));
        }
        return number;
    }

    // The song's or the rig file's "assets" (ADR-0414): what each says it is,
    // by its hash. Their bytes are read when a block plays them. The list says
    // what the files are and the archive holds them, so nothing wrong in it
    // keeps the song from opening nor a file from being read (ADR-0447): of
    // two entries for one file the first counts, one whose hash is not one is
    // left out, a text too long is cut, and a type that is not one is read as
    // the usual one of its kind; each with a warning, up to kMostListWarnings.
    void readAssetList(yyjson_val* root) {
        yyjson_val* entries = optionalArray(root, "assets");
        if (entries == nullptr) {
            return;
        }
        Scope scope(*this, "assets");
        std::size_t wrong = 0;
        const auto warn = [&](LossPhrase what, std::vector<std::string> args = {}) {
            if (++wrong <= kMostListWarnings) {
                warnings_.push_back(lossOf(what, std::move(args), path_.toString()));
            }
        };
        forEach(entries, [&](std::size_t, yyjson_val* entry) {
            const auto text = [entry](const char* key) -> std::optional<std::string_view> {
                yyjson_val* value = yyjson_obj_get(entry, key);
                if (!yyjson_is_str(value)) {
                    return std::nullopt;
                }
                return std::string_view(yyjson_get_str(value), yyjson_get_len(value));
            };
            const std::optional<Sha256> hash = sha256OfHex(text("hash").value_or(""));
            if (!hash) {
                warn("the description of a file whose hash is not 64 hexadecimal digits left out");
                return;
            }
            const auto [place, fresh] = files_.try_emplace(*hash);
            if (!fresh) {
                warn("a file listed twice: the first description is kept");
                return;
            }
            ListedFile& file = place->second;
            file.listed = true;
            const auto kind = parseName<AssetKind>(text("kind").value_or(""));
            if (!kind) {
                warn("a kind of file this Ghostnote does not know: read as its block's");
            }
            file.kindKnown = kind.has_value();
            file.about.kind = kind.value_or(AssetKind::ImpulseResponse);
            file.about.extension = text("type").value_or("");
            if (!isAssetExtension(file.about.extension)) {
                warn("a file's type is not 1 to 8 lowercase letters and digits: read as the usual "
                     "one of its kind");
                file.about.extension.clear();
            }
            const auto described = [&](const char* key) {
                const std::string_view whole = text(key).value_or("");
                const std::string_view kept = assetText(whole);
                if (kept.size() != whole.size()) {
                    warn("a file's {} longer than {} bytes cut",
                         {std::string(key), std::to_string(kMaxAssetText)});
                }
                return std::string(kept);
            };
            file.about.name = described("name");
            file.about.author = described("author");
            file.about.licence = described("licence");
            file.builtin = assetText(text("builtin").value_or(""));
        });
        if (wrong > kMostListWarnings) {
            warnings_.push_back(lossOf("{} more problems like these",
                                       {std::to_string(wrong - kMostListWarnings)},
                                       path_.toString()));
        }
    }

    // The files of a block of `kind` from its "assets", by their hashes. One
    // whose bytes cannot be read (missing from the archive, damaged, too large
    // or not matching their hash) stays in its place without them, with a
    // warning: the block keeps its own switch and the sound goes past the file
    // (ADR-0447). The kind is the block's, whatever the list says, so that the
    // same bytes played by two kinds of block read back as they were.
    std::vector<AssetRef> readBlockFiles(yyjson_val* block, EffectKind kind) {
        yyjson_val* hashes = optionalArray(block, "assets");
        if (hashes == nullptr) {
            return {};
        }
        Scope scope(*this, "assets");
        if (yyjson_arr_size(hashes) > kMaxBlockFiles) {
            fail(std::format("a block plays at most {} files", kMaxBlockFiles));
        }
        std::vector<AssetRef> files;
        files.reserve(yyjson_arr_size(hashes));
        forEach(hashes, [&](std::size_t, yyjson_val* value) {
            if (!yyjson_is_str(value)) {
                fail("expected a hash");
            }
            const std::optional<Sha256> hash =
                sha256OfHex(std::string_view(yyjson_get_str(value), yyjson_get_len(value)));
            if (!hash) {
                fail("an asset's hash is 64 hexadecimal digits");
            }
            const ListedFile& file = fileOf(*hash, blockFiles(kind).kind);
            if (file.asset->missing()) {
                const std::string& name = file.about.name;
                Loss lost = file.why;
                lost.who = path_.toString();
                lost.args.insert(lost.args.begin(),
                                 name.empty()
                                     ? hexOf(*hash).substr(0, 12)
                                     : std::format("{} ({})", name, hexOf(*hash).substr(0, 12)));
                warnKept(std::move(lost));
            }
            if (file.asset->kind() == blockFiles(kind).kind) {
                files.emplace_back(file.asset);
            } else {
                AssetAbout about = file.asset->about();
                about.kind = blockFiles(kind).kind;
                files.emplace_back(file.asset->withAbout(std::move(about)));
            }
        });
        return files;
    }

    // A file of the song: what the list says of it, and once a block has asked
    // for it (fileOf()) its asset, missing when its bytes could not be read,
    // with why.
    struct ListedFile {
        bool listed = false;
        bool kindKnown = false; // else its block's
        AssetAbout about{};
        std::string builtin; // the name it comes with the program by (ADR-0436)
        std::shared_ptr<const Asset> asset;
        Loss why{};
    };

    // The file of `hash`, its bytes read and hashed the first time a block (of
    // a kind that plays files of `kind`) asks for it.
    const ListedFile& fileOf(const Sha256& hash, AssetKind kind) {
        ListedFile& file = files_[hash];
        if (file.asset) {
            return file;
        }
        if (!file.kindKnown) {
            file.about.kind = kind;
        }
        if (file.about.extension.empty()) {
            file.about.extension = file.about.kind == AssetKind::Capture ? "nam" : "wav";
        }
        file.asset = readFile(hash, file);
        if (!file.asset) {
            // A file that comes with the program is known by its hash whatever
            // the list says of it.
            file.asset = builtinFileWithHash(hash);
            if (file.asset && file.listed && file.builtin.empty()) {
                file.asset = file.asset->withAbout(file.about);
            }
        }
        if (!file.asset) {
            file.asset = Asset::withoutBytes(hash, file.about);
        } else if (!file.listed) {
            warnKept(lossOf("the file {} is not listed in \"assets\": read without its "
                            "name, author and licence",
                            {hexOf(hash).substr(0, 12)}, path_.toString()));
        }
        return file;
    }

    // The asset of `hash`, its bytes the program's own or the archive's and
    // checked against it; null with the reason in `file.why` when they are not
    // there or not it.
    std::shared_ptr<const Asset> readFile(const Sha256& hash, ListedFile& file) const {
        const auto failure = [&file](LossPhrase reason, std::vector<std::string> args = {}) {
            file.why = lossOf(reason, std::move(args));
            return nullptr;
        };
        // A file that comes with the program is not in the archive: this
        // version's own copy, if it has one by that name and those bytes.
        if (!file.builtin.empty()) {
            std::shared_ptr<const Asset> own = builtinFile(file.builtin);
            if (!own) {
                return failure("the file {} could not be read (the built-in file {} is not in "
                               "this version): it is kept in the "
                               "song by its name and hash, and the sound goes past it",
                               {file.builtin});
            }
            if (own->hash() != hash) {
                return failure("the file {} could not be read (the built-in file {} is not the "
                               "one it was): it is kept in the "
                               "song by its name and hash, and the sound goes past it",
                               {file.builtin});
            }
            if (own->missing()) {
                return failure("the file {} could not be read (missing): it is kept in the "
                               "song by its name and hash, and the sound goes past it");
            }
            return own;
        }
        if (entries_ == nullptr) {
            return failure("the file {} could not be read (missing): it is kept in the "
                           "song by its name and hash, and the sound goes past it");
        }
        std::optional<std::string> entry;
        try {
            entry = (*entries_)(std::format("assets/{}.{}", hexOf(hash), file.about.extension));
        } catch (const FormatError& error) {
            return failure("the file {} could not be read ({}): it is kept in the "
                           "song by its name and hash, and the sound goes past it",
                           {error.message});
        }
        if (!entry) {
            return failure("the file {} could not be read (missing): it is kept in the "
                           "song by its name and hash, and the sound goes past it");
        }
        if (entry->size() > kMaxAssetBytes) {
            return failure("the file {} could not be read (larger than {} MiB): it is kept in the "
                           "song by its name and hash, and the sound goes past it",
                           {std::to_string(kMaxAssetBytes >> 20U)});
        }
        std::vector<std::uint8_t> bytes(entry->begin(), entry->end());
        entry.reset();
        std::shared_ptr<const Asset> asset = Asset::ofHash(hash, std::move(bytes), file.about);
        if (!asset) {
            return failure("the file {} could not be read (damaged: its bytes do not match its "
                           "hash): it is kept in the "
                           "song by its name and hash, and the sound goes past it");
        }
        return asset;
    }

    // A warning of something that saving keeps all the same.
    void warnKept(Loss warning) {
        warnings_.push_back(std::move(warning));
        ++kept_;
    }

    // The cables written into a block, from its "from": a block by its
    // identifier, the rig's input as "input", or an object with "block"
    // (none for the rig's input), "port" and "into".
    std::vector<RigCable> readCables(yyjson_val* block) {
        yyjson_val* entries = optionalArray(block, "from");
        if (entries == nullptr) {
            return {};
        }
        Scope scope(*this, "from");
        if (yyjson_arr_size(entries) > kMaxRigBlocks) {
            fail(std::format("a block takes at most {} cables", kMaxRigBlocks));
        }
        std::vector<RigCable> cables;
        cables.reserve(yyjson_arr_size(entries));
        forEach(entries, [&](std::size_t, yyjson_val* entry) {
            RigCable cable;
            if (yyjson_is_str(entry)) {
                if (keyOf(entry) != "input") {
                    fail("expected \"input\", a block or a cable");
                }
            } else if (yyjson_is_obj(entry)) {
                if (const auto from = optionalInteger(entry, "block", 1, kMaxRigIdentifier)) {
                    cable.from = static_cast<RigBlockId>(*from);
                }
                cable.fromPort =
                    static_cast<std::uint8_t>(optionalInteger(entry, "port", 0, 255).value_or(0));
                cable.toPort =
                    static_cast<std::uint8_t>(optionalInteger(entry, "into", 0, 255).value_or(0));
            } else {
                cable.from = static_cast<RigBlockId>(integerValue(entry, 1, kMaxRigIdentifier));
            }
            cables.push_back(cable);
        });
        return cables;
    }

    // The parameters of a block of `kind` that follow a score lane, from its
    // "follows": objects with "parameter" and "lane". A parameter or a lane
    // this Ghostnote does not know is left out with a warning (ADR-0139).
    std::vector<RigFollow> readFollows(yyjson_val* block, EffectKind kind) {
        yyjson_val* entries = optionalArray(block, "follows");
        if (entries == nullptr) {
            return {};
        }
        Scope scope(*this, "follows");
        std::vector<RigFollow> follows;
        forEach(entries, [&](std::size_t, yyjson_val* entry) {
            if (!yyjson_is_obj(entry)) {
                fail("expected an object");
            }
            const std::string_view parameterName = requiredText(entry, "parameter");
            const std::string_view laneName = requiredText(entry, "lane");
            const std::optional<std::size_t> parameter = parameterIndex(kind, parameterName);
            const std::optional<LaneSource> lane = parseName<LaneSource>(laneName);
            if (!parameter || !lane) {
                warnings_.push_back(lossOf("a lane this Ghostnote does not know left out: {} {}",
                                           {std::string(parameterName), std::string(laneName)}));
                return;
            }
            follows.push_back({.parameter = *parameter, .source = *lane});
        });
        return follows;
    }

    // Where the player put a block on the board, from its "at": [x, y].
    std::optional<BoardCell> readBoardCell(yyjson_val* block) {
        yyjson_val* at = optionalArray(block, "at");
        if (at == nullptr) {
            return std::nullopt;
        }
        Scope scope(*this, "at");
        if (yyjson_arr_size(at) != 2) {
            fail("expected [x, y]");
        }
        return BoardCell{.x = static_cast<std::int32_t>(
                             integerValue(yyjson_arr_get(at, 0), -kMaxBoardCell, kMaxBoardCell)),
                         .y = static_cast<std::int32_t>(
                             integerValue(yyjson_arr_get(at, 1), -kMaxBoardCell, kMaxBoardCell))};
    }

    // The chain of effects under `key` (ADR-0340), into the chain at `place`.
    // An effect of a kind this Ghostnote does not know, or a parameter of one
    // it does not know, is left out with a warning: a newer Ghostnote may
    // have written it (ADR-0139).
    void readEffects(yyjson_val* object, std::string_view key, Song& song, ChainPlace place) {
        const std::string name(key);
        yyjson_val* entries = optionalArray(object, name.c_str());
        if (entries == nullptr) {
            return;
        }
        Scope where(*this, name.c_str());
        if (yyjson_arr_size(entries) > kMaxEffects) {
            fail(std::format("a chain holds at most {} effects", kMaxEffects));
        }
        std::vector<Effect> chain;
        chain.reserve(yyjson_arr_size(entries));
        forEach(entries, [&](std::size_t at, yyjson_val* entry) {
            std::optional<Effect> effect = readEffect(entry, kEffectKeys);
            if (effect) {
                // Its identifier (ADR-0415), or its place plus one, as the
                // writer leaves it out and as a file before ids reads.
                effect->id =
                    static_cast<EffectId>(optionalInteger(entry, "id", 1, kMaxEffectId)
                                              .value_or(static_cast<std::int64_t>(at) + 1));
                readEffectChanges(entry, requiredText(entry, "kind"), song, *effect);
                chain.push_back(std::move(*effect));
            }
        });
        guarded([&] { song.setEffects(place, std::move(chain)); });
    }

    // One effect (or `what` it is) from `entry`, its keys but `keys` its
    // parameters by name,
    // without its changes; nothing for a kind this Ghostnote does not know,
    // left out with a warning, and a parameter or a choice it does not know
    // is left at its default with a warning (ADR-0139).
    std::optional<Effect> readEffect(yyjson_val* entry, std::span<const std::string_view> keys,
                                     bool block = false) {
        if (!yyjson_is_obj(entry)) {
            fail("expected an object");
        }
        const std::string_view kindName = requiredText(entry, "kind");
        const std::optional<EffectKind> kind = parseName<EffectKind>(kindName);
        if (!kind) {
            const LossPhrase unknown =
                block ? LossPhrase{"a block this Ghostnote does not know left out: {}"}
                      : LossPhrase{"an effect this Ghostnote does not know left out: {}"};
            warnings_.push_back(lossOf(unknown, {std::string(kindName)}));
            return std::nullopt;
        }
        Effect effect = Effect::of(*kind);
        effect.bypassed = flag(entry, "bypassed");
        yyjson_obj_iter fields = yyjson_obj_iter_with(entry);
        while (yyjson_val* keyJson = yyjson_obj_iter_next(&fields)) {
            const std::string_view field = keyOf(keyJson);
            if (std::ranges::find(keys, field) != keys.end()) {
                continue;
            }
            const std::optional<std::size_t> p = parameterIndex(*kind, field);
            if (!p) {
                warnings_.push_back(
                    lossOf("a {} parameter this Ghostnote does not know left out: {}",
                           {std::string(kindName), std::string(field)}));
                continue;
            }
            const EffectParameter& parameter = effectParameters(*kind)[*p];
            yyjson_val* value = yyjson_obj_iter_get_val(keyJson);
            const std::string fieldName(field);
            Scope scope(*this, fieldName.c_str());
            if (parameter.unit == ParameterUnit::Choice) {
                // A choice by its name; one a newer Ghostnote added is
                // left at its default with a warning.
                if (!yyjson_is_str(value)) {
                    fail("expected a name");
                }
                const std::string_view chosen = keyOf(value);
                const auto found = std::ranges::find(parameter.choices, chosen);
                if (found == parameter.choices.end()) {
                    warnings_.push_back(lossOf(
                        "a choice this Ghostnote does not know left at its default: {} {} {}",
                        {std::string(kindName), std::string(field), std::string(chosen)}));
                    continue;
                }
                effect.values[*p] = static_cast<double>(found - parameter.choices.begin());
                continue;
            }
            if (yyjson_is_str(value) && keyOf(value) == "inf" && std::isinf(parameter.max)) {
                // A ratio of infinity, written as a word (ADR-0343).
                effect.values[*p] = parameter.max;
                continue;
            }
            if (!yyjson_is_num(value)) {
                fail(std::isinf(parameter.max) ? "expected a number or \"inf\""
                                               : "expected a number");
            }
            const double number = yyjson_get_num(value);
            if (!parameter.allows(number)) {
                fail(parameter.unit == ParameterUnit::Switch
                         ? std::format("{} is not 0 or 1", number)
                         : std::format("{} is outside {}..{}", number, parameter.min,
                                       parameter.max));
            }
            effect.values[*p] = number;
        }
        return effect;
    }

    // How `effect`'s parameters change during the song (ADR-0342), from
    // `entry`'s "changes". A change of a parameter or to a choice this
    // Ghostnote does not know is left out with a warning (ADR-0139).
    void readEffectChanges(yyjson_val* entry, std::string_view kindName, const Song& song,
                           Effect& effect) {
        yyjson_val* entries = optionalArray(entry, "changes");
        if (entries == nullptr) {
            return;
        }
        Scope where(*this, "changes");
        const auto last = static_cast<std::int64_t>(song.measureCount()) - 1;
        const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
        effect.changes.reserve(yyjson_arr_size(entries));
        forEach(entries, [&](std::size_t, yyjson_val* change) {
            if (!yyjson_is_obj(change)) {
                fail("expected an object");
            }
            const auto m = static_cast<std::size_t>(integer(change, "measure", 0, last));
            const std::string_view name = requiredText(change, "parameter");
            const std::optional<std::size_t> p = parameterIndex(effect.kind, name);
            if (!p) {
                warnings_.push_back(
                    lossOf("a change of a {} parameter this Ghostnote does not know left out: {}",
                           {std::string(kindName), std::string(name)}));
                return;
            }
            const EffectParameter& parameter = parameters[*p];
            yyjson_val* value = yyjson_obj_get(change, "value");
            double changed = 0.0;
            if (parameter.unit == ParameterUnit::Choice) {
                if (!yyjson_is_str(value)) {
                    fail("expected a name as \"value\"");
                }
                const std::string_view chosen = keyOf(value);
                const auto found = std::ranges::find(parameter.choices, chosen);
                if (found == parameter.choices.end()) {
                    warnings_.push_back(lossOf(
                        "a change to a choice this Ghostnote does not know left out: {} {} {}",
                        {std::string(kindName), std::string(name), std::string(chosen)}));
                    return;
                }
                changed = static_cast<double>(found - parameter.choices.begin());
            } else if (yyjson_is_str(value) && keyOf(value) == "inf" && std::isinf(parameter.max)) {
                changed = parameter.max; // a ratio of infinity (ADR-0343)
            } else {
                if (!yyjson_is_num(value)) {
                    fail("expected a number as \"value\"");
                }
                changed = yyjson_get_num(value);
                if (!parameter.allows(changed)) {
                    fail(std::format("{} {} is outside {}..{}", name, changed, parameter.min,
                                     parameter.max));
                }
            }
            effect.changes.push_back(EffectChange{.measure = m,
                                                  .offset = offset(change),
                                                  .parameter = *p,
                                                  .value = changed,
                                                  .gradual = flag(change, "gradual")});
        });
        // In order, as the song keeps them; two at one place fail with the
        // chain.
        std::ranges::stable_sort(effect.changes, effectChangeBefore);
    }

    // The passages saved to practise (ADR-0197), each a name and the first and
    // last of its measures.
    void readLoops(yyjson_val* root, Song& song) {
        yyjson_val* entries = optionalArray(root, "loops");
        if (entries == nullptr) {
            return;
        }
        Scope where(*this, "loops");
        const auto last = static_cast<std::int64_t>(song.measureCount()) - 1;
        std::vector<NamedLoop> loops;
        forEach(entries, [&](std::size_t, yyjson_val* entry) {
            if (!yyjson_is_obj(entry)) {
                fail("expected an object");
            }
            loops.push_back(
                NamedLoop{.name = std::string(requiredText(entry, "name")),
                          .first = static_cast<std::size_t>(integer(entry, "first", 0, last)),
                          .last = static_cast<std::size_t>(integer(entry, "last", 0, last))});
        });
        guarded([&] { song.setLoops(std::move(loops)); });
    }

    // The external audio recording attached to the song, if present.
    void readRecording(yyjson_val* root, Song& song) {
        yyjson_val* obj = optionalObject(root, "recording");
        if (obj == nullptr) {
            return;
        }
        Scope where(*this, "recording");
        const std::string_view path = requiredText(obj, "path");
        if (path.empty()) {
            Scope pathScope(*this, "path");
            fail("path must not be empty");
        }
        if (!detail::isValidUtf8(path)) {
            Scope pathScope(*this, "path");
            fail("not valid UTF-8");
        }
        RecordingAttachment attachment;
        attachment.path = std::string(path);
        if (const auto hex = optionalText(obj, "sha256")) {
            if (hex->size() != 64) {
                Scope shaScope(*this, "sha256");
                fail("expected 64 hex characters");
            }
            for (std::size_t i = 0; i < attachment.sha256.size(); ++i) {
                const auto hi = parseHexNibble((*hex)[i * std::size_t{2}]);
                const auto lo = parseHexNibble((*hex)[(i * std::size_t{2}) + 1]);
                if (!hi || !lo) {
                    Scope shaScope(*this, "sha256");
                    fail("expected 64 hex characters");
                }
                attachment.sha256[i] = static_cast<std::uint8_t>((*hi << 4U) | *lo);
            }
        }
        if (const auto volume =
                optionalNumberIn(obj, "volume", kMinRecordingVolume, kMaxRecordingVolume)) {
            if (!std::isfinite(*volume)) {
                Scope volumeScope(*this, "volume");
                fail("must be finite");
            }
            attachment.volume = *volume;
        }
        attachment.muted = flag(obj, "muted");
        if (const auto referenceA4Hz = optionalNumberIn(
                obj, "referenceA4Hz", kMinRecordingReferenceA4Hz, kMaxRecordingReferenceA4Hz)) {
            if (!std::isfinite(*referenceA4Hz)) {
                Scope a4Scope(*this, "referenceA4Hz");
                fail("must be finite");
            }
            attachment.referenceA4Hz = *referenceA4Hz;
        }
        attachment.followsPlayOrder = flag(obj, "followsPlayOrder");
        if (yyjson_val* points = optionalArray(obj, "syncPoints")) {
            Scope pointsScope(*this, "syncPoints");
            const std::size_t count = yyjson_arr_size(points);
            const std::size_t maxSyncPoints = budget_.budget().maxMeasures + 1;
            if (count > maxSyncPoints) {
                throw detail::limitExceededError(path_.toString(), "sync points", count,
                                                 maxSyncPoints);
            }
            attachment.syncPoints.reserve(count);
            const auto maxMeasure = static_cast<std::int64_t>(song.measureCount());
            forEach(points, [&](std::size_t, yyjson_val* entry) {
                if (!yyjson_is_obj(entry)) {
                    fail("expected an object");
                }
                RecordingSyncAnchor point;
                point.measure = static_cast<std::size_t>(integer(entry, "measure", 0, maxMeasure));
                point.occurrence = static_cast<std::size_t>(
                    optionalInteger(entry, "occurrence", 0, std::numeric_limits<int>::max())
                        .value_or(0));
                point.position = optionalNumberIn(entry, "position", 0.0, 1.0).value_or(0.0);
                const auto seconds = optionalNumber(entry, "seconds");
                if (!seconds) {
                    fail("missing \"seconds\"");
                }
                if (!std::isfinite(*seconds) || *seconds < 0.0) {
                    Scope secondsScope(*this, "seconds");
                    fail("must be a non-negative finite number");
                }
                point.recordingSeconds = *seconds;
                if (!attachment.syncPoints.empty()) {
                    const RecordingSyncAnchor& prev = attachment.syncPoints.back();
                    if (!core::anchoredBefore(prev, point)) {
                        Scope measureScope(*this, "measure");
                        fail("sync points must go forward in the score");
                    }
                    if (!attachment.followsPlayOrder &&
                        point.recordingSeconds <= prev.recordingSeconds) {
                        Scope secondsScope(*this, "seconds");
                        fail("sync point timestamps must strictly increase");
                    }
                }
                attachment.syncPoints.push_back(point);
            });
        }
        guarded([&] { song.setRecording(std::move(attachment)); });
    }

    // How track `t`'s volume and pan change (ADR-0191): either "volume" or
    // "pan" holds each change's value; and its program (ADR-0208), each change
    // of "programChanges" holding a "program".
    void readMixChanges(yyjson_val* object, Song& song, std::size_t t) {
        yyjson_val* entries = optionalArray(object, "mixChanges");
        yyjson_val* programs = optionalArray(object, "programChanges");
        if (entries == nullptr && programs == nullptr) {
            return;
        }
        const auto last = static_cast<std::int64_t>(song.measureCount()) - 1;
        std::vector<MixChange> changes;
        changes.reserve((entries != nullptr ? yyjson_arr_size(entries) : 0) +
                        (programs != nullptr ? yyjson_arr_size(programs) : 0));
        if (entries != nullptr) {
            Scope where(*this, "mixChanges");
            forEach(entries, [&](std::size_t, yyjson_val* entry) {
                if (!yyjson_is_obj(entry)) {
                    fail("expected an object");
                }
                const auto m = static_cast<std::size_t>(integer(entry, "measure", 0, last));
                // Exactly one of the parameters' keys, by the parameter's name.
                std::optional<MixParameter> parameter;
                double value = 0.0;
                for (std::size_t p = 0; p < kEnumCount<MixParameter>; ++p) {
                    const auto candidate = static_cast<MixParameter>(p);
                    const core::MixParameterFacts& row = core::mixParameterFacts(candidate);
                    if (row.role == core::MixRole::Sound) {
                        continue; // a program change has its own list
                    }
                    const std::string key(nameOf(candidate));
                    if (const std::optional<double> found =
                            optionalNumberIn(entry, key.c_str(), row.low, row.high)) {
                        if (parameter) {
                            parameter.reset();
                            break;
                        }
                        parameter = candidate;
                        value = *found;
                    }
                }
                if (!parameter) {
                    fail("a mix change sets one of \"volume\", \"pan\", \"reverb-send\" or "
                         "\"delay-send\"");
                }
                changes.push_back(MixChange{.measure = m,
                                            .offset = offset(entry),
                                            .parameter = *parameter,
                                            .value = value,
                                            .gradual = flag(entry, "gradual")});
            });
        }
        if (programs != nullptr) {
            Scope where(*this, "programChanges");
            const MixParameterFacts& program = mixParameterFacts(MixParameter::Program);
            forEach(programs, [&](std::size_t, yyjson_val* entry) {
                if (!yyjson_is_obj(entry)) {
                    fail("expected an object");
                }
                const auto m = static_cast<std::size_t>(integer(entry, "measure", 0, last));
                changes.push_back(
                    MixChange{.measure = m,
                              .offset = offset(entry),
                              .parameter = MixParameter::Program,
                              .value = static_cast<double>(
                                  integer(entry, "program", static_cast<std::int64_t>(program.low),
                                          static_cast<std::int64_t>(program.high)))});
            });
        }
        Scope where(*this, entries != nullptr ? "mixChanges" : "programChanges");
        guarded([&] { song.setMixChanges(t, std::move(changes)); });
    }

    // The song's layout settings (ADR-0153): each in its range, then the margin
    // against the paper.
    void readLayoutSettings(yyjson_val* object, Song& song) {
        using S = LayoutSettings;
        S settings;
        const auto number = [&](const char* key, double min, double max, double& value) {
            value = optionalNumberIn(object, key, min, max).value_or(value);
        };
        number("paperWidth", S::kMinPaper, S::kMaxPaper, settings.paperWidth);
        number("paperHeight", S::kMinPaper, S::kMaxPaper, settings.paperHeight);
        number("staffSpace", S::kMinStaffSpace, S::kMaxStaffSpace, settings.staffSpace);
        number("margin", 0.0, S::kMaxPaper / 3, settings.margin);
        if (const auto density =
                optionalInteger(object, "density", S::kMinDensity, S::kMaxDensity)) {
            settings.density = static_cast<std::uint8_t>(*density);
        }
        number("staffDistance", 0.0, S::kMaxDistance, settings.staffDistance);
        number("staffInkGap", 0.0, S::kMaxDistance, settings.staffInkGap);
        number("systemDistance", 0.0, S::kMaxDistance, settings.systemDistance);
        number("systemInkGap", 0.0, S::kMaxDistance, settings.systemInkGap);
        number("lastSystemFill", 0.0, 1.0, settings.lastSystemFill);
        guarded([&] { song.setLayoutSettings(settings); });
    }

    // The measure layouts of a scope (ADR-0152): the measures that differ.
    void readLayouts(yyjson_val* object, Song& song, LayoutScope scope) {
        yyjson_val* entries = optionalArray(object, "layout");
        if (entries == nullptr) {
            return;
        }
        Scope where(*this, "layout");
        const std::size_t count = song.measureCount();
        std::vector<MeasureLayout> layouts(count);
        forEach(entries, [&](std::size_t, yyjson_val* entry) {
            if (!yyjson_is_obj(entry)) {
                fail("expected an object");
            }
            const auto m = static_cast<std::size_t>(
                integer(entry, "measure", 0, static_cast<std::int64_t>(count) - 1));
            layouts[m].breakBefore = enumValue(entry, "break", Break::Auto);
            layouts[m].spacing = static_cast<std::uint8_t>(
                optionalInteger(entry, "spacing", MeasureLayout::kMinSpacing,
                                MeasureLayout::kMaxSpacing)
                    .value_or(MeasureLayout::kDefaultSpacing));
        });
        song.setMeasureLayouts(scope, MeasureLayouts(std::move(layouts)));
    }

    // The measures that change the staff's clef (ADR-0087).
    void readClefs(yyjson_val* staffJson, Staff& staff, std::size_t measureCount) {
        yyjson_val* clefs = optionalArray(staffJson, "clefs");
        if (clefs == nullptr) {
            return;
        }
        Scope scope(*this, "clefs");
        forEach(clefs, [&](std::size_t, yyjson_val* change) {
            if (!yyjson_is_obj(change)) {
                fail("expected an object");
            }
            const auto m = static_cast<std::size_t>(
                integer(change, "measure", 0, static_cast<std::int64_t>(measureCount) - 1));
            const std::string_view name = requiredText(change, "clef");
            const auto clef = parseName<Clef>(name);
            if (!clef) {
                Scope inner(*this, "clef");
                fail(std::format("unknown value: {}", name));
            }
            staff.measure(m).clef = *clef;
        });
    }

    // Retunings have as many strings as the staff's tuning (ADR-0201).
    // Older versions could put a change at zero when deleting the start.
    void readTunings(yyjson_val* staffJson, Staff& staff, std::size_t measureCount) {
        yyjson_val* tunings = optionalArray(staffJson, "tunings");
        if (tunings == nullptr) {
            return;
        }
        Scope scope(*this, "tunings");
        if (!staff.tuning()) {
            fail("a staff without strings has no tuning to change");
        }
        forEach(tunings, [&](std::size_t, yyjson_val* change) {
            if (!yyjson_is_obj(change)) {
                fail("expected an object");
            }
            const auto m = static_cast<std::size_t>(
                integer(change, "measure", 0, static_cast<std::int64_t>(measureCount) - 1));
            const Tuning tuning = parsed<Tuning>(change, "tuning", Tuning::parse, "a tuning");
            if (tuning.stringCount() != staff.tuning()->stringCount()) {
                Scope inner(*this, "tuning");
                fail(std::format("{} strings, but the staff has {}", tuning.stringCount(),
                                 staff.tuning()->stringCount()));
            }
            if (m == 0) {
                staff.setTuning(tuning, staff.capo());
            } else {
                staff.measure(m).tuning = SharedOptional<Tuning>(tuning);
            }
        });
    }

    // The staff's measure repeats (ADR-0102).
    void readRepeats(yyjson_val* staffJson, Staff& staff, std::size_t measureCount) {
        yyjson_val* repeats = optionalArray(staffJson, "repeats");
        if (repeats == nullptr) {
            return;
        }
        Scope scope(*this, "repeats");
        forEach(repeats, [&](std::size_t, yyjson_val* sign) {
            if (!yyjson_is_obj(sign)) {
                fail("expected an object");
            }
            const auto m = static_cast<std::size_t>(
                integer(sign, "measure", 0, static_cast<std::int64_t>(measureCount) - 1));
            const std::string_view name = requiredText(sign, "repeat");
            const auto repeat = parseName<MeasureRepeat>(name);
            if (!repeat) {
                Scope inner(*this, "repeat");
                fail(std::format("unknown value: {}", name));
            }
            staff.measure(m).repeat = *repeat;
        });
    }

    void readMeasures(yyjson_val* staffJson, Staff& staff, std::size_t measureCount) {
        yyjson_val* measures = optionalArray(staffJson, "measures");
        if (measures == nullptr) {
            return;
        }
        Scope scope(*this, "measures");
        if (yyjson_arr_size(measures) > measureCount) {
            fail(std::format("{} measures, but the song has {}", yyjson_arr_size(measures),
                             measureCount));
        }
        const int strings = staff.tuning() ? staff.tuning()->stringCount() : Tuning::kMaxStrings;
        forEach(measures, [&](std::size_t m, yyjson_val* voices) {
            if (!yyjson_is_arr(voices) || yyjson_arr_size(voices) > Measure::kMaxVoices) {
                fail(std::format("expected an array of at most {} voices", Measure::kMaxVoices));
            }
            Measure& measure = staff.measure(m);
            forEach(voices, [&](std::size_t v, yyjson_val* beats) {
                if (!yyjson_is_arr(beats)) {
                    fail("expected an array of beats");
                }
                auto& target = measure.voices[v].beats;
                const std::size_t beatCount = yyjson_arr_size(beats);
                budget_.checkBeatsPerVoice(beatCount);
                budget_.addBeats(beatCount);
                target.reserve(beatCount);
                forEach(beats, [&](std::size_t, yyjson_val* beat) {
                    target.push_back(readBeat(beat, strings));
                });
            });
        });
    }

    // One syllable per verse, "" for a verse that sings nothing (ADR-0084).
    SharedOptional<std::vector<Syllable>> readLyrics(yyjson_val* array) {
        std::vector<Syllable> verses;
        verses.reserve(yyjson_arr_size(array));
        forEach(array, [&](std::size_t, yyjson_val* item) {
            if (!yyjson_is_str(item)) {
                fail("expected a string");
            }
            std::string_view text(yyjson_get_str(item), yyjson_get_len(item));
            // Each mark follows the text it is of, so a syllable is never one alone.
            const auto takes = [&](char mark) {
                const bool there = text.size() > 1 && text.ends_with(mark);
                text.remove_suffix(there ? 1 : 0);
                return there;
            };
            const bool lineEnd = takes('\n');
            const bool extend = takes('_');
            const bool hyphen = takes('-');
            verses.push_back(Syllable{
                .text = std::string(text), .hyphen = hyphen, .extend = extend, .lineEnd = lineEnd});
        });
        while (!verses.empty() && verses.back().text.empty()) {
            verses.pop_back();
        }
        return verses.empty() ? SharedOptional<std::vector<Syllable>>{}
                              : SharedOptional(std::move(verses));
    }

    Beat readBeat(yyjson_val* object, int strings) {
        if (!yyjson_is_obj(object)) {
            fail("expected an object");
        }
        Beat beat{};
        bool hasDuration = false;
        yyjson_obj_iter iter = yyjson_obj_iter_with(object);
        while (yyjson_val* keyVal = yyjson_obj_iter_next(&iter)) {
            const std::string_view key = keyOf(keyVal);
            yyjson_val* val = yyjson_obj_iter_get_val(keyVal);
            if (key == "duration") {
                beat.duration = durationValue(val, "duration");
                hasDuration = true;
            } else if (key == "notes") {
                Scope scope(*this, "notes");
                if (!yyjson_is_arr(val)) {
                    fail("expected an array");
                }
                const std::size_t noteCount = yyjson_arr_size(val);
                budget_.checkNotesPerBeat(noteCount);
                budget_.addNotes(noteCount);
                beat.notes.reserve(noteCount);
                forEach(val, [&](std::size_t, yyjson_val* note) {
                    beat.notes.push_back(readNote(note, strings));
                });
            } else if (key == "effects") {
                Scope scope(*this, "effects");
                if (!yyjson_is_obj(val)) {
                    fail("expected an object");
                }
                beat.effects = readBeatEffects(val);
            } else if (key == "chord") {
                Scope scope(*this, "chord");
                if (!yyjson_is_obj(val)) {
                    fail("expected an object");
                }
                beat.chord = readChord(val);
            } else if (key == "room") {
                if (!yyjson_is_num(val)) {
                    Scope scope(*this, "room");
                    fail("expected a number");
                }
                const double room = yyjson_get_num(val);
                constexpr double kMinRoom = Beat::kMinRoom / 4.0;
                constexpr double kMaxRoom = Beat::kMaxRoom / 4.0;
                if (!(room >= kMinRoom && room <= kMaxRoom)) {
                    Scope scope(*this, "room");
                    fail(std::format("{} is outside {}..{}", room, kMinRoom, kMaxRoom));
                }
                const double quarters = room * 4.0;
                if (std::trunc(quarters) != quarters) {
                    Scope scope(*this, "room");
                    fail(std::format("{} is not a multiple of 0.25", room));
                }
                beat.room = static_cast<std::int8_t>(quarters); // ADR-0152
            } else if (key == "text") {
                if (!yyjson_is_str(val)) {
                    Scope scope(*this, "text");
                    fail("expected a string");
                }
                beat.text = SharedOptional(
                    std::string(yyjson_get_str(val), yyjson_get_len(val))); // ADR-0081
            } else if (key == "lyrics") {
                Scope scope(*this, "lyrics");
                if (!yyjson_is_arr(val)) {
                    fail("expected an array");
                }
                beat.lyrics = readLyrics(val);
            } else if (key == "graces") {
                Scope scope(*this, "graces");
                if (!yyjson_is_arr(val)) {
                    fail("expected an array");
                }
                const std::size_t graceCount = yyjson_arr_size(val);
                budget_.checkGracesPerBeat(graceCount);
                budget_.addBeats(graceCount);
                beat.graces.reserve(graceCount);
                forEach(val, [&](std::size_t, yyjson_val* grace) {
                    beat.graces.push_back(readGrace(grace, strings));
                });
            }
        }
        if (!hasDuration) {
            fail("missing \"duration\"");
        }
        return beat;
    }

    // Beats that name the same chord share one symbol (ADR-0080).
    SharedOptional<ChordSymbol> readChord(yyjson_val* object) {
        ChordSymbol symbol{.name = std::string(optionalText(object, "name").value_or("")),
                           .diagram = {}};
        if (yyjson_val* diagram = optionalObject(object, "diagram")) {
            Scope scope(*this, "diagram");
            ChordDiagram grid{.firstFret = static_cast<std::uint8_t>(
                                  integer(diagram, "firstFret", 1, Tuning::kMaxFret)),
                              .frets = {}};
            yyjson_val* frets = requiredArray(diagram, "frets");
            Scope inner(*this, "frets");
            const std::size_t count = yyjson_arr_size(frets);
            if (count < 1 || count > static_cast<std::size_t>(Tuning::kMaxStrings)) {
                fail(std::format("expected 1 to {} strings", Tuning::kMaxStrings));
            }
            grid.frets.reserve(count);
            forEach(frets, [&](std::size_t, yyjson_val* fret) {
                grid.frets.push_back(static_cast<std::int8_t>(
                    integerValue(fret, ChordDiagram::kMuted, Tuning::kMaxFret)));
            });
            symbol.diagram = std::move(grid);
        }
        return chords_.share(std::move(symbol));
    }

    Grace readGrace(yyjson_val* object, int strings) {
        if (!yyjson_is_obj(object)) {
            fail("expected an object");
        }
        Grace grace{.duration = duration(object, "duration"), .notes = {}};
        if (yyjson_val* notes = optionalArray(object, "notes")) {
            Scope scope(*this, "notes");
            const std::size_t noteCount = yyjson_arr_size(notes);
            budget_.checkNotesPerBeat(noteCount);
            budget_.addNotes(noteCount);
            grace.notes.reserve(noteCount);
            forEach(notes, [&](std::size_t, yyjson_val* note) {
                grace.notes.push_back(readNote(note, strings));
            });
        }
        grace.onBeat = flag(object, "onBeat");
        return grace;
    }

    Note readNote(yyjson_val* object, int strings) {
        if (!yyjson_is_obj(object)) {
            fail("expected an object");
        }
        Note note{};
        bool hasPitch = false;
        std::optional<int> string;
        std::optional<int> fret;
        yyjson_obj_iter iter = yyjson_obj_iter_with(object);
        while (yyjson_val* keyVal = yyjson_obj_iter_next(&iter)) {
            const std::string_view key = keyOf(keyVal);
            yyjson_val* val = yyjson_obj_iter_get_val(keyVal);
            if (key == "pitch") {
                note.pitch = parsedValue<Pitch>(val, "pitch", Pitch::parse, "a pitch");
                hasPitch = true;
            } else if (key == "drumArticulation") {
                note.drumArticulation = static_cast<std::uint8_t>(integerValue(val, 1, 127));
            } else if (key == "drumSource") {
                note.drumSource = static_cast<std::uint8_t>(integerValue(val, 1, 255));
            } else if (key == "string") {
                Scope scope(*this, "string");
                string = static_cast<int>(integerValue(val, 1, strings));
            } else if (key == "fret") {
                Scope scope(*this, "fret");
                fret = static_cast<int>(integerValue(val, 0, Tuning::kMaxFret));
            } else if (key == "effects") {
                Scope scope(*this, "effects");
                if (!yyjson_is_obj(val)) {
                    fail("expected an object");
                }
                note.effects = readNoteEffects(val);
            }
        }
        if (!hasPitch) {
            fail("missing \"pitch\"");
        }
        if (string.has_value() != fret.has_value()) {
            fail("\"string\" and \"fret\" go together");
        }
        if (string) {
            note.position = FretPosition{.string = static_cast<std::int8_t>(*string),
                                         .fret = static_cast<std::int8_t>(*fret)};
        }
        return note;
    }

    BendCurve readCurvePoints(yyjson_val* points, const char* key) {
        Scope scope(*this, key);
        if (!yyjson_is_arr(points)) {
            fail("expected an array");
        }
        const std::size_t pointCount = yyjson_arr_size(points);
        budget_.checkBendPoints(pointCount);
        std::vector<BendPoint> result;
        result.reserve(std::min(pointCount, BendCurve::kMaxPoints));
        forEach(points, [&](std::size_t, yyjson_val* pair) {
            if (!yyjson_is_arr(pair) || yyjson_arr_size(pair) != 2) {
                fail("expected [position, cents]");
            }
            constexpr std::int64_t kLimit = 1'000'000; // the curve checks the real limits
            result.push_back(BendPoint{
                .position =
                    static_cast<int>(integerValue(yyjson_arr_get(pair, 0), -kLimit, kLimit)),
                .cents = static_cast<int>(integerValue(yyjson_arr_get(pair, 1), -kLimit, kLimit))});
        });
        return guarded([&] { return BendCurve(std::move(result)); });
    }

    Harmonic readHarmonic(yyjson_val* harmonic) {
        Scope scope(*this, "harmonic");
        if (!yyjson_is_obj(harmonic)) {
            fail("expected an object");
        }
        Harmonic result{};
        result.kind = enumValue(harmonic, "kind", HarmonicKind::None);
        if (const auto fret = optionalNumber(harmonic, "fret")) {
            const double tenths = std::round(*fret * 10.0);
            if (!(tenths >= 0.0 && tenths <= Tuning::kMaxFret * 10.0)) {
                fail(std::format("harmonic fret outside 0..{}", Tuning::kMaxFret));
            }
            result.fretTenths = static_cast<std::int16_t>(tenths);
        }
        return result;
    }

    Trill readTrill(yyjson_val* trill) {
        Scope scope(*this, "trill");
        if (!yyjson_is_obj(trill)) {
            fail("expected an object");
        }
        Trill result{};
        const auto semitones =
            integer(trill, "semitones", -Trill::kMaxSemitones, Trill::kMaxSemitones);
        if (semitones == 0) {
            fail("a trill needs semitones other than 0");
        }
        result.semitones = static_cast<std::int8_t>(semitones);
        if (yyjson_obj_get(trill, "speed") != nullptr) {
            const Duration speed = duration(trill, "speed");
            if (speed.dots() != 0 || !speed.tuplet().isNone()) {
                Scope inner(*this, "speed");
                fail("expected a plain note value such as 32");
            }
            result.speed = speed.value();
        }
        return result;
    }

    NoteVelocity readNoteVelocity(yyjson_val* velocity) {
        Scope scope(*this, "velocity");
        if (!yyjson_is_obj(velocity)) {
            fail("expected an object");
        }
        const std::string_view modeText = requiredText(velocity, "mode");
        const std::optional<VelocityMode> mode = parseName<VelocityMode>(modeText);
        if (!mode) {
            Scope inner(*this, "mode");
            fail(std::format("unknown value: {}", modeText));
        }
        NoteVelocity result{.mode = *mode};
        switch (*mode) {
        case VelocityMode::Dynamic:
            result.value =
                static_cast<std::int8_t>(optionalInteger(velocity, "value", 0, 0).value_or(0));
            break;
        case VelocityMode::Offset:
            result.value =
                static_cast<std::int8_t>(integer(velocity, "value", -kMidiMax, kMidiMax));
            break;
        case VelocityMode::Value:
            result.value = static_cast<std::int8_t>(integer(velocity, "value", 1, kMidiMax));
            break;
        }
        return result;
    }

    StrumTiming readStrumTiming(yyjson_val* timing) {
        Scope scope(*this, "strumTiming");
        if (!yyjson_is_obj(timing)) {
            fail("expected an object");
        }
        StrumTiming result{};
        yyjson_obj_iter iter = yyjson_obj_iter_with(timing);
        while (yyjson_val* keyVal = yyjson_obj_iter_next(&iter)) {
            const std::string_view key = keyOf(keyVal);
            yyjson_val* val = yyjson_obj_iter_get_val(keyVal);
            if (key == "ticks") {
                Scope inner(*this, "ticks");
                result.ticks =
                    static_cast<std::uint16_t>(integerValue(val, 0, StrumTiming::kMaxTicks));
            } else if (key == "before") {
                Scope inner(*this, "before");
                result.before = static_cast<std::uint8_t>(integerValue(val, 0, 100));
            } else {
                fail(std::format("unknown field: {}", key));
            }
        }
        return result;
    }

    NoteTiming readNoteTiming(yyjson_val* timing) {
        Scope scope(*this, "timing");
        if (!yyjson_is_obj(timing)) {
            fail("expected an object");
        }
        NoteTiming result{};
        bool seenStart = false;
        bool seenLength = false;
        yyjson_obj_iter iter = yyjson_obj_iter_with(timing);
        while (yyjson_val* keyVal = yyjson_obj_iter_next(&iter)) {
            const std::string_view key = keyOf(keyVal);
            yyjson_val* val = yyjson_obj_iter_get_val(keyVal);
            if (key == "startOffset") {
                Scope inner(*this, "startOffset");
                if (seenStart) {
                    fail("duplicate \"startOffset\"");
                }
                seenStart = true;
                result.startOffset = static_cast<std::int16_t>(
                    integerValue(val, -NoteTiming::kMaxStartOffset, NoteTiming::kMaxStartOffset));
            } else if (key == "playedLength") {
                Scope inner(*this, "playedLength");
                if (seenLength) {
                    fail("duplicate \"playedLength\"");
                }
                seenLength = true;
                result.playedLength =
                    static_cast<std::uint16_t>(integerValue(val, 0, NoteTiming::kMaxLength));
            } else {
                fail(std::format("unknown field: {}", key));
            }
        }
        return result;
    }

    NoteEffects readNoteEffects(yyjson_val* object) {
        NoteEffects fx;
        yyjson_obj_iter iter = yyjson_obj_iter_with(object);
        while (yyjson_val* keyVal = yyjson_obj_iter_next(&iter)) {
            const std::string_view key = keyOf(keyVal);
            yyjson_val* val = yyjson_obj_iter_get_val(keyVal);
            if (key == "palmMute") {
                // Its percent, when it says one, may have come before.
                fx.palmMute = !boolValue(val, "palmMute") ? core::PalmMute{}
                              : fx.palmMute               ? fx.palmMute
                                                          : core::PalmMute(true);
            } else if (key == "palmMutePercent") {
                Scope scope(*this, "palmMutePercent");
                fx.palmMute = core::PalmMute::of(
                    static_cast<int>(integerValue(val, 1, core::PalmMute::kWhole)));
            } else if (key == "legatoFromPrevious") {
                fx.legatoFromPrevious = boolValue(val, "legatoFromPrevious");
            } else if (key == "tiedFromPrevious") {
                fx.tiedFromPrevious = boolValue(val, "tiedFromPrevious");
            } else if (key == "bend") {
                fx.bend = readCurvePoints(val, "bend");
            } else if (key == "deadNote") {
                fx.deadNote = boolValue(val, "deadNote");
            } else if (key == "ghost") {
                fx.ghost = boolValue(val, "ghost");
            } else if (key == "letRing") {
                fx.letRing = boolValue(val, "letRing");
            } else if (key == "staccato") {
                fx.staccato = boolValue(val, "staccato");
            } else if (key == "staccatissimo") {
                fx.staccatissimo = boolValue(val, "staccatissimo");
            } else if (key == "tenuto") {
                fx.tenuto = boolValue(val, "tenuto");
            } else if (key == "slideIn") {
                fx.slideIn = enumValueOf<SlideIn>(val, "slideIn");
            } else if (key == "slideOut") {
                fx.slideOut = enumValueOf<SlideOut>(val, "slideOut");
            } else if (key == "vibrato") {
                fx.vibrato = enumValueOf<Vibrato>(val, "vibrato");
            } else if (key == "accent") {
                fx.accent = enumValueOf<Accent>(val, "accent");
            } else if (key == "ornament") {
                fx.ornament = enumValueOf<Ornament>(val, "ornament");
            } else if (key == "fingering") {
                fx.fingering = enumValueOf<Finger>(val, "fingering");
            } else if (key == "pluck") {
                fx.pluck = enumValueOf<Finger>(val, "pluck");
            } else if (key == "sticking") {
                fx.sticking = enumValueOf<Sticking>(val, "sticking");
            } else if (key == "hatPedal") {
                Scope scope(*this, "hatPedal");
                fx.hatPedal.value = static_cast<std::int8_t>(integerValue(val, 0, kMidiMax));
            } else if (key == "hatPedalTo") {
                Scope scope(*this, "hatPedalTo");
                fx.hatPedal.to = static_cast<std::int8_t>(integerValue(val, 0, kMidiMax));
            } else if (key == "dynamic") {
                fx.dynamic = enumValueOf<Dynamic>(val, "dynamic");
            } else if (key == "harmonic") {
                fx.harmonic = readHarmonic(val);
            } else if (key == "trill") {
                fx.trill = readTrill(val);
            } else if (key == "velocity") {
                fx.velocity = readNoteVelocity(val);
            } else if (key == "timing") {
                fx.timing = readNoteTiming(val);
            }
        }
        return fx;
    }

    BeatEffects readBeatEffects(yyjson_val* object) {
        BeatEffects fx;
        yyjson_obj_iter iter = yyjson_obj_iter_with(object);
        while (yyjson_val* keyVal = yyjson_obj_iter_next(&iter)) {
            const std::string_view key = keyOf(keyVal);
            yyjson_val* val = yyjson_obj_iter_get_val(keyVal);
            if (key == "whammyBar") {
                fx.whammyBar = readCurvePoints(val, "whammyBar");
            } else if (key == "pickStroke") {
                fx.pickStroke = enumValueOf<PickStroke>(val, "pickStroke");
            } else if (key == "strum") {
                fx.strum = enumValueOf<Strum>(val, "strum");
            } else if (key == "strumStyle") {
                fx.strumStyle = enumValueOf<StrumStyle>(val, "strumStyle");
            } else if (key == "strumTiming") {
                fx.strumTiming = readStrumTiming(val);
            } else if (key == "pickScrape") {
                fx.pickScrape = enumValueOf<PickScrape>(val, "pickScrape");
            } else if (key == "barVibrato") {
                fx.barVibrato = enumValueOf<Vibrato>(val, "barVibrato");
            } else if (key == "pizzicato") {
                fx.pizzicato = enumValueOf<Pizzicato>(val, "pizzicato");
            } else if (key == "golpe") {
                fx.golpe = boolValue(val, "golpe");
            } else if (key == "buzzRoll") {
                fx.buzzRoll = boolValue(val, "buzzRoll");
            } else if (key == "fade") {
                fx.fade = enumValueOf<Fade>(val, "fade");
            } else if (key == "stress") {
                fx.stress = enumValueOf<Stress>(val, "stress");
            } else if (key == "tremoloPicking") {
                const Duration speed = durationValue(val, "tremoloPicking");
                if (speed.dots() != 0 || !speed.tuplet().isNone()) {
                    Scope scope(*this, "tremoloPicking");
                    fail("expected a plain note value such as 16");
                }
                fx.tremoloPicking = speed.value();
            } else if (key == "bassTechnique") {
                fx.bassTechnique = enumValueOf<BassTechnique>(val, "bassTechnique");
            } else if (key == "hairpin") {
                fx.hairpin = enumValueOf<Hairpin>(val, "hairpin");
            } else if (key == "fermata") {
                fx.fermata = enumValueOf<Fermata>(val, "fermata");
            } else if (key == "slur") {
                fx.slur = boolValue(val, "slur");
            } else if (key == "ottava") {
                fx.ottava = enumValueOf<Ottava>(val, "ottava");
            } else if (key == "pedal") {
                fx.pedal = enumValueOf<Pedal>(val, "pedal");
            } else if (key == "breath") {
                fx.breath = enumValueOf<Breath>(val, "breath");
            } else if (key == "wah") {
                fx.wah = enumValueOf<Wah>(val, "wah");
            }
        }
        return fx;
    }

    JsonPath path_;
    detail::BudgetCounter budget_;
    std::vector<Loss> warnings_;
    detail::ChordPool chords_;
    std::string generator_;
    std::size_t kept_ = 0; // the warnings of warnKept()
    // Assets (ADR-0414): the archive's entries, and each file by its hash.
    const AssetEntries* entries_ = nullptr;
    std::map<Sha256, ListedFile> files_;
};

using Version = std::array<int, 3>;

// The three numbers "X.Y.Z" start with, whatever follows them ("-beta.2").
std::optional<Version> versionOf(std::string_view text) {
    Version numbers{};
    const char* at = text.data();
    const char* const end = text.data() + text.size();
    for (std::size_t i = 0; i < numbers.size(); ++i) {
        if (i > 0) {
            if (at == end || *at != '.') {
                return std::nullopt;
            }
            ++at;
        }
        const auto [next, problem] = std::from_chars(at, end, numbers[i]);
        if (problem != std::errc{} || next == at) {
            return std::nullopt;
        }
        at = next;
    }
    return numbers;
}

// What reading a song written by `generator` cannot keep (ADR-0139): a newer
// Ghostnote can have added data this one does not read.
std::optional<Loss> newerWarning(std::string_view generator) {
    if (!generator.starts_with(kGeneratorName)) {
        return std::nullopt;
    }
    const auto theirs = versionOf(generator.substr(kGeneratorName.size()));
    const auto ours = versionOf(version());
    if (!theirs || !ours || *theirs <= *ours) {
        return std::nullopt;
    }
    return lossOf("saved by {}, newer than this one ({}): what it added is not shown, and "
                  "saving here leaves it out",
                  {std::string(generator), std::string(version())});
}

Song songOf(ImportResult&& read) {
    return std::move(read.song);
}

} // namespace

std::string songToJson(const Song& song) {
    return Writer().write(song);
}

namespace {

// yyjson's pool of values starts at a guess from the text's size, a value for
// every 6 bytes, and grows by half through realloc() when the guess falls
// short, holding both blocks while it copies. song.json has a value for about
// every 5.5 bytes, so the pool of a large song grows once. Each block gets
// that half more room when it is made, and a realloc() that fits stays.
namespace roomy {

constexpr std::size_t kHeader = 16; // the block's room, keeping malloc()'s alignment

void* allocate(void* /*context*/, std::size_t size) noexcept {
    const std::size_t room = size + (size / 2);
    auto* block = static_cast<unsigned char*>(std::malloc(kHeader + room));
    if (block == nullptr) {
        return nullptr;
    }
    std::memcpy(block, &room, sizeof room);
    return block + kHeader;
}

void release(void* /*context*/, void* data) noexcept {
    if (data != nullptr) {
        std::free(static_cast<unsigned char*>(data) - kHeader);
    }
}

void* reallocate(void* context, void* data, std::size_t oldSize, std::size_t size) noexcept {
    std::size_t room = 0;
    std::memcpy(&room, static_cast<unsigned char*>(data) - kHeader, sizeof room);
    if (size <= room) {
        return data;
    }
    void* grown = allocate(context, size);
    if (grown != nullptr) {
        std::memcpy(grown, data, std::min(oldSize, size));
        release(context, data);
    }
    return grown;
}

constexpr yyjson_alc kAllocator{
    .malloc = allocate, .realloc = reallocate, .free = release, .ctx = nullptr};

} // namespace roomy

// Reads `length` bytes of song.json at `text`. Without YYJSON_READ_INSITU in
// `flags` yyjson copies them and never modifies them; with it, it parses them
// where they are, which needs YYJSON_PADDING_SIZE zero bytes after them.
// `entries` gives the assets its blocks play; with none, those that do not
// come with the program are missing (ADR-0447).
std::expected<ImportResult, FormatError> readJson(char* text, std::size_t length,
                                                  yyjson_read_flag flags,
                                                  const yyjson_alc* allocator = nullptr,
                                                  const AssetEntries* entries = nullptr) {
    yyjson_read_err error{};
    yyjson_doc* doc = yyjson_read_opts(text, length, flags, allocator, &error);
    if (doc == nullptr) {
        return std::unexpected(FormatError{
            std::format("invalid JSON at byte {}: {}", error.pos, error.msg ? error.msg : "")});
    }
    const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> owner(doc, yyjson_doc_free);
    return detail::finishImport(
        "Ghostnote",
        [doc, entries] {
            Reader reader(entries);
            ImportResult result{.song = reader.read(yyjson_doc_get_root(doc)), .warnings = {}};
            if (auto warning = newerWarning(reader.generator())) {
                result.warnings.push_back(std::move(*warning));
            }
            for (Loss& warning : reader.warnings()) {
                result.warnings.push_back(std::move(warning));
            }
            return result;
        },
        detail::Utf8Policy::Refuse);
}

// The JSON entry of a native file or a rig file, followed by the zero bytes
// that readInPlace() needs, and whether the archive holds assets.
struct ArchiveJson {
    std::string json;
    bool assets = false;
};

std::expected<ArchiveJson, FormatError> archiveJson(std::span<const std::uint8_t> bytes,
                                                    std::string_view mimeType,
                                                    const std::string& jsonName,
                                                    std::string_view what) {
    try {
        const detail::ImportBudget& budget = detail::kDefaultImportBudget;
        detail::ZipReader zip(bytes, budget.maxArchiveBytes);
        if (!zip.ok()) {
            return std::unexpected(FormatError{std::format("not a {} (not a zip archive)", what)});
        }
        const auto mime = zip.entry("mimetype", std::min<std::size_t>(256, budget.maxEntryBytes));
        if (mime && *mime != mimeType) {
            return std::unexpected(FormatError{std::format("not a {} (mimetype {})", what, *mime)});
        }
        auto json = zip.entry(jsonName, budget.maxEntryBytes, YYJSON_PADDING_SIZE);
        if (!json) {
            return std::unexpected(FormatError{std::format("not a {} (no {})", what, jsonName)});
        }
        const std::vector<std::string> names = zip.names();
        const bool assets = std::ranges::any_of(
            names, [](const std::string& name) { return name.starts_with("assets/"); });
        return ArchiveJson{.json = *std::move(json), .assets = assets};
    } catch (const FormatError& failure) {
        return std::unexpected(failure);
    }
}

constexpr std::string_view kSongWhat = "Ghostnote file";
constexpr std::string_view kRigWhat = "Ghostnote rig file";
const std::string kSongJson = "song.json";
const std::string kRigJson = "rig.json";

// The assets of the archive `bytes`, read when a block plays one: the
// archive is opened again only then, so a song without assets never is.
class LazyEntries {
public:
    explicit LazyEntries(std::span<const std::uint8_t> bytes)
        : entries_([this, bytes](const std::string& name) -> std::optional<std::string> {
              if (!zip_) {
                  zip_.emplace(bytes, detail::kDefaultImportBudget.maxArchiveBytes);
              }
              if (!zip_->ok()) {
                  return std::nullopt;
              }
              return zip_->entry(name, kMaxAssetBytes);
          }) {}
    LazyEntries(const LazyEntries&) = delete;
    LazyEntries& operator=(const LazyEntries&) = delete;
    LazyEntries(LazyEntries&&) = delete;
    LazyEntries& operator=(LazyEntries&&) = delete;
    ~LazyEntries() = default;

    [[nodiscard]] const AssetEntries* get() const noexcept { return &entries_; }

private:
    std::optional<detail::ZipReader> zip_;
    AssetEntries entries_;
};

// Reads archiveJson()'s text where it is, without a copy of it, the assets
// from `entries`.
std::expected<ImportResult, FormatError> readInPlace(std::string& json,
                                                     const AssetEntries* entries) {
    return readJson(json.data(), json.size() - YYJSON_PADDING_SIZE, YYJSON_READ_INSITU,
                    &roomy::kAllocator, entries);
}

// The song of a native file's `bytes`, its assets read from them as its
// blocks ask.
std::expected<ImportResult, FormatError> readNativeBytes(std::span<const std::uint8_t> bytes) {
    auto parts = archiveJson(bytes, kNativeMimeType, kSongJson, kSongWhat);
    if (!parts) {
        return std::unexpected(parts.error());
    }
    if (!parts->assets) {
        return readInPlace(parts->json, nullptr);
    }
    const LazyEntries entries(bytes);
    return readInPlace(parts->json, entries.get());
}

// The entries of an archive: its mimetype, its JSON and each asset, stored
// at deflate level 1 (an impulse response gains little from more).
std::vector<std::uint8_t> archiveOf(std::string_view mimeType, std::string_view jsonName,
                                    const std::string& json, const std::vector<AssetRef>& assets) {
    std::vector<std::string> names;
    names.reserve(assets.size());
    for (const AssetRef& asset : assets) {
        names.push_back(asset->entryName());
    }
    std::vector<detail::ZipEntry> entries;
    entries.reserve(2 + assets.size());
    entries.push_back({.name = "mimetype", .content = mimeType, .level = 0});
    entries.push_back({.name = jsonName, .content = json});
    for (std::size_t i = 0; i < assets.size(); ++i) {
        const std::span<const std::uint8_t> bytes = assets[i]->bytes();
        entries.push_back(
            {.name = names[i],
             .content = std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
             .level = 1});
    }
    return detail::writeZip(entries);
}

// The rig of a rig file's JSON, with its warnings.
std::expected<RigImport, FormatError> readRigJson(std::string& json, const AssetEntries* entries) {
    yyjson_read_err error{};
    yyjson_doc* doc = yyjson_read_opts(json.data(), json.size() - YYJSON_PADDING_SIZE,
                                       YYJSON_READ_INSITU, &roomy::kAllocator, &error);
    if (doc == nullptr) {
        return std::unexpected(FormatError{
            std::format("invalid JSON at byte {}: {}", error.pos, error.msg ? error.msg : "")});
    }
    const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> owner(doc, yyjson_doc_free);
    try {
        Reader reader(entries);
        RigImport result;
        result.rig = reader.readRigFile(yyjson_doc_get_root(doc), &result.tags);
        result.leftOut = reader.leftOut();
        if (auto warning = newerWarning(reader.generator())) {
            result.warnings.push_back(std::move(*warning));
            result.leftOut = true;
        }
        for (Loss& warning : reader.warnings()) {
            result.warnings.push_back(std::move(warning));
        }
        return result;
    } catch (const FormatError& failure) {
        return std::unexpected(failure);
    } catch (const std::exception& failure) {
        return std::unexpected(FormatError{failure.what()});
    }
}

std::expected<RigImport, FormatError> readRigBytes(std::span<const std::uint8_t> bytes) {
    auto parts = archiveJson(bytes, kRigMimeType, kRigJson, kRigWhat);
    if (!parts) {
        return std::unexpected(parts.error());
    }
    const LazyEntries entries(bytes);
    return readRigJson(parts->json, entries.get());
}

// The preset of a preset file's text, with its warnings.
std::expected<PresetImport, FormatError> readPresetJson(std::string_view json) {
    yyjson_read_err error{};
    yyjson_doc* doc = yyjson_read_opts(const_cast<char*>(json.data()), json.size(),
                                       YYJSON_READ_NOFLAG, &roomy::kAllocator, &error);
    if (doc == nullptr) {
        return std::unexpected(FormatError{
            std::format("invalid JSON at byte {}: {}", error.pos, error.msg ? error.msg : "")});
    }
    const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> owner(doc, yyjson_doc_free);
    try {
        Reader reader;
        PresetImport result;
        result.preset = reader.readPreset(yyjson_doc_get_root(doc));
        result.leftOut = reader.leftOut();
        if (auto warning = newerWarning(reader.generator())) {
            result.warnings.push_back(std::move(*warning));
            result.leftOut = true;
        }
        for (Loss& warning : reader.warnings()) {
            result.warnings.push_back(std::move(warning));
        }
        return result;
    } catch (const FormatError& failure) {
        return std::unexpected(failure);
    } catch (const std::exception& failure) {
        return std::unexpected(FormatError{failure.what()});
    }
}

} // namespace

std::expected<ImportResult, FormatError> readSongJson(std::string_view json) {
    return readJson(const_cast<char*>(json.data()), json.size(), YYJSON_READ_NOFLAG);
}

std::expected<Song, FormatError> songFromJson(std::string_view json) {
    return readSongJson(json).transform(songOf);
}

std::vector<std::uint8_t> encodeNative(const Song& song) {
    Writer writer;
    const std::string json = writer.write(song);
    return archiveOf(kNativeMimeType, kSongJson, json, writer.assets());
}

std::expected<ImportResult, FormatError> readNative(std::span<const std::uint8_t> bytes) {
    return readNativeBytes(bytes);
}

std::expected<Song, FormatError> decodeNative(std::span<const std::uint8_t> bytes) {
    return readNative(bytes).transform(songOf);
}

void saveNative(const Song& song, const std::filesystem::path& path) {
    // What would not open again is not written over what does.
    if (const std::optional<std::string> what = core::malformation(song)) {
        throw std::runtime_error(std::format("the song cannot be saved: {}", *what));
    }
    const std::vector<std::uint8_t> bytes = encodeNative(song);
    detail::writeFileAtomically(
        path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

std::expected<Song, FormatError> loadNative(const std::filesystem::path& path) {
    return openNative(path).transform(songOf);
}

std::expected<ImportResult, FormatError> openNative(const std::filesystem::path& path) {
    auto bytes = detail::readFile(path, detail::kDefaultImportBudget.maxFileBytes);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    auto parts = archiveJson(*bytes, kNativeMimeType, kSongJson, kSongWhat);
    if (!parts) {
        return std::unexpected(parts.error());
    }
    if (!parts->assets) {
        // The file's bytes go before the song is read: only its text is held
        // then.
        bytes->clear();
        bytes->shrink_to_fit();
        return readInPlace(parts->json, nullptr);
    }
    // Its assets are read from the file's bytes as the song's blocks ask.
    const LazyEntries entries(*bytes);
    return readInPlace(parts->json, entries.get());
}

std::vector<std::uint8_t> encodeRigFile(const Rig& rig, const RigTags& tags) {
    checkRig(rig);
    Writer writer;
    const std::string json = writer.writeRig(rig, tags);
    return archiveOf(kRigMimeType, kRigJson, json, writer.assets());
}

std::expected<RigImport, FormatError> readRigFile(std::span<const std::uint8_t> bytes) {
    return readRigBytes(bytes);
}

void saveRigFile(const Rig& rig, const std::filesystem::path& path, const RigTags& tags) {
    const std::vector<std::uint8_t> bytes = encodeRigFile(rig, tags);
    detail::writeFileAtomically(
        path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

std::expected<RigFileSummary, FormatError> readRigFileSummary(std::span<const std::uint8_t> bytes) {
    auto parts = archiveJson(bytes, kRigMimeType, kRigJson, kRigWhat);
    if (!parts) {
        return std::unexpected(parts.error());
    }
    yyjson_read_err error{};
    yyjson_doc* doc = yyjson_read_opts(parts->json.data(), parts->json.size() - YYJSON_PADDING_SIZE,
                                       YYJSON_READ_INSITU, &roomy::kAllocator, &error);
    if (doc == nullptr) {
        return std::unexpected(FormatError{
            std::format("invalid JSON at byte {}: {}", error.pos, error.msg ? error.msg : "")});
    }
    const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> owner(doc, yyjson_doc_free);
    try {
        Reader reader;
        return reader.readRigSummary(yyjson_doc_get_root(doc));
    } catch (const FormatError& failure) {
        return std::unexpected(failure);
    } catch (const std::exception& failure) {
        return std::unexpected(FormatError{failure.what()});
    }
}

std::expected<RigFileSummary, FormatError> readRigFileSummary(const std::filesystem::path& path) {
    return detail::readFile(path, detail::kDefaultImportBudget.maxFileBytes)
        .and_then([](const std::vector<std::uint8_t>& bytes) { return readRigFileSummary(bytes); });
}

std::expected<RigImport, FormatError> openRigFile(const std::filesystem::path& path) {
    return detail::readFile(path, detail::kDefaultImportBudget.maxFileBytes)
        .and_then([](const std::vector<std::uint8_t>& bytes) { return readRigBytes(bytes); });
}

std::string encodePresetFile(const PresetFile& preset) {
    checkPresetFile(preset);
    Writer writer;
    return writer.writePreset(preset);
}

std::expected<PresetImport, FormatError> readPresetFile(std::string_view json) {
    return readPresetJson(json);
}

void savePresetFile(const PresetFile& preset, const std::filesystem::path& path) {
    detail::writeFileAtomically(path, encodePresetFile(preset));
}

std::expected<PresetImport, FormatError> openPresetFile(const std::filesystem::path& path) {
    return detail::readFile(path, kMaxPresetFileBytes)
        .and_then([](const std::vector<std::uint8_t>& bytes) {
            return readPresetJson(
                std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        });
}

} // namespace ghostnote::io

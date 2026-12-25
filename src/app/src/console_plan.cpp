// SPDX-License-Identifier: AGPL-3.0-or-later
#include "console_plan.hpp"

#include <ghostnote/core/song.hpp>

#include "track_layout.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::app {
namespace {

std::span<const core::Effect> chainOf(const core::Song& song, int channel) {
    if (channel >= 0) {
        const auto track = static_cast<std::size_t>(channel);
        return track < song.trackCount()
                   ? std::span<const core::Effect>(song.track(track).effects())
                   : std::span<const core::Effect>();
    }
    const core::Bus bus = channel == -1   ? core::Bus::Reverb
                          : channel == -2 ? core::Bus::Delay
                                          : core::Bus::Master;
    return song.effects(core::ChainPlace::ofBus(bus));
}

} // namespace

void ConsolePlan::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::songChanged, this, &ConsolePlan::follow);
        connect(document_, &ScoreDocument::songReplaced, this, &ConsolePlan::follow);
    }
    emit asked();
    follow();
}

void ConsolePlan::setChannels(const QVariantList& channels) {
    if (channels_ != channels) {
        channels_ = channels;
        emit asked();
        follow();
    }
}

void ConsolePlan::setBeside(const QVariantList& beside) {
    if (beside_ != beside) {
        beside_ = beside;
        emit asked();
        follow();
    }
}

void ConsolePlan::follow() {
    room_.channels.clear();
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    for (const QVariant& each : std::as_const(channels_)) {
        const int channel = each.toInt();
        ConsoleChannel at{.beside = beside_.contains(channel)};
        if (song != nullptr) {
            const auto chain = chainOf(*song, channel);
            at.effects = static_cast<int>(chain.size());
            if (channel >= 0) {
                at.curves = static_cast<int>(
                    std::ranges::count(chain, core::EffectKind::Equalizer, &core::Effect::kind));
            }
        }
        room_.channels.push_back(at);
    }
    update();
}

void ConsolePlan::update() {
    const ConsoleLayout now = layOutConsole(room_);
    if (now != layout_) {
        layout_ = now;
        emit changed();
    }
}

QVariantMap ConsolePlan::chain(int effects, int curves, bool quick) const {
    const ConsoleChain chain = layOutChain(layout_, room_.scale, effects, curves, quick);
    return {{QStringLiteral("row"), chain.rows.row},     {QStringLiteral("gap"), chain.rows.gap},
            {QStringLiteral("curve"), chain.rows.curve}, {QStringLiteral("plus"), chain.rows.plus},
            {QStringLiteral("height"), chain.height},    {QStringLiteral("more"), chain.more},
            {QStringLiteral("shown"), chain.shown},      {QStringLiteral("quick"), chain.quick}};
}

QVariantMap ConsolePlan::track(double width, double height, int tracks, int buses, int effects,
                               bool bus, bool side, bool tabs) const {
    static const std::array kKinds{QStringLiteral("line"), QStringLiteral("low"),
                                   QStringLiteral("medium"), QStringLiteral("high"),
                                   QStringLiteral("side")};
    const TrackLayout laid = layOutTrack({.width = width,
                                          .height = height,
                                          .scale = room_.scale,
                                          .tracks = tracks,
                                          .buses = buses,
                                          .effects = effects,
                                          .bus = bus,
                                          .side = side,
                                          .tabs = tabs});
    return {{QStringLiteral("kind"), kKinds[static_cast<std::size_t>(laid.kind)]},
            {QStringLiteral("mixer"), laid.mixer},
            {QStringLiteral("row"), laid.row},
            {QStringLiteral("cell"), laid.cell},
            {QStringLiteral("rows"), laid.rows},
            {QStringLiteral("trackColumns"), laid.trackColumns},
            {QStringLiteral("busColumns"), laid.busColumns},
            {QStringLiteral("busCell"), laid.busCell},
            {QStringLiteral("one"), laid.one},
            {QStringLiteral("scrolls"), laid.scrolls},
            {QStringLiteral("stacked"), laid.stacked},
            {QStringLiteral("tiny"), laid.tiny},
            {QStringLiteral("lean"), laid.lean},
            {QStringLiteral("chained"), laid.chained},
            {QStringLiteral("inputs"), laid.inputs},
            {QStringLiteral("output"), laid.output},
            {QStringLiteral("joint"), laid.joint},
            {QStringLiteral("add"), laid.add},
            {QStringLiteral("wide"), laid.wide},
            {QStringLiteral("rest"), laid.rest},
            {QStringLiteral("slim"), laid.slim},
            {QStringLiteral("overflows"), laid.overflows},
            {QStringLiteral("columns"), laid.columns},
            {QStringLiteral("lines"), laid.lines},
            {QStringLiteral("bars"), laid.bars}};
}

} // namespace ghostnote::app

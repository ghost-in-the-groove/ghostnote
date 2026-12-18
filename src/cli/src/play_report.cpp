// SPDX-License-Identifier: AGPL-3.0-or-later
#include "play_report.hpp"

#include "json_writer.hpp"

#include <format>
#include <string>

namespace ghostnote::cli {

std::string playReportJson(const PlayReport& report) {
    JsonWriter out;
    out.beginObject()
        .field("file", report.file)
        .field("device", report.device)
        .field("from", report.from)
        .field("to", report.to)
        .field("finished", report.finished)
        .field("speed", report.speed)
        .field("metronome", report.metronome)
        .key("countIn")
        .beginObject()
        .field("clicks", report.countIn.clicks)
        .field("interval", report.countIn.interval)
        .endObject()
        .key("loop");
    if (report.loop) {
        out.beginArray().value(report.loop->first).value(report.loop->second).endArray();
    } else {
        out.null();
    }
    if (report.blocks.count > 0) {
        out.key("blocks")
            .beginObject()
            .field("count", report.blocks.count)
            .field("sampled", report.blocks.sampled)
            .field("sampleRate", report.blocks.sampleRate)
            .field("blockSize", report.blocks.blockSize)
            .field("budgetUs", report.blocks.budgetUs)
            .field("medianUs", report.blocks.medianUs)
            .field("p99Us", report.blocks.p99Us)
            .field("worstUs", report.blocks.worstUs)
            .field("medianPercent", report.blocks.medianPercent)
            .field("p99Percent", report.blocks.p99Percent)
            .field("worstPercent", report.blocks.worstPercent)
            .field("overruns", report.blocks.overruns)
            .endObject();
    }
    if (report.firstSample.recorded) {
        out.key("firstSample")
            .beginObject()
            .field("latencyUs", report.firstSample.latencyUs)
            .field("framesWait", report.firstSample.framesWait)
            .field("sampleRate", report.firstSample.sampleRate)
            .field("outputLatencyFrames", report.firstSample.outputLatencyFrames)
            .field("outputLatencyMs", report.firstSample.outputLatencyMs)
            .endObject();
    }
    if (report.recording) {
        out.key("recording")
            .beginObject()
            .field("path", report.recording->path)
            .field("volume", report.recording->volume)
            .field("muted", report.recording->muted)
            .field("referenceA4Hz", report.recording->referenceA4Hz)
            .field("syncPoints", report.recording->syncPoints)
            .endObject();
    }
    out.endObject();
    return out.text();
}

std::string playReportText(const PlayReport& report) {
    std::string text = std::format("played {} from {:.3f} s to {:.3f} s on {}\n", report.file,
                                   report.from, report.to, report.device);
    if (report.blocks.count > 0) {
        text += audio::formatBlockTiming(report.blocks);
        text += '\n';
    }
    if (report.firstSample.recorded) {
        text += audio::formatFirstSampleTiming(report.firstSample);
        text += '\n';
    }
    if (report.recording) {
        text +=
            std::format("  recording: {} (volume {:.2f}, A4 {:.1f} Hz{})\n", report.recording->path,
                        report.recording->volume, report.recording->referenceA4Hz,
                        report.recording->muted ? ", muted" : "");
    }
    return text;
}

} // namespace ghostnote::cli

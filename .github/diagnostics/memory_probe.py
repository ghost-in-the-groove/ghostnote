# SPDX-License-Identifier: AGPL-3.0-or-later
"""Instrument two revisions and record Windows heap and score lifetimes."""

import json
import os
import shutil
from pathlib import Path
import subprocess
import sys


def edit(path, old, new):
    text = path.read_text(encoding="utf-8")
    if text.count(old) != 1:
        raise ValueError(f"{path}: expected one occurrence of {old!r}")
    path.write_text(text.replace(old, new), encoding="utf-8")


def instrument():
    app = Path("src/app/src")
    (app / "memory_heap.hpp").write_bytes(
        Path(__file__).with_name("memory_heap.hpp").read_bytes()
    )
    measuring = app / "measuring.cpp"
    edit(measuring, '#include "measuring.hpp"', '''#include "measuring.hpp"

#include "memory_heap.hpp"
#include <QQmlEngine>
#include <QPointer>

#include <memory>''')
    edit(measuring, 'steps_.emplace_back([name] {', '''steps_.emplace_back([this, name] {
        if (name == QStringLiteral("start") || name.endsWith(QStringLiteral(" closed"))) {
            probeMemory(name, *window_, "settled");
            std::printf("paints: %s|%d|%d|%d\\n", qPrintable(name), ScorePage::paintCount(),
                        window_->width(), window_->height());
            if (qEnvironmentVariableIsSet("GHOSTNOTE_PROBE_TRIM_HEAP")) {
                HEAP_OPTIMIZE_RESOURCES_INFORMATION args{HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION, 0};
                const auto size = static_cast<DWORD>(sizeof(args));
                if (HeapSetInformation(nullptr, HeapOptimizeResources, &args, size)) {
                    probeMemory(name, *window_, "trimmed");
                } else {
                    std::printf("heap trim failed: %lu\\n", GetLastError());
                }
            }
            if (qEnvironmentVariableIsSet("GHOSTNOTE_PROBE_QML_GC")) {
                if (auto* engine = qmlEngine(window_)) {
                    engine->collectGarbage();
                    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                    probeMemory(name, *window_, "gc");
                }
            }
        }''')
    edit(measuring, '''    steps_.emplace_back([this] {
        songs_->close(songs_->currentIndex());
        return true;
    });''', '''    struct Closing {
        QPointer<ScoreDocument> document;
        std::weak_ptr<const core::Song> song;
        std::weak_ptr<const notation::DisplayList> page;
    };
    auto closing = std::make_shared<Closing>();
    steps_.emplace_back([this, closing] {
        closing->document = songs_->current();
        closing->song = songs_->current()->song();
        closing->page = songs_->current()->page(0);
        songs_->close(songs_->currentIndex());
        return true;
    });''')
    edit(measuring, '    mark(QStringLiteral("cycle %1 closed").arg(cycle));', '''    steps_.emplace_back([closing, cycle] {
        std::printf("lifetime: %d|%d|%d|%d\\n", cycle, closing->document ? 1 : 0,
                    closing->song.expired() ? 0 : 1, closing->page.expired() ? 0 : 1);
        return true;
    });
    mark(QStringLiteral("cycle %1 closed").arg(cycle));''')
    edit(app / "score_page.cpp", 'void ScorePage::repaint() {', '''void ScorePage::repaint() {
    static const bool skipPaint = qEnvironmentVariableIsSet("GHOSTNOTE_PROBE_NO_PAINT");
    if (skipPaint) {
        return;
    }''')


HEAP_FIELDS = (
    "busy", "free", "largest_free", "heap_regions_commit", "busy_blocks",
    "failed_heaps", "private_regions", "mapped_regions", "private_commit",
)


def build():
    sys.path.insert(0, str(Path("scripts").resolve()))
    import ghostnote

    code = ghostnote.ensure_configured("release")
    if code == 0:
        code = ghostnote.run(
            ["cmake", "--build", "--preset", "release", "--target", "ghostnote", "ghostnote-cli"]
        )
    raise SystemExit(code)


def segment_executable(app, output):
    sys.path.insert(0, str(Path("scripts").resolve()))
    import ghostnote

    env = ghostnote.build_env()
    tool = shutil.which("mt.exe", path=env["PATH"])
    if not tool:
        raise RuntimeError("mt.exe missing from MSVC environment")
    fragment = output.joinpath("segment-heap.manifest").resolve()
    fragment.write_text(
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
        '<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0" '
        'xmlns:asmv3="urn:schemas-microsoft-com:asm.v3">\n'
        '<asmv3:application><asmv3:windowsSettings '
        'xmlns="http://schemas.microsoft.com/SMI/2020/WindowsSettings">\n'
        '<heapType>SegmentHeap</heapType>\n'
        '</asmv3:windowsSettings></asmv3:application></assembly>\n',
        encoding="utf-8",
    )
    target = app.with_name("ghostnote-segment.exe")
    shutil.copyfile(app, target)
    subprocess.run(
        [tool, "-nologo", "-manifest", str(fragment), f"-inputresource:{app};#1",
         f"-outputresource:{target};#1"],
        env=env, check=True,
    )
    subprocess.run(
        [tool, "-nologo", f"-inputresource:{target};#1",
         f"-out:{output.joinpath('embedded.manifest').resolve()}"],
        env=env, check=True,
    )
    return target


def measure():
    sys.path.insert(0, str(Path("probe/scripts").resolve()))
    import usage

    output = Path("memory-evidence")
    output.mkdir(exist_ok=True)
    env = dict(os.environ)
    env["PATH"] = str(Path(env["QT_ROOT_DIR"]) / "bin") + os.pathsep + env["PATH"]
    env["QT_QPA_PLATFORM"] = "windows"
    env["QT_FORCE_STDERR_LOGGING"] = "1"
    programs = usage.find_programs(Path("build/release/bin").resolve())
    songs = []
    for measures in (500, 1500):
        xml = Path(f"cycle-{measures}.musicxml").resolve()
        native = xml.with_suffix(".ghost")
        count = usage.write_song(xml, 20, measures)
        subprocess.run(
            [str(programs.cli), "import", str(xml), "--out", str(native), "--force"],
            env=env, check=True,
        )
        print(f"{native.name}: 20 tracks, {measures} measures, {count} notes")
        songs.append(str(native))

    failed = []
    modes = {
        "default": {},
        "software": {"QT_QUICK_BACKEND": "software"},
        "no-paint": {"GHOSTNOTE_PROBE_NO_PAINT": "1"},
        "qml-gc": {"GHOSTNOTE_PROBE_QML_GC": "1"},
        "trim-heap": {"GHOSTNOTE_PROBE_TRIM_HEAP": "1"},
        "segment-heap": {},
    }
    for mode, settings in modes.items():
        print(f"\n=== {mode} ===", flush=True)
        app = programs.app
        if mode == "segment-heap":
            try:
                app = segment_executable(app, output)
            except (OSError, RuntimeError, subprocess.SubprocessError) as error:
                print(f"{mode}: {error}")
                failed.append(mode)
                continue
        run = usage.measure(
            [str(app), "--size", "1280x860", "--cycles", "20", *songs],
            env=env | settings, timeout=600,
        )
        output.joinpath(mode + ".log").write_text(run.output, encoding="utf-8")
        heaps = []
        lifetimes = []
        paints = []
        marks = [(name, {key: value for key, value in counters.items()
                         if isinstance(key, str) and isinstance(value, (int, float))})
                 for name, counters in run.marks]
        for line in run.output.splitlines():
            if line.startswith("heap: "):
                name, phase, api, platform, *counters = line[6:].split("|")
                heaps.append(dict(mark=name, phase=phase, api=int(api), platform=platform)
                             | dict(zip(HEAP_FIELDS, map(int, counters), strict=True)))
            elif line.startswith("paints: "):
                name, count, width, height = line[8:].split("|")
                paints.append(dict(mark=name, count=int(count), width=int(width), height=int(height)))
            elif line.startswith("lifetime: "):
                cycle, document, song, page = map(int, line[10:].split("|"))
                lifetimes.append(dict(cycle=cycle, document=document, song=song, page=page))
        output.joinpath(mode + ".json").write_text(
            json.dumps(dict(exit_code=run.exit_code, timed_out=run.timed_out, heaps=heaps,
                            lifetimes=lifetimes, marks=marks, paints=paints, peak=run.peak_private), indent=2),
            encoding="utf-8",
        )
        for h in heaps:
            if h["mark"] in ("start", "cycle 2 closed", "cycle 10 closed", "cycle 20 closed"):
                values = " ".join(f"{key}={h[key] / 2**20:.1f}"
                                  for key in ("private_commit", "busy", "free",
                                              "heap_regions_commit", "private_regions"))
                print(f"{h['mark']} {h['phase']} {h['platform']} api={h['api']} "
                      f"{values} MiB walk-errors={h['failed_heaps']}")
        survivors = [row for row in lifetimes if row["document"] or row["song"] or row["page"]]
        print(f"Closed documents sampled: {len(lifetimes)}, retained sampled objects: {survivors}")
        phases = {h["phase"] for h in heaps}
        phase_missing = (mode == "qml-gc" and "gc" not in phases
                         or mode == "trim-heap" and "trimmed" not in phases)
        if run.exit_code != 0 or len(lifetimes) != 20 or len(heaps) < 21 or phase_missing:
            failed.append(mode)
            print(run.output[-5000:])
    if failed:
        raise SystemExit(f"Incomplete measurement: {', '.join(failed)}")


if __name__ == "__main__":
    {"instrument": instrument, "build": build, "measure": measure}[sys.argv[1]]()

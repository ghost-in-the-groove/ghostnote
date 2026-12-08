# SPDX-License-Identifier: AGPL-3.0-or-later
"""Compare the production executable with a copy that uses the default Windows heap."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET

from memory_probe import build


def default_heap_copy(app, work, tools_env):
    mt = shutil.which("mt.exe", path=tools_env["PATH"])
    if mt is None:
        raise RuntimeError("The Windows manifest tool is missing")
    before = work / "segment.manifest"
    after = work / "default.manifest"
    subprocess.run([mt, "-nologo", f"-inputresource:{app};#1", f"-out:{before}"],
                   env=tools_env, check=True)
    tree = ET.parse(before)
    tag = "{http://schemas.microsoft.com/SMI/2020/WindowsSettings}heapType"
    settings = next(parent for parent in tree.iter() if parent.find(tag) is not None)
    heap = settings.find(tag)
    if heap.text != "SegmentHeap":
        raise RuntimeError("The production executable does not request the segment heap")
    settings.remove(heap)
    tree.write(after, encoding="utf-8", xml_declaration=True)
    classic = app.with_name("ghostnote-default-heap.exe")
    shutil.copyfile(app, classic)
    subprocess.run([mt, "-nologo", "-manifest", str(after), f"-outputresource:{classic};#1"],
                   env=tools_env, check=True)
    return classic, mt


def check_manifest(test_path, mt, executable, tools_env, expected):
    result = subprocess.run(
        ["cmake", f"-DMT={mt}", f"-DAPP={executable}", "-P", str(test_path)],
        env=tools_env, capture_output=True, text=True,
    )
    if expected and result.returncode != 0:
        raise RuntimeError(result.stdout + result.stderr)
    if not expected and (result.returncode == 0
                         or "does not request the Windows segment heap" not in result.stderr):
        raise RuntimeError("Unexpected result from manifest regression test: " + result.stderr)
    print(f"Manifest regression {'passes' if expected else 'fails as expected'} for {executable.name}")


def measure():
    sys.path.insert(0, str(Path("scripts").resolve()))
    import ghostnote
    import usage

    tools_env = ghostnote.build_env()
    exec_env = dict(os.environ)
    exec_env["PATH"] = str(Path(exec_env["QT_ROOT_DIR"]) / "bin") + os.pathsep + exec_env["PATH"]
    exec_env["QT_QPA_PLATFORM"] = "windows"
    exec_env["QT_FORCE_STDERR_LOGGING"] = "1"
    output = Path("memory-evidence").resolve()
    output.mkdir(exist_ok=True)
    products = usage.find_programs(Path("build/release/bin").resolve())
    classic, mt = default_heap_copy(products.app, output, tools_env)
    check = Path("tests/app/windows_heap_manifest.cmake").resolve()
    check_manifest(check, mt, classic, tools_env, expected=False)
    check_manifest(check, mt, products.app, tools_env, expected=True)
    songs = []
    for measures in (500, 1500):
        xml = output.parent / f"compare-{measures}.musicxml"
        native = xml.with_suffix(".ghost")
        usage.write_song(xml, 20, measures)
        subprocess.run([str(products.cli), "import", str(xml), "--out", str(native), "--force"],
                       env=exec_env, check=True, stdout=subprocess.DEVNULL)
        songs.append(str(native))
    trials = []
    settings = [
        ("default", classic),
        ("segment", products.app),
        ("segment", products.app),
        ("default", classic),
    ]
    for index, (heap, app) in enumerate(settings, 1):
        for name, args in (
            ("cycles", ["--cycles", "20", *songs]),
            ("typing-one", [songs[0], "--type-notes", "40"]),
            ("typing-all", [songs[0], "--track", "all", "--type-notes", "40"]),
        ):
            run = usage.measure([str(app), "--size", "1280x860", *args], env=exec_env, timeout=600)
            output.joinpath(f"{index}-{heap}-{name}.log").write_text(run.output, encoding="utf-8")
            if run.exit_code != 0:
                raise RuntimeError(run.output[-5000:])
            row = dict(trial=index, heap=heap, scenario=name, wall=run.wall,
                       cpu=run.cpu, peak_commit=run.peak_private)
            if name == "cycles":
                closed = {mark: counters["private_mib"] for mark, counters in run.marks
                          if mark.endswith(" closed")}
                if len(closed) != 20:
                    raise RuntimeError(f"Expected 20 closed marks, found {len(closed)}")
                row.update(close2=closed["cycle 2 closed"], close20=closed["cycle 20 closed"],
                           highest_close=max(closed.values()))
            else:
                keys = usage.parse_keys(run.output)
                if keys is None or keys["shown"] != 40:
                    raise RuntimeError("The typing test did not show all 40 notes: " + run.output)
                row.update(keys)
            trials.append(row)
            print(json.dumps(row), flush=True)
            output.joinpath("allocator-comparison.json").write_text(
                json.dumps(trials, indent=2), encoding="utf-8",
            )


if __name__ == "__main__":
    {"build": build, "measure": measure}[sys.argv[1]]()

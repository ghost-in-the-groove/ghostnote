#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Measure Ghostnote under heavy use, as a person would run it.

The micro-benchmarks (`ghostnote.py bench`) time one function on a song built in
memory. This runs the real programs on large songs written to disk and reports
what each run cost the machine: wall time, processor time (all threads), peak
memory (working set and committed private bytes), bytes read and written, and
the size of what it wrote. It also sizes the programs and, given a package's
install folder, what that folder holds.

    python scripts/ghostnote.py usage                       # build, then measure
    python scripts/usage.py --bin build/release/bin     # measure these programs
    python scripts/usage.py --bin build/package/stage/bin --stage build/package/stage

The songs are written by this script (self-made, see tests/corpus/README.md):
guitar tracks of eighth-note pairs and quarter notes on varied frets, with
articulations, dynamics and rests, so that files compress as real ones do.
Only the standard library is used; counters come from the operating system
(Windows: GetProcessMemoryInfo, GetProcessTimes, GetProcessIoCounters; elsewhere
wait4's rusage, where the peak is the resident set and private bytes are not
reported).

Beyond one process and one sample, the app reports what only it can see, and
only when a check asks: while held (`--hold`) when each moment of its start
came, and the wake-ups of its event loop and the frames it shows over the
second half; notes typed at the caret, each timed from its key to the frame
that shows it (`--type-notes`); and cycles of open, edit, every view, undo and
close (`--cycles`), with a `mark:` line at each step this script samples
memory, threads and handles at. A start as a person's (`--settings`, ADR-0246)
is measured warm and, from a fresh copy of the package, cold. `--ps02` runs the
blank, typical multitrack and large open/idle baselines alongside the cycle
baseline (comparing warmed cycle 2 to the final closed cycle and reporting
unavailable spans and deferred app hooks explicitly rather than faking zeros).
Threads, handles and the context switches of each of the process's threads are
read from outside (Windows: NtQuerySystemInformation and GetGuiResources; Linux:
/proc); the switches over a span are those of the threads alive at its end.
"""
from __future__ import annotations

import argparse
import json
import os
import platform
import re
import shutil
import signal
import statistics
import struct
import subprocess
import sys
import tempfile
import threading
import time
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WINDOWS = os.name == "nt"
EXE = ".exe" if WINDOWS else ""
MIB = 1024 * 1024  # sizes are reported in MiB
# What the app opens, for the cycles through a folder of songs.
SONGS = (".ghost", ".gp", ".gpx", ".gp5", ".gp4", ".gp3", ".musicxml", ".mxl", ".xml", ".mid")

@dataclass(frozen=True)
class InstalledPrograms:
    """Locations of Ghostnote's app, CLI, and bundled resources."""
    app: Path
    cli: Path
    tools_dir: Path
    soundfonts_dir: Path | None = None
    sfz_dir: Path | None = None


def package_tools_dir(stage: Path, *, system: str | None = None) -> Path:
    """Folder inside a package install tree holding ghostnote and ghostnote-cli."""
    sys_name = system or platform.system()
    if sys_name == "Darwin":
        return stage / "ghostnote.app" / "Contents" / "MacOS"
    return stage / "bin"


def package_resources_dir(stage: Path, *, system: str | None = None) -> Path:
    """Folder inside a package install tree holding bundled SoundFont/SFZ assets."""
    sys_name = system or platform.system()
    if sys_name == "Darwin":
        return stage / "ghostnote.app" / "Contents" / "Resources"
    return stage / "share" / "ghostnote"


def find_programs(bin_dir: Path | None = None, stage: Path | None = None, *,
                  system: str | None = None) -> InstalledPrograms:
    """Locates ghostnote and ghostnote-cli in either a package install tree
    (`stage`) or a build/tools folder (`bin_dir`), handling Windows, Linux, and
    the macOS .app bundle layout in one shared place."""
    sys_name = system or platform.system()
    exe = ".exe" if sys_name == "Windows" else ""
    if bin_dir is None:
        if stage is None:
            raise ValueError("either bin_dir or stage must be provided")
        tools_dir = package_tools_dir(stage, system=sys_name)
        app = tools_dir / f"ghostnote{exe}"
        cli = tools_dir / f"ghostnote-cli{exe}"
        resources = package_resources_dir(stage, system=sys_name)
    elif sys_name == "Darwin":
        bundle_macos = bin_dir / "ghostnote.app" / "Contents" / "MacOS"
        if bundle_macos.is_dir():
            tools_dir = bundle_macos
            app = bundle_macos / "ghostnote"
            direct_cli = bin_dir / "ghostnote-cli"
            bundle_cli = bundle_macos / "ghostnote-cli"
            cli = direct_cli if direct_cli.exists() or not bundle_cli.exists() else bundle_cli
        else:
            tools_dir = bin_dir
            app = bin_dir / "ghostnote"
            cli = bin_dir / "ghostnote-cli"
        if stage is not None:
            resources = package_resources_dir(stage, system=sys_name)
        elif tools_dir.name == "MacOS" and tools_dir.parent.name == "Contents":
            resources = tools_dir.parent / "Resources"
        else:
            resources = bin_dir.parent / "share" / "ghostnote"
    else:
        tools_dir = bin_dir
        app = bin_dir / f"ghostnote{exe}"
        cli = bin_dir / f"ghostnote-cli{exe}"
        resources = (package_resources_dir(stage, system=sys_name)
                     if stage is not None else bin_dir.parent / "share" / "ghostnote")
    return InstalledPrograms(
        app=app,
        cli=cli,
        tools_dir=tools_dir,
        soundfonts_dir=resources / "soundfonts",
        sfz_dir=resources / "sfz",
    )


# ---------------------------------------------------------------------------
# Process counters and counter definitions


def counter_definitions(system: str | None = None) -> dict[str, dict[str, str]]:
    """What each reported counter actually measures and which OS interface
    provides it on `system` (Windows, Linux, or Darwin)."""
    sys_name = system or platform.system()
    if sys_name == "Windows":
        return {
            "wall_s": {"label": "Wall s", "unit": "s",
                       "measures": "elapsed wall-clock time",
                       "source": "time.perf_counter()"},
            "cpu_s": {"label": "CPU s", "unit": "s",
                      "measures": "processor time across all threads (user + kernel)",
                      "source": "GetProcessTimes"},
            "peak_ws_mib": {"label": "Peak working set MiB", "unit": "MiB",
                            "measures": "peak working set size",
                            "source": "GetProcessMemoryInfo.PeakWorkingSetSize"},
            "peak_private_mib": {"label": "Peak commit MiB", "unit": "MiB",
                                 "measures": "peak committed private/pagefile bytes",
                                 "source": "GetProcessMemoryInfo.PeakPagefileUsage"},
            "read_mib": {"label": "Read MiB", "unit": "MiB",
                         "measures": "all I/O bytes read (file, pipe, device)",
                         "source": "GetProcessIoCounters.ReadTransferCount"},
            "written_mib": {"label": "Written MiB", "unit": "MiB",
                            "measures": "all I/O bytes written (file, pipe, device)",
                            "source": "GetProcessIoCounters.WriteTransferCount"},
            "hold_cpu_percent": {"label": "CPU % of a core", "unit": "%",
                                 "measures": "processor share while held (one core = 100 %; "
                                             "multi-threaded work can exceed 100 %)",
                                 "source": "GetProcessTimes delta over wall span"},
            "ws_mib": {"label": "Working set MiB", "unit": "MiB",
                       "measures": "working set size",
                       "source": "GetProcessMemoryInfo.WorkingSetSize"},
            "private_mib": {"label": "Private commit MiB", "unit": "MiB",
                            "measures": "committed private bytes",
                            "source": "GetProcessMemoryInfo.PrivateUsage"},
            "threads": {"label": "Threads", "unit": "count",
                        "measures": "live OS threads",
                        "source": "NtQuerySystemInformation"},
            "handles": {"label": "Handles", "unit": "count",
                        "measures": "open kernel handles",
                        "source": "NtQuerySystemInformation"},
            "gdi": {"label": "GDI objects", "unit": "count",
                    "measures": "GDI object handles",
                    "source": "GetGuiResources(GR_GDIOBJECTS)"},
            "user": {"label": "USER objects", "unit": "count",
                     "measures": "USER object handles",
                     "source": "GetGuiResources(GR_USEROBJECTS)"},
            "switches_per_s": {"label": "Context switches/s (all threads)", "unit": "1/s",
                               "measures": "thread context switches per second",
                               "source": "NtQuerySystemInformation"},
        }
    if sys_name == "Darwin":
        return {
            "wall_s": {"label": "Wall s", "unit": "s",
                       "measures": "elapsed wall-clock time",
                       "source": "time.perf_counter()"},
            "cpu_s": {"label": "CPU s", "unit": "s",
                      "measures": "processor time across all threads (user + kernel)",
                      "source": "os.wait4 rusage (ru_utime + ru_stime)"},
            "peak_ws_mib": {"label": "Peak RSS MiB", "unit": "MiB",
                            "measures": "peak resident set size",
                            "source": "os.wait4 rusage.ru_maxrss (bytes)"},
            "peak_private_mib": {"label": "Peak private MiB", "unit": "MiB",
                                 "measures": "peak private bytes",
                                 "source": "unavailable (os.wait4 rusage does not report "
                                           "private memory)"},
            "read_mib": {"label": "Read MiB", "unit": "MiB",
                         "measures": "block device input (512-byte blocks; cache hits omitted)",
                         "source": "os.wait4 rusage.ru_inblock"},
            "written_mib": {"label": "Written MiB", "unit": "MiB",
                            "measures": "block device output (512-byte blocks)",
                            "source": "os.wait4 rusage.ru_oublock"},
            "hold_cpu_percent": {"label": "CPU % of a core", "unit": "%",
                                 "measures": "processor share while held (one core = 100 %)",
                                 "source": "unavailable (not sampled while running on macOS)"},
            "ws_mib": {"label": "Working set MiB", "unit": "MiB",
                       "measures": "resident set size",
                       "source": "unavailable (macOS has no /proc live polling)"},
            "private_mib": {"label": "Private MiB", "unit": "MiB",
                            "measures": "private bytes",
                            "source": "unavailable (macOS has no /proc live polling)"},
            "threads": {"label": "Threads", "unit": "count",
                        "measures": "live OS threads",
                        "source": "unavailable (macOS has no /proc live polling)"},
            "handles": {"label": "Handles", "unit": "count",
                        "measures": "open file descriptors",
                        "source": "unavailable (macOS has no /proc live polling)"},
            "gdi": {"label": "GDI objects", "unit": "count",
                    "measures": "Windows-only GUI resource counter",
                    "source": "unavailable (Windows only)"},
            "user": {"label": "USER objects", "unit": "count",
                     "measures": "Windows-only GUI resource counter",
                     "source": "unavailable (Windows only)"},
            "switches_per_s": {"label": "Context switches/s (all threads)", "unit": "1/s",
                               "measures": "thread context switches per second",
                               "source": "unavailable (macOS has no /proc live polling)"},
        }
    return {
        "wall_s": {"label": "Wall s", "unit": "s",
                   "measures": "elapsed wall-clock time",
                   "source": "time.perf_counter()"},
        "cpu_s": {"label": "CPU s", "unit": "s",
                  "measures": "processor time across all threads (user + kernel)",
                  "source": "os.wait4 rusage (ru_utime + ru_stime)"},
        "peak_ws_mib": {"label": "Peak RSS MiB", "unit": "MiB",
                        "measures": "peak resident set size",
                        "source": "os.wait4 rusage.ru_maxrss (KiB)"},
        "peak_private_mib": {"label": "Peak private MiB", "unit": "MiB",
                             "measures": "peak private bytes",
                             "source": "unavailable (os.wait4 rusage does not report "
                                       "private memory)"},
        "read_mib": {"label": "Read MiB", "unit": "MiB",
                     "measures": "block device input (512-byte blocks; page-cache hits omitted)",
                     "source": "os.wait4 rusage.ru_inblock"},
        "written_mib": {"label": "Written MiB", "unit": "MiB",
                        "measures": "block device output (512-byte blocks)",
                        "source": "os.wait4 rusage.ru_oublock"},
        "hold_cpu_percent": {"label": "CPU % of a core", "unit": "%",
                             "measures": "processor share while held (one core = 100 %)",
                             "source": "unavailable (not sampled while running on Linux)"},
        "ws_mib": {"label": "RSS (VmRSS) MiB", "unit": "MiB",
                   "measures": "resident set size",
                   "source": "/proc/<pid>/status VmRSS"},
        "private_mib": {"label": "Anonymous RSS (RssAnon) MiB", "unit": "MiB",
                        "measures": "resident anonymous memory (not committed private bytes)",
                        "source": "/proc/<pid>/status RssAnon (None when omitted)"},
        "threads": {"label": "Threads", "unit": "count",
                    "measures": "live OS threads",
                    "source": "/proc/<pid>/status Threads"},
        "handles": {"label": "Open FDs", "unit": "count",
                    "measures": "open file descriptors",
                    "source": "/proc/<pid>/fd"},
        "gdi": {"label": "GDI objects", "unit": "count",
                "measures": "Windows-only GUI resource counter",
                "source": "unavailable (Windows only)"},
        "user": {"label": "USER objects", "unit": "count",
                 "measures": "Windows-only GUI resource counter",
                 "source": "unavailable (Windows only)"},
        "switches_per_s": {"label": "Context switches/s (all threads)", "unit": "1/s",
                           "measures": "thread context switches per second",
                           "source": "/proc/<pid>/task/*/status ctxt_switches"},
    }


def missing_counter_reason(key: str, system: str | None = None) -> str:
    """Human-readable reason why counter `key` was unavailable on `system`."""
    defs = counter_definitions(system)
    normalized = {
        "hold_ws": "ws_mib",
        "hold_private": "private_mib",
        "hold_threads": "threads",
        "hold_handles": "handles",
        "hold_switches_per_s": "switches_per_s",
    }.get(key, key)
    info = defs.get(normalized)
    if info and info["source"].startswith("unavailable"):
        return info["source"].removeprefix("unavailable").strip(" ()")
    return f"not reported by {system or platform.system()}"


@dataclass
class Run:
    exit_code: int | None
    wall: float                      # seconds
    cpu: float | None                # seconds of processor time, user and kernel
    peak_ws: float | None            # MiB: peak working set (Windows) / peak RSS (POSIX)
    peak_private: float | None       # MiB: peak commit charge (Windows); None elsewhere
    read: float | None               # MiB read (all I/O on Windows, block input elsewhere)
    written: float | None            # MiB written
    hold: dict[str, float | None] = field(default_factory=dict)  # a window while the app held
    output: str = ""
    marks: list[tuple[str, dict]] = field(default_factory=list)  # counters at each mark
    timed_out: bool = False
    failure_reason: str | None = None
    missing: dict[str, str] = field(default_factory=dict)


if WINDOWS:
    import ctypes
    import ctypes.wintypes as wt

    class _MemoryCounters(ctypes.Structure):
        _fields_ = [("cb", wt.DWORD), ("PageFaultCount", wt.DWORD),
                    ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                    ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                    ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t),
                    ("PrivateUsage", ctypes.c_size_t)]

    class _IoCounters(ctypes.Structure):
        _fields_ = [(name, ctypes.c_ulonglong) for name in (
            "ReadOperationCount", "WriteOperationCount", "OtherOperationCount",
            "ReadTransferCount", "WriteTransferCount", "OtherTransferCount")]

    class _JobBasicLimitInfo(ctypes.Structure):
        _fields_ = [("PerProcessUserTimeLimit", ctypes.c_int64),
                    ("PerJobUserTimeLimit", ctypes.c_int64),
                    ("LimitFlags", wt.DWORD),
                    ("MinimumWorkingSetSize", ctypes.c_size_t),
                    ("MaximumWorkingSetSize", ctypes.c_size_t),
                    ("ActiveProcessLimit", wt.DWORD),
                    ("Affinity", ctypes.c_size_t),
                    ("PriorityClass", wt.DWORD),
                    ("SchedulingClass", wt.DWORD)]

    class _JobExtendedLimitInfo(ctypes.Structure):
        _fields_ = [("BasicLimitInformation", _JobBasicLimitInfo),
                    ("IoInfo", _IoCounters),
                    ("ProcessMemoryLimit", ctypes.c_size_t),
                    ("JobMemoryLimit", ctypes.c_size_t),
                    ("PeakProcessMemoryUsed", ctypes.c_size_t),
                    ("PeakJobMemoryUsed", ctypes.c_size_t)]

    _JOB_OBJECT_EXTENDED_LIMIT_INFO = 9
    _JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x2000

    _psapi = ctypes.WinDLL("psapi")
    _kernel32 = ctypes.WinDLL("kernel32")
    _kernel32.CreateJobObjectW.restype = wt.HANDLE
    _kernel32.CreateJobObjectW.argtypes = [ctypes.c_void_p, wt.LPCWSTR]
    _kernel32.SetInformationJobObject.restype = wt.BOOL
    _kernel32.SetInformationJobObject.argtypes = [wt.HANDLE, ctypes.c_int, ctypes.c_void_p, wt.DWORD]
    _kernel32.AssignProcessToJobObject.restype = wt.BOOL
    _kernel32.AssignProcessToJobObject.argtypes = [wt.HANDLE, wt.HANDLE]
    _kernel32.TerminateJobObject.restype = wt.BOOL
    _kernel32.TerminateJobObject.argtypes = [wt.HANDLE, wt.UINT]
    _kernel32.CloseHandle.restype = wt.BOOL
    _kernel32.CloseHandle.argtypes = [wt.HANDLE]

    def _memory(handle: int) -> _MemoryCounters:
        counters = _MemoryCounters()
        counters.cb = ctypes.sizeof(counters)
        _psapi.GetProcessMemoryInfo(wt.HANDLE(handle), ctypes.byref(counters), counters.cb)
        return counters

    def _cpu(handle: int) -> float:
        times = [wt.FILETIME() for _ in range(4)]
        _kernel32.GetProcessTimes(wt.HANDLE(handle), *[ctypes.byref(t) for t in times])
        return sum((t.dwHighDateTime << 32 | t.dwLowDateTime) for t in times[2:]) / 1e7

    def _io(handle: int) -> _IoCounters:
        counters = _IoCounters()
        _kernel32.GetProcessIoCounters(wt.HANDLE(handle), ctypes.byref(counters))
        return counters

    _ntdll = ctypes.WinDLL("ntdll")
    _user32 = ctypes.WinDLL("user32")
    _kernel32.OpenProcess.restype = wt.HANDLE
    _QUERY_LIMITED = 0x1000  # PROCESS_QUERY_LIMITED_INFORMATION

    def _threads_handles_switches(
            pid: int) -> tuple[int, int, dict[tuple[int, int], int]] | None:
        """A process's threads, handles and the context switches of each of
        its threads so far, by thread id and creation time (ids are used
        again), from the system's list of processes
        (the x64 layout of SYSTEM_PROCESS_INFORMATION and
        SYSTEM_THREAD_INFORMATION: None on another)."""
        if ctypes.sizeof(ctypes.c_void_p) != 8:
            return None
        size = 1 << 20
        while True:
            buffer = ctypes.create_string_buffer(size)
            needed = wt.ULONG(0)
            status = _ntdll.NtQuerySystemInformation(5, buffer, size, ctypes.byref(needed))
            if status & 0xFFFFFFFF == 0xC0000004:  # STATUS_INFO_LENGTH_MISMATCH
                size = max(size * 2, needed.value + 65536)
                continue
            if status != 0:
                return None
            break
        data = buffer.raw
        offset = 0
        while True:
            following, threads = struct.unpack_from("<II", data, offset)
            if struct.unpack_from("<Q", data, offset + 80)[0] == pid:
                handles = struct.unpack_from("<I", data, offset + 96)[0]
                switches = {}
                for i in range(threads):
                    thread = offset + 256 + 80 * i
                    created = struct.unpack_from("<q", data, thread + 16)[0]
                    tid = struct.unpack_from("<Q", data, thread + 48)[0]
                    switches[(tid, created)] = struct.unpack_from("<I", data, thread + 64)[0]
                return threads, handles, switches
            if following == 0:
                return None
            offset += following


def _parse_proc_status(text: str) -> dict[str, str]:
    return dict(line.split(":", 1) for line in text.splitlines() if ":" in line)


def _read_linux_proc_counters(folder: Path) -> dict | None:
    """Reads live process counters from a Linux /proc/<pid> directory.
    Counters omitted by the kernel (such as RssAnon) are recorded as None with
    the reason in `missing`, never 0."""
    if not folder.is_dir():
        return None
    try:
        status = _parse_proc_status((folder / "status").read_text())
        switches: dict[tuple[int, int], int] = {}
        for task in (folder / "task").iterdir():
            try:
                lines = (task / "status").read_text().splitlines()
                # The start time, field 22, after the name in parentheses.
                started = int((task / "stat").read_text().rsplit(")", 1)[1].split()[19])
            except OSError:
                continue  # the thread ended while the list was read
            switches[(int(task.name), started)] = sum(
                int(line.split(":", 1)[1]) for line in lines if "ctxt_switches:" in line)
        missing: dict[str, str] = {
            "gdi": "Windows-only GUI resource counter",
            "user": "Windows-only GUI resource counter",
        }
        ws_mib: float | None = None
        if "VmRSS" in status:
            ws_mib = int(status["VmRSS"].split()[0]) / 1024
        else:
            missing["ws_mib"] = "VmRSS not present in /proc/<pid>/status"
        private_mib: float | None = None
        if "RssAnon" in status:
            private_mib = int(status["RssAnon"].split()[0]) / 1024
        else:
            missing["private_mib"] = "RssAnon not present in /proc/<pid>/status"
        threads: int | None = None
        if "Threads" in status:
            threads = int(status["Threads"])
        else:
            missing["threads"] = "Threads not present in /proc/<pid>/status"
        handles = len(list((folder / "fd").iterdir()))
        return {"ws_mib": ws_mib, "private_mib": private_mib,
                "threads": threads, "handles": handles,
                "gdi": None, "user": None, "switches": switches,
                "missing": missing}
    except (OSError, ValueError):
        return None


def process_counters(proc) -> dict | None:
    """What a running process holds now: working set/resident set and private
    bytes (Windows: PrivateUsage committed private bytes; Linux: RssAnon
    resident anonymous memory, None if omitted; MiB), threads, handles (open
    file descriptors on Linux), GDI and USER objects (Windows only), and the
    context switches of each thread so far, by thread id and start. Returns
    None where the system does not report live counters (such as macOS)."""
    if WINDOWS:
        counted = _threads_handles_switches(proc.pid)
        if counted is None:
            return None
        handle = getattr(proc, "_handle", None)
        opened = None
        if handle is None:
            opened = _kernel32.OpenProcess(_QUERY_LIMITED, False, proc.pid)
            handle = opened
        try:
            memory = _memory(int(handle))
            gdi = _user32.GetGuiResources(wt.HANDLE(int(handle)), 0)
            user = _user32.GetGuiResources(wt.HANDLE(int(handle)), 1)
        finally:
            if opened:
                _kernel32.CloseHandle(opened)
        threads, handles, switches = counted
        return {"ws_mib": memory.WorkingSetSize / MIB, "private_mib": memory.PrivateUsage / MIB,
                "threads": threads, "handles": handles, "gdi": gdi, "user": user,
                "switches": switches, "missing": {}}
    return _read_linux_proc_counters(Path("/proc") / str(proc.pid))


def switches_between(before: dict, after: dict) -> int:
    """The context switches between two readings of process_counters(), thread
    by thread: those of a thread that started in between all count, those of
    one that ended in between since the first reading are not seen. A count
    lower than before is a thread used again, counted from nothing."""
    total = 0
    for tid, count in after.items():
        was = before.get(tid, 0)
        total += count - was if count >= was else count
    return total


def _reader(stream, lines: list[str], hold_seen: threading.Event, ready: list[float],
            on_mark, output_done: threading.Event | None = None,
            ready_cond: threading.Condition | None = None) -> None:
    try:
        for raw in iter(stream.readline, b""):
            line = raw.decode("utf-8", "replace")
            lines.append(line)
            if line.startswith("mark:"):
                # A mark not read is a mark missing; the app's output is still
                # read to its end, or the app would block on a full pipe.
                try:
                    on_mark(line[len("mark:"):].strip())
                except Exception as error:  # noqa: BLE001
                    print(f"[usage] {line.strip()}: not read ({error})", file=sys.stderr)
            if line.startswith("hold:") and not hold_seen.is_set():
                if ready_cond is not None:
                    with ready_cond:
                        ready.append(time.perf_counter())
                        hold_seen.set()
                        ready_cond.notify_all()
                else:
                    ready.append(time.perf_counter())
                    hold_seen.set()
    finally:
        stream.close()
        if ready_cond is not None:
            with ready_cond:
                if output_done is not None:
                    output_done.set()
                ready_cond.notify_all()
        elif output_done is not None:
            output_done.set()


def _create_windows_job():
    """Creates a Job Object configured to kill all assigned processes and their
    children when terminated or closed."""
    job = _kernel32.CreateJobObjectW(None, None)
    if not job:
        return None
    info = _JobExtendedLimitInfo()
    info.BasicLimitInformation.LimitFlags = _JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
    if not _kernel32.SetInformationJobObject(
            wt.HANDLE(job), _JOB_OBJECT_EXTENDED_LIMIT_INFO, ctypes.byref(info),
            ctypes.sizeof(info)):
        _kernel32.CloseHandle(wt.HANDLE(job))
        return None
    return job


def _kill_windows_process_tree(proc: subprocess.Popen, job, assigned: bool) -> None:
    """Terminates the measured process and every child process it spawned."""
    if job and assigned and _kernel32.TerminateJobObject(wt.HANDLE(job), 1):
        return
    subprocess.run(["taskkill", "/T", "/F", "/PID", str(proc.pid)],
                   capture_output=True, check=False)
    try:
        proc.kill()
    except OSError:
        pass


def _kill_posix_process_group(pid: int, output_done: threading.Event) -> None:
    """Stops the child's entire process group on timeout: SIGTERM, short grace,
    then SIGKILL before the leader is reaped so the pgid stays valid."""
    try:
        os.killpg(pid, signal.SIGTERM)
    except ProcessLookupError:
        return
    output_done.wait(0.2)
    try:
        os.killpg(pid, getattr(signal, "SIGKILL", signal.SIGTERM))
    except ProcessLookupError:
        pass


def _collect_hold_window(proc: subprocess.Popen, hold: float, start: float, deadline: float,
                         hold_seen: threading.Event, ready: list[float],
                         output_done: threading.Event,
                         ready_cond: threading.Condition) -> tuple[dict[str, float | None], dict[str, str]]:
    """Waits for `hold:` up to `deadline` (stopping early on EOF), then samples
    counters over the second half of the hold window."""
    window: dict[str, float | None] = {}
    missing: dict[str, str] = {}
    with ready_cond:
        while not hold_seen.is_set() and not output_done.is_set():
            remaining = deadline - time.perf_counter()
            if remaining <= 0:
                return window, missing
            ready_cond.wait(timeout=remaining)
    if not hold_seen.is_set() or output_done.is_set() or time.perf_counter() >= deadline:
        return window, missing
    settle = hold / 2
    span = max(hold - settle - 0.5, 0.5)
    remaining = deadline - time.perf_counter()
    if remaining <= 0 or output_done.wait(min(settle, remaining)):
        return window, missing
    remaining = deadline - time.perf_counter()
    if remaining <= 0:
        return window, missing
    before = process_counters(proc)
    if WINDOWS:
        handle = int(proc._handle)  # noqa: SLF001 - the process handle Popen holds
        cpu0, t0 = _cpu(handle), time.perf_counter()
        output_done.wait(min(span, max(0.0, deadline - t0)))
        cpu1, t1 = _cpu(handle), time.perf_counter()
        memory = _memory(handle)
        dt = max(t1 - t0, 1e-9)
        window = {"cpu_percent": 100.0 * (cpu1 - cpu0) / dt,
                  "ws": memory.WorkingSetSize / MIB,
                  "private": memory.PrivateUsage / MIB}
    else:
        t0 = time.perf_counter()
        output_done.wait(min(span, max(0.0, deadline - t0)))
        t1 = time.perf_counter()
        dt = max(t1 - t0, 1e-9)
        window["cpu_percent"] = None
        missing["hold_cpu_percent"] = missing_counter_reason("hold_cpu_percent")
    after = process_counters(proc)
    if before is not None and after is not None:
        window["switches_per_s"] = switches_between(before["switches"], after["switches"]) / dt
        window["threads"] = after["threads"]
        window["handles"] = after["handles"]
        if not WINDOWS:
            window["ws"] = after["ws_mib"]
            window["private"] = after["private_mib"]
            for key, win_key in (("ws_mib", "hold_ws"), ("private_mib", "hold_private"),
                                 ("threads", "hold_threads")):
                if key in after.get("missing", {}):
                    missing[win_key] = after["missing"][key]
    elif not WINDOWS:
        reason = missing_counter_reason("ws_mib")
        for win_key in ("hold_ws", "hold_private", "hold_switches_per_s",
                        "hold_threads", "hold_handles"):
            window[win_key.removeprefix("hold_")] = None
            missing[win_key] = reason
    window["ready_s"] = ready[0] - start
    return window, missing


def measure(cmd: list[str], *, env: dict[str, str] | None = None, hold: float = 0.0,
            timeout: float = 900.0) -> Run:
    """Runs cmd to its end with a hard wall-clock deadline (`timeout` seconds),
    stopping the process and every child process it started on timeout. With
    hold, the app prints `hold: N s` once it is ready and stays open N seconds:
    the processor time and memory over the second half of that time, once what
    opening started (pages painting) has settled, are reported apart. At each
    `mark:` line the app prints, the process's counters are read
    (process_counters())."""
    lines: list[str] = []
    hold_seen = threading.Event()
    output_done = threading.Event()
    ready_cond = threading.Condition()
    ready: list[float] = []
    marks: list[tuple[str, dict]] = []
    start = time.perf_counter()
    deadline = start + timeout

    job = _create_windows_job() if WINDOWS else None
    assigned = False
    popen_kwargs: dict = {"stdout": subprocess.PIPE, "stderr": subprocess.STDOUT, "env": env}
    if not WINDOWS:
        popen_kwargs["start_new_session"] = True
    proc = subprocess.Popen(cmd, **popen_kwargs)
    if WINDOWS and job:
        assigned = bool(_kernel32.AssignProcessToJobObject(
            wt.HANDLE(job), wt.HANDLE(int(proc._handle))))  # noqa: SLF001

    def on_mark(name: str) -> None:
        counters = process_counters(proc)
        if counters is None:
            reason = (
                "live process counters unavailable when mark was read (process may have exited)"
                if WINDOWS or sys.platform.startswith("linux")
                else missing_counter_reason("ws_mib")
            )
            counters = {
                **dict.fromkeys(_MARK_KEYS),
                "missing": {key: reason for key in _MARK_KEYS},
            }
        marks.append((name, counters))

    reader = threading.Thread(
        target=_reader,
        args=(proc.stdout, lines, hold_seen, ready, on_mark, output_done, ready_cond),
        daemon=True,
    )
    reader.start()

    try:
        window: dict[str, float | None] = {}
        missing: dict[str, str] = {}
        # Not proc.poll() elsewhere on POSIX: it would reap the child before wait4 reads its usage.
        if hold > 0:
            window, missing = _collect_hold_window(
                proc, hold, start, deadline, hold_seen, ready, output_done, ready_cond)
        timed_out = False
        if WINDOWS:
            remaining = max(0.0, deadline - time.perf_counter())
            try:
                proc.wait(timeout=remaining)
            except subprocess.TimeoutExpired:
                timed_out = True
                _kill_windows_process_tree(proc, job, assigned)
                proc.wait(timeout=5)
            wall = time.perf_counter() - start
            handle = int(proc._handle)  # noqa: SLF001
            memory, io = _memory(handle), _io(handle)
            run = Run(
                proc.returncode, wall, _cpu(handle),
                memory.PeakWorkingSetSize / MIB, memory.PeakPagefileUsage / MIB,
                io.ReadTransferCount / MIB, io.WriteTransferCount / MIB,
                window, timed_out=timed_out,
                failure_reason=(f"timed out after {timeout:g} s" if timed_out else None),
                missing=missing,
            )
        else:
            status = 0
            rusage = None
            delay = 0.001
            while True:
                waited_pid, status, rusage = os.wait4(proc.pid, os.WNOHANG)
                if waited_pid == proc.pid:
                    break
                remaining = deadline - time.perf_counter()
                if remaining <= 0:
                    timed_out = True
                    break
                output_done.wait(min(delay, remaining))
                delay = min(delay * 2, 0.02)
            if timed_out:
                _kill_posix_process_group(proc.pid, output_done)
                _, status, rusage = os.wait4(proc.pid, 0)
            wall = time.perf_counter() - start
            proc.returncode = os.waitstatus_to_exitcode(status)
            peak = rusage.ru_maxrss / (MIB if sys.platform == "darwin" else 1024)
            missing.setdefault("peak_private_mib", missing_counter_reason("peak_private_mib"))
            run = Run(
                proc.returncode, wall, rusage.ru_utime + rusage.ru_stime,
                peak, None, rusage.ru_inblock * 512 / MIB, rusage.ru_oublock * 512 / MIB,
                window, timed_out=timed_out,
                failure_reason=(f"timed out after {timeout:g} s" if timed_out else None),
                missing=missing,
            )
        reader.join(5)
        run.output = "".join(lines)
        run.marks = marks
        return run
    finally:
        if WINDOWS and job:
            _kernel32.CloseHandle(wt.HANDLE(job))


# ---------------------------------------------------------------------------
# What the app reports


_HELD = re.compile(r"^held: ([0-9.]+) s, (\d+) wake-ups, (\d+) frames", re.MULTILINE)
_SPREAD = r"median ([0-9.]+) ms, 95th percentile ([0-9.]+) ms, worst ([0-9.]+) ms"
_KEYS = re.compile(rf"^keys: (\d+) typed, (\d+) shown; to the frame: {_SPREAD}; "
                   rf"to the layout: {_SPREAD}", re.MULTILINE)
_NONE_SHOWN = re.compile(r"^keys: (\d+) typed, 0 shown\r?$", re.MULTILINE)
_KEY_TIMES = ("frame_median_ms", "frame_p95_ms", "frame_worst_ms", "layout_median_ms",
              "layout_p95_ms", "layout_worst_ms")
_AUDIO_BLOCKS = re.compile(
    r"^audio-blocks: (\d+) blocks @ ([0-9.]+) Hz, (\d+) frames \(budget ([0-9.]+) us\): "
    r"median ([0-9.]+) us \(([0-9.]+) %\), "
    r"99th percentile ([0-9.]+) us \(([0-9.]+) %\), "
    r"worst ([0-9.]+) us \(([0-9.]+) %\), "
    r"(\d+) overruns\r?$",
    re.MULTILINE,
)
_GRAPHICS_BACKEND = re.compile(r"^graphics-backend: (.+?) \(([^()\r\n]+)\)\r?$", re.MULTILINE)
_PAGES_KEPT = re.compile(r"^pages kept: (\d+)\r?$", re.MULTILINE)
_WORKER_COUNTS = re.compile(
    r"^(layouts|sequences): (\d+) asked, (\d+) run, (\d+) skipped, (\d+) stale\r?$",
    re.MULTILINE,
)
_CYCLES_SUMMARY = re.compile(r"^cycles: (\d+) cycles\r?$", re.MULTILINE)
_CLOSED_CYCLE = re.compile(r"cycle (\d+) closed")

DEFERRED_PS02_APP_HOOKS = (
    "open request timestamp (separate from process creation)",
    "resource-loading span (bundled fonts, icons and themes)",
    "initial layout duration span under --hold",
    "first usable frame timestamp (replacing the external Popen-to-hold proxy)",
    "audio-device readiness span (separate from SoundFont file loading)",
    "panel detach and dock steps inside UseCycles (--cycles)",
    "per-cycle retained object, QQuickWindow, ScoreDocument and subscription counts "
    "(plus idle/GC settle mark)",
)


def parse_chat(output: str) -> dict | None:
    """Timing of a completed, requested panel check (ADR-0452)."""
    match = re.search(r"^chat: (closed|open|turn), panel (\d+\.\d+) ms, turn (\d+\.\d+) ms\r?$",
                      output, re.MULTILINE)
    if not match:
        return None
    return {"mode": match[1], "panel_ms": float(match[2]), "turn_ms": float(match[3])}


def parse_held(output: str) -> dict | None:
    """The app's `held:` line as rates: wake-ups of its event loop and frames
    shown, a second, over the span it counted."""
    found = _HELD.search(output)
    if found is None or float(found[1]) <= 0:
        return None
    span = float(found[1])
    return {"wake_ups_per_s": int(found[2]) / span, "frames_per_s": int(found[3]) / span}


def parse_keys(output: str) -> dict | None:
    """The app's `keys:` line: notes typed and shown, and how the time from a
    key to its layout and to the frame showing it spread, in milliseconds
    (None when no note was shown)."""
    found = _KEYS.search(output)
    if found is None:
        none = _NONE_SHOWN.search(output)
        if none is None:
            return None
        return {"typed": int(none[1]), "shown": 0, **dict.fromkeys(_KEY_TIMES)}
    values = [float(v) for v in found.groups()[2:]]
    return {"typed": int(found[1]), "shown": int(found[2]), **dict(zip(_KEY_TIMES, values))}


def parse_audio_blocks(output: str) -> dict | None:
    """The `audio-blocks:` line printed by `ghostnote-cli play` and the app:
    block count, device sample rate and block size, budget, median, 99th
    percentile and worst block duration in microseconds (and % of budget), and
    overruns."""
    found = _AUDIO_BLOCKS.search(output)
    if found is None:
        return None
    return {
        "count": int(found[1]),
        "sample_rate_hz": float(found[2]),
        "block_size": int(found[3]),
        "budget_us": float(found[4]),
        "median_us": float(found[5]),
        "median_percent": float(found[6]),
        "p99_us": float(found[7]),
        "p99_percent": float(found[8]),
        "worst_us": float(found[9]),
        "worst_percent": float(found[10]),
        "overruns": int(found[11]),
    }


def parse_graphics_backend(output: str) -> dict[str, str] | None:
    """The `graphics-backend:` line printed by the app: Qt Quick's graphics
    API and QPA platform plugin."""
    found = _GRAPHICS_BACKEND.search(output)
    if found is None:
        return None
    api = found[1].strip()
    platform_name = found[2].strip()
    return {
        "api": api,
        "platform": platform_name,
        "label": f"{api} ({platform_name})",
    }


_START = re.compile(r"^start: (.*) \(from (the process|main)\)\s*$", re.MULTILINE)
_MOMENT = re.compile(r"([a-z ]+) ([0-9.]+) ms")
START_MOMENTS = ("main", "application", "engine", "loaded", "first frame", "sound restored")


def moment_key(moment: str) -> str:
    """The key of a moment of the start: `first frame` is `first_frame_ms`."""
    return moment.replace(" ", "_") + "_ms"


def parse_start(output: str) -> dict | None:
    """The app's `start:` lines (under `--hold`): when each moment of its start
    came, in milliseconds from the process's creation, or from main where the
    system does not tell it, as `<moment>_ms` with spaces as underscores."""
    found = list(_START.finditer(output))
    if not found:
        return None
    start: dict = {"from": found[0][2]}
    for line in found:
        for name, value in _MOMENT.findall(line[1]):
            name = name.strip()
            if name in START_MOMENTS:
                start[moment_key(name)] = float(value)
    return start


def parse_pages_kept(output: str) -> int | None:
    """The app's `pages kept:` line printed at the end of a scored hold run."""
    found = _PAGES_KEPT.search(output)
    return None if found is None else int(found[1])


def parse_worker_counts(output: str) -> dict[str, dict[str, int]]:
    """The app's `layouts:` and `sequences:` work summaries."""
    counts: dict[str, dict[str, int]] = {}
    for found in _WORKER_COUNTS.finditer(output):
        counts[found[1]] = {
            "asked": int(found[2]),
            "run": int(found[3]),
            "skipped": int(found[4]),
            "stale": int(found[5]),
        }
    return counts


def parse_cycles_summary(output: str) -> dict[str, int] | None:
    """The app's `cycles: N cycles` line printed when UseCycles finishes."""
    found = _CYCLES_SUMMARY.search(output)
    return None if found is None else {"cycles": int(found[1])}


def expected_cycle_count(cmd: list[str]) -> int | None:
    """Returns the integer argument passed to `--cycles` in `cmd`, if any."""
    try:
        idx = cmd.index("--cycles")
        return int(cmd[idx + 1])
    except (ValueError, IndexError):
        return None


def _span_diff(after: float | None, before: float | None) -> float | None:
    if after is None or before is None:
        return None
    return after - before


def ps02_timing_spans(row: dict) -> dict:
    """Derives PS-02 start-up and load spans from real same-clock `start:`
    timestamps in `row`, leaving unemitted spans as None with explicit reasons."""
    start_from = row.get("start_from")
    main_ms = row.get("start_main_ms")
    application_ms = row.get("start_application_ms")
    engine_ms = row.get("start_engine_ms")
    loaded_ms = row.get("start_loaded_ms")
    first_frame_ms = row.get("start_first_frame_ms")
    sound_restored_ms = row.get("start_sound_restored_ms")
    hold_ready_s = row.get("hold_ready_s")

    spans: dict = {
        "name": row.get("name"),
        "start_from": start_from,
        "request_ms": None,
        "pre_main_ms": main_ms if start_from == "the process" else None,
        "app_init_ms": _span_diff(application_ms, main_ms),
        "before_engine_ms": _span_diff(engine_ms, application_ms),
        "resources_ms": None,
        "qml_creation_ms": _span_diff(loaded_ms, engine_ms),
        "layout_ms": None,
        "first_paint_ms": first_frame_ms,
        "first_paint_after_load_ms": _span_diff(first_frame_ms, loaded_ms),
        "first_usable_frame_ms": None,
        "hold_ready_s": hold_ready_s,
        "audio_readiness_ms": None,
        "sound_restored_ms": sound_restored_ms,
        "sound_restored_after_load_ms": _span_diff(sound_restored_ms, loaded_ms),
    }
    missing: dict[str, str] = {
        "request_ms": "app does not emit an open-request timestamp (only process-start stamps "
                      "exist in start:)",
        "resources_ms": "app does not emit a separate resource-loading span (fonts, icons and "
                        "themes load across pre-engine and QML load)",
        "layout_ms": "app does not emit an initial layout duration span under --hold",
        "first_usable_frame_ms": "app does not emit a first-usable-frame timestamp; hold_ready_s "
                                 "is an external Popen-to-hold wall-clock proxy",
        "audio_readiness_ms": "app does not emit an audio-device readiness span; "
                              "sound_restored_ms only covers SoundFont file loading when restored",
    }
    if spans["pre_main_ms"] is None:
        missing["pre_main_ms"] = (
            "start: measured from main, not process creation"
            if start_from == "main" else "main timestamp not emitted"
        )
    if spans["app_init_ms"] is None:
        missing["app_init_ms"] = "requires both main and application start: timestamps"
    if spans["before_engine_ms"] is None:
        missing["before_engine_ms"] = "requires both application and engine start: timestamps"
    if spans["qml_creation_ms"] is None:
        missing["qml_creation_ms"] = (
            "requires both engine and loaded start: timestamps (engine.loadFromModule)"
        )
    if spans["first_paint_ms"] is None:
        missing["first_paint_ms"] = "first frame timestamp not emitted in start:"
    if spans["first_paint_after_load_ms"] is None:
        missing["first_paint_after_load_ms"] = (
            "requires both loaded and first frame start: timestamps"
        )
    if hold_ready_s is None:
        missing["hold_ready_s"] = "hold: marker was not observed"
    if sound_restored_ms is None:
        missing["sound_restored_ms"] = "no SoundFont restored at start (or not emitted)"
    if spans["sound_restored_after_load_ms"] is None:
        missing["sound_restored_after_load_ms"] = (
            "requires both loaded and sound restored start: timestamps"
        )
    spans["missing"] = missing
    return spans


_MARK_KEYS = ("ws_mib", "private_mib", "threads", "handles", "gdi", "user")


def merge_marks(runs: list[list[tuple[str, dict]]]) -> list[dict]:
    """The marks of several runs, mark by mark in the order of the first run
    that has each, every counter the median of the runs that reached it."""
    names: list[str] = []
    seen: dict[str, list[dict]] = {}
    for marks in runs:
        for name, counters in marks:
            if name not in seen:
                names.append(name)
                seen[name] = []
            seen[name].append(counters)
    merged = []
    for name in names:
        row: dict = {"name": name}
        for key in _MARK_KEYS:
            row[key] = _median([c.get(key) for c in seen[name]])
        merged.append(row)
    return merged


def cycle_growth(marks: list[dict]) -> dict | None:
    """How much the app held more after its last cycle than after the second,
    each counted once the song closed: flat is what the cycles look for. Also
    the private bytes after the last against those before the first."""
    closed = [m for m in marks if _CLOSED_CYCLE.fullmatch(m["name"])]
    if len(closed) < 2:
        return None
    second, last = closed[1], closed[-1]
    growth: dict = {"cycles": len(closed), "from": second["name"], "to": last["name"]}
    for key in ("private_mib", "threads", "handles", "gdi", "user"):
        before, after = second.get(key), last.get(key)
        growth[key] = None if before is None or after is None else after - before
    start = next((m for m in marks if m["name"] == "start"), None)
    growth["over_start_mib"] = (None if start is None or start.get("private_mib") is None
                                or last.get("private_mib") is None
                                else last["private_mib"] - start["private_mib"])
    return growth


def ps02_cycle_baseline(marks: list[dict], *, name: str | None = None,
                        pages_kept: int | None = None,
                        cycles_expected: int | None = None) -> dict:
    """Compares closed-cycle memory and OS resource counts against the warmed
    baseline (`cycle 2 closed`) and `start`, and explicitly marks deferred
    detach/dock coverage and per-cycle retained-object counters."""
    closed = sorted(
        (m for m in marks if _CLOSED_CYCLE.fullmatch(m["name"])),
        key=lambda m: int(_CLOSED_CYCLE.fullmatch(m["name"])[1]),  # type: ignore[index]
    )
    start = next((m for m in marks if m["name"] == "start"), None)
    deltas: dict[str, float | None] = dict.fromkeys(_MARK_KEYS)
    over_start: dict[str, float | None] = dict.fromkeys(_MARK_KEYS)
    peak_closed: dict[str, float | None] = {"private_mib": None, "ws_mib": None}
    baseline_mark = None
    final_mark = None
    missing: dict[str, str] = {
        "retained_objects_delta": "app UseCycles does not emit per-cycle retained object, "
                                  "QQuickWindow, ScoreDocument or subscription counts",
        "detach_dock_covered": "UseCycles runs open/edit/views/continuous/undo/close without "
                               "panel detach or dock steps",
    }
    if len(closed) < 2:
        missing["deltas_from_baseline"] = (
            f"need at least 2 closed cycles for a warmed baseline (saw {len(closed)})"
        )
    else:
        second, last = closed[1], closed[-1]
        baseline_mark = second["name"]
        final_mark = last["name"]
        for key in _MARK_KEYS:
            deltas[key] = _span_diff(last.get(key), second.get(key))
            if deltas[key] is None:
                missing[f"cycle_delta_{key}"] = missing_counter_reason(key)
        if start is not None:
            for key in _MARK_KEYS:
                over_start[key] = _span_diff(last.get(key), start.get(key))
        else:
            missing["over_start"] = "start mark was not emitted"
        for key in ("private_mib", "ws_mib"):
            vals = [m[key] for m in closed[1:] if m.get(key) is not None]
            peak_closed[key] = max(vals) if vals else None

    mem_key = "private_mib" if deltas["private_mib"] is not None else "ws_mib"
    mem_delta = deltas[mem_key]
    res_keys = ("threads", "handles", "gdi", "user")
    res_grew = [k for k in res_keys if deltas[k] is not None and deltas[k] > 0]
    if mem_delta is None and all(deltas[k] is None for k in res_keys):
        pattern = "unavailable"
        explanation = "insufficient cycle marks or OS counters to compare against warmed baseline"
    elif res_grew and mem_delta is not None and mem_delta > 0:
        pattern = "mixed-growth"
        detail = ", ".join(f"{k} {deltas[k]:+.0f}" for k in res_grew)
        explanation = (f"{mem_key} grew {mem_delta:+.1f} MiB and OS resources grew ({detail}); "
                       "investigate leaked windows/handles/subscriptions and retained memory")
    elif res_grew:
        pattern = "resource-growth"
        detail = ", ".join(f"{k} {deltas[k]:+.0f}" for k in res_grew)
        explanation = f"OS resources grew ({detail}) without positive {mem_key} delta"
    elif mem_delta is not None and mem_delta > 0:
        pattern = "memory-only-growth"
        explanation = (f"{mem_key} grew {mem_delta:+.1f} MiB while tracked OS resources stayed "
                       "flat; consistent with heap page retention or uncounted retained objects "
                       "(app emits no per-cycle object counts)")
    else:
        pattern = "flat"
        mem_note = "unavailable" if mem_delta is None else f"{mem_delta:+.1f} MiB {mem_key}"
        explanation = f"flat or shrinking from warmed baseline ({mem_note}, tracked OS resources flat)"

    return {
        "name": name,
        "cycles_expected": cycles_expected,
        "cycles_closed": len(closed),
        "baseline_mark": baseline_mark,
        "final_mark": final_mark,
        "deltas_from_baseline": deltas,
        "over_start": over_start,
        "peak_closed": peak_closed,
        "closed_series": [
            {"name": m["name"], **{k: m.get(k) for k in _MARK_KEYS}} for m in closed
        ],
        "pages_kept_end": pages_kept,
        "retained_objects_delta": None,
        "detach_dock_covered": False,
        "growth_pattern": pattern,
        "growth_explanation": explanation,
        "missing": missing,
    }


def build_ps02_report(results: list[dict], songs: dict) -> dict:
    """Assembles the structured PS-02 baseline section for `--json` output."""
    passing = [r for r in results if not r.get("failed")]
    return {
        "fixtures": {k: songs[k] for k in ("blank", "typical", "large") if k in songs},
        "timing": [r["ps02_spans"] for r in passing if "ps02_spans" in r],
        "cycles": [r["ps02_cycles"] for r in passing if "ps02_cycles" in r],
        "deferred_app_hooks": list(DEFERRED_PS02_APP_HOOKS),
    }


# ---------------------------------------------------------------------------
# Songs

_TUNING = (40, 45, 50, 55, 59, 64)  # E2 A2 D3 G3 B3 E4, string 6 to string 1
_STEPS = (("C", 0), ("C", 1), ("D", 0), ("D", 1), ("E", 0), ("F", 0), ("F", 1), ("G", 0),
          ("G", 1), ("A", 0), ("A", 1), ("B", 0))


def _pitch(midi: int) -> str:
    step, alter = _STEPS[midi % 12]
    alter_text = f"<alter>{alter}</alter>" if alter else ""
    return f"<pitch><step>{step}</step>{alter_text}<octave>{midi // 12 - 1}</octave></pitch>"


def _note(string: int, fret: int, duration: int, kind: str, *, chord: bool = False,
          extra: str = "") -> str:
    midi = _TUNING[6 - string] + fret
    return (f"<note>{'<chord/>' if chord else ''}{_pitch(midi)}<duration>{duration}</duration>"
            f"<voice>1</voice><type>{kind}</type><notations>{extra}<technical>"
            f"<string>{string}</string><fret>{fret}</fret></technical></notations></note>")


def _write_musicxml_score(path: Path, tracks: int, measures: int, *, title: str,
                         rest_only: bool = False) -> int:
    """Writes a MusicXML song of guitar tracks; returns its number of notes."""
    seed = 12345

    def rand(n: int) -> int:
        nonlocal seed
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        return (seed >> 16) % n

    tuning = "".join(
        f'<staff-tuning line="{line}"><tuning-step>{_STEPS[m % 12][0]}</tuning-step>'
        + (f"<tuning-alter>{_STEPS[m % 12][1]}</tuning-alter>" if _STEPS[m % 12][1] else "")
        + f"<tuning-octave>{m // 12 - 1}</tuning-octave></staff-tuning>"
        for line, m in enumerate(_TUNING, start=1))
    dynamics = ("p", "mp", "mf", "f")
    notes = 0
    with path.open("w", encoding="utf-8", newline="\n") as out:
        out.write('<?xml version="1.0" encoding="UTF-8"?>\n<score-partwise version="4.0">\n'
                  f"<work><work-title>{title}</work-title></work>\n<part-list>\n")
        for t in range(tracks):
            out.write(f'<score-part id="P{t + 1}"><part-name>Guitar {t + 1}</part-name>'
                      f"</score-part>\n")
        out.write("</part-list>\n")
        for t in range(tracks):
            out.write(f'<part id="P{t + 1}">\n')
            for m in range(measures):
                out.write(f'<measure number="{m + 1}">')
                if m == 0:
                    out.write("<attributes><divisions>2</divisions><key><fifths>0</fifths></key>"
                              "<time><beats>4</beats><beat-type>4</beat-type></time>"
                              "<clef><sign>G</sign><line>2</line>"
                              "<clef-octave-change>-1</clef-octave-change></clef>"
                              f"<staff-details><staff-lines>6</staff-lines>{tuning}"
                              "</staff-details></attributes>")
                    if t == 0:
                        out.write('<direction placement="above"><direction-type><metronome>'
                                  "<beat-unit>quarter</beat-unit><per-minute>120</per-minute>"
                                  '</metronome></direction-type><sound tempo="120"/></direction>')
                if rest_only:
                    out.write("<note><rest/><duration>8</duration><voice>1</voice>"
                              "<type>whole</type></note></measure>\n")
                    continue
                if m % 8 == 0:
                    out.write('<direction placement="below"><direction-type><dynamics>'
                              f"<{dynamics[(m // 8 + t) % 4]}/></dynamics></direction-type>"
                              "</direction>")
                shape = (m + t) % 4
                if shape == 3 and rand(4) == 0:
                    out.write("<note><rest/><duration>8</duration><voice>1</voice>"
                              "<type>whole</type></note>")
                elif shape == 2:
                    for _ in range(4):
                        string = 1 + rand(6)
                        extra = "<articulations><accent/></articulations>" if rand(5) == 0 else ""
                        out.write(_note(string, rand(13), 2, "quarter", extra=extra))
                        notes += 1
                else:
                    for _ in range(8):
                        low = 4 + rand(3)
                        fret = rand(13)
                        extra = ("<articulations><staccato/></articulations>"
                                 if rand(6) == 0 else "")
                        out.write(_note(low, fret, 1, "eighth", extra=extra))
                        out.write(_note(low - 2, min(fret + 2, 15), 1, "eighth", chord=True))
                        notes += 2
                out.write("</measure>\n")
            out.write("</part>\n")
        out.write("</score-partwise>\n")
    return notes


def write_song(path: Path, tracks: int, measures: int) -> int:
    """Writes a MusicXML song of guitar tracks; returns its number of notes."""
    return _write_musicxml_score(path, tracks, measures, title="Usage Song")


def write_blank_song(path: Path) -> int:
    """Writes a blank 1-track, 1-measure whole-rest MusicXML song (0 notes)."""
    return _write_musicxml_score(path, 1, 1, title="Blank Song", rest_only=True)


# ---------------------------------------------------------------------------
# Cold starts


def can_start_cold() -> bool:
    """Whether fresh_copy() can leave a copy out of the file cache here."""
    return WINDOWS or hasattr(os, "posix_fadvise")


def fresh_copy(source: Path, target: Path) -> Path:
    """Copies the folder source to target so that the file cache holds none
    of it, as on the first start after installing or after a restart: on
    Windows written unbuffered (robocopy /J), elsewhere copied, then each
    file's pages dropped from the cache (posix_fadvise). Returns target."""
    if target.exists():
        shutil.rmtree(target)
    if WINDOWS:
        done = subprocess.run(["robocopy", str(source), str(target), "/E", "/J", "/NFL", "/NDL",
                               "/NJH", "/NJS", "/NP"], capture_output=True, text=True)
        if done.returncode >= 8:  # robocopy: 0 to 7 is success
            raise OSError(f"robocopy failed ({done.returncode}): {done.stdout[-500:]}")
        return target
    shutil.copytree(source, target, symlinks=True)
    for file in target.rglob("*"):
        if file.is_file() and not file.is_symlink():
            fd = os.open(file, os.O_RDONLY)
            try:
                os.fsync(fd)  # written pages are dropped only once on disk
                os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_DONTNEED)
            finally:
                os.close(fd)
    return target


# ---------------------------------------------------------------------------
# Scenarios


@dataclass
class Scenario:
    name: str
    cmd: list[str]
    output: Path | None = None    # a file the run writes, sized after it
    hold: float = 0.0
    app: bool = False
    runs: int | None = None  # in place of --runs: the cycles are one long run each
    timeout: float | None = None
    # The command of each run in place of cmd, given its number: the cold
    # starts make a fresh copy of the package for each.
    prepare: Callable[[int], list[str]] | None = None
    validate: Callable[[Run], str | None] | None = None


def _median(values: list[float | None]) -> float | None:
    present = [v for v in values if v is not None]
    return statistics.median(present) if present else None


def _run_failure_reason(scenario: Scenario, run: Run) -> str | None:
    """Returns a non-empty failure reason if `run` did not succeed cleanly,
    catching timeouts, non-zero exits, missing/empty output files, and
    truncated stdout markers; returns None when the run passed."""
    if run.timed_out:
        return run.failure_reason or "timed out"
    if run.exit_code != 0:
        return run.failure_reason or f"exit {run.exit_code}"
    if scenario.output is not None:
        if not scenario.output.exists():
            return f"missing output file {scenario.output.name}"
        if scenario.output.stat().st_size == 0:
            return f"empty output file {scenario.output.name}"
    if scenario.hold > 0 and parse_held(run.output) is None:
        return "truncated output: missing held summary"
    if "--type-notes" in scenario.cmd and parse_keys(run.output) is None:
        return "truncated output: missing keys summary"
    if "--cycles" in scenario.cmd:
        if not run.marks:
            return "truncated output: missing cycle marks"
        expected = expected_cycle_count(scenario.cmd)
        closed = {
            match[1]
            for name, _ in run.marks
            if (match := _CLOSED_CYCLE.fullmatch(name)) is not None
        }
        if expected is not None and len(closed) < expected:
            return f"truncated output: expected {expected} closed cycles, saw {len(closed)}"
        summary = parse_cycles_summary(run.output)
        if expected is not None and summary is not None and summary["cycles"] != expected:
            return f"truncated output: expected {expected} cycles summary, saw {summary['cycles']}"
    if "--chat-check" in scenario.cmd:
        result = parse_chat(run.output)
        if not result or result["mode"] != scenario.cmd[scenario.cmd.index("--chat-check") + 1]:
            return "missing or incomplete chat check"
    if "--smoke-test" in scenario.cmd and "smoke-test: ok" not in run.output:
        return "truncated output: missing smoke-test ok line"
    if scenario.validate is not None:
        return scenario.validate(run)
    return None


def _collect_missing_reasons(samples: list[Run], row: dict) -> dict[str, str]:
    """Collects explicit reasons for every counter left empty (None) in `row`."""
    reasons: dict[str, str] = {}
    for run in samples:
        reasons.update(run.missing)
        for _, counters in run.marks:
            for key, reason in counters.get("missing", {}).items():
                reasons.setdefault(key, reason)
    for key in ("peak_ws_mib", "peak_private_mib", "read_mib", "written_mib",
                "hold_cpu_percent", "hold_ws", "hold_private",
                "hold_switches_per_s", "hold_threads", "hold_handles"):
        if key in row and row[key] is None:
            reasons.setdefault(key, missing_counter_reason(key))
    for mark in row.get("marks", []):
        for key in ("ws_mib", "private_mib", "threads", "handles", "gdi", "user"):
            if mark.get(key) is None:
                reasons.setdefault(key, missing_counter_reason(key))
    return reasons


def run_scenarios(scenarios: list[Scenario], runs: int, env: dict[str, str], *,
                  timeout: float = 900.0) -> list[dict]:
    results = []
    for scenario in scenarios:
        runs_asked = scenario.runs or runs
        all_runs: list[Run] = []
        run_records: list[dict] = []
        sizes_mib: list[float] = []
        run_timeout = scenario.timeout if scenario.timeout is not None else timeout
        for number in range(runs_asked):
            if scenario.output is not None and scenario.output.exists():
                scenario.output.unlink()
            cmd = scenario.prepare(number) if scenario.prepare else scenario.cmd
            run = measure(cmd, env=env, hold=scenario.hold, timeout=run_timeout)
            reason = _run_failure_reason(scenario, run)
            file_mib = (scenario.output.stat().st_size / MIB
                        if reason is None and scenario.output is not None
                        and scenario.output.exists() else None)
            if reason is not None:
                print(f"[usage] {scenario.name} (run {number + 1}/{runs_asked}): {reason}\n"
                      f"{run.output[-2000:]}", file=sys.stderr)
            elif file_mib is not None:
                sizes_mib.append(file_mib)
            all_runs.append(run)
            record = {
                "run": number + 1,
                "status": "timed_out" if run.timed_out else ("failed" if reason else "passed"),
                "ok": reason is None,
                "timed_out": run.timed_out,
                "exit_code": run.exit_code,
                "reason": reason,
                "wall_s": run.wall,
                "cpu_s": run.cpu,
                "peak_ws_mib": run.peak_ws,
                "peak_private_mib": run.peak_private,
                "read_mib": run.read,
                "written_mib": run.written,
                "output_mib": file_mib,
            }
            chat = parse_chat(run.output)
            if chat:
                record["chat"] = chat
            graphics = parse_graphics_backend(run.output)
            if graphics is not None:
                record["graphics_backend"] = graphics["label"]
                record["graphics_api"] = graphics["api"]
                record["graphics_platform"] = graphics["platform"]
            run_records.append(record)

        failed_records = [r for r in run_records if not r["ok"]]
        timed_out_count = sum(1 for r in run_records if r["timed_out"])
        failed = bool(failed_records)
        status = ("passed" if not failed
                  else ("timed_out" if timed_out_count == len(failed_records) else "failed"))
        row: dict = {
            "name": scenario.name,
            "status": status,
            "failed": failed,
            "timed_out": timed_out_count > 0,
            "runs": runs_asked,
            "runs_asked": runs_asked,
            "runs_done": len(run_records),
            "runs_failed": len(failed_records),
            "runs_timed_out": timed_out_count,
            "failure_reasons": [r["reason"] for r in failed_records if r["reason"]],
            "run_results": run_records,
        }
        graphics_runs = [g for g in (parse_graphics_backend(r.output) for r in all_runs)
                         if g is not None]
        if graphics_runs:
            labels = list(dict.fromkeys(g["label"] for g in graphics_runs))
            apis = list(dict.fromkeys(g["api"] for g in graphics_runs))
            platforms = list(dict.fromkeys(g["platform"] for g in graphics_runs))
            row["graphics_backend"] = ", ".join(labels)
            row["graphics_api"] = ", ".join(apis)
            row["graphics_platform"] = ", ".join(platforms)
        if failed:
            results.append(row)
            print(f"[usage] {_line(row)}", flush=True)
            continue

        row.update({
            "wall_s": _median([r.wall for r in all_runs]),
            "cpu_s": _median([r.cpu for r in all_runs]),
            "peak_ws_mib": _median([r.peak_ws for r in all_runs]),
            "peak_private_mib": _median([r.peak_private for r in all_runs]),
            "read_mib": _median([r.read for r in all_runs]),
            "written_mib": _median([r.written for r in all_runs]),
            "output_mib": _median(sizes_mib),
        })
        if scenario.hold:
            held = [parse_held(r.output) or {} for r in all_runs]
            for key in ("ready_s", "cpu_percent", "ws", "private", "switches_per_s", "threads",
                        "handles"):
                row[f"hold_{key}"] = _median([r.hold.get(key) for r in all_runs])
            for key in ("wake_ups_per_s", "frames_per_s"):
                row[f"hold_{key}"] = _median([h.get(key) for h in held])
        chat_runs = [record["chat"] for record in run_records if "chat" in record]
        if chat_runs:
            row["chat_mode"] = chat_runs[0]["mode"]
            for key in ("panel_ms", "turn_ms"):
                row["chat_" + key] = _median([item[key] for item in chat_runs])
        starts = [m for m in (parse_start(r.output) for r in all_runs) if m is not None]
        if starts:
            row["start_from"] = starts[0]["from"]
            for moment in START_MOMENTS:
                key = moment_key(moment)
                row[f"start_{key}"] = _median([m.get(key) for m in starts])
        keys = [k for k in (parse_keys(r.output) for r in all_runs) if k is not None]
        if keys:
            for key in keys[0]:
                row[f"keys_{key}"] = _median([k[key] for k in keys])
        audio_blocks = [b for b in (parse_audio_blocks(r.output) for r in all_runs) if b is not None]
        if audio_blocks:
            for key in audio_blocks[0]:
                row[f"audio_blocks_{key}"] = _median([b[key] for b in audio_blocks])
        if any(r.marks for r in all_runs):
            row["marks"] = merge_marks([r.marks for r in all_runs])
            row["cycle_growth"] = cycle_growth(row["marks"])
        pages_kept = [p for p in (parse_pages_kept(r.output) for r in all_runs) if p is not None]
        if pages_kept:
            row["pages_kept"] = _median(pages_kept)
        worker_runs = [parse_worker_counts(r.output) for r in all_runs]
        worker_counts: dict[str, dict[str, float | None]] = {}
        for kind in ("layouts", "sequences"):
            present = [w[kind] for w in worker_runs if kind in w]
            if present:
                worker_counts[kind] = {
                    field: _median([entry[field] for entry in present])
                    for field in ("asked", "run", "skipped", "stale")
                }
        if worker_counts:
            row["worker_counts"] = worker_counts
        missing = _collect_missing_reasons(all_runs, row)
        if "start_from" in row:
            row["ps02_spans"] = ps02_timing_spans(row)
            for key, reason in row["ps02_spans"]["missing"].items():
                missing.setdefault(f"ps02_{key}", reason)
        if row.get("marks"):
            row["ps02_cycles"] = ps02_cycle_baseline(
                row["marks"],
                name=scenario.name,
                pages_kept=(int(row["pages_kept"]) if row.get("pages_kept") is not None else None),
                cycles_expected=expected_cycle_count(scenario.cmd),
            )
            for key, reason in row["ps02_cycles"]["missing"].items():
                missing.setdefault(f"ps02_{key}", reason)
        if missing:
            row["missing"] = missing
        results.append(row)
        print(f"[usage] {_line(row)}", flush=True)
    return results


def _fmt(value: float | None, digits: int = 1) -> str:
    return "-" if value is None else f"{value:.{digits}f}"


def _failure_summary(row: dict) -> str:
    label = "timed out" if row.get("status") == "timed_out" else "failed"
    asked = row.get("runs_asked")
    failed = row.get("runs_failed")
    reasons = "; ".join(dict.fromkeys(row.get("failure_reasons") or []))
    if asked is not None and failed is not None:
        detail = f"{failed}/{asked} failed"
        if reasons:
            detail += f": {reasons}"
        return f"{label} ({detail})"
    return f"{label} ({reasons})" if reasons else label


def _line(row: dict) -> str:
    if row.get("failed"):
        return f"{row['name']}: {_failure_summary(row)}"
    text = (f"{row['name']}: {_fmt(row['wall_s'], 2)} s, cpu {_fmt(row['cpu_s'], 2)} s, "
            f"peak {_fmt(row['peak_ws_mib'])} MiB ws / "
            f"{_fmt(row['peak_private_mib'])} MiB private, "
            f"read {_fmt(row['read_mib'])} MiB, wrote {_fmt(row['written_mib'])} MiB")
    if row.get("output_mib") is not None:
        text += f", file {_fmt(row['output_mib'], 2)} MiB"
    if "hold_cpu_percent" in row:
        text += (f"; ready after {_fmt(row['hold_ready_s'], 2)} s, held: "
                 f"cpu {_fmt(row['hold_cpu_percent'], 2)} % of a core (1 core = 100 %), "
                 f"{_fmt(row['hold_ws'])} MiB ws / {_fmt(row['hold_private'])} MiB private, "
                 f"{_fmt(row.get('hold_wake_ups_per_s'))} wake-ups/s, "
                 f"{_fmt(row.get('hold_switches_per_s'))} switches/s, "
                 f"{_fmt(row.get('hold_frames_per_s'))} frames/s")
    if "start_from" in row:
        text += "; start: " + ", ".join(
            f"{m} {_fmt(row['start_' + moment_key(m)], 0)} ms" for m in START_MOMENTS
            if row.get("start_" + moment_key(m)) is not None)
    if "keys_typed" in row:
        text += (f"; {row['keys_shown']:g} of {row['keys_typed']:g} notes shown, to the frame "
                 f"{_fmt(row['keys_frame_median_ms'])} / {_fmt(row['keys_frame_p95_ms'])} / "
                 f"{_fmt(row['keys_frame_worst_ms'])} ms (median / 95th / worst)")
    if "audio_blocks_count" in row:
        text += (f"; audio blocks ({_count(row['audio_blocks_count'])} @ "
                 f"{_count(row['audio_blocks_sample_rate_hz'])} Hz, "
                 f"{_count(row['audio_blocks_block_size'])} frames, "
                 f"budget {_fmt(row['audio_blocks_budget_us'])} us): "
                 f"{_fmt(row['audio_blocks_median_us'])} / "
                 f"{_fmt(row['audio_blocks_p99_us'])} / "
                 f"{_fmt(row['audio_blocks_worst_us'])} us "
                 f"(median / 99th / worst, {_fmt(row['audio_blocks_worst_percent'])} % max), "
                 f"{_count(row['audio_blocks_overruns'])} overruns")
    if "graphics_backend" in row:
        text += f"; graphics {row['graphics_backend']}"
    if row.get("cycle_growth"):
        growth = row["cycle_growth"]
        text += (f"; from {growth['from']} to {growth['to']}: "
                 f"private {_signed(growth['private_mib'])} MiB, "
                 f"threads {_signed(growth['threads'], 0)}, "
                 f"handles {_signed(growth['handles'], 0)}")
    return text


def _signed(value: float | None, digits: int = 1) -> str:
    return "-" if value is None else f"{value:+.{digits}f}"


def _count(value: float | None) -> str:
    return "-" if value is None else f"{value:.0f}"


def markdown(results: list[dict], *, system: str | None = None) -> str:
    """The results as Markdown tables: every scenario's cost, then the held
    windows, the notes typed and the cycles, each where some scenario has
    them, followed by counter definitions and any missing-counter reasons."""
    sys_name = system or platform.system()
    defs = counter_definitions(sys_name)
    head = (f"| Scenario | {defs['wall_s']['label']} | {defs['cpu_s']['label']} | "
            f"{defs['peak_ws_mib']['label']} | {defs['peak_private_mib']['label']} | "
            f"{defs['read_mib']['label']} | {defs['written_mib']['label']} | File MiB |\n"
            "|---|---|---|---|---|---|---|---|\n")
    rows = []
    for row in results:
        if row.get("failed"):
            rows.append(f"| {row['name']} | {_failure_summary(row)} |||||||")
            continue
        rows.append(f"| {row['name']} | {_fmt(row['wall_s'], 2)} | {_fmt(row['cpu_s'], 2)} | "
                    f"{_fmt(row['peak_ws_mib'])} | {_fmt(row['peak_private_mib'])} | "
                    f"{_fmt(row['read_mib'])} | {_fmt(row['written_mib'])} | "
                    f"{_fmt(row['output_mib'], 2)} |")
    text = head + "\n".join(rows) + "\n"
    passing = [r for r in results if not r.get("failed")]
    held = [r for r in passing if "hold_cpu_percent" in r]
    if held:
        text += (f"\n| Held | Ready s | {defs['hold_cpu_percent']['label']} (1 core = 100 %) | "
                 f"{defs['ws_mib']['label']} | {defs['private_mib']['label']} "
                 "| Wake-ups/s (event loop) | Context switches/s (all threads) | Frames/s "
                 f"| {defs['threads']['label']} | {defs['handles']['label']} |\n"
                 "|---|---|---|---|---|---|---|---|---|---|\n")
        text += "".join(
            f"| {r['name']} | {_fmt(r['hold_ready_s'], 2)} | {_fmt(r['hold_cpu_percent'], 2)} | "
            f"{_fmt(r['hold_ws'])} | {_fmt(r['hold_private'])} | "
            f"{_fmt(r.get('hold_wake_ups_per_s'))} | {_fmt(r.get('hold_switches_per_s'))} | "
            f"{_fmt(r.get('hold_frames_per_s'))} | {_count(r.get('hold_threads'))} | "
            f"{_count(r.get('hold_handles'))} |\n" for r in held)
    chat = [r for r in passing if "chat_mode" in r]
    if chat:
        baseline = next((r.get("hold_private") for r in chat if r["chat_mode"] == "closed"), None)
        text += ("\n| Chat | Panel ms | Recorded turn ms | Private MiB above closed |\n"
                 "|---|---|---|---|\n")
        for r in chat:
            private = r.get("hold_private")
            delta = private - baseline if private is not None and baseline is not None else None
            text += (f"| {r['chat_mode']} | {_fmt(r['chat_panel_ms'])} | "
                     f"{_fmt(r['chat_turn_ms'])} | {_signed(delta)} |\n")
    started = [r for r in passing if "start_from" in r]
    if started:
        text += ("\n| Start-up, ms from the process | Main | Application made | Engine loading "
                 "| Window loaded | First frame | Sound restored |\n|---|---|---|---|---|---|---|\n")
        text += "".join(
            f"| {r['name']}{'' if r['start_from'] == 'the process' else ' (from main)'} | "
            + " | ".join(_fmt(r.get("start_" + moment_key(m)), 0) for m in START_MOMENTS)
            + " |\n" for r in started)
    typing = [r for r in passing if "keys_typed" in r]
    if typing:
        text += ("\n| Typing | Notes shown / typed | Key to frame ms: median, 95th percentile, "
                 "worst | Key to layout ms: median, 95th percentile, worst |\n"
                 "|---|---|---|---|\n")
        text += "".join(
            f"| {r['name']} | {r['keys_shown']:g} / {r['keys_typed']:g} | "
            f"{_fmt(r['keys_frame_median_ms'])}, {_fmt(r['keys_frame_p95_ms'])}, "
            f"{_fmt(r['keys_frame_worst_ms'])} | {_fmt(r['keys_layout_median_ms'])}, "
            f"{_fmt(r['keys_layout_p95_ms'])}, {_fmt(r['keys_layout_worst_ms'])} |\n"
            for r in typing)
    audio_blocks = [r for r in passing if "audio_blocks_count" in r]
    if audio_blocks:
        text += ("\n| Audio blocks | Device | Budget us | Blocks | Overruns | "
                 "Block time us: median, 99th percentile, worst | % of budget |\n"
                 "|---|---|---|---|---|---|---|\n")
        text += "".join(
            f"| {r['name']} | {_count(r['audio_blocks_sample_rate_hz'])} Hz, "
            f"{_count(r['audio_blocks_block_size'])} frames | "
            f"{_fmt(r['audio_blocks_budget_us'])} | {_count(r['audio_blocks_count'])} | "
            f"{_count(r['audio_blocks_overruns'])} | "
            f"{_fmt(r['audio_blocks_median_us'])}, {_fmt(r['audio_blocks_p99_us'])}, "
            f"{_fmt(r['audio_blocks_worst_us'])} | "
            f"{_fmt(r['audio_blocks_median_percent'])} %, "
            f"{_fmt(r['audio_blocks_p99_percent'])} %, "
            f"{_fmt(r['audio_blocks_worst_percent'])} % |\n"
            for r in audio_blocks)
    cycled = [r for r in passing if r.get("marks")]
    if cycled:
        text += (f"\n| Cycles | At | {defs['private_mib']['label']} | {defs['ws_mib']['label']} | "
                 f"{defs['threads']['label']} | {defs['handles']['label']} | "
                 f"{defs['gdi']['label']} | {defs['user']['label']} |\n"
                 "|---|---|---|---|---|---|---|---|\n")
        for r in cycled:
            closed = [m for m in r["marks"] if m["name"].endswith(" closed")]
            shown = [m for m in r["marks"] if m["name"] == "start"] + closed[:2] + closed[-1:]
            if r["marks"][-1] not in shown:
                shown.append(r["marks"][-1])
            for m in {id(m): m for m in shown}.values():
                text += (f"| {r['name']} | {m['name']} | {_fmt(m['private_mib'])} | "
                         f"{_fmt(m['ws_mib'])} | {_count(m['threads'])} | "
                         f"{_count(m['handles'])} | {_count(m['gdi'])} | "
                         f"{_count(m['user'])} |\n")

    ps02_spans_rows = [r for r in passing if r.get("ps02_spans")]
    if ps02_spans_rows:
        text += ("\n| PS-02 span (ms) | Request | Resources | QML creation | Layout | First paint | "
                 "First usable frame | Audio readiness | Hold ready proxy (s) | SoundFont load |\n"
                 "|---|---|---|---|---|---|---|---|---|---|\n")
        for r in ps02_spans_rows:
            s = r["ps02_spans"]
            text += (f"| {r['name']} | {_fmt(s['request_ms'])} | {_fmt(s['resources_ms'])} | "
                     f"{_fmt(s['qml_creation_ms'])} | {_fmt(s['layout_ms'])} | "
                     f"{_fmt(s['first_paint_ms'])} | {_fmt(s['first_usable_frame_ms'])} | "
                     f"{_fmt(s['audio_readiness_ms'])} | {_fmt(s['hold_ready_s'], 2)} | "
                     f"{_fmt(s['sound_restored_ms'])} |\n")

    ps02_cycle_rows = [r for r in passing if r.get("ps02_cycles")]
    if ps02_cycle_rows:
        text += ("\n| PS-02 cycle baseline | Warmed -> Final | Private MiB delta | "
                 "WS/RSS MiB delta | Peak closed private MiB | Over start MiB | "
                 "Threads | Handles | GDI | USER | Retained objects | Detach/dock | "
                 "Assessment |\n"
                 "|---|---|---|---|---|---|---|---|---|---|---|---|---|\n")
        for r in ps02_cycle_rows:
            c = r["ps02_cycles"]
            d = c["deltas_from_baseline"]
            pair = (f"{c['baseline_mark']} -> {c['final_mark']}"
                    if c["baseline_mark"] and c["final_mark"] else "-")
            text += (f"| {r['name']} | {pair} | {_signed(d['private_mib'])} | "
                     f"{_signed(d['ws_mib'])} | {_fmt(c['peak_closed']['private_mib'])} | "
                     f"{_signed(c['over_start']['private_mib'])} | "
                     f"{_signed(d['threads'], 0)} | {_signed(d['handles'], 0)} | "
                     f"{_signed(d['gdi'], 0)} | {_signed(d['user'], 0)} | "
                     f"{_signed(c['retained_objects_delta'], 0)} | "
                     f"{'yes' if c['detach_dock_covered'] else 'no (deferred)'} | "
                     f"{c['growth_explanation']} |\n")

    if ps02_spans_rows or ps02_cycle_rows:
        text += "\nPS-02 deferred app hooks:\n"
        for item in DEFERRED_PS02_APP_HOOKS:
            text += f"- {item}\n"

    graphics = [r for r in results if r.get("graphics_backend")]
    if graphics:
        backends = list(dict.fromkeys(r["graphics_backend"] for r in graphics))
        text += f"\nGraphics backend: {', '.join(backends)}\n"
        if len(backends) > 1:
            text += "\n| Graphics | Backend | Platform |\n|---|---|---|\n"
            text += "".join(
                f"| {r['name']} | {r.get('graphics_api', r['graphics_backend'])} | "
                f"{r.get('graphics_platform', '-')} |\n"
                for r in graphics)

    missing_notes: dict[str, str] = {}
    for r in results:
        for key, reason in r.get("missing", {}).items():
            missing_notes.setdefault(key, reason)
    text += (f"\nCounters ({sys_name}; compare within one system only; "
             "CPU % counts one core as 100 % so multi-threaded work can exceed 100 %):\n")
    for key in ("peak_ws_mib", "peak_private_mib", "read_mib", "written_mib",
                "ws_mib", "private_mib"):
        text += f"- {defs[key]['label']}: {defs[key]['measures']} ({defs[key]['source']})\n"
    if missing_notes:
        text += "\nEmpty counters (`-`):\n"
        for key, reason in missing_notes.items():
            text += f"- {key}: {reason}\n"
    return text


# ---------------------------------------------------------------------------
# Sizes


def _tree_size(path: Path) -> int:
    return sum(f.stat().st_size for f in path.rglob("*") if f.is_file())


def _stage_part(relative: str) -> str:
    name = relative.lower()
    base = name.rsplit("/", 1)[-1]
    if "/soundfonts/" in name or name.endswith((".sf2", ".sf3")):
        return "SoundFont"
    if "/sfz/" in name:
        return "guitar SFZ"
    if base in (f"ghostnote{EXE}", f"ghostnote-cli{EXE}"):
        return "Ghostnote programs"
    if "/fonts/" in name:
        return "fonts for the CLI"
    if "/captures/" in name:
        return "captures"
    if name.startswith(("qml/", "lib/qml/")) or "/qml/" in name:
        return "Qt QML modules"
    if name.startswith("plugins/") or "/plugins/" in name:
        return "Qt plugins"
    if base.startswith(("qt6", "libqt6")) or "qt6" in base:
        return "Qt libraries"
    if base.startswith(("d3dcompiler", "dxcompiler", "dxil", "opengl32sw")):
        return "graphics shader compilers"
    if base.startswith(("msvcp", "vcruntime", "concrt", "vccorlib")):
        return "C++ runtime"
    if base.endswith((".dll", ".so", ".dylib")) or ".so." in base:
        return "other libraries"
    if "translations/" in name:
        return "Qt translations"
    return "other"


def sizes(bin_dir: Path | None, stage: Path | None, *,
          programs: InstalledPrograms | None = None) -> dict:
    resolved = programs or find_programs(bin_dir, stage)
    report: dict = {"programs": {}}
    for path in (resolved.app, resolved.cli):
        if path.exists():
            report["programs"][path.name] = path.stat().st_size / MIB
    if stage is not None and stage.is_dir():
        parts: dict[str, float] = {}
        files: list[tuple[float, str]] = []
        for f in stage.rglob("*"):
            if f.is_file():
                relative = f.relative_to(stage).as_posix()
                size = f.stat().st_size / MIB
                parts[_stage_part(relative)] = parts.get(_stage_part(relative), 0.0) + size
                files.append((size, relative))
        report["stage_mib"] = sum(parts.values())
        report["stage_files"] = len(files)
        report["stage_parts"] = dict(sorted(parts.items(), key=lambda kv: -kv[1]))
        report["largest"] = [(round(s, 2), n) for s, n in sorted(files, reverse=True)[:25]]
        archives = (sorted(stage.parent.glob("Ghostnote-*.zip"))
                    + sorted(stage.parent.glob("*.msi"))
                    + sorted(stage.parent.glob("Ghostnote-*.dmg"))
                    + sorted(stage.parent.glob("Ghostnote-*.tar.gz"))
                    + sorted(stage.parent.glob("Ghostnote-*.AppImage")))
        report["archives"] = {a.name: a.stat().st_size / MIB for a in archives}
    return report


# ---------------------------------------------------------------------------


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--bin", type=Path, default=None,
                        help="folder holding ghostnote and ghostnote-cli "
                             "(default: build/release/bin, or inferred from --stage)")
    parser.add_argument("--stage", type=Path, help="a package's install folder, to size it")
    parser.add_argument("--work", type=Path, help="folder for the songs and outputs "
                        "(default: a temporary one)")
    parser.add_argument("--tracks", type=int, default=20)
    parser.add_argument("--measures", type=int, default=500,
                        help="measures of the large song the app opens")
    parser.add_argument("--huge-measures", type=int, default=1500,
                        help="measures of the song the CLI works on")
    parser.add_argument("--typical", type=Path, default=None,
                        help="existing multitrack score for the typical PS-02 fixture "
                             "(e.g. tests/corpus/gp/band.gp); default generates a 4-track "
                             "x 64-measure song")
    parser.add_argument("--typical-tracks", type=int, default=4,
                        help="tracks of the generated typical song (default: 4)")
    parser.add_argument("--typical-measures", type=int, default=64,
                        help="measures of the generated typical song (default: 64)")
    parser.add_argument("--ps02", action="store_true",
                        help="run only the PS-02 timing and memory baseline matrix "
                             "(welcome, blank, typical, large open/idle and cycle baseline)")
    parser.add_argument("--runs", type=int, default=3, help="runs per scenario (median)")
    parser.add_argument("--timeout", type=float, default=900.0,
                        help="hard wall-clock deadline in seconds per run")
    parser.add_argument("--hold", type=float, default=10.0,
                        help="seconds the app stays open for the idle and playback scenarios")
    parser.add_argument("--notes", type=int, default=40,
                        help="notes the typing scenarios type, one every 200 ms")
    parser.add_argument("--cycles", type=int, default=20,
                        help="cycles of open, edit, views, undo and close in the cycle scenarios")
    parser.add_argument("--songs", type=Path, default=ROOT / "tests" / "corpus" / "gp",
                        help="a folder of songs the app also cycles through (default: the "
                             "Guitar Pro corpus)")
    parser.add_argument("--only", help="run only scenarios whose name contains this text")
    parser.add_argument("--no-app", action="store_true", help="measure the CLI only")
    parser.add_argument("--offscreen", action="store_true",
                        help="run the app without a screen (Qt's offscreen platform)")
    parser.add_argument("--json", type=Path, help="also write the results here")
    args = parser.parse_args(argv)

    if args.runs < 1:
        print(f"[usage] --runs must be at least 1 (got {args.runs})", file=sys.stderr)
        return 1
    for flag, value in (("--tracks", args.tracks), ("--measures", args.measures),
                        ("--huge-measures", args.huge_measures),
                        ("--typical-tracks", args.typical_tracks),
                        ("--typical-measures", args.typical_measures),
                        ("--cycles", args.cycles)):
        if value < 1:
            print(f"[usage] {flag} must be at least 1 (got {value})", file=sys.stderr)
            return 1
    typical_override = args.typical.resolve() if args.typical is not None else None
    if typical_override is not None and not typical_override.is_file():
        print(f"[usage] --typical file is missing: {typical_override}", file=sys.stderr)
        return 1

    stage = args.stage.resolve() if args.stage else None
    bin_dir = (args.bin.resolve() if args.bin is not None
               else (None if stage is not None else ROOT / "build" / "release" / "bin"))
    programs = find_programs(bin_dir, stage)
    bin_dir = bin_dir or programs.tools_dir
    cli = programs.cli
    app = programs.app
    if not cli.exists():
        print(f"[usage] {cli} is missing: build it first (ghostnote.py usage does)", file=sys.stderr)
        return 1
    if args.ps02 and (args.no_app or not app.exists()):
        print(f"[usage] --ps02 requires the ghostnote app binary ({app})", file=sys.stderr)
        return 1
    env = dict(os.environ)
    qt_root = env.get("QT_ROOT_DIR")
    if WINDOWS and qt_root:
        env["PATH"] = env.get("PATH", "") + os.pathsep + str(Path(qt_root) / "bin")
    if args.offscreen:
        env["QT_QPA_PLATFORM"] = "offscreen"

    temporary = None
    if args.work is None:
        temporary = tempfile.TemporaryDirectory(prefix="ghostnote-usage-")
        work = Path(temporary.name)
    else:
        work = args.work.resolve()
        work.mkdir(parents=True, exist_ok=True)

    report: dict = {"machine": {"system": platform.platform(), "processor": platform.processor(),
                                "os": platform.system(),
                                "cpus": os.cpu_count(), "python": platform.python_version()},
                    "counters": counter_definitions(),
                    "bin": str(bin_dir)}
    try:
        large_xml = work / "large.musicxml"
        huge_xml = work / "huge.musicxml"
        report["songs"] = {
            "large": {"tracks": args.tracks, "measures": args.measures,
                      "notes": write_song(large_xml, args.tracks, args.measures),
                      "musicxml_mib": large_xml.stat().st_size / MIB},
            "huge": {"tracks": args.tracks, "measures": args.huge_measures,
                     "notes": write_song(huge_xml, args.tracks, args.huge_measures),
                     "musicxml_mib": huge_xml.stat().st_size / MIB},
        }
        large, huge = work / "large.ghost", work / "huge.ghost"
        for xml, song in ((large_xml, large), (huge_xml, huge)):
            done = subprocess.run([str(cli), "import", str(xml), "--out", str(song), "--force"],
                                  env=env, capture_output=True, text=True)
            if done.returncode != 0:
                print(done.stdout + done.stderr, file=sys.stderr)
                return 1
        huge_mid = work / "huge.mid"
        subprocess.run([str(cli), "export", str(huge), str(huge_mid), "--force"], env=env,
                       check=True, capture_output=True)
        for key, song in (("large", large), ("huge", huge)):
            report["songs"][key]["ghostnote_mib"] = song.stat().st_size / MIB

        blank: Path | None = None
        typical: Path | None = None
        if (not args.no_app and app.exists()) or args.ps02:
            blank_xml = work / "blank.musicxml"
            blank = work / "blank.ghost"
            report["songs"]["blank"] = {
                "tracks": 1,
                "measures": 1,
                "notes": write_blank_song(blank_xml),
                "musicxml_mib": blank_xml.stat().st_size / MIB,
            }
            done = subprocess.run([str(cli), "import", str(blank_xml), "--out", str(blank),
                                   "--force"], env=env, capture_output=True, text=True)
            if done.returncode != 0:
                print(done.stdout + done.stderr, file=sys.stderr)
                return 1
            report["songs"]["blank"]["ghostnote_mib"] = blank.stat().st_size / MIB

            if typical_override is not None:
                typical = typical_override
                report["songs"]["typical"] = {
                    "path": str(typical),
                    "file_mib": typical.stat().st_size / MIB,
                }
            else:
                typical_xml = work / "typical.musicxml"
                typical = work / "typical.ghost"
                report["songs"]["typical"] = {
                    "tracks": args.typical_tracks,
                    "measures": args.typical_measures,
                    "notes": write_song(typical_xml, args.typical_tracks, args.typical_measures),
                    "musicxml_mib": typical_xml.stat().st_size / MIB,
                }
                done = subprocess.run([str(cli), "import", str(typical_xml), "--out",
                                       str(typical), "--force"], env=env, capture_output=True,
                                      text=True)
                if done.returncode != 0:
                    print(done.stdout + done.stderr, file=sys.stderr)
                    return 1
                report["songs"]["typical"]["ghostnote_mib"] = typical.stat().st_size / MIB

        out = work / "out"
        out.mkdir(exist_ok=True)
        c = str(cli)
        transposes = [f"transpose {1 if i % 2 == 0 else -1}" for i in range(20)]
        scenarios = [
            Scenario("cli: version (start and quit)", [c, "--json", "version"]),
            Scenario("cli: import huge MusicXML, save .ghost",
                     [c, "import", str(huge_xml), "--out", str(out / "i.ghost"), "--force"],
                     out / "i.ghost"),
            Scenario("cli: import huge MIDI", [c, "import", str(huge_mid)]),
            Scenario("cli: open huge .ghost, save again",
                     [c, "edit", "--in", str(huge), "--out", str(out / "s.ghost")],
                     out / "s.ghost"),
            Scenario("cli: transpose huge song 20 times",
                     [c, "edit", "--in", str(huge), *transposes]),
            Scenario("cli: export huge as MusicXML",
                     [c, "export", str(huge), str(out / "e.musicxml"), "--force"],
                     out / "e.musicxml"),
            Scenario("cli: export huge as MXL",
                     [c, "export", str(huge), str(out / "e.mxl"), "--force"], out / "e.mxl"),
            Scenario("cli: export huge as MIDI",
                     [c, "export", str(huge), str(out / "e.mid"), "--force"], out / "e.mid"),
            Scenario("cli: export huge as MIDI as it sounds",
                     [c, "export", str(huge), str(out / "s.mid"), "--as-it-sounds", "--force"],
                     out / "s.mid"),
            Scenario("cli: sequence huge", [c, "sequence", str(huge)]),
            Scenario("cli: render large to audio (built-in synth)",
                     [c, "render-audio", str(large)]),
            Scenario("cli: one track of large as PDF pages",
                     [c, "render", str(large), "--layout", "page", "--pdf",
                      str(out / "t.pdf"), "--force"], out / "t.pdf"),
        ]
        sf_dir = programs.soundfonts_dir
        sfz_dir = programs.sfz_dir
        soundfonts = sorted(sf_dir.glob("*.sf[23]")) if sf_dir and sf_dir.is_dir() else []
        sfzs = sorted(sfz_dir.rglob("*.sfz")) if sfz_dir and sfz_dir.is_dir() else []
        if soundfonts:
            scenarios.append(Scenario("cli: render large to audio (included SoundFont)",
                                      [c, "render-audio", str(large), "--soundfont",
                                       str(soundfonts[0])]))
        if sfzs:
            scenarios.append(Scenario("cli: read the included guitar SFZ",
                                      [c, "sfz", str(sfzs[0])]))
        ps02_names: set[str] = set()
        if not args.no_app and app.exists():
            a = str(app)
            size = ["--size", "1280x860"]
            shot = str(out / "shot.png")
            assert blank is not None and typical is not None
            scenarios += [
                Scenario("app: start, show the welcome pane, quit",
                         [a, *size, "--screenshot", shot], app=True),
                Scenario("app: open blank song",
                         [a, str(blank), *size, "--screenshot", shot], app=True),
                Scenario("app: open typical song",
                         [a, str(typical), *size, "--screenshot", shot], app=True),
                Scenario("app: open large song, first track", [a, str(large), *size,
                                                               "--screenshot", shot], app=True),
                Scenario("app: open large song, all tracks",
                         [a, str(large), *size, "--track", "all", "--screenshot", shot],
                         app=True),
                Scenario("app: open large song, continuous view",
                         [a, str(large), *size, "--continuous", "--screenshot", shot],
                         app=True),
                Scenario("app: open large song, notation only",
                         [a, str(large), *size, "--view", "notation", "--screenshot", shot],
                         app=True),
                Scenario("app: open large song, tablature only",
                         [a, str(large), *size, "--view", "tab", "--screenshot", shot],
                         app=True),
                Scenario("app: smoke-test session on large song (edits, views, PDF, export)",
                         [a, str(large), *size, "--smoke-test"], app=True),
            ]
            help_text = subprocess.run([a, "--help"], env=env, capture_output=True,
                                       text=True).stdout
            if "--hold" in help_text:
                hold = f"{args.hold:g}"
                ps02_hold = [
                    Scenario("app: welcome pane, idle", [a, *size, "--hold", hold],
                             hold=args.hold, app=True),
                    Scenario("app: blank song open and idle", [a, str(blank), *size, "--hold",
                                                               hold], hold=args.hold, app=True),
                    Scenario("app: typical song open and idle", [a, str(typical), *size, "--hold",
                                                                 hold], hold=args.hold, app=True),
                    Scenario("app: large song open and idle", [a, str(large), *size, "--hold",
                                                               hold], hold=args.hold, app=True),
                ]
                scenarios += ps02_hold
                ps02_names.update(s.name for s in ps02_hold)
                if "--chat-check" in help_text:
                    for mode in ("closed", "open", "turn"):
                        scenarios.append(Scenario(
                            f"app: chat {mode} on the large song",
                            [a, str(large), *size, "--hold", hold, "--chat-check", mode],
                            hold=args.hold, app=True))
                if "--every-view" in help_text:
                    # One view of every track kept laid out, then the six of them
                    # (ADR-0175, ADR-0242).
                    scenarios += [
                        Scenario("app: large song, every track shown, idle",
                                 [a, str(large), *size, "--track", "all", "--hold", hold],
                                 hold=args.hold, app=True),
                        Scenario("app: large song, every track shown in its six views, idle",
                                 [a, str(large), *size, "--track", "all", "--every-view", "--hold",
                                  hold], hold=args.hold, app=True),
                    ]
                scenarios += [
                    Scenario("app: large song playing (built-in synth)",
                             [a, str(large), *size, "--hold", hold, "--play"], hold=args.hold,
                             app=True),
                ]
                if soundfonts:
                    scenarios.append(Scenario(
                        "app: large song playing (included SoundFont)",
                        [a, str(large), *size, "--hold", hold, "--play", "--included-soundfont"],
                        hold=args.hold, app=True))
                if sfzs:
                    scenarios.append(Scenario(
                        "app: large song playing (included guitar SFZ)",
                        [a, str(large), *size, "--hold", hold, "--play",
                         "--included-guitar-sfz"], hold=args.hold, app=True))
                scenarios += [
                    Scenario("app: huge song open and idle", [a, str(huge), *size, "--hold",
                                                              hold], hold=args.hold, app=True),
                    Scenario("app: huge song playing (built-in synth)",
                             [a, str(huge), *size, "--hold", hold, "--play"], hold=args.hold,
                             app=True),
                ]
                if "--lower-panel" in help_text:
                    # The lower panel (ADR-0265) open over the large and the
                    # huge song, still and following playback.
                    for key, song in (("large", large), ("huge", huge)):
                        scenarios += [
                            Scenario(f"app: {key} song open and idle, lower panel open",
                                     [a, str(song), *size, "--lower-panel", "--hold", hold],
                                     hold=args.hold, app=True),
                            Scenario(f"app: {key} song playing (built-in synth), lower panel open",
                                     [a, str(song), *size, "--lower-panel", "--hold", hold,
                                      "--play"], hold=args.hold, app=True),
                        ]
                scenarios += [
                    Scenario("app: large song after 3 s of playback, stopped",
                             [a, str(large), *size, "--hold", hold, "--play", "--stop-after",
                              "3"], hold=args.hold, app=True),
                    Scenario("app: large song open, window minimised",
                             [a, str(large), *size, "--hold", hold, "--minimised"],
                             hold=args.hold, app=True),
                    Scenario("app: large song playing, window minimised",
                             [a, str(large), *size, "--hold", hold, "--play", "--minimised"],
                             hold=args.hold, app=True),
                ]
            elif args.ps02:
                print("[usage] warning: app lacks --hold; PS-02 open/idle rows omitted",
                      file=sys.stderr)
            if "--settings" in help_text:
                # A person's start: settings of its own, the sound of the
                # last session restored (with none saved, the included
                # SoundFont). Warm: the settings kept from run to run, none
                # at the first. Cold: from a fresh copy of the package for
                # each run, where the cache can be left out, and settings of
                # its own, so that the sound it restores is the copy's.
                settings = work / "settings"
                shutil.rmtree(settings, ignore_errors=True)
                scenarios.append(Scenario(
                    "app: start as a person does, warm",
                    [a, *size, "--hold", "3", "--settings", str(settings)], hold=3.0, app=True))
                if stage is not None and can_start_cold() and app.is_relative_to(stage):
                    inside = app.relative_to(stage)

                    def cold(person: bool):
                        def prepare(number: int) -> list[str]:
                            copy = fresh_copy(stage, work / f"cold-{number}")
                            extra = ["--hold", "3"]
                            if person:
                                own = work / f"cold-{number}-settings"
                                shutil.rmtree(own, ignore_errors=True)
                                extra += ["--settings", str(own)]
                            return [str(copy / inside), *size, *extra]
                        return prepare

                    scenarios += [
                        Scenario("app: start as a person does, cold", [], hold=3.0, app=True,
                                 prepare=cold(True)),
                        Scenario("app: start for the checks (welcome pane), cold", [], hold=3.0,
                                 app=True, prepare=cold(False)),
                    ]
            if "--type-notes" in help_text:
                notes = str(args.notes)
                for where, track in (("one track", []), ("all tracks", ["--track", "all"])):
                    for state, play in (("idle", []), ("playing", ["--play"])):
                        scenarios.append(Scenario(
                            f"app: type {notes} notes into the large song, {where}, {state}",
                            [a, str(large), *size, *track, *play, "--type-notes", notes],
                            app=True))
                if "--lower-panel" in help_text:
                    scenarios.append(Scenario(
                        f"app: type {notes} notes into the large song, one track, idle, "
                        "lower panel open",
                        [a, str(large), *size, "--lower-panel", "--type-notes", notes], app=True))
            if "--cycles" in help_text:
                songs = sorted(f for f in args.songs.glob("*") if f.suffix.lower() in SONGS) \
                    if args.songs and args.songs.is_dir() else []
                ps02_cycle_name = (
                    f"app: {args.cycles} cycles of open, edit, views, undo, close "
                    "(blank, typical, large)"
                )
                scenarios.append(Scenario(
                    ps02_cycle_name,
                    [a, *size, "--cycles", str(args.cycles), str(blank), str(typical), str(large)],
                    app=True, runs=1))
                ps02_names.add(ps02_cycle_name)
                scenarios.append(Scenario(
                    f"app: {args.cycles} cycles of open, edit, views, undo, close "
                    "(generated songs)",
                    [a, *size, "--cycles", str(args.cycles), str(large), str(huge)],
                    app=True, runs=1))
                if songs:
                    scenarios.append(Scenario(
                        f"app: {args.cycles} cycles of open, edit, views, undo, close "
                        f"({args.songs.name}, {len(songs)} songs)",
                        [a, *size, "--cycles", str(args.cycles), *map(str, songs)],
                        app=True, runs=1))
            elif args.ps02:
                print("[usage] warning: app lacks --cycles; PS-02 cycle baseline row omitted",
                      file=sys.stderr)
        if args.ps02:
            scenarios = [s for s in scenarios if s.name in ps02_names]
        if args.only:
            scenarios = [s for s in scenarios if args.only in s.name]
        if not scenarios:
            detail = f" matching --only {args.only!r}" if args.only else ""
            if args.ps02:
                detail += " for --ps02"
            print(f"[usage] no scenarios selected{detail}", file=sys.stderr)
            return 1
        report["results"] = run_scenarios(scenarios, args.runs, env, timeout=args.timeout)
        if args.ps02 or any(r.get("ps02_spans") or r.get("ps02_cycles")
                            for r in report["results"]):
            report["ps02"] = build_ps02_report(report["results"], report["songs"])
        graphics_backends = list(dict.fromkeys(
            r["graphics_backend"] for r in report["results"] if r.get("graphics_backend")))
        if graphics_backends:
            report["graphics_backends"] = graphics_backends
            report["graphics_backend"] = (
                graphics_backends[0] if len(graphics_backends) == 1
                else ", ".join(graphics_backends))
        report["sizes"] = sizes(bin_dir, stage, programs=programs)
    finally:
        if temporary is not None:
            temporary.cleanup()

    print()

    def _song_summary(name: str, info: dict) -> str:
        if "path" in info:
            return f"{name} {info['path']} ({_fmt(info.get('file_mib'), 2)} MiB)"
        return (f"{name} {info['tracks']} tracks x {info['measures']} measures, "
                f"{info['notes']} notes, {_fmt(info['musicxml_mib'])} MiB MusicXML, "
                f"{_fmt(info['ghostnote_mib'], 2)} MiB .ghost")

    print("Songs: " + "; ".join(_song_summary(k, v) for k, v in report["songs"].items()))
    print()
    print(markdown(report["results"]))
    sz = report["sizes"]
    print("Programs: " + ", ".join(f"{k} {_fmt(v, 2)} MiB" for k, v in sz["programs"].items()))
    if "stage_mib" in sz:
        print(f"Install folder: {_fmt(sz['stage_mib'])} MiB in {sz['stage_files']} files; "
              + ", ".join(f"{k} {_fmt(v)} MiB" for k, v in sz["stage_parts"].items()))
        if sz["archives"]:
            print("Archives: " + ", ".join(f"{k} {_fmt(v)} MiB" for k, v in sz["archives"].items()))
    if args.json:
        args.json.write_text(json.dumps(report, indent=2), encoding="utf-8")
    if not report["results"] or any(r.get("failed") for r in report["results"]):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

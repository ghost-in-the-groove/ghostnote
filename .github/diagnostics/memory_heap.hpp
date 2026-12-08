// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>

#include <QByteArray>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QString>

#include <array>
#include <cstdint>
#include <cstdio>

namespace {

struct ProbeHeap {
    unsigned long long busy = 0;
    unsigned long long free = 0;
    unsigned long long largestFree = 0;
    unsigned long long committed = 0;
    unsigned long long blocks = 0;
    unsigned long failed = 0;
};

ProbeHeap probeHeap() {
    ProbeHeap result;
    std::array<HANDLE, 256> heaps{};
    const DWORD count = GetProcessHeaps(static_cast<DWORD>(heaps.size()), heaps.data());
    if (count == 0 || count > heaps.size()) {
        result.failed = 1;
        return result;
    }
    for (DWORD i = 0; i < count; ++i) {
        const HANDLE heap = heaps[i];
        if (!HeapLock(heap)) {
            ++result.failed;
            continue;
        }
        PROCESS_HEAP_ENTRY entry{};
        while (HeapWalk(heap, &entry)) {
            if ((entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) != 0) {
                result.busy += entry.cbData;
                ++result.blocks;
            } else if ((entry.wFlags & PROCESS_HEAP_REGION) != 0) {
                result.committed += entry.Region.dwCommittedSize;
            } else if ((entry.wFlags & PROCESS_HEAP_UNCOMMITTED_RANGE) == 0) {
                result.free += entry.cbData;
                if (entry.cbData > result.largestFree) {
                    result.largestFree = entry.cbData;
                }
            }
        }
        if (GetLastError() != ERROR_NO_MORE_ITEMS) {
            ++result.failed;
        }
        HeapUnlock(heap);
    }
    return result;
}

void probeMemory(const QString& name, const QQuickWindow& window, const char* phase) {
    const ProbeHeap heap = probeHeap();
    MEMORY_BASIC_INFORMATION region{};
    unsigned long long privateRegions = 0;
    unsigned long long mappedRegions = 0;
    for (std::uintptr_t base = 0;
         VirtualQuery(reinterpret_cast<const void*>(base), &region, sizeof(region)) != 0;
         base = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize) {
        if (region.State == MEM_COMMIT) {
            if (region.Type == MEM_PRIVATE) {
                privateRegions += region.RegionSize;
            } else if (region.Type == MEM_MAPPED) {
                mappedRegions += region.RegionSize;
            }
        }
    }

    PROCESS_MEMORY_COUNTERS_EX counters{};
    const auto size = static_cast<DWORD>(sizeof(counters));
    const auto commit = K32GetProcessMemoryInfo(
                            GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                            size)
                            ? static_cast<unsigned long long>(counters.PrivateUsage)
                            : 0ULL;
    std::printf("heap: %s|%s|%d|%s|%llu|%llu|%llu|%llu|%llu|%lu|%llu|%llu|%llu\n",
                qPrintable(name), phase, static_cast<int>(window.rendererInterface()->graphicsApi()),
                qPrintable(QGuiApplication::platformName()), heap.busy, heap.free, heap.largestFree,
                heap.committed, heap.blocks, heap.failed, privateRegions, mappedRegions, commit);
}

} // namespace

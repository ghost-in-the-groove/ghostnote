# 0307. Segment heap for the Windows app

- Status: Accepted
- Date: 2026-12-08

## Context

Alternating large songs, edits and views raised private commit after closing
the songs, even when the document, song snapshot and page had been released.
The Windows CI reproduction and allocator controls are recorded in
[performance.md](../performance.md#windows-heap-retention-after-closing-songs).

## Decision

The MSVC build of the desktop app embeds a manifest requesting the Windows
segment heap and retaining Qt's default Windows settings. Windows supports this setting starting with Windows 10 version
2004. Earlier supported releases use their default heap (ADR-0296).
[Microsoft application manifests](https://learn.microsoft.com/en-us/windows/win32/sbscs/application-manifests#heaptype)

## Consequences

The loader chooses the heap at process startup. Closing a document does not
have to walk or trim the process heap. The app builds and ships the manifest
with its executable. On Windows, `app.windows_heap_manifest` checks the
heap setting and Qt's long-path and compatibility settings in the built
executable.

# SPDX-License-Identifier: AGPL-3.0-or-later
set(manifest "${CMAKE_CURRENT_BINARY_DIR}/app-windows-heap.manifest")
execute_process(
  COMMAND "${MT}" -nologo "-inputresource:${APP};#1" "-out:${manifest}"
  COMMAND_ERROR_IS_FATAL ANY)
file(READ "${manifest}" contents)
file(REMOVE "${manifest}")
# mt may put the Windows Settings namespace on the heapType element itself.
set(heap_element "<([A-Za-z0-9_.-]+:)?heapType([ \t\r\n]+[^>]*)?>[ \t\r\n]*SegmentHeap[ \t\r\n]*</([A-Za-z0-9_.-]+:)?heapType>")
if(NOT contents MATCHES "${heap_element}")
  message(FATAL_ERROR "The desktop executable does not request the Windows segment heap.\n${contents}")
endif()

# Qt's default manifest supports long paths and declares Windows 10 compatibility.
set(long_paths "<([A-Za-z0-9_.-]+:)?longPathAware([ \t\r\n]+[^>]*)?>[ \t\r\n]*true[ \t\r\n]*</([A-Za-z0-9_.-]+:)?longPathAware>")
if(NOT contents MATCHES "${long_paths}" OR NOT contents MATCHES "8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a")
  message(FATAL_ERROR "The desktop executable lost Qt's default manifest settings.\n${contents}")
endif()

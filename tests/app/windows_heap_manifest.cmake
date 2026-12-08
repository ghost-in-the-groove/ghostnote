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

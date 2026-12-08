# SPDX-License-Identifier: AGPL-3.0-or-later
set(manifest "${CMAKE_CURRENT_BINARY_DIR}/app-windows-heap.manifest")
execute_process(
  COMMAND "${MT}" -nologo "-inputresource:${APP};#1" "-out:${manifest}"
  COMMAND_ERROR_IS_FATAL ANY)
file(READ "${manifest}" contents)
file(REMOVE "${manifest}")
if(NOT contents MATCHES "<([A-Za-z0-9_]+:)?heapType>SegmentHeap</([A-Za-z0-9_]+:)?heapType>")
  message(FATAL_ERROR "The desktop executable does not request the Windows segment heap.")
endif()

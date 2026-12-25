# ghostnote_fetch_file(<url> <file> <sha256> <what>)
#
# Downloads <url> to <file> unless <file> already has the SHA-256 <sha256>.
# A CI runner now and then gets a transient HTTP error from the file host, on
# a bad day for half of what it asks, so a failed or corrupt download is
# retried several times before configure stops.
# The hash is checked here rather than with EXPECTED_HASH, which turns any
# failed transfer into an error that no retry can undo.

set(GHOSTNOTE_FETCH_ATTEMPTS 10 CACHE STRING "How many times a third-party file download is tried")
set(GHOSTNOTE_FETCH_RETRY_DELAY 5 CACHE STRING "Seconds to wait before trying a download again")

function(ghostnote_fetch_file url file sha256 what)
  if(EXISTS "${file}")
    file(SHA256 "${file}" _have)
    if(_have STREQUAL sha256)
      return()
    endif()
  endif()
  message(STATUS "Downloading ${what}")
  set(_reason "")
  foreach(_attempt RANGE 1 ${GHOSTNOTE_FETCH_ATTEMPTS})
    if(_attempt GREATER 1)
      message(STATUS "Downloading ${what} again (attempt ${_attempt}): ${_reason}")
      execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep ${GHOSTNOTE_FETCH_RETRY_DELAY})
    endif()
    file(DOWNLOAD "${url}" "${file}" TLS_VERIFY ON INACTIVITY_TIMEOUT 60 STATUS _status)
    list(GET _status 0 _code)
    if(_code EQUAL 0)
      file(SHA256 "${file}" _have)
      if(_have STREQUAL sha256)
        return()
      endif()
      set(_reason "SHA-256 ${_have}, expected ${sha256}")
    else()
      list(GET _status 1 _reason)
    endif()
    file(REMOVE "${file}")
  endforeach()
  message(FATAL_ERROR "Could not download ${what} from ${url}: ${_reason}")
endfunction()

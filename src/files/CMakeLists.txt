# ghostnote_files: a file's name as UTF-8 text and back, and a file published
# over its target whole or not at all (ADR-0391), and the recording an imported
# score links to, found. The standard library only,
# below every module but core (see README.md).
add_library(ghostnote_files STATIC
  src/external_recording.cpp
  src/file_name.cpp
  src/publication.cpp)
add_library(ghostnote::files ALIAS ghostnote_files)

target_include_directories(ghostnote_files PUBLIC include)
ghostnote_target_warnings(ghostnote_files)

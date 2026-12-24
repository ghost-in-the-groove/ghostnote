# The steps of `ghostnote-cli edit`, parsed and run against a document, in a library
# of their own so that tests run them without the executable; with them, the
# names the command line takes and the nearest of them to a word (ADR-0230), and
# the compact notation that read prints and the write step reads (ADR-0231), and
# what a run of steps changed (ADR-0232), and the app's commands each step
# does (ADR-0233), and a reply cut into pages (ADR-0234), and the values read
# from words, the same for a step and a command's options, and the rows of a
# staff's lyric sheet (ADR-0480).
add_library(ghostnote_steps STATIC src/edit_steps.cpp src/names.cpp src/compact_notation.cpp
  src/app_commands.cpp src/reply_pages.cpp src/values.cpp src/replies.cpp src/json_writer.cpp
  src/lyrics_reply.cpp)
add_library(ghostnote::steps ALIAS ghostnote_steps)
target_include_directories(ghostnote_steps PUBLIC include)
target_link_libraries(ghostnote_steps PUBLIC ghostnote::core ghostnote::notation PRIVATE ghostnote::io ghostnote::files)
ghostnote_target_warnings(ghostnote_steps)

# Headless chat protocols and tools (ADR-0452).
find_package(yyjson CONFIG REQUIRED)
add_library(ghostnote_chat STATIC src/json.cpp src/tools.cpp src/acp.cpp src/mcp.cpp src/loop.cpp)
add_library(ghostnote::chat ALIAS ghostnote_chat)
target_include_directories(ghostnote_chat PUBLIC include)
target_link_libraries(ghostnote_chat PUBLIC ghostnote::steps PRIVATE yyjson::yyjson)
ghostnote_target_warnings(ghostnote_chat)
target_sources(ghostnote_chat PRIVATE src/message_context.cpp)

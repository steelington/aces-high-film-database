cmake_minimum_required(VERSION 3.21)
project(ahdb VERSION 0.3.1 LANGUAGES CXX)
add_compile_definitions(AHDB_VERSION="${PROJECT_VERSION}")

# AH Film Database (AHDB): index a player's films through the Aces High film viewer's socket, search them, and play
# the moment in the viewer. Clean-room: it talks only to the viewer's socket and never reads inside a film file.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Network Sql Concurrent Qml Quick QuickControls2)
qt_standard_project_setup(REQUIRES 6.5)

configure_file(app.rc.in ${CMAKE_CURRENT_BINARY_DIR}/app.rc @ONLY)

qt_add_executable(AHDB WIN32
    src/main.cpp
    src/viewer_link.cpp src/viewer_link.h
    src/viewer_process.cpp src/viewer_process.h
    src/event_line.cpp src/event_line.h
    src/library.cpp src/library.h
    src/indexer.cpp src/indexer.h
    src/core.cpp src/core.h
    src/http_api.cpp src/http_api.h
    src/local_api.cpp src/local_api.h
    src/deep_pass.cpp src/deep_pass.h
    src/shot_score.cpp src/shot_score.h
    src/event_match.cpp src/event_match.h src/core_events.cpp src/core_update.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/app.rc
)
qt_add_qml_module(AHDB
    URI FilmLibrary
    VERSION 1.0
    QML_FILES qml/Main.qml qml/Setup.qml qml/Go.qml qml/Strip.qml qml/Legend.qml
    RESOURCES assets/app_icon.png
)
target_link_libraries(AHDB PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Sql Qt6::Concurrent Qt6::Qml Qt6::Quick Qt6::QuickControls2)
if(WIN32)
    target_link_libraries(AHDB PRIVATE user32)
endif()

# The help (help/index.html and its pictures) goes beside the program: the Help button opens it from there.
add_custom_target(copy_help ALL COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/help $<TARGET_FILE_DIR:AHDB>/help)

# ahdb-mcp: the MCP server a player's AI starts (Claude Desktop, Claude Code); it calls the app over its private pipe.
qt_add_executable(ahdb-mcp src/mcp/mcp_main.cpp)
set_target_properties(ahdb-mcp PROPERTIES WIN32_EXECUTABLE OFF)
target_link_libraries(ahdb-mcp PRIVATE Qt6::Core Qt6::Network)

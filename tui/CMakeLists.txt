cmake_minimum_required(VERSION 3.28)

# The panel's remote control: a host program, built on its own (`just tui`), not part of the firmware build. It talks
# Protocol.hpp to the socket uc_log_printer opens for the firmware's "control" duplex channel. Its screen is RTXUI (HTML
# templates and CSS), not FTXUI.
project(psu_hmi_tui LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)

# aglio: the sibling checkout if it is there, as for the firmware; its own CMake brings glaze.
set(AGLIO_USE_ENCHANTUM OFF)
if(NOT AGLIO_ROOT)
    set(AGLIO_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../aglio)
endif()
if(EXISTS ${AGLIO_ROOT}/CMakeLists.txt)
    add_subdirectory(${AGLIO_ROOT} ${CMAKE_BINARY_DIR}/aglio)
else()
    FetchContent_Declare(
        aglio
        GIT_REPOSITORY https://github.com/dominicpoeschko/aglio.git
        GIT_TAG master)
    FetchContent_MakeAvailable(aglio)
endif()

# RTXUI v0.1.5, the newest release (jbc_solder_station_fw's and uc_log's printer's pin), always fetched into this tree's
# own _deps (never another tree's copy).
FetchContent_Declare(
    rtxui
    GIT_REPOSITORY https://github.com/ArthurSonzogni/RTXUI
    GIT_TAG v0.1.5)
FetchContent_MakeAvailable(rtxui)
# RTXUI's own sources, not ours (v0.1.5 has one library target, `rtxui`)
target_compile_options(rtxui PRIVATE -w)

add_executable(psu_hmi_tui main.cpp)
target_include_directories(psu_hmi_tui PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../src)
target_link_libraries(psu_hmi_tui PRIVATE aglio::aglio rtxui)
# Where `just log` puts the printer's unix sockets: the tui looks there for duplex.0.sock when not told otherwise.
target_compile_definitions(psu_hmi_tui PRIVATE TUI_RTT_LOG_DIR="${CMAKE_CURRENT_LIST_DIR}/../build/rtt_log")
target_compile_options(psu_hmi_tui PRIVATE -Wall -Wextra)

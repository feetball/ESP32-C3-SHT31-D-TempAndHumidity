cmake_minimum_required(VERSION 3.16.0)

# Read version from include/version.h and set PROJECT_VER so esp_app_desc.version
# is populated from the same single source-of-truth used at runtime.
file(READ "${CMAKE_SOURCE_DIR}/include/version.h" VERSION_HEADER)
string(REGEX MATCH "#define[ \t]+CURRENT_VERSION[ \t]+\"([^\"]+)\"" _VER_MATCH "${VERSION_HEADER}")
if (CMAKE_MATCH_1)
    set(PROJECT_VER "${CMAKE_MATCH_1}")
    message(STATUS "Project version set from include/version.h: ${PROJECT_VER}")
else()
    message(WARNING "include/version.h not found or malformed — PROJECT_VER not set")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ESP32-C3-SHT31-D-TempAndHumidity)

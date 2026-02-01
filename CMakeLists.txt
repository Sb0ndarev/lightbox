# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

# =============================================================================
# Subprojects (внешние зависимости)
# =============================================================================
# Раскомментировать строку ниже для подключения subprojects
#include(${CMAKE_CURRENT_LIST_DIR}/subprojects/CMakeLists.txt)

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
add_compile_definitions(APP_DEBUG)
elseif(CMAKE_BUILD_TYPE STREQUAL "Release")
add_compile_definitions(APP_RELEASE)
endif()

# Компоненты в поддиректориях components/
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/components/services"
    "${CMAKE_CURRENT_LIST_DIR}/components/hardware"
    "${CMAKE_CURRENT_LIST_DIR}/subprojects/dfw-creator-sw"
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(rfid-reader)

# UPD НЕ ПОЛУЧИЛОСЬ, НЕ РАБОТАЕТ!!!!!!!

# =============================================================================
# External Dependencies Configuration
# =============================================================================
# Управление внешними зависимостями через CMake ExternalProject.
# Каждая зависимость описана в отдельном .cmake модуле.
#
# Использование:
#   include(${CMAKE_CURRENT_LIST_DIR}/subprojects/CMakeLists.txt)
#
# Добавление новой зависимости:
#   1. Создать файл <name>.cmake в директории subprojects/
#   2. Использовать ExternalProject_Add() или FetchContent для подключения
#   3. Модуль будет автоматически загружен при конфигурации
#   4. Добавить в set(EXTRA_COMPONENT_DIRS) в корневом CMakeLists.txt путь к компоненту
# =============================================================================

include(FetchContent)
include(ExternalProject)

# -----------------------------------------------------------------------------
# Options
# -----------------------------------------------------------------------------
option(FETCH_DEPENDENCIES "Fetch and build external dependencies" ON)
option(DEPENDENCIES_OFFLINE "Use only already downloaded dependencies" OFF)

# -----------------------------------------------------------------------------
# Paths
# -----------------------------------------------------------------------------
set(DEPS_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}" CACHE PATH "Dependencies source directory")
set(DEPS_BINARY_DIR "${CMAKE_BINARY_DIR}/external" CACHE PATH "Dependencies build directory")

# -----------------------------------------------------------------------------
# Auto-include all dependency modules (*.cmake)
# -----------------------------------------------------------------------------
file(GLOB _dependency_modules "${DEPS_SOURCE_DIR}/*.cmake")

foreach(_module IN LISTS _dependency_modules)
    get_filename_component(_module_name ${_module} NAME)
    message(STATUS "[Dependencies] Loading module: ${_module_name}")
    include(${_module})
endforeach()

unset(_dependency_modules)
unset(_module)
unset(_module_name)

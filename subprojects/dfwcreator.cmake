# UPD НЕ ПОЛУЧИЛОСЬ, НЕ РАБОТАЕТ!!!!!!!


# =============================================================================
# dfwcreator - DFW Creator Software
# =============================================================================
# External project module for DFW Creator
#
# Repository: git@192.168.1.168:rd/dfw-creator-sw.git
# Version:    v0.4.3
# =============================================================================

set(DFWCREATOR_GIT_REPOSITORY "git@192.168.1.168:rd/dfw-creator-sw.git")
set(DFWCREATOR_GIT_TAG "v0.4.3")

# -----------------------------------------------------------------------------
# Paths
# -----------------------------------------------------------------------------
set(DFWCREATOR_SOURCE_DIR "${DEPS_SOURCE_DIR}/dfwcreator"
    CACHE PATH "dfwcreator source directory")
set(DFWCREATOR_BINARY_DIR "${DEPS_BINARY_DIR}/dfwcreator"
    CACHE PATH "dfwcreator build directory")

# -----------------------------------------------------------------------------
# ExternalProject definition
# -----------------------------------------------------------------------------
if(FETCH_DEPENDENCIES)
    ExternalProject_Add(dfwcreator
        GIT_REPOSITORY      ${DFWCREATOR_GIT_REPOSITORY}
        GIT_TAG             ${DFWCREATOR_GIT_TAG}
        GIT_SHALLOW         ON
        SOURCE_DIR          ${DFWCREATOR_SOURCE_DIR}
        CONFIGURE_COMMAND   ""
        BUILD_COMMAND       make
        BUILD_IN_SOURCE     ON
        INSTALL_COMMAND     ""
        UPDATE_DISCONNECTED ${DEPENDENCIES_OFFLINE}
    )

    # -------------------------------------------------------------------------
    # Imported targets (uncomment if needed)
    # -------------------------------------------------------------------------
    # add_library(dfwcreator::lib STATIC IMPORTED GLOBAL)
    # set_target_properties(dfwcreator::lib PROPERTIES
    #     IMPORTED_LOCATION "${DFWCREATOR_SOURCE_DIR}/build/libdfwcreator.a"
    #     INTERFACE_INCLUDE_DIRECTORIES "${DFWCREATOR_SOURCE_DIR}/include"
    # )
    # add_dependencies(dfwcreator::lib dfwcreator)
endif()

message(STATUS "[Dependencies] dfwcreator: ${DFWCREATOR_SOURCE_DIR} @ ${DFWCREATOR_GIT_TAG}")

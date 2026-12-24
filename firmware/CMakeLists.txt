cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Choose the badge with -DBADGE=<name in config.yaml>, e.g. idf.py -B build-kitchen -DBADGE=kitchen build
# Its places, buttons and Wi-Fi come from config.yaml, which is private and lives outside the repo.
if(NOT BADGE)
    message(FATAL_ERROR "Say which badge to build: -DBADGE=<name>. ./badge-config check lists them.")
endif()
get_filename_component(REPO ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)
set(BADGE_FILES ${CMAKE_BINARY_DIR}/badge)
idf_build_get_property(python PYTHON)
execute_process(COMMAND ${python} ${REPO}/badge-config firmware ${BADGE} ${BADGE_FILES}
                RESULT_VARIABLE failed OUTPUT_VARIABLE summary ERROR_VARIABLE problem)
if(failed)
    message(FATAL_ERROR "${problem}")
endif()
message(STATUS "Building ${summary}")
# Run this again when any of these change.
execute_process(COMMAND ${python} ${REPO}/badge-config path OUTPUT_VARIABLE config OUTPUT_STRIP_TRAILING_WHITESPACE)
file(GLOB source_files ${REPO}/relay/sources/*.py)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${config} ${REPO}/tools/badge_config.py ${source_files})

project(billboard_weather_standalone)

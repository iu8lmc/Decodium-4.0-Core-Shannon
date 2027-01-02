cmake_minimum_required(VERSION 3.20)
project(DecodiumRadeStreamProbe LANGUAGES C CXX)

set(RADE_C_SOURCE_DIR "" CACHE PATH "Path to the RADE C source checkout")
set(RADE_INCLUDE_DIR "" CACHE PATH "Path to the directory containing rade_api.h and rade_speech.h")
set(RADE_LIBRARY "" CACHE FILEPATH "Path to a built RADE shared library")
if(RADE_C_SOURCE_DIR AND EXISTS "${RADE_C_SOURCE_DIR}/src/rade_api.h")
    # This separate offline lab is not linked into Decodium and cannot open
    # CAT/PTT or change the live audio pipeline.
    add_subdirectory("${RADE_C_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/rade-c")
    set(DECODIUM_RADE_TARGET rade)
elseif(RADE_INCLUDE_DIR AND EXISTS "${RADE_INCLUDE_DIR}/rade_api.h" AND EXISTS "${RADE_INCLUDE_DIR}/rade_speech.h" AND EXISTS "${RADE_LIBRARY}")
    add_library(decodium_rade_external UNKNOWN IMPORTED)
    set_target_properties(decodium_rade_external PROPERTIES
        IMPORTED_LOCATION "${RADE_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${RADE_INCLUDE_DIR}")
    set(DECODIUM_RADE_TARGET decodium_rade_external)
else()
    message(FATAL_ERROR "Set RADE_C_SOURCE_DIR, or set both RADE_INCLUDE_DIR and RADE_LIBRARY")
endif()

add_executable(decodium_rade_stream_probe rade_stream_probe.cpp)
target_link_libraries(decodium_rade_stream_probe PRIVATE ${DECODIUM_RADE_TARGET})
target_compile_features(decodium_rade_stream_probe PRIVATE cxx_std_17)
if(RADE_LIBRARY)
    get_filename_component(RADE_LIBRARY_DIR "${RADE_LIBRARY}" DIRECTORY)
    set_target_properties(decodium_rade_stream_probe PROPERTIES BUILD_RPATH "${RADE_LIBRARY_DIR}")
endif()

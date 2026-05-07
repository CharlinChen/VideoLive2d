cmake_minimum_required(VERSION 3.16)
project(chroma_player VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Options
option(BUILD_TESTS "Build tests" ON)
option(BUILD_PYTHON "Build Python bindings" ON)

# Find FFmpeg components
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(AVFORMAT libavformat)
    pkg_check_modules(AVCODEC libavcodec)
    pkg_check_modules(AVUTIL libavutil)
    pkg_check_modules(SWSCALE libswscale)
    pkg_check_modules(SWRESAMPLE libswresample)
endif()

# If pkg-config didn't find FFmpeg, try manual paths
if(NOT AVFORMAT_FOUND)
    find_path(AVFORMAT_INCLUDE_DIRS libavformat/avformat.h
        PATHS ${FFMPEG_ROOT}/include $ENV{FFMPEG_ROOT}/include)
    find_library(AVFORMAT_LIBRARIES avformat
        PATHS ${FFMPEG_ROOT}/lib $ENV{FFMPEG_ROOT}/lib)
    find_path(AVCODEC_INCLUDE_DIRS libavcodec/avcodec.h
        PATHS ${FFMPEG_ROOT}/include $ENV{FFMPEG_ROOT}/include)
    find_library(AVCODEC_LIBRARIES avcodec
        PATHS ${FFMPEG_ROOT}/lib $ENV{FFMPEG_ROOT}/lib)
    find_path(AVUTIL_INCLUDE_DIRS libavutil/avutil.h
        PATHS ${FFMPEG_ROOT}/include $ENV{FFMPEG_ROOT}/include)
    find_library(AVUTIL_LIBRARIES avutil
        PATHS ${FFMPEG_ROOT}/lib $ENV{FFMPEG_ROOT}/lib)
    find_path(SWSCALE_INCLUDE_DIRS libswscale/swscale.h
        PATHS ${FFMPEG_ROOT}/include $ENV{FFMPEG_ROOT}/include)
    find_library(SWSCALE_LIBRARIES swscale
        PATHS ${FFMPEG_ROOT}/lib $ENV{FFMPEG_ROOT}/lib)
    find_path(SWRESAMPLE_INCLUDE_DIRS libswresample/swresample.h
        PATHS ${FFMPEG_ROOT}/include $ENV{FFMPEG_ROOT}/include)
    find_library(SWRESAMPLE_LIBRARIES swresample
        PATHS ${FFMPEG_ROOT}/lib $ENV{FFMPEG_ROOT}/lib)
endif()

# nlohmann/json (local single-header copy)
add_library(nlohmann_json INTERFACE)
add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)
target_include_directories(nlohmann_json INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

# Core library
add_library(chroma_player_core STATIC
    src/config_manager.cpp
    src/chroma_key_renderer.cpp
    src/playback_schedule.cpp
    src/video_decoder.cpp
    src/audio_decoder.cpp
    src/audio_player.cpp
    src/layered_window.cpp
    src/playback_controller.cpp
    src/frame_queue.cpp
    src/decode_worker.cpp
    src/preload_worker.cpp
)

target_include_directories(chroma_player_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# Add FFmpeg include dirs if found
if(AVFORMAT_INCLUDE_DIRS)
    target_include_directories(chroma_player_core PUBLIC
        ${AVFORMAT_INCLUDE_DIRS}
        ${AVCODEC_INCLUDE_DIRS}
        ${AVUTIL_INCLUDE_DIRS}
        ${SWSCALE_INCLUDE_DIRS}
        ${SWRESAMPLE_INCLUDE_DIRS}
    )
endif()

target_link_libraries(chroma_player_core PUBLIC
    nlohmann_json::nlohmann_json
)

# Link FFmpeg if found
if(AVFORMAT_LIBRARIES)
    target_link_libraries(chroma_player_core PUBLIC
        ${AVFORMAT_LIBRARIES}
        ${AVCODEC_LIBRARIES}
        ${AVUTIL_LIBRARIES}
        ${SWSCALE_LIBRARIES}
        ${SWRESAMPLE_LIBRARIES}
    )
endif()

# Windows-specific linking
if(WIN32)
    target_link_libraries(chroma_player_core PUBLIC
        user32 gdi32 ole32 oleaut32 winmm uuid msimg32
    )
endif()

# Main executable
add_executable(chroma_player src/main.cpp)
target_link_libraries(chroma_player PRIVATE chroma_player_core)

# Python bindings
if(BUILD_PYTHON)
    find_package(pybind11 QUIET)
    if(pybind11_FOUND)
        pybind11_add_module(chroma_player_py python/python_interface.cpp)
        target_link_libraries(chroma_player_py PRIVATE chroma_player_core)
        set_target_properties(chroma_player_py PROPERTIES
            OUTPUT_NAME "chroma_player"
        )
    else()
        message(WARNING "pybind11 not found, skipping Python bindings")
    endif()
endif()

# Tests
if(BUILD_TESTS)
    enable_testing()

    find_package(GTest QUIET)
    if(NOT GTest_FOUND)
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        add_subdirectory(third_party/googletest)
    endif()

    # Rapidcheck
    find_package(rapidcheck QUIET)
    if(NOT rapidcheck_FOUND)
        set(RC_ENABLE_GTEST ON CACHE BOOL "Build Google Test integration for rapidcheck" FORCE)
        add_subdirectory(third_party/rapidcheck)
    endif()

    add_executable(chroma_player_tests
        tests/test_chroma_key.cpp
        tests/test_playback_schedule.cpp
        tests/test_config.cpp
        tests/test_aspect_ratio.cpp
        tests/test_frame_queue.cpp
    )

    target_link_libraries(chroma_player_tests PRIVATE
        chroma_player_core
        GTest::gtest_main
        rapidcheck
        rapidcheck_gtest
    )

    include(GoogleTest)
    gtest_discover_tests(chroma_player_tests
        DISCOVERY_MODE PRE_TEST
    )
endif()

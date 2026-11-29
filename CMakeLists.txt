cmake_minimum_required(VERSION 3.18)
project(capiodata VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(BUILD_CLI "Build standalone capiodata CLI tool" ON)
option(BUILD_OBS_PLUGIN "Build OBS Studio source plugin" ON)
option(ENABLE_FFMPEG "Enable FFmpeg MPEG-2 decoding for GV-MC/TZ" ON)

find_package(PkgConfig QUIET)

# --- libusb-1.0 ---
if(PkgConfig_FOUND)
    pkg_check_modules(LIBUSB IMPORTED_TARGET libusb-1.0)
endif()

# --- FFmpeg (optional, used to decode GV-MC/TZ MPEG-2 stream to raw frames) ---
set(HAVE_FFMPEG OFF)
if(ENABLE_FFMPEG AND PkgConfig_FOUND)
    pkg_check_modules(AVFORMAT IMPORTED_TARGET libavformat)
    pkg_check_modules(AVCODEC IMPORTED_TARGET libavcodec)
    pkg_check_modules(AVUTIL IMPORTED_TARGET libavutil)
    pkg_check_modules(SWSCALE IMPORTED_TARGET libswscale)
    pkg_check_modules(SWRESAMPLE IMPORTED_TARGET libswresample)
    if(AVFORMAT_FOUND AND AVCODEC_FOUND AND AVUTIL_FOUND AND SWSCALE_FOUND AND SWRESAMPLE_FOUND)
        set(HAVE_FFMPEG ON)
    endif()
endif()

# --- Core library (libcapiodata) ---
set(CORE_SOURCES
    core/capiodata.c
    core/usb_libusb.c
    core/gvusb2.c
    core/gvmctz.c
    core/mpeg2_decode.c
)
if(WIN32)
    list(APPEND CORE_SOURCES core/usb_winusb.c)
endif()

add_library(capiodata STATIC ${CORE_SOURCES})
set_target_properties(capiodata PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(capiodata
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/core/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/core
)

if(LIBUSB_FOUND)
    target_link_libraries(capiodata PUBLIC PkgConfig::LIBUSB)
elseif(WIN32)
    # Windows builds without pkg-config can pass -DLIBUSB_INCLUDE_DIR=... -DLIBUSB_LIBRARY=...
    if(DEFINED LIBUSB_INCLUDE_DIR)
        target_include_directories(capiodata PRIVATE ${LIBUSB_INCLUDE_DIR})
    endif()
    if(DEFINED LIBUSB_LIBRARY)
        target_link_libraries(capiodata PUBLIC ${LIBUSB_LIBRARY})
    endif()
else()
    message(WARNING "libusb-1.0 development headers not found (install libusb-1.0-0-dev)")
endif()

if(WIN32)
    target_link_libraries(capiodata PUBLIC winusb setupapi)
endif()

if(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(capiodata PUBLIC Threads::Threads)
endif()

if(HAVE_FFMPEG)
    target_compile_definitions(capiodata PRIVATE CAPIODATA_HAVE_FFMPEG=1)
    target_link_libraries(capiodata PUBLIC
        PkgConfig::AVFORMAT PkgConfig::AVCODEC PkgConfig::AVUTIL
        PkgConfig::SWSCALE PkgConfig::SWRESAMPLE)
endif()

# --- CLI ---
if(BUILD_CLI)
    add_executable(capiodata-cli cli/main.c)
    target_link_libraries(capiodata-cli PRIVATE capiodata)
endif()

# --- OBS Studio Plugin ---
if(BUILD_OBS_PLUGIN)
    find_package(libobs QUIET)
    if(NOT libobs_FOUND AND PkgConfig_FOUND)
        pkg_check_modules(LIBOBS IMPORTED_TARGET libobs)
    endif()
    if(libobs_FOUND OR LIBOBS_FOUND)
        add_library(capiodata-obs MODULE obs-plugin/plugin-main.c)
        target_link_libraries(capiodata-obs PRIVATE capiodata)
        if(libobs_FOUND)
            target_link_libraries(capiodata-obs PRIVATE OBS::libobs)
        else()
            target_link_libraries(capiodata-obs PRIVATE PkgConfig::LIBOBS)
        endif()
        set_target_properties(capiodata-obs PROPERTIES PREFIX "")
    else()
        message(STATUS "libobs not found; skipping OBS plugin target (pass -Dlibobs_DIR=... or install libobs-dev)")
    endif()
endif()

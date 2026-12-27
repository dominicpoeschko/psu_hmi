cmake_minimum_required(VERSION 3.28)

# Kvasir_SDK: KVASIR_ROOT (variable or environment), else the checkout next to this repository, else fetched; the chip
# package and kvasir_devices the same way (kvasir_locate: Kvasir_SDK cmake/kvasir_locate.cmake)
if(NOT KVASIR_ROOT AND DEFINED ENV{KVASIR_ROOT})
    set(KVASIR_ROOT "$ENV{KVASIR_ROOT}")
endif()
if(NOT KVASIR_ROOT AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/../Kvasir_SDK/cmake/kvasir_locate.cmake")
    get_filename_component(KVASIR_ROOT "${CMAKE_CURRENT_LIST_DIR}/../Kvasir_SDK" ABSOLUTE)
elseif(NOT KVASIR_ROOT)
    include(FetchContent)
    FetchContent_Declare(
        kvasir_sdk
        GIT_REPOSITORY https://github.com/kvasir-io/Kvasir_SDK.git
        GIT_TAG master
        GIT_SHALLOW TRUE
        GIT_SUBMODULES "" SOURCE_SUBDIR fetch-only)
    FetchContent_MakeAvailable(kvasir_sdk)
    set(KVASIR_ROOT "${kvasir_sdk_SOURCE_DIR}")
endif()
include("${KVASIR_ROOT}/cmake/kvasir_locate.cmake")
kvasir_locate(USE_ENVIRONMENT SDK_SUBMODULES ALL CHIP chip_atsamc21 DEVICES)

# The 48-pin part: the board uses PORTB (encoders, piezo, the debug UART's pins). chip_atsamc21's default is the 32-pin
# ATSAMC21E17A.
set(KVASIR_ATSAMC21_MPU ATSAMC21G17A)

include(${KVASIR_ROOT}/cmake/kvasir.cmake)

project(
    "psu_hmi"
    VERSION 0.2.0
    DESCRIPTION "The PSU front panel: three RGB rotary encoders and five RGB buttons on a PCA9956B, ATSAMC21G17A")

include(${KVASIR_ROOT}/cmake/util.cmake)

kvasir_executable_variants(
    ""
    SOURCES
    src/main.cpp
    LIBRARIES
    kvasir::devices
    OPTIMIZATION
    size
    # the image CRC descriptor: the firmware checks its own flash (ApplicationConfig.hpp ImageCheck); a corrupt image is
    # a panic in the field variants, a log line in the bench ones
    IMAGE_CRC)
foreach(_variant release release_log)
    target_compile_definitions(${_variant} PRIVATE PSU_HMI_IMAGE_PANIC=1)
endforeach()

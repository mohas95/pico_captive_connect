# ====================================================================================
# pico_captive_connect — Wi-Fi provisioning (captive portal) + MQTT for Pico W / Pico 2 W
#
# Use as a library:
#     add_subdirectory(path/to/pico_captive_connect)
#     target_link_libraries(my_app pico_captive_connect)
#
# Built as a standalone example when this directory is the top-level project.
# ====================================================================================

cmake_minimum_required(VERSION 3.13)

set(PICO_CAPTIVE_CONNECT_VERSION 0.2.0)

# ------------------------------------------------------------------------------------
# Top-level only: bring in the Pico SDK. When used via add_subdirectory(), the parent
# project has already done this and must not be re-initialised.
# ------------------------------------------------------------------------------------
if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(CMAKE_C_STANDARD 11)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

    if (NOT DEFINED PICO_SDK_PATH AND NOT DEFINED ENV{PICO_SDK_PATH})
        set(PICO_SDK_FETCH_FROM_GIT ON)
    endif()
    set(PICOTOOL_FETCH_FROM_GIT_PATH "${CMAKE_SOURCE_DIR}/.pico-deps" CACHE PATH "Shared picotool path")

    if (NOT PICO_BOARD)
        set(PICO_BOARD pico2_w CACHE STRING "Board type")
    endif()

    include(pico_sdk_import.cmake)
    project(pico_captive_connect VERSION ${PICO_CAPTIVE_CONNECT_VERSION} LANGUAGES C CXX ASM)
    pico_sdk_init()
    set(PCC_TOP_LEVEL ON)
endif()

option(PICO_CAPTIVE_CONNECT_DEFAULT_LWIPOPTS
    "Use the lwipopts.h shipped with pico_captive_connect. Turn OFF if your project provides its own."
    ON)

# ------------------------------------------------------------------------------------
# Library (INTERFACE, like the Pico SDK's own libraries, so it is compiled with the
# same lwIP configuration and flags as the application that links it)
# ------------------------------------------------------------------------------------
add_library(pico_captive_connect INTERFACE)

target_sources(pico_captive_connect INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/src/pico_captive_connect.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/creds_store.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/http_server.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/pcc_util.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/http_portal.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/sta_portal.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/dns_hijack.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/dhcpserver.c
)

# All headers live in include/. Your code only needs pico_captive_connect.h;
# the others are internal to the library.
target_include_directories(pico_captive_connect INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/include
)

if (PICO_CAPTIVE_CONNECT_DEFAULT_LWIPOPTS)
    target_include_directories(pico_captive_connect INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/config
    )
endif()

# The library uses the thread-safe background lwIP mode. Do not also link
# pico_cyw43_arch_lwip_poll or pico_cyw43_arch_lwip_sys_freertos in your app.
target_link_libraries(pico_captive_connect INTERFACE
    pico_stdlib
    pico_cyw43_arch_lwip_threadsafe_background
    pico_lwip_mqtt
    pico_unique_id
    pico_flash
    hardware_flash
    hardware_watchdog
)

# ------------------------------------------------------------------------------------
# Standalone example
# ------------------------------------------------------------------------------------
if (PCC_TOP_LEVEL)
    add_executable(pico_captive_connect_standalone
        src/main.cpp
    )

    target_link_libraries(pico_captive_connect_standalone pico_captive_connect pico_rand)

    pico_set_program_name(pico_captive_connect_standalone "pico_captive_connect_standalone")
    pico_set_program_version(pico_captive_connect_standalone "${PICO_CAPTIVE_CONNECT_VERSION}")

    pico_enable_stdio_uart(pico_captive_connect_standalone 0)
    pico_enable_stdio_usb(pico_captive_connect_standalone 1)

    pico_add_extra_outputs(pico_captive_connect_standalone)
endif()

# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2024 - present Mikael Sundell
# https://github.com/mikaelsundell/stageviz

option(STAGEVIZ_BUILD_HDPRMAN "Build the RenderMan delegate when a compatible SDK is available" ON)
set(RENDERMAN_LOCATION "" CACHE PATH "Optional RenderMan Pro Server SDK location")
set(OPENUSD_SOURCE_DIR "" CACHE PATH "Optional OpenUSD 25.11 source tree supplying the RenderMan plugin")
include("${CMAKE_CURRENT_LIST_DIR}/FindRenderMan.cmake")

function(stageviz_add_hdprman application)
    if(NOT STAGEVIZ_BUILD_HDPRMAN)
        set(reason "disabled by STAGEVIZ_BUILD_HDPRMAN")
    elseif(APPLE)
        set(reason "macOS build integration is a placeholder")
    elseif(NOT WIN32)
        set(reason "build integration on this platform is a placeholder")
    elseif(NOT MSVC OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
        set(reason "requires x64 MSVC")
    endif()

    if(NOT reason)
        get_filename_component(usd_prefix "${OpenUSD_INCLUDE_DIR}" DIRECTORY)
        set(usd_source "${OPENUSD_SOURCE_DIR}")
        if(NOT usd_source)
            set(usd_source "$ENV{OPENUSD_SOURCE_DIR}")
        endif()
        if(NOT usd_source)
            set(usd_source "${usd_prefix}/src/openusd/OpenUSD-25.11")
        endif()
        get_filename_component(usd_source "${usd_source}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
        set(delegate_source "${usd_source}/third_party/renderman-27/plugin/hdPrman")
        if(NOT EXISTS "${usd_prefix}/cmake/pxrTargets-release.cmake")
            set(reason "requires the x64 Release OpenUSD 25.11 install")
        elseif(NOT EXISTS "${delegate_source}/framebuffer.cpp")
            set(reason "OpenUSD 25.11 RenderMan delegate sources not found at ${delegate_source}, set OPENUSD_SOURCE_DIR")
        endif()
    endif()

    if(NOT reason)
        stageviz_find_renderman_sdk(sdk sdk_version)
        if(NOT sdk)
            set(reason "RenderMan Pro Server 28.0 or 27.3 SDK was not found")
        endif()
    endif()

    if(reason)
        message(STATUS "hdPrman: ${reason}")
        add_custom_target(stageviz_hdprman COMMAND "${CMAKE_COMMAND}" -E echo "hdPrman: ${reason}" VERBATIM)
        return()
    endif()

    message(STATUS "hdPrman: RenderMan ${sdk_version} SDK at ${sdk} (Release and RelWithDebInfo)")
    message(STATUS "hdPrman: OpenUSD delegate sources at ${delegate_source}")
    add_custom_target(stageviz_hdprman
        COMMAND "${CMAKE_COMMAND}"
            "-Dconfiguration=$<CONFIG>"
            "-Dbuild_dir=${CMAKE_BINARY_DIR}/prman/${sdk_version}$<$<CONFIG:RelWithDebInfo>:/symbols>"
            "-Dplugin_dir=$<TARGET_FILE_DIR:${application}>/plugin/usd/hdprman"
            "-Dgenerator=${CMAKE_GENERATOR}"
            "-Dplatform=${CMAKE_GENERATOR_PLATFORM}"
            "-Dtoolset=${CMAKE_GENERATOR_TOOLSET}"
            "-Dinstance=${CMAKE_GENERATOR_INSTANCE}"
            "-Dusd_prefix=${usd_prefix}"
            "-Dusd_source=${usd_source}"
            "-Drenderman_sdk=${sdk}"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/BuildHdPrman.cmake"
        COMMENT "Building and staging the RenderMan Hydra delegate"
        VERBATIM
        USES_TERMINAL)
    add_dependencies(${application} stageviz_hdprman)

    if(CMAKE_GENERATOR MATCHES "^Visual Studio ")
        set_property(TARGET ${application} APPEND_STRING PROPERTY VS_DEBUGGER_ENVIRONMENT
            "$<$<CONFIG:Release,RelWithDebInfo>:\nRMANTREE=${sdk}\nRMAN_SHADERPATH=${sdk}/lib/shaders;$<TARGET_FILE_DIR:${application}>/plugin/usd/hdprman/resources/shaders;$(RMAN_SHADERPATH)>")
    endif()
endfunction()

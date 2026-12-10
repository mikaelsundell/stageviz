# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2024 - present Mikael Sundell
# https://github.com/mikaelsundell/stageviz

cmake_minimum_required(VERSION 3.24)

if(NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    include("${CMAKE_CURRENT_LIST_DIR}/cmake/HdPrman.cmake")
    stageviz_add_hdprman(${PROJECT_NAME})
    return()
endif()

project(StagevizHdPrman LANGUAGES CXX)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "This project requires 64-bit Windows and MSVC.")
endif()

get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(multi_config)
    set(CMAKE_CONFIGURATION_TYPES Release)
elseif(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build configuration" FORCE)
elseif(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
    message(FATAL_ERROR "Use a Release configuration with the Release OpenUSD prefix.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "Plugin install directory" FORCE)
endif()

get_filename_component(default_usd_root
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../3rdparty/build/win/x64.release" ABSOLUTE)
set(OPENUSD_ROOT "${default_usd_root}" CACHE PATH "Installed OpenUSD 25.11 Release prefix")
set(OPENUSD_SOURCE_DIR "${OPENUSD_ROOT}/src/openusd/OpenUSD-25.11"
    CACHE PATH "OpenUSD 25.11 source tree supplying the RenderMan plugin")
set(RENDERMAN_LOCATION "$ENV{RMANTREE}" CACHE PATH "RenderMan Pro Server 27.3 installation")

foreach(input_root IN ITEMS OPENUSD_ROOT OPENUSD_SOURCE_DIR RENDERMAN_LOCATION)
    if(NOT IS_DIRECTORY "${${input_root}}")
        message(FATAL_ERROR "Set ${input_root} to an existing directory.")
    endif()
    file(REAL_PATH "${${input_root}}" ${input_root})
    foreach(output_root IN ITEMS CMAKE_BINARY_DIR CMAKE_INSTALL_PREFIX)
        if(EXISTS "${${output_root}}")
            file(REAL_PATH "${${output_root}}" normalized_output)
        else()
            cmake_path(ABSOLUTE_PATH ${output_root} NORMALIZE OUTPUT_VARIABLE normalized_output)
        endif()
        cmake_path(IS_PREFIX ${input_root} "${normalized_output}" NORMALIZE inside_dependency)
        if(inside_dependency)
            message(FATAL_ERROR "${output_root} must be outside ${input_root}.")
        endif()
    endforeach()
endforeach()

list(PREPEND CMAKE_PREFIX_PATH "${OPENUSD_ROOT}")
find_package(OpenGL REQUIRED)
set(pxr_DIR "${OPENUSD_ROOT}")
find_package(pxr CONFIG REQUIRED NO_DEFAULT_PATH)
if(NOT PXR_VERSION EQUAL 2511 OR NOT TARGET hd OR NOT TARGET hdMtlx)
    message(FATAL_ERROR "Use the shared OpenUSD 25.11 Release build with Hydra and MaterialX.")
endif()
get_target_property(hydra_library_type hd TYPE)
if(NOT hydra_library_type STREQUAL "SHARED_LIBRARY")
    message(FATAL_ERROR "The installed OpenUSD Hydra library must be shared.")
endif()

list(PREPEND CMAKE_MODULE_PATH "${OPENUSD_SOURCE_DIR}/cmake/modules")
find_package(Renderman REQUIRED MODULE)
if(NOT RENDERMAN_VERSION STREQUAL "27.3" OR NOT EXISTS "${RENDERMAN_BINARY_DIR}/oslc.exe")
    message(FATAL_ERROR "Use the RenderMan 27.3 SDK with its OSL compiler.")
endif()

set(plugin_source "${OPENUSD_SOURCE_DIR}/third_party/renderman-27/plugin")
if(NOT EXISTS "${plugin_source}/hdPrman/framebuffer.cpp")
    message(FATAL_ERROR "OPENUSD_SOURCE_DIR must contain the OpenUSD 25.11 RenderMan 27 sources.")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/cmake/PrmanPlugin.cmake")
set(PXR_ENABLE_MATERIALX_SUPPORT ON)
set(PXR_ENABLE_OPENVDB_SUPPORT OFF)
set(PXR_ENABLE_OSL_SUPPORT OFF)
foreach(plugin IN ITEMS rmanArgsParser rmanDiscovery hdPrman hdPrmanLoader
        hdPrmanXpuLoader rtx_hioImage rmanOslParser rmanUsdValidators)
    add_subdirectory("${plugin_source}/${plugin}" "${plugin}")
endforeach()

# The upstream shader targets use PROJECT_SOURCE_DIR to locate the USD shaders.
set(PROJECT_SOURCE_DIR "${OPENUSD_SOURCE_DIR}")
add_subdirectory("${plugin_source}/../shaders" shaders)

file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/plugInfo.json"
    CONTENT "{ \"Includes\": [\"*/resources/\"] }\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/plugInfo.json" DESTINATION plugin/usd)
install(DIRECTORY "${RENDERMAN_LOCATION}/lib/usd_plugins/usdRiPxr/Resources/"
    DESTINATION plugin/usd/usdRiPxr/resources
    FILES_MATCHING PATTERN "plugInfo.json" PATTERN "*.usda")

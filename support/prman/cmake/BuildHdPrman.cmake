# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2024 - present Mikael Sundell
# https://github.com/mikaelsundell/stageviz

cmake_minimum_required(VERSION 3.27)

if(NOT configuration STREQUAL "Release")
    message(STATUS "hdPrman uses the Release OpenUSD build and is only built for Release.")
    return()
endif()

set(generator_args -G "${generator}")
if(platform)
    list(APPEND generator_args -A "${platform}")
endif()
if(toolset)
    list(APPEND generator_args -T "${toolset}")
endif()
if(instance)
    list(APPEND generator_args "-DCMAKE_GENERATOR_INSTANCE=${instance}")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}/.." -B "${build_dir}" ${generator_args}
    "-DOPENUSD_ROOT=${usd_prefix}"
    "-DOPENUSD_SOURCE_DIR=${usd_source}"
    "-DRENDERMAN_LOCATION=${renderman_sdk}"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${build_dir}" --config Release --parallel
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${build_dir}" --config Release
    --prefix "${build_dir}/install"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
    "${build_dir}/install/plugin/usd" "${plugin_dir}"
    COMMAND_ERROR_IS_FATAL ANY)

# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2024 - present Mikael Sundell
# https://github.com/mikaelsundell/stageviz

cmake_minimum_required(VERSION 3.27)

set(project_name "stageviz")
set(project_output_name "Stageviz")

project(${project_name})

if(MSVC)
    # USD-heavy translation units can exceed the standard COFF section limit.
    add_compile_options(/bigobj)
endif()

# options
# DEPLOY_BUILD must be set explicitly by the build script for packaged builds.
# Local development builds should keep this OFF and reuse the discovered runtime paths.
option(DEPLOY_BUILD "Use deployed app bundle runtime paths" OFF)
option(STAGEVIZ_RELEASE_DEBUG "Build debuggable Windows binaries against Release dependencies" OFF)
if(STAGEVIZ_RELEASE_DEBUG)
    if(NOT WIN32 OR NOT MSVC)
        message(FATAL_ERROR "STAGEVIZ_RELEASE_DEBUG requires Windows and MSVC.")
    endif()
    get_property(stageviz_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(stageviz_multi_config)
        set(CMAKE_CONFIGURATION_TYPES RelWithDebInfo)
    elseif(NOT CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
        message(FATAL_ERROR "STAGEVIZ_RELEASE_DEBUG requires CMAKE_BUILD_TYPE=RelWithDebInfo.")
    endif()
    set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
    # Keep configuration-independent imports such as the Windows OpenGL library available.
    set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO "Release;")
    add_compile_options($<$<CONFIG:RelWithDebInfo>:/Od> $<$<CONFIG:RelWithDebInfo>:/Ob0>)
    add_link_options($<$<CONFIG:RelWithDebInfo>:/DEBUG:FULL>)
endif()

# packages
set(qt6_modules Core Concurrent Gui Network OpenGLWidgets Widgets)
find_package(Qt6 COMPONENTS ${qt6_modules} CONFIG REQUIRED)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(OpenUSD REQUIRED)
if(STAGEVIZ_RELEASE_DEBUG)
    get_filename_component(stageviz_usd_prefix "${OpenUSD_INCLUDE_DIR}" DIRECTORY)
    if(NOT EXISTS "${stageviz_usd_prefix}/cmake/pxrTargets-release.cmake")
        message(FATAL_ERROR "release-debug requires the Release OpenUSD install.")
    endif()
endif()
find_package(MaterialX CONFIG REQUIRED)
find_package(OpenImageIO CONFIG REQUIRED)
find_package(OpenColorIO 2.4 CONFIG REQUIRED)
find_package(TBB CONFIG REQUIRED)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
include(python)
include(boost)

if(WIN32)
    set(Python3_FIND_ABI OFF ANY ANY)
    find_package(Python3 COMPONENTS Interpreter Development.Embed REQUIRED)
    find_python_runtime(python)
    find_boost_python(boost_python)
else()
    find_package(Python3 COMPONENTS Interpreter Development REQUIRED)
endif()

function(find_python_package_root out_python_dir out_package_dir prefix package_name module_glob)
    set(found_python_dir "")
    set(found_package_dir "")

    # preserve the existing mac/Linux search locations and add the Windows
    # layout used by this 3rdparty build, e.g.:
    #   <prefix>/python/MaterialX/PyMaterialXCore*.pyd
    set(candidates
        "${prefix}/${package_name}"
        "${prefix}/python/${package_name}"
        "${prefix}/Python/${package_name}"
        "${prefix}/site-packages/${package_name}"
        "${prefix}/lib/site-packages/${package_name}"
        "${prefix}/Lib/site-packages/${package_name}"
        "${prefix}/lib/python${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}/site-packages/${package_name}"
        "${prefix}/Lib/python${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}/site-packages/${package_name}"
        "${prefix}/python${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}/site-packages/${package_name}"
        "${prefix}/Python${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}/site-packages/${package_name}"
    )

    message(STATUS "Searching Python runtime for ${package_name} under: ${prefix}")

    foreach(candidate IN LISTS candidates)
        message(STATUS "  checking: ${candidate}")

        file(GLOB found_modules
            "${candidate}/${module_glob}.so"
            "${candidate}/${module_glob}.pyd"
            "${candidate}/${module_glob}.dll"
        )

        if(found_modules)
            list(GET found_modules 0 first_match)
            message(STATUS "  found ${package_name} module: ${first_match}")

            set(found_package_dir "${candidate}")
            get_filename_component(found_python_dir "${candidate}" DIRECTORY)
            break()
        endif()
    endforeach()

    set(${out_python_dir} "${found_python_dir}" PARENT_SCOPE)
    set(${out_package_dir} "${found_package_dir}" PARENT_SCOPE)
endfunction()

function(require_python_package_root python_dir_var package_name prefix)
    if(NOT DEFINED ${python_dir_var} OR "${${python_dir_var}}" STREQUAL "")
        message(FATAL_ERROR "Failed to locate ${package_name} Python runtime under ${prefix}")
    endif()
endfunction()

function(append_existing_paths out_var)
    set(result "${${out_var}}")
    foreach(path IN LISTS ARGN)
        if(EXISTS "${path}")
            list(APPEND result "${path}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES result)
    set(${out_var} "${result}" PARENT_SCOPE)
endfunction()

get_filename_component(materialx_prefix "${MaterialX_DIR}/../../.." ABSOLUTE)
get_filename_component(openimageio_prefix "${OpenImageIO_DIR}/../../.." ABSOLUTE)
get_filename_component(opencolorio_prefix "${OpenColorIO_DIR}/../../.." ABSOLUTE)
find_python_package_root(OpenColorIO_PYTHON_DIR OpenColorIO_PACKAGE_DIR
    "${opencolorio_prefix}" "PyOpenColorIO" "PyOpenColorIO*")
require_python_package_root(OpenColorIO_PYTHON_DIR "PyOpenColorIO" "${opencolorio_prefix}")
get_filename_component(qt6_prefix "${Qt6_DIR}/../../.." ABSOLUTE)

find_python_package_root(
    MaterialX_PYTHON_DIR
    MaterialX_PACKAGE_DIR
    "${materialx_prefix}"
    "MaterialX"
    "PyMaterialXCore*"
)

find_python_package_root(
    OpenImageIO_PYTHON_DIR
    OpenImageIO_PACKAGE_DIR
    "${openimageio_prefix}"
    "OpenImageIO"
    "*"
)

# avoid find_package(PySide6 CONFIG REQUIRED) here because the current
# PySide6Config may fail on missing development-side typesystem paths even when
# the runtime Python package itself is present.
find_python_package_root(
    PySide6_PYTHON_DIR
    PySide6_PACKAGE_DIR
    "${qt6_prefix}"
    "PySide6"
    "QtCore*"
)

find_python_package_root(
    Shiboken6_PYTHON_DIR
    Shiboken6_PACKAGE_DIR
    "${qt6_prefix}"
    "shiboken6"
    "Shiboken*"
)

if(NOT OpenUSD_PYTHON_DIR)
    message(FATAL_ERROR "OpenUSD_PYTHON_DIR is not set")
endif()

require_python_package_root(MaterialX_PYTHON_DIR "MaterialX" "${materialx_prefix}")
require_python_package_root(OpenImageIO_PYTHON_DIR "OpenImageIO" "${openimageio_prefix}")
require_python_package_root(PySide6_PYTHON_DIR "PySide6" "${qt6_prefix}")
require_python_package_root(Shiboken6_PYTHON_DIR "shiboken6" "${qt6_prefix}")

# python import paths (sys.path)
set(python_module_paths
    "${OpenUSD_PYTHON_DIR}"
    "${MaterialX_PYTHON_DIR}"
    "${OpenImageIO_PYTHON_DIR}"
    "${OpenColorIO_PYTHON_DIR}"
    "${PySide6_PYTHON_DIR}"
    "${Shiboken6_PYTHON_DIR}"
)
list(REMOVE_DUPLICATES python_module_paths)
list(JOIN python_module_paths ";" PYTHON_MODULE_PATHS_STR)

# native runtime library paths (DLL/.so/.dylib lookup)
set(python_runtime_library_paths)

append_existing_paths(python_runtime_library_paths
    "${materialx_prefix}/bin"
    "${materialx_prefix}/lib"
    "${materialx_prefix}/lib64"
    "${opencolorio_prefix}/bin"
    "${opencolorio_prefix}/lib"
    "${opencolorio_prefix}/lib64"
    "${openimageio_prefix}/bin"
    "${openimageio_prefix}/lib"
    "${openimageio_prefix}/lib64"
    "${qt6_prefix}/bin"
    "${qt6_prefix}/lib"
)

list(REMOVE_DUPLICATES python_runtime_library_paths)
list(JOIN python_runtime_library_paths ";" PYTHON_RUNTIME_LIBRARY_PATHS_STR)

message(STATUS "python_module_paths:")
foreach(path IN LISTS python_module_paths)
    message(STATUS "  ${path}")
endforeach()

message(STATUS "python_runtime_library_paths:")
foreach(path IN LISTS python_runtime_library_paths)
    message(STATUS "  ${path}")
endforeach()

configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/config.h.in"
    "${CMAKE_BINARY_DIR}/config.h"
    @ONLY
)

if(WIN32)
    find_package(OpenGL REQUIRED)

    # Use the same dependencies for debugger launches and native tests.
    # CMake resolves a single third-party prefix for each generated solution.
    set(stageviz_windows_runtime_paths ${Python3_RUNTIME_LIBRARY_DIRS} ${python_runtime_library_paths})
    foreach(openusd_library_dir IN LISTS OpenUSD_LIBRARY_DIRS)
        get_filename_component(openusd_runtime_prefix "${openusd_library_dir}" DIRECTORY)
        append_existing_paths(stageviz_windows_runtime_paths
            "${openusd_runtime_prefix}/bin"
            "${openusd_library_dir}"
        )
    endforeach()
    list(REMOVE_DUPLICATES stageviz_windows_runtime_paths)
endif()

file(GLOB_RECURSE project_sources CONFIGURE_DEPENDS
    LIST_DIRECTORIES false
    "${CMAKE_SOURCE_DIR}/sources/*.h"
    "${CMAKE_SOURCE_DIR}/sources/*.cpp"
    "${CMAKE_SOURCE_DIR}/sources/*.qrc"
    "${CMAKE_SOURCE_DIR}/sources/*.ui"
)

# Keep regression/test entry points out of the application target. These
# sources have their own executables under CTest and each defines main().
list(FILTER project_sources EXCLUDE REGEX "(^|/)(regression|gui_regression|test)\\.cpp$")
list(FILTER project_sources EXCLUDE REGEX "/platform/os_win\\.cpp$")

# Make all feature directories available to AUTOUIC. UI files live beside the
# feature that owns them, while generated ui_*.h includes retain their names.
set(project_source_dirs)
foreach(source IN LISTS project_sources)
    get_filename_component(source_dir "${source}" DIRECTORY)
    list(APPEND project_source_dirs "${source_dir}")
endforeach()
list(APPEND project_source_dirs "${CMAKE_SOURCE_DIR}/sources/platform")
list(REMOVE_DUPLICATES project_source_dirs)

file(GLOB project_resources
    "resources/*.qss"
    "resources/*.glslfx"
    "resources/*.exr"
)

# build
string(TIMESTAMP project_build_date "%y%m%d")
if(CMAKE_CONFIGURATION_TYPES)
    set(project_build_config "$<CONFIG>")
else()
    set(project_build_config "${CMAKE_BUILD_TYPE}")
endif()

# source groups
source_group("Resource Files" FILES ${project_resources})

set(project_copyright "Copyright 2025-present Contributors to the ${project_name} project")
set(project_identifier "com.github.mikaelsundell.${project_name}")
set(project_long_version "0.6.5")
set(project_short_version "0.6")
set(project_url "https://github.com/mikaelsundell/stageviz")

if(APPLE)
    set(project_bundle
        "${CMAKE_SOURCE_DIR}/resources/MacOSXBundle.plist.in"
    )
    list(APPEND project_resources "resources/AppIcon.icns")
    set(MACOSX_BUNDLE_EXECUTABLE_NAME ${project_name})
    set(MACOSX_BUNDLE_INFO_STRING ${project_output_name})
    set(MACOSX_BUNDLE_BUNDLE_NAME ${project_output_name})
    set(MACOSX_BUNDLE_GUI_IDENTIFIER ${project_identifier})
    set(MACOSX_BUNDLE_ICON_FILE AppIcon.icns)
    set(MACOSX_BUNDLE_LONG_VERSION_STRING ${project_short_version})
    set(MACOSX_BUNDLE_SHORT_VERSION_STRING ${project_short_version})
    set(MACOSX_BUNDLE_BUNDLE_VERSION ${project_long_version})
    set(MACOSX_BUNDLE_COPYRIGHT ${project_copyright})
    set(MACOSX_DEPLOYMENT_TARGET ${CMAKE_OSX_DEPLOYMENT_TARGET})

    set_source_files_properties(${project_resources} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    list(APPEND project_sources "${CMAKE_SOURCE_DIR}/sources/platform/os_mac.mm")

    add_executable(${project_name} MACOSX_BUNDLE ${project_sources} ${project_resources})
    set_target_properties(${project_name} PROPERTIES
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${project_identifier}"
        XCODE_ATTRIBUTE_MACOSX_DEPLOYMENT_TARGET "${MACOSX_DEPLOYMENT_TARGET}"
        MACOSX_BUNDLE_INFO_PLIST "${project_bundle}"
        OUTPUT_NAME "${project_name}"
    )

    target_compile_definitions(${project_name} PRIVATE
        GL_SILENCE_DEPRECATION
    )

    if(DEPLOY_BUILD)
        target_compile_definitions(${project_name} PRIVATE DEPLOY_BUILD=1)
    else()
        target_compile_definitions(${project_name} PRIVATE DEPLOY_BUILD=0)
    endif()

    find_package(Boost CONFIG REQUIRED COMPONENTS python39)

    target_link_libraries(${project_name}
        Qt6::Core
        Qt6::Concurrent
        Qt6::Gui
        Qt6::Network
        Qt6::OpenGLWidgets
        Qt6::Widgets
        Boost::python39
        MaterialXCore
        MaterialXFormat
        OpenImageIO::OpenImageIO
        OpenColorIO::OpenColorIO
        OpenUSD::OpenUSD
        TBB::tbb
        Python3::Python
        "-framework CoreFoundation"
        "-framework AppKit"
    )

    # Query the SDK directly in a headless tool; never execute user startup Python
    # while generating build metadata. Regenerate before normal bundle signing.
    add_executable(stageviz_usd_formats tools/usd_file_formats.cpp)
    target_compile_features(stageviz_usd_formats PRIVATE cxx_std_17)
    target_link_libraries(stageviz_usd_formats PRIVATE Qt6::Core OpenUSD::OpenUSD TBB::tbb)
    add_dependencies(${project_name} stageviz_usd_formats)
    set(stageviz_document_type_options)
    if(DEPLOY_BUILD)
        list(APPEND stageviz_document_type_options --deploy-build)
    endif()
    add_custom_command(TARGET ${project_name} POST_BUILD
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/update_macos_document_types.py"
                --formats-tool $<TARGET_FILE:stageviz_usd_formats>
                --bundle $<TARGET_BUNDLE_DIR:${project_name}>
                --configuration $<CONFIG> ${stageviz_document_type_options}
        VERBATIM
        COMMENT "Generating Finder associations from native USD file formats"
    )

elseif(WIN32)
    list(APPEND project_sources "${CMAKE_SOURCE_DIR}/sources/platform/os_win.cpp")

    add_executable(${project_name} WIN32 ${project_sources} ${project_resources})
    set_target_properties(${project_name} PROPERTIES
        OUTPUT_NAME "${project_output_name}"
    )
    if(CMAKE_GENERATOR MATCHES "^Visual Studio ")
        string(REPLACE "/" "\\" stageviz_debugger_path "${stageviz_windows_runtime_paths}")
        set_property(TARGET ${project_name} PROPERTY VS_DEBUGGER_ENVIRONMENT
            "PATH=${stageviz_debugger_path};$(Path)"
        )
        set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT ${project_name})
    endif()

    target_compile_definitions(${project_name} PRIVATE
        WIN32
        WINVER=0x0A00
        GL_SILENCE_DEPRECATION
        $<$<CONFIG:Debug>:TBB_USE_DEBUG=1>
        $<$<CONFIG:Debug>:BOOST_DEBUG_PYTHON=1>
    )

    if(DEPLOY_BUILD)
        target_compile_definitions(${project_name} PRIVATE DEPLOY_BUILD=1)
    else()
        target_compile_definitions(${project_name} PRIVATE DEPLOY_BUILD=0)
    endif()

    target_link_libraries(${project_name}
        Qt6::Core
        Qt6::Concurrent
        Qt6::Gui
        Qt6::Network
        Qt6::OpenGLWidgets
        Qt6::Widgets
        boost_python
        MaterialXCore
        MaterialXFormat
        OpenImageIO::OpenImageIO
        OpenColorIO::OpenColorIO
        OpenGL::GL
        OpenUSD::OpenUSD
        python
        TBB::tbb
        "User32.lib"
        "Gdi32.lib"
        "Ole32.lib"
        "Shell32.lib"
    )

    set(project_icon "${CMAKE_SOURCE_DIR}/resources/resources.rc")
    target_sources(${project_name} PRIVATE ${project_icon})

    set(project_resource_dir "$<TARGET_FILE_DIR:${project_name}>/resources")
    foreach(resource_file ${project_resources})
        get_filename_component(resource_name ${resource_file} NAME)
        add_custom_command(TARGET ${project_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${project_resource_dir}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${resource_file}
                "${project_resource_dir}/${resource_name}"
        )
    endforeach()
else()
    message(WARNING "Unknown platform. ${project_name} may not be built correctly.")
endif()

add_subdirectory(support/prman)

# Mirror the on-disk source layout in IDE project views (Visual Studio/Xcode).
source_group(
    TREE "${CMAKE_SOURCE_DIR}/sources"
    PREFIX "Source Files"
    FILES ${project_sources}
)

target_compile_definitions(${project_name} PRIVATE
    -DPROJECT_NAME="${project_output_name}"
    -DPROJECT_VERSION="${project_long_version}"
    -DPROJECT_COPYRIGHT="${project_copyright}"
    -DPROJECT_IDENTIFIER="${project_identifier}"
    -DPROJECT_CONFIG="${project_build_config}"
    -DPROJECT_DATE="${project_build_date}"
    -DGITHUB_URL="${project_url}"
    -DQT_NO_KEYWORDS
)

target_include_directories(${project_name} PRIVATE
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/sources
    ${project_source_dirs}
    ${CMAKE_BINARY_DIR}
)

# Native regressions and standalone preflight; Python editor suites are not registered.
option(BUILD_TESTING "Build native Stageviz regression tests" OFF)
include(CTest)
if(BUILD_TESTING)
    add_subdirectory(CTest)
endif()

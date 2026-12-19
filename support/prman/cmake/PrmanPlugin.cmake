# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2024 - present Mikael Sundell
# https://github.com/mikaelsundell/stageviz

include("${CMAKE_CURRENT_LIST_DIR}/PrmanColorSpace.cmake")

# Adapt the OpenUSD 25.11 plugin source lists to the installed CMake targets.
function(pxr_plugin name)
    cmake_parse_arguments(PARSE_ARGV 1 plugin "DISABLE_PRECOMPILED_HEADERS" ""
        "LIBRARIES;INCLUDE_DIRS;PUBLIC_CLASSES;PRIVATE_CLASSES;PUBLIC_HEADERS;PRIVATE_HEADERS;CPPFILES;RESOURCE_FILES")
    if(plugin_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "Unexpected upstream arguments for ${name}: ${plugin_UNPARSED_ARGUMENTS}")
    endif()

    set(sources ${plugin_CPPFILES} ${plugin_PUBLIC_HEADERS} ${plugin_PRIVATE_HEADERS})
    foreach(class IN LISTS plugin_PUBLIC_CLASSES plugin_PRIVATE_CLASSES)
        list(APPEND sources "${class}.cpp" "${class}.h")
    endforeach()

    if(name STREQUAL "hdPrman")
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/materialColorSpace.cpp")
            stageviz_patch_hdprman_color(sources)
            set(color_source_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/..")
            list(APPEND sources "${color_source_dir}/materialColorSpace.cpp")
        endif()
        # RenderMan 27.3 adds a ParamList argument to Display API v4's Rebind.
        # Keep the upstream file untouched, including when it is already patched.
        set(original "${CMAKE_CURRENT_SOURCE_DIR}/framebuffer.cpp")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
        file(READ "${original}" framebuffer)
        set(unpatched "const size_t noutputs) override")
        string(FIND "${framebuffer}" "${unpatched}" unpatched_offset)
        if(NOT unpatched_offset EQUAL -1)
            string(REPLACE "${unpatched}"
                "const size_t noutputs, const pxrcore::ParamList& /*params*/) override"
                framebuffer "${framebuffer}")
        elseif(NOT framebuffer MATCHES "bool Rebind[^{}]*const pxrcore::ParamList&")
            message(FATAL_ERROR "Unrecognized hdPrman framebuffer Rebind signature.")
        endif()
        string(REPLACE "#include \"framebuffer.h\"" "#include \"hdPrman/framebuffer.h\""
            framebuffer "${framebuffer}")
        set(patched "${CMAKE_CURRENT_BINARY_DIR}/framebuffer.cpp")
        file(CONFIGURE OUTPUT "${patched}" CONTENT "@framebuffer@" @ONLY)
        list(REMOVE_ITEM sources framebuffer.cpp)
        list(APPEND sources "${patched}")

        # RenderMan scales sphere lights by their radius. USD point and spot
        # lights can have zero radius, which would produce a singular matrix.
        set(original "${CMAKE_CURRENT_SOURCE_DIR}/light.cpp")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
        file(READ "${original}" light)
        set(sphere_scale "geomScale *= radius.UncheckedGet<float>() / 0.5;")
        string(FIND "${light}" "${sphere_scale}" sphere_scale_offset)
        if(sphere_scale_offset EQUAL -1)
            message(FATAL_ERROR "Unrecognized hdPrman sphere-light radius conversion.")
        endif()
        string(REPLACE "${sphere_scale}" [=[
const float lightRadius = radius.UncheckedGet<float>();
                geomScale *= (lightRadius == 0.0f ? 0.01f : lightRadius) / 0.5;]=] light "${light}")
        stageviz_patch_hdprman_dome_color(light)
        set(patched "${CMAKE_CURRENT_BINARY_DIR}/light.cpp")
        file(CONFIGURE OUTPUT "${patched}" CONTENT "@light@" @ONLY)
        list(REMOVE_ITEM sources light.cpp)
        list(APPEND sources "${patched}")

        # A removed camera API can make a legacy parameter disappear. Drop the
        # cached value so an undone screen window cannot stretch the IPR image.
        set(original "${CMAKE_CURRENT_SOURCE_DIR}/camera.cpp")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
        file(READ "${original}" camera)
        set(cache_update [=[
                _params[param] = val;
            }]=])
        string(FIND "${camera}" "${cache_update}" cache_update_offset)
        if(cache_update_offset EQUAL -1)
            message(FATAL_ERROR "Unrecognized hdPrman camera parameter cache update.")
        endif()
        string(REPLACE "${cache_update}" [=[
                _params[param] = val;
            } else {
                _params.erase(param);
            }]=] camera "${camera}")
        set(patched "${CMAKE_CURRENT_BINARY_DIR}/camera.cpp")
        file(CONFIGURE OUTPUT "${patched}" CONTENT "@camera@" @ONLY)
        list(REMOVE_ITEM sources camera.cpp)
        list(APPEND sources "${patched}")
    elseif(name STREQUAL "RtxHioImage")
        stageviz_patch_rtx_hio_color(sources)
        list(APPEND plugin_LIBRARIES gf hio "${PRMAN_STATS_LIBRARY}")
    elseif(name STREQUAL "rmanOslParser")
        # Sdr can register parsers before the shelf script selects RenderMan.
        # Resolve the RenderMan entry point when a shader is actually parsed.
        set(original "${CMAKE_CURRENT_SOURCE_DIR}/rmanOslParser.cpp")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
        file(READ "${original}" parser)
        set(entry_point "RixContext* ctx = RixGetContextViaRMANTREE();")
        string(FIND "${parser}" "${entry_point}" entry_offset)
        if(entry_offset EQUAL -1)
            message(FATAL_ERROR "Unrecognized rmanOslParser RenderMan entry point.")
        endif()
        string(PREPEND parser "#include <windows.h>\n#include <filesystem>\n#include \"pxr/base/tf/getenv.h\"\n")
        string(REPLACE "${entry_point}" [=[
HMODULE library = GetModuleHandleW(L"libprman.dll");
    if (!library) {
        const auto root = TfGetenv("RMANTREE");
        if (root.empty()) {
            return nullptr;
        }
        const auto path = std::filesystem::u8path(root) / "lib" / "libprman.dll";
        library = LoadLibraryExW(path.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    }
    const auto getContext = library ? reinterpret_cast<decltype(&RixGetContextViaRMANTREE)>(
        GetProcAddress(library, "RixGetContextViaRMANTREE")) : nullptr;
    RixContext* ctx = getContext ? getContext(nullptr, true) : nullptr;]=] parser "${parser}")
        set(patched "${CMAKE_CURRENT_BINARY_DIR}/rmanOslParser.cpp")
        file(CONFIGURE OUTPUT "${patched}" CONTENT "@parser@" @ONLY)
        list(REMOVE_ITEM sources rmanOslParser.cpp)
        list(APPEND sources "${patched}")
    endif()

    add_library(${name} SHARED ${sources})
    if(color_source_dir)
        target_include_directories(${name} PRIVATE "${color_source_dir}")
    endif()
    target_include_directories(${name} PRIVATE "${plugin_source}" ${plugin_INCLUDE_DIRS})
    target_link_libraries(${name} PRIVATE ${plugin_LIBRARIES})
    string(TOUPPER "${name}" export_prefix)
    if(name STREQUAL "rmanArgsParser")
        set(export_prefix RMAN_ARGS_PARSER)
    endif()
    target_compile_definitions(${name} PRIVATE
        "${export_prefix}_EXPORTS=1"
        "MFB_PACKAGE_NAME=${name}"
        "MFB_ALT_PACKAGE_NAME=${name}"
        "MFB_PACKAGE_MODULE=${name}"
        NOMINMAX WIN32_LEAN_AND_MEAN
        PXR_MATERIALX_SUPPORT_ENABLED=1)
    target_compile_options(${name} PRIVATE /bigobj /Zc:__cplusplus /utf-8)
    install(TARGETS ${name} RUNTIME DESTINATION plugin/usd)

    foreach(resource IN LISTS plugin_RESOURCE_FILES)
        set(PLUG_INFO_LIBRARY_PATH "../${name}.dll")
        set(PLUG_INFO_RESOURCE_PATH "resources")
        set(PLUG_INFO_ROOT "..")
        configure_file("${resource}" "${CMAKE_CURRENT_BINARY_DIR}/resources/${resource}" @ONLY)
        install(FILES "${CMAKE_CURRENT_BINARY_DIR}/resources/${resource}"
            DESTINATION "plugin/usd/${name}/resources")
    endforeach()
endfunction()

# The upstream lists also declare tests intended for an OpenUSD source build.
function(pxr_build_test)
endfunction()
function(pxr_register_test)
endfunction()
function(pxr_test_scripts)
endfunction()

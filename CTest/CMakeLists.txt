# SPDX-License-Identifier: BSD-3-Clause

add_test(
    NAME stageviz.python_documentation
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/check_python_documentation.py"
)
add_test(
    NAME stageviz.python_documentation_guard
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_python_documentation.py"
)
add_test(
    NAME stageviz.test_app_runner
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_run_all.py"
)
set_tests_properties(stageviz.test_app_runner PROPERTIES LABELS "python;tooling" TIMEOUT 30)
add_test(
    NAME stageviz.performance_baseline
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_performance_baseline.py"
)
set_tests_properties(stageviz.performance_baseline PROPERTIES LABELS "python;tooling" TIMEOUT 30)
add_test(
    NAME stageviz.clang_format_scope
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_clang_format.py"
)
set_tests_properties(stageviz.clang_format_scope PROPERTIES LABELS "python;tooling" TIMEOUT 30)
set_tests_properties(stageviz.python_documentation stageviz.python_documentation_guard PROPERTIES
    LABELS "python;documentation"
    TIMEOUT 30
)

add_test(
    NAME stageviz.renderman_preflight
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_renderman_preflight.py"
)
set_tests_properties(stageviz.renderman_preflight PROPERTIES
    LABELS "python;regression"
    TIMEOUT 30
)

# Reuse the application's sources and dependency settings so Session and its
# collaborators are tested without replacing them with test doubles. This
# executable has a QCoreApplication entry point and does not initialize Python.
source_group(
    TREE "${CMAKE_CURRENT_SOURCE_DIR}"
    PREFIX "Test Files"
    FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/regression.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/gui_regression.cpp"
)

get_target_property(stageviz_test_sources ${project_name} SOURCES)
list(FILTER stageviz_test_sources EXCLUDE REGEX "(^|/)(main|test|regression|gui_regression)\\.cpp$")
list(FILTER stageviz_test_sources EXCLUDE REGEX "\\.rc$")
set(stageviz_test_absolute_sources)
foreach(source IN LISTS stageviz_test_sources)
    if(IS_ABSOLUTE "${source}")
        list(APPEND stageviz_test_absolute_sources "${source}")
    else()
        list(APPEND stageviz_test_absolute_sources "${PROJECT_SOURCE_DIR}/${source}")
    endif()
endforeach()

add_executable(stageviz_regressions regression.cpp ${stageviz_test_absolute_sources})
target_include_directories(stageviz_regressions PRIVATE
    "${PROJECT_SOURCE_DIR}/sources"
    "$<TARGET_PROPERTY:${project_name},INCLUDE_DIRECTORIES>"
)
target_compile_definitions(stageviz_regressions PRIVATE
    "$<TARGET_PROPERTY:${project_name},COMPILE_DEFINITIONS>"
)
target_link_libraries(stageviz_regressions PRIVATE
    "$<TARGET_PROPERTY:${project_name},LINK_LIBRARIES>"
)
set_target_properties(stageviz_regressions PROPERTIES
    AUTOUIC_SEARCH_PATHS "${project_source_dirs}"
)

foreach(case IN ITEMS
    perf_scope_unset
    perf_scope_empty
    perf_scope_enabled
    render_material_context_invalidation_api
    progressive_material_bindings_api
    render_material_color_spaces_api
    render_scene_index_removal
    hydra_renderer_discovery
    save_twice_usda
    save_twice_usdc
    save_failure
    save_retarget_identity
    console_output_file_api
    console_utf8_api
    viewport_color_query_api
    sublayer_save
    save_as
    save_as_payload_anchor
    corrupt_state
    payload_state
    legacy_payload_state
    reparent_dependencies
    rename_dependencies
    rename_material_layer_parent
    material_container_layers
    clear_inert_material_opinions
    explicit_override_paths_api
    convert_to_mesh_api
    replace_material_network_api
    layer_authoring_variants_api
    reparent_collision
    reparent_into_descendant
    reparent_batch
    namespace_load_rules
    namespace_load_rules_batch
    namespace_load_rules_batch_failure
    namespace_load_rules_rename
    export_session_opinions
    export_subset_metadata
    export_instances
    export_multiple_session_opinions
    merge_asset_paths
    merge_composition_asset_paths
    selection_list_api
    selection_list_semantics
    selection_list_large
    view_camera_api
    camera_live_scene_clipping_api
    camera_preview_clipping_api
    session_geometry_bounds_notifications_api
    viewport_purpose_state_api
    view_state_api
    session_core_api
    session_file_api
    file_format_registry_api
    file_input_paths_api
    usdz_package_export_api
    usd_file_format_discovery_api
    uri_identifier_api
    session_layer_colors_api
    session_edit_layer_api
    session_layer_commands
    create_sublayer_replace_api
    session_layer_batch_api
    session_layer_update_api
    session_state_api
    session_layer_state_api
    session_state_dirty_api
    session_load_policy_api
    command_merge_api
    attribute_preview_target_api
    attribute_pivot_variant_target_api
    bounds_evaluation_time_api
    render_selection_usd_parity_api
    namespace_editor_crud_api
    usd_path_utils_api
    transform_instance_targets
    transform_source_child_api
    indexed_path_api
    qt_path_hash_api
    spec_deletion_api
    batched_attribute_authoring
    bbox_cache_invalidation
    batched_transform_authoring
    usd_stage_utils_api
    usd_payload_utils_api
    material_utils_api
    geometry_subset_api
    material_menu_api
    command_material_api
    material_assignment_subsets_api
    material_assignment_instances_api
    relationship_opinions_api
    clear_opinion_groups_api
    make_editable_instance_api
    flattened_instance_cleanup_api
    flattened_instance_dependencies_api
    flattened_instance_nested_cleanup_api
    command_selection_api
    render_isolation_instances
    render_isolation_ordinary_prims
    command_authoring_api
    root_prim_editing_order
    root_prim_creation_order
    cross_layer_child_creation_api
    new_xform_grouping_api
    command_generated_geometry_api
    command_property_api
    command_attribute_lifecycle_api
    command_pivot_lifecycle_api
    command_center_pivot_object_space
    command_visibility_stage_api
    command_material_variant_api
    command_composition_api
    command_composition_batch_api
    command_move_api
    light_command_api
    render_resources_api
    copy_transform_api
    transform_operation_api
    pivot_operation_api
    command_payload_api
    payload_nested_rules
    payload_overlapping_batch
)
    add_test(NAME stageviz.${case} COMMAND $<TARGET_FILE:stageviz_regressions> ${case})
    set_tests_properties(stageviz.${case} PROPERTIES LABELS "native;regression" TIMEOUT 60)
endforeach()

# GUI/offscreen regressions use QApplication because Qt requires QWindow-backed
# offscreen surfaces and OpenGL resources to be created on the GUI thread.
add_executable(stageviz_gui_regressions gui_regression.cpp ${stageviz_test_absolute_sources})
# Both executables share an output directory. Copy its shaders once so parallel
# builds cannot race to replace the same files.
add_custom_target(stageviz_test_resources
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:stageviz_regressions>/resources"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_SOURCE_DIR}/resources/Render.glslfx"
        "${PROJECT_SOURCE_DIR}/resources/SceneId.glslfx"
        "$<TARGET_FILE_DIR:stageviz_regressions>/resources"
    VERBATIM
)
add_dependencies(stageviz_regressions stageviz_test_resources)
add_dependencies(stageviz_gui_regressions stageviz_test_resources)
target_include_directories(stageviz_gui_regressions PRIVATE
    "${PROJECT_SOURCE_DIR}/sources"
    "$<TARGET_PROPERTY:${project_name},INCLUDE_DIRECTORIES>"
)
target_compile_definitions(stageviz_gui_regressions PRIVATE
    "$<TARGET_PROPERTY:${project_name},COMPILE_DEFINITIONS>"
)
target_link_libraries(stageviz_gui_regressions PRIVATE
    "$<TARGET_PROPERTY:${project_name},LINK_LIBRARIES>"
)
set_target_properties(stageviz_gui_regressions PROPERTIES
    AUTOUIC_SEARCH_PATHS "${project_source_dirs}"
)

foreach(case IN ITEMS
    viewport_components_api
    mcp_server_api
    viewport_capture_paths_api
    material_render_status_api
    save_material_handoff_api
    viewer_tools_panel_api
    outliner_layer_mute_api
    outliner_display_menu_api
    outliner_purpose_filter_api
    rich_tooltips_api
    viewport_lights_api
    viewport_scene_camera_api
    viewport_transform_lead_frame_api
    viewport_gizmo_affine_frame_api
    viewport_transform_isolated_parent_api
    property_matrix_summary_api
    property_refresh_layout_api
    viewer_multi_file_drop_api
    viewer_directory_drop_api
    composition_batch_python_api
    import_options_persistence_api
    viewport_transform_pivot_api
    viewport_transform_clipping_api
    viewport_transform_hierarchy_sync_api
    viewport_transform_individual_rotation_api
    viewport_transform_planes_api
    viewport_transform_individual_scale_api
    viewport_gizmo_default_frame_api
    viewport_look_through_gizmo_api
    viewport_gizmo_clipping_api
    viewport_transform_selection_refresh_api
    transform_operation_applied_api
    pivot_operation_applied_api
    settings_api
    treewidget_selection_api
    indextree_selection_api
    indextree_selection_modes_api
    ui_api
    property_preview_cancellation_api
    viewport_evaluation_time_api
    viewport_animated_clipping_api
    numeric_editor_api
    property_numeric_entry_api
    outliner_light_icon_api
    color_channel_menu_api
    renderengine_api
    render_resource_sharing_api
    shader_function_cache_api
    material_handoff_api
    render_primitive_selection_api
    render_coincident_selection_api
    render_color_management_gl_api
    render_color_management_api
    render_cpu_display_image_api
    render_display_mode_warmup_api
    renderengine_hdri_api
    material_browser_api
    material_browser_display_menu_api
    material_select_multi_selection_api
    material_follow_selection_api
    material_graph_disconnected_network_layout_api
    material_graph_shared_branch_layout_api
    material_dialog_refresh_after_layer_removal_api
    property_reveal_file_api
    material_reveal_file_api
    material_numeric_editor_api
    property_asset_editor_api
    property_material_light_dropdown_api
    material_swatch_alpha_api
    material_preview_worker_api
    material_raw_color_space_api
    material_swatch_color_view_api
    geometry_subset_gui_api
    outliner_clear_opinions_menu_api
    outliner_layer_colors_api
    outliner_edit_layer_font_api
    outliner_defined_prims_api
    outliner_empty_group_checkbox_api
    outliner_instance_payload_resync_api
    outliner_payload_group_checkbox_api
    outliner_payload_queued_checkbox_api
    changes_dialog_api
    preserve_state_menu_api
    layer_tree_root_row_api
    layer_create_replace_dialog_api
    layer_tree_multi_selection_api
)
    if(APPLE AND case STREQUAL "render_color_management_gl_api")
        # HgiGL requires OpenGL 4.5; macOS supports at most 4.1 and uses Metal.
        continue()
    endif()
    if(APPLE)
        # Qt debug frameworks on macOS use the _debug image suffix. The GUI
        # Debug regression executable links against Qt*_debug, and the Cocoa platform
        # plugin must resolve against the same debug Qt binaries. Set the suffix
        # before the test process starts so dyld never mixes release and debug
        # Qt frameworks in one process. In non-Debug configurations the suffix is
        # explicitly empty, which preserves the normal release lookup behavior.
        add_test(
            NAME stageviz.gui.${case}
            COMMAND ${CMAKE_COMMAND} -E env
                "DYLD_IMAGE_SUFFIX=$<$<CONFIG:Debug>:_debug>"
                $<TARGET_FILE:stageviz_gui_regressions>
                ${case}
        )
    else()
        add_test(
            NAME stageviz.gui.${case}
            COMMAND $<TARGET_FILE:stageviz_gui_regressions> ${case}
        )
    endif()

    set_tests_properties(stageviz.gui.${case} PROPERTIES
        LABELS "native;gui;regression"
        TIMEOUT 120
    )
endforeach()

# This case drives popup actions with synthetic Qt key events. Native desktop
# focus changes can dismiss the menu before its inspection timer runs. Keep
# the C++ selection/command assertions deterministic without relying on OS focus.
if(NOT WIN32)
    foreach(popup_case IN ITEMS layer_tree_multi_selection_api material_select_multi_selection_api
                               material_browser_display_menu_api viewer_multi_file_drop_api composition_batch_python_api
                               import_options_persistence_api)
        set_property(TEST stageviz.gui.${popup_case} APPEND PROPERTY
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        )
    endforeach()
endif()

set_property(TEST stageviz.gui.composition_batch_python_api stageviz.gui.import_options_persistence_api APPEND PROPERTY
    ENVIRONMENT "STAGEVIZ_TEST_PYTHON_DIR=${CMAKE_CURRENT_SOURCE_DIR}/python"
)
# Native test executables are outside the deployed bundle's site-packages.
# Reuse the configured development modules for this interpreter-only case.
if(WIN32)
    string(REPLACE ";" "\\;" stageviz_batch_python_path "${python_module_paths}")
else()
    list(JOIN python_module_paths ":" stageviz_batch_python_path)
endif()
set_property(TEST stageviz.gui.composition_batch_python_api stageviz.gui.import_options_persistence_api APPEND PROPERTY
    ENVIRONMENT "PYTHONPATH=${stageviz_batch_python_path}"
)

if(APPLE)
    set(stageviz_document_type_test_options)
    if(DEPLOY_BUILD)
        list(APPEND stageviz_document_type_test_options --deploy-build)
    endif()
    add_test(NAME stageviz.macos_document_types
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_macos_document_types.py"
                --formats-tool $<TARGET_FILE:stageviz_usd_formats>
                --bundle $<TARGET_BUNDLE_DIR:${project_name}>
                --configuration $<CONFIG> ${stageviz_document_type_test_options}
    )
    set_tests_properties(stageviz.macos_document_types PROPERTIES
        LABELS "tooling;fileformats" TIMEOUT 60
    )
    # Also cover native and Python tests launched directly with ctest, clearing
    # any suffix inherited by a non-Debug configuration.
    get_property(stageviz_registered_tests DIRECTORY PROPERTY TESTS)
    foreach(test_name IN LISTS stageviz_registered_tests)
        set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT
            "DYLD_IMAGE_SUFFIX=$<$<CONFIG:Debug>:_debug>"
        )
    endforeach()
endif()

if(WIN32)
    set(stageviz_test_runtime_paths ${stageviz_windows_runtime_paths})
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/test-runtime-$<CONFIG>.txt"
        CONTENT "$<JOIN:${stageviz_test_runtime_paths},\n>\n"
    )
    # Native tests need the configured dependency DLLs before any other build
    # configuration inherited through PATH (notably OpenUSD's same-named DLLs).
    # CTest applies successive prepends in order. Reverse the list to match the
    # search order in the manifest consumed by the external Python runner.
    list(REVERSE stageviz_test_runtime_paths)
    get_property(stageviz_registered_tests DIRECTORY PROPERTY TESTS)
    foreach(test_name IN LISTS stageviz_registered_tests)
        get_test_property(${test_name} LABELS test_labels)
        if("native" IN_LIST test_labels)
            foreach(runtime_dir IN LISTS stageviz_test_runtime_paths)
                set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:${runtime_dir}"
                )
            endforeach()
        endif()
    endforeach()
endif()

# Convenience target that builds every native Stageviz regression executable.
# This intentionally builds the executables only; CTest remains responsible
# for executing the individual registered test cases.
add_custom_target(stageviz_tests)
add_dependencies(stageviz_tests
    stageviz_regressions
    stageviz_gui_regressions
)

add_test(
    NAME stageviz.fileformat_startup
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_fileformat_startup.py"
            --app $<TARGET_FILE:${project_name}> --configuration $<CONFIG>
)
set_tests_properties(stageviz.fileformat_startup PROPERTIES LABELS "python;gui;fileformats" TIMEOUT 150 RUN_SERIAL TRUE)

# A real resolver loaded from an external plugin directory before Session/Ar startup.
add_library(stageviz_test_uri_resolver SHARED uriresolver.cpp)
target_compile_features(stageviz_test_uri_resolver PRIVATE cxx_std_17)
target_include_directories(stageviz_test_uri_resolver PRIVATE "$<TARGET_PROPERTY:${project_name},INCLUDE_DIRECTORIES>")
target_link_libraries(stageviz_test_uri_resolver PRIVATE Qt6::Core OpenUSD::OpenUSD TBB::tbb)
if(WIN32)
    # Match the Python ABI used by the application that loads this plugin.
    target_compile_definitions(stageviz_test_uri_resolver PRIVATE $<$<CONFIG:Debug>:BOOST_DEBUG_PYTHON=1>)
    target_link_libraries(stageviz_test_uri_resolver PRIVATE python)
else()
    target_link_libraries(stageviz_test_uri_resolver PRIVATE Python3::Python)
endif()
add_dependencies(stageviz_tests stageviz_test_uri_resolver)
add_test(NAME stageviz.uri_startup
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_uri_startup.py"
            --app $<TARGET_FILE:${project_name}> --configuration $<CONFIG>
            --resolver $<TARGET_FILE:stageviz_test_uri_resolver>
)
set_tests_properties(stageviz.uri_startup PROPERTIES LABELS "python;gui;fileformats" TIMEOUT 150 RUN_SERIAL TRUE)

if(UNIX)
    add_test(NAME stageviz.deploymac_signing
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_deploymac_signing.py")
    set_tests_properties(stageviz.deploymac_signing PROPERTIES LABELS "python;tooling" TIMEOUT 30)
endif()

add_test(NAME stageviz.http_resolver
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_http_resolver.py"
            --native $<TARGET_FILE:stageviz_regressions> --configuration $<CONFIG>)
set_tests_properties(stageviz.http_resolver PROPERTIES LABELS "native;regression;http" TIMEOUT 90)

add_test(NAME stageviz.http_assets
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_http_assets.py"
            --app $<TARGET_FILE:${project_name}> --configuration $<CONFIG>)
set_tests_properties(stageviz.http_assets PROPERTIES LABELS "python;gui;http;materials" TIMEOUT 300 RUN_SERIAL TRUE)

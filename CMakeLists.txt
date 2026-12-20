cmake_minimum_required(VERSION 3.20)
project(OpenDrip LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "OpenDrip requires a Windows x64 toolchain")
endif()
enable_language(RC)
set(OPENDRIP_ATLAS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources/optional-fonts")
set(OPENDRIP_ATLAS_RC "${CMAKE_CURRENT_BINARY_DIR}/generated/original_font_atlas.rc")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/src/render/visual/original_font_atlas.rc.in"
    "${OPENDRIP_ATLAS_RC}" @ONLY)
include(CheckCXXSourceCompiles)
check_cxx_source_compiles("
#if !defined(_M_X64) && !defined(__x86_64__)
#error x64 required
#endif
int main() { return 0; }
" OPENDRIP_WINDOWS_X64)
if(NOT OPENDRIP_WINDOWS_X64)
    message(FATAL_ERROR "OpenDrip requires a Windows x64 toolchain")
endif()

add_library(libdrip_lite SHARED
    src/bootstrap.cpp
    src/client.cpp
    src/control/pipe_server.cpp
    src/modules/visual/target_indicator.cpp
    src/modules/visual/bed_plates_layout.cpp
    src/modules/visual/bed_plates.cpp
    src/modules/visual/block_esp_palette.cpp
    src/modules/visual/block_esp_mesh.cpp
    src/modules/visual/block_esp_scan.cpp
    src/modules/visual/block_esp_section.cpp
    src/modules/utility/auto_item.cpp
    src/modules/utility/auto_item_buckets.cpp
    src/modules/utility/auto_item_hold.cpp
    src/modules/utility/auto_item_selection.cpp
    src/modules/combat/sprint_reset.cpp
    src/modules/visual/tracers_arrows.cpp
    src/modules/visual/tracers.cpp
    src/modules/combat/auto_clicker.cpp
    src/modules/combat/auto_clicker_cadence.cpp
    src/modules/combat/auto_clicker_phase_one.cpp
    src/modules/combat/auto_clicker_sampling.cpp
    src/modules/utility/chest_stealer_plan.cpp
    src/modules/utility/chest_stealer_transfer.cpp
    src/modules/utility/refill.cpp
    src/modules/utility/right_clicker.cpp
    src/modules/movement/bridge_assist.cpp
    src/modules/visual/chams_render.cpp
    src/modules/utility/macros.cpp
    src/modules/settings/options.cpp
    src/modules/movement/sprint.cpp
    src/modules/movement/strafe.cpp
    src/modules/movement/strafe_geometry.cpp
    src/modules/movement/timer.cpp
    src/modules/combat/hit_select.cpp
    src/modules/utility/fast_break_fast_place.cpp
    src/modules/utility/auto_soup.cpp
    src/modules/utility/auto_totem.cpp
    src/modules/combat/triggerbot.cpp
    src/modules/combat/triggerbot_selection.cpp
    src/modules/combat/reach_range.cpp
    src/modules/combat/reach_hit.cpp
    src/modules/combat/reach_history.cpp
    src/modules/combat/reach_history_layout.cpp
    src/modules/settings/options_brightness.cpp
    src/modules/visual/item_esp_boxes.cpp
    src/modules/visual/item_esp_labels.cpp
    src/modules/visual/item_esp.cpp
    src/modules/visual/hud_fps.cpp
    src/modules/visual/hud_font_metrics.cpp
    src/modules/visual/fireballs_warning.cpp
    src/modules/visual/hud_header.cpp
    src/modules/utility/refill_inventory_hint.cpp
    src/modules/visual/hud_list.cpp
    src/modules/visual/hud_list_sort.cpp
    src/modules/visual/hud_mask.cpp
    src/modules/visual/hud_module_list.cpp
    src/modules/visual/notifications.cpp
    src/modules/visual/notifications_queue.cpp
    src/modules/visual/chat_panel_composer.cpp
    src/modules/visual/chat_panel_outbox.cpp
    src/modules/visual/chat_panel_count.cpp
    src/modules/visual/chat_panel_records.cpp
    src/modules/visual/chat_panel_inbox.cpp
    src/modules/visual/chat_panel_wrap.cpp
    src/modules/visual/radar.cpp
    src/modules/settings/friends_roster.cpp
    src/modules/utility/anti_bot.cpp
    src/modules/visual/chat_unread.cpp
    src/modules/combat/velocity.cpp
    src/modules/utility/block_in.cpp
    src/modules/utility/block_in_actions.cpp
    src/modules/utility/block_in_interlock.cpp
    src/modules/utility/block_in_inventory.cpp
    src/modules/utility/block_in_targets.cpp
    src/modules/visual/player_esp_skeleton.cpp
    src/modules/visual/player_esp_boxes.cpp
    src/modules/visual/player_screen_equipment.cpp
    src/modules/visual/outlines.cpp
    src/modules/visual/name_tags.cpp
    src/modules/visual/name_tags_background.cpp
    src/modules/visual/name_tags_equipment.cpp
    src/modules/visual/name_tags_held_item.cpp
    src/modules/movement/fake_lag.cpp
    src/modules/combat/backtrack.cpp
    src/modules/combat/backtrack_selection.cpp
    src/modules/combat/lag_range.cpp
    src/modules/shared/scheduled_bindings.cpp
    src/modules/shared/scheduled_window_events.cpp
    src/modules/combat/aim_assist.cpp
    src/modules/visual/trajectories.cpp
    src/modules/visual/trajectories_color.cpp
    src/modules/visual/trajectories_replay.cpp
    src/modules/visual/freelook.cpp
    src/modules/visual/freelook_distance.cpp
    src/modules/visual/freelook_transform.cpp
    src/render/rectangles.cpp
    src/render/gl_blur_work.cpp
    src/render/world_box_gl.cpp
    src/render/world_depth_gl.cpp
    src/render/visual/player_esp_skeleton_gpu.cpp
    src/render/visual/item_esp_labels_gl.cpp
    src/render/visual/world_glyph_batch.cpp
    src/render/visual/hud_gl.cpp
    src/render/visual/hud_frame.cpp
    src/render/visual/fireballs_warning.cpp
    src/render/visual/bed_plates.cpp
    src/render/visual/chat_panel.cpp
    src/render/visual/radar.cpp
    src/render/visual/hud_overlay.cpp
    src/render/visual/trajectories_gl.cpp
    src/render/visual/target_indicator_gl.cpp
    src/jvm/visual/target_indicator_inputs.cpp
    src/jvm/visual/bed_plates_world.cpp
    src/jvm/visual/block_esp_world.cpp
    src/jvm/utility/auto_item_inputs.cpp
    src/jvm/utility/auto_item_bucket_inputs.cpp
    src/jvm/utility/auto_item_hold_inputs.cpp
    src/jvm/utility/auto_item_selection_inputs.cpp
    src/jvm/combat/sprint_reset_inputs.cpp
    src/jvm/combat/sprint_reset_target.cpp
    src/jvm/movement/bridge_assist_inputs.cpp
    src/jvm/settings/options_inputs.cpp
    src/jvm/visual/chams_inputs.cpp
    src/jvm/utility/macros_inputs.cpp
    src/jvm/movement/sprint_inputs.cpp
    src/jvm/movement/strafe_inputs.cpp
    src/jvm/movement/timer_inputs.cpp
    src/jvm/combat/hit_select_inputs.cpp
    src/jvm/combat/auto_clicker_inputs.cpp
    src/jvm/container_menu.cpp
    src/jvm/container_input_queue.cpp
    src/jvm/utility/chest_stealer_item_inputs.cpp
    src/jvm/utility/chest_stealer_transfer_inputs.cpp
    src/jvm/utility/refill_inputs.cpp
    src/jvm/utility/right_clicker_inputs.cpp
    src/jvm/nearest_player.cpp
    src/jvm/utility/fast_break_fast_place_inputs.cpp
    src/jvm/utility/auto_soup_inputs.cpp
    src/jvm/utility/auto_totem_inputs.cpp
    src/jvm/visual/item_esp_inputs.cpp
    src/jvm/combat/triggerbot_inputs.cpp
    src/jvm/combat/triggerbot_timing.cpp
    src/jvm/utility/refill_inventory.cpp
    src/jvm/splash_effects.cpp
    src/jvm/visual/fireballs_camera.cpp
    src/jvm/visual/fireballs_entities.cpp
    src/jvm/combat/reach_history_inputs.cpp
    src/jvm/combat/reach_hit_inputs.cpp
    src/jvm/visual/radar.cpp
    src/jvm/visual/radar_colors.cpp
    src/jvm/settings/friends_target.cpp
    src/jvm/utility/anti_bot.cpp
    src/jvm/runtime.cpp
    src/jvm/nio_socket_source.cpp
    src/jvm/minecraft.cpp
    src/jvm/player_inventory.cpp
    src/jvm/visual/tracers_inputs.cpp
    src/jvm/native_read_dispatch.cpp
    src/jvm/nio_thread_filter.cpp
    src/jvm/combat/backtrack_inputs.cpp
    src/jvm/native_write_queue.cpp
    src/jvm/combat/lag_range_inputs.cpp
    src/jvm/combat/velocity_inputs.cpp
    src/jvm/mouse_controls.cpp
    src/jvm/utility/block_in_host.cpp
    src/jvm/utility/block_in_keys.cpp
    src/jvm/utility/block_in_runtime.cpp
    src/jvm/visual/chat_panel_clipboard.cpp
    src/jvm/visual/chat_panel_cursor.cpp
    src/jvm/visual/chat_panel_window.cpp
    src/jvm/visual/player_esp_skeleton_inputs.cpp
    src/jvm/visual/name_tags_inputs.cpp
    src/jvm/visual/name_tags_armor_inputs.cpp
    src/jvm/visual/name_tags_held_inputs.cpp
    src/jvm/enchantment_level.cpp
    src/jvm/visual/name_tags_legacy_font.cpp
    src/jvm/movement/fake_lag_inputs.cpp
    src/jvm/combat/aim_assist_inputs.cpp
    src/jvm/visual/trajectories_collision.cpp
    src/jvm/visual/trajectories_inputs.cpp
    src/jvm/visual/freelook_inputs.cpp
)
set_target_properties(libdrip_lite PROPERTIES PREFIX "")
add_library(opendrip_atlas_resource OBJECT "${OPENDRIP_ATLAS_RC}")
target_sources(libdrip_lite PRIVATE $<TARGET_OBJECTS:opendrip_atlas_resource>)
target_include_directories(libdrip_lite PUBLIC include)
target_compile_definitions(libdrip_lite PRIVATE OPENDRIP_EXPORTS)
find_package(JNI REQUIRED)
target_include_directories(libdrip_lite PRIVATE ${JNI_INCLUDE_DIRS})
target_link_libraries(libdrip_lite PRIVATE opengl32 gdi32 user32)

function(opendrip_compile_options target)
    target_compile_features(${target} PRIVATE cxx_std_17)
    set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX /fp:strict /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror
            -fno-fast-math -ffp-contract=off)
        if(MINGW)
            target_link_options(${target} PRIVATE -static)
        endif()
    endif()
endfunction()

add_library(opendrip_host_mapping OBJECT
    src/jvm/host_mapping.cpp
    src/jvm/host_mapping_data.cpp)
target_include_directories(opendrip_host_mapping PRIVATE include src ${JNI_INCLUDE_DIRS})
opendrip_compile_options(opendrip_host_mapping)
target_sources(libdrip_lite PRIVATE $<TARGET_OBJECTS:opendrip_host_mapping>)

opendrip_compile_options(libdrip_lite)

set(opendrip_control_html "${CMAKE_CURRENT_SOURCE_DIR}/web/control/index.html")
set(opendrip_control_adapter "${CMAKE_CURRENT_SOURCE_DIR}/web/control/official-adapter.js")
set(opendrip_control_template "${CMAKE_CURRENT_SOURCE_DIR}/src/control/ui_embedded.hpp.in")
set(opendrip_control_embed "${CMAKE_CURRENT_SOURCE_DIR}/src/control/embed_ui.cmake")
set(opendrip_control_header "${CMAKE_CURRENT_BINARY_DIR}/generated/ui_embedded.hpp")
add_custom_command(
    OUTPUT "${opendrip_control_header}"
    COMMAND "${CMAKE_COMMAND}" "-DHTML=${opendrip_control_html}" "-DADAPTER=${opendrip_control_adapter}"
        "-DTEMPLATE=${opendrip_control_template}" "-DOUTPUT=${opendrip_control_header}"
        -P "${opendrip_control_embed}"
    DEPENDS "${opendrip_control_html}" "${opendrip_control_adapter}" "${opendrip_control_template}" "${opendrip_control_embed}"
    VERBATIM
)
add_executable(opendrip_injector src/control/injector.cpp src/control/injector_console.cpp
    src/control/console.cpp "${opendrip_control_header}")
target_include_directories(opendrip_injector PRIVATE include ${JNI_INCLUDE_DIRS} "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(opendrip_injector PRIVATE shell32 user32 ws2_32)
opendrip_compile_options(opendrip_injector)

include(CTest)
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT BUILD_TESTING)
    set(opendrip_release_resource "${CMAKE_CURRENT_BINARY_DIR}/generated/release_build.rc")
    add_custom_target(opendrip_release_stamp
        BYPRODUCTS "${opendrip_release_resource}"
        COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${opendrip_release_resource}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/src/control/release_stamp.cmake"
        VERBATIM
    )
    add_library(opendrip_release_resource OBJECT "${opendrip_release_resource}")
    add_dependencies(opendrip_release_resource opendrip_release_stamp)
    target_sources(opendrip_injector PRIVATE $<TARGET_OBJECTS:opendrip_release_resource>)
    target_sources(libdrip_lite PRIVATE $<TARGET_OBJECTS:opendrip_release_resource>)
endif()

if(BUILD_TESTING)
    # The per-behavior trace suite is kept for image reconciliation, but the
    # default run stays small enough to use during ordinary development.
    option(OPENDRIP_FULL_TESTS "Register every per-behavior regression test" OFF)
    set(OPENDRIP_CORE_TESTS
        bootstrap_lifecycle
        control_pipe_lifecycle
        offline_host
        offline_hud
        hud_fps_state
        target_indicator_wgl
        gl_blur_work_wgl
        native_io_integration
        jvm_native_load
        jvm_host_profiles
        jvm_bootstrap_load
        jvm_local_controls
        jvm_module_controls
    )

    function(opendrip_register_test)
        list(GET ARGN 0 keyword)
        if(keyword STREQUAL "NAME")
            list(GET ARGN 1 name)
        else()
            set(name "${keyword}")
        endif()
        if(NOT OPENDRIP_FULL_TESTS AND NOT name IN_LIST OPENDRIP_CORE_TESTS)
            return()
        endif()
        add_test(${ARGN})
        set_property(GLOBAL APPEND PROPERTY OPENDRIP_REGISTERED_TESTS "${name}")
    endfunction()

    function(opendrip_set_test_properties)
        set(names)
        set(properties)
        set(collecting_names TRUE)
        foreach(argument IN LISTS ARGN)
            if(collecting_names AND argument STREQUAL "PROPERTIES")
                set(collecting_names FALSE)
                list(APPEND properties "${argument}")
            elseif(collecting_names)
                list(APPEND names "${argument}")
            else()
                list(APPEND properties "${argument}")
            endif()
        endforeach()
        get_property(registered GLOBAL PROPERTY OPENDRIP_REGISTERED_TESTS)
        set(filtered)
        foreach(name IN LISTS names)
            if(name IN_LIST registered)
                list(APPEND filtered "${name}")
            endif()
        endforeach()
        if(filtered)
            set_tests_properties(${filtered} ${properties})
        endif()
    endfunction()

    add_executable(bootstrap_lifecycle tests/shared/bootstrap_lifecycle.cpp)
    target_include_directories(bootstrap_lifecycle PRIVATE include)
    opendrip_compile_options(bootstrap_lifecycle)
    opendrip_register_test(NAME bootstrap_lifecycle COMMAND bootstrap_lifecycle $<TARGET_FILE:libdrip_lite>)
    opendrip_set_test_properties(bootstrap_lifecycle PROPERTIES TIMEOUT 10)
    add_executable(module_constructor_defaults tests/shared/module_constructor_defaults.cpp
        src/modules/movement/bridge_assist.cpp
        src/modules/visual/hud_header.cpp
        src/modules/visual/hud_font_metrics.cpp
        src/modules/visual/hud_fps.cpp)
    target_include_directories(module_constructor_defaults PRIVATE src include)
    opendrip_compile_options(module_constructor_defaults)
    opendrip_register_test(NAME module_constructor_defaults COMMAND module_constructor_defaults)
    add_executable(font_atlas_source tests/visual/font_atlas_source.cpp
        src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(font_atlas_source PRIVATE src include)
    target_link_libraries(font_atlas_source PRIVATE gdi32)
    opendrip_compile_options(font_atlas_source)
    add_dependencies(font_atlas_source libdrip_lite)
    opendrip_register_test(NAME font_atlas_source COMMAND font_atlas_source)
    opendrip_set_test_properties(font_atlas_source PROPERTIES TIMEOUT 30
        ENVIRONMENT "OPENDRIP_FONT_DIR=${CMAKE_CURRENT_SOURCE_DIR}/resources/optional-fonts")
    add_executable(font_atlas_embedded_default tests/visual/font_atlas_source.cpp
        src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(font_atlas_embedded_default PRIVATE src include)
    target_link_libraries(font_atlas_embedded_default PRIVATE libdrip_lite gdi32)
    target_compile_definitions(font_atlas_embedded_default PRIVATE OPENDRIP_ATLAS_EMBEDDED_TEST)
    opendrip_compile_options(font_atlas_embedded_default)
    add_dependencies(font_atlas_embedded_default libdrip_lite)
    opendrip_register_test(NAME font_atlas_embedded_default COMMAND font_atlas_embedded_default)
    opendrip_set_test_properties(font_atlas_embedded_default PROPERTIES TIMEOUT 30
        ENVIRONMENT "OPENDRIP_FONT_DIR=")
    add_executable(font_atlas_partial_override tests/visual/font_atlas_source.cpp
        src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(font_atlas_partial_override PRIVATE src include)
    target_link_libraries(font_atlas_partial_override PRIVATE libdrip_lite gdi32)
    target_compile_definitions(font_atlas_partial_override PRIVATE OPENDRIP_ATLAS_PARTIAL_TEST)
    opendrip_compile_options(font_atlas_partial_override)
    add_dependencies(font_atlas_partial_override libdrip_lite)
    opendrip_register_test(NAME font_atlas_partial_override COMMAND font_atlas_partial_override)
    opendrip_set_test_properties(font_atlas_partial_override PROPERTIES TIMEOUT 30
        ENVIRONMENT "OPENDRIP_FONT_DIR=")

    add_executable(control_pipe_lifecycle tests/shared/control_pipe_lifecycle.cpp)
    target_include_directories(control_pipe_lifecycle PRIVATE src include ${JNI_INCLUDE_DIRS})
    opendrip_compile_options(control_pipe_lifecycle)
    opendrip_register_test(NAME control_pipe_lifecycle COMMAND control_pipe_lifecycle $<TARGET_FILE:libdrip_lite>)
    opendrip_set_test_properties(control_pipe_lifecycle PROPERTIES TIMEOUT 10)
    add_executable(offline_host tests/shared/offline_host.cpp)
    target_include_directories(offline_host PRIVATE include)
    opendrip_compile_options(offline_host)
    opendrip_register_test(NAME offline_host COMMAND offline_host $<TARGET_FILE:libdrip_lite>)

    add_executable(offline_hud tests/shared/offline_hud.cpp)
    target_link_libraries(offline_hud PRIVATE libdrip_lite opengl32 gdi32 user32)
    opendrip_compile_options(offline_hud)
    opendrip_register_test(NAME offline_hud COMMAND offline_hud)
    opendrip_set_test_properties(offline_hud PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(hud_fps_trace tests/visual/hud_fps_trace.cpp src/modules/visual/hud_fps.cpp
        src/modules/visual/hud_header.cpp src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(hud_fps_trace PRIVATE include src)
    opendrip_compile_options(hud_fps_trace)

    add_executable(hud_font_metrics_trace tests/visual/hud_font_metrics_trace.cpp src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(hud_font_metrics_trace PRIVATE src)
    opendrip_compile_options(hud_font_metrics_trace)

    add_executable(hud_module_list_rows_trace tests/visual/hud_module_list_rows_trace.cpp src/modules/visual/hud_module_list.cpp
        src/modules/visual/hud_list.cpp src/modules/visual/hud_list_sort.cpp src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(hud_module_list_rows_trace PRIVATE include src ${JNI_INCLUDE_DIRS})
    target_link_libraries(hud_module_list_rows_trace PRIVATE user32)
    opendrip_compile_options(hud_module_list_rows_trace)
    opendrip_register_test(NAME hud_module_list_rows_state COMMAND hud_module_list_rows_trace)

    add_executable(hud_notice_rows_trace tests/visual/notifications_rows_trace.cpp src/modules/visual/notifications.cpp
        src/modules/visual/notifications_queue.cpp src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(hud_notice_rows_trace PRIVATE include src)
    opendrip_compile_options(hud_notice_rows_trace)
    opendrip_register_test(NAME hud_notice_rows_state COMMAND hud_notice_rows_trace)

    add_executable(bed_labels_state_trace tests/visual/bed_plates_state_trace.cpp src/modules/visual/bed_plates.cpp)
    target_include_directories(bed_labels_state_trace PRIVATE src)
    opendrip_compile_options(bed_labels_state_trace)

    add_executable(bed_label_layout_trace tests/visual/bed_plates_layout_trace.cpp src/modules/visual/bed_plates_layout.cpp)
    target_include_directories(bed_label_layout_trace PRIVATE src)
    opendrip_compile_options(bed_label_layout_trace)
    opendrip_register_test(NAME hud_fps_state COMMAND hud_fps_trace --check)

    add_executable(block_highlight_palette_trace tests/visual/block_esp_palette_trace.cpp
        src/modules/visual/block_esp_palette.cpp)
    target_include_directories(block_highlight_palette_trace PRIVATE src)
    opendrip_compile_options(block_highlight_palette_trace)

    add_executable(block_highlight_scan_trace tests/visual/block_esp_scan_trace.cpp src/modules/visual/block_esp_scan.cpp)
    target_include_directories(block_highlight_scan_trace PRIVATE src)
    opendrip_compile_options(block_highlight_scan_trace)

    add_executable(block_highlight_section_trace tests/visual/block_esp_section_trace.cpp
        src/modules/visual/block_esp_section.cpp)
    target_include_directories(block_highlight_section_trace PRIVATE src)
    opendrip_compile_options(block_highlight_section_trace)

    add_executable(block_highlight_mesh_trace tests/visual/block_esp_mesh_trace.cpp src/modules/visual/block_esp_mesh.cpp)
    target_include_directories(block_highlight_mesh_trace PRIVATE src)
    opendrip_compile_options(block_highlight_mesh_trace)

    add_executable(dropped_items_collection_trace tests/visual/item_esp_collection_trace.cpp src/modules/visual/item_esp.cpp)
    target_include_directories(dropped_items_collection_trace PRIVATE src)
    opendrip_compile_options(dropped_items_collection_trace)

    add_executable(dropped_item_boxes_trace tests/visual/item_esp_boxes_trace.cpp src/modules/visual/item_esp_boxes.cpp)
    target_include_directories(dropped_item_boxes_trace PRIVATE src)
    opendrip_compile_options(dropped_item_boxes_trace)

    add_executable(dropped_item_labels_trace tests/visual/item_esp_labels_trace.cpp
        src/modules/visual/item_esp_labels.cpp src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(dropped_item_labels_trace PRIVATE src)
    opendrip_compile_options(dropped_item_labels_trace)

    add_executable(world_glyph_batch_state tests/visual/world_glyph_batch_state.cpp
        src/render/visual/world_glyph_batch.cpp src/modules/visual/hud_font_metrics.cpp
        src/modules/visual/name_tags_equipment.cpp)
    target_include_directories(world_glyph_batch_state PRIVATE src)
    opendrip_compile_options(world_glyph_batch_state)
    opendrip_register_test(NAME world_glyph_batch_state COMMAND world_glyph_batch_state)

    add_executable(window_input_queue_trace tests/jvm/window_input_queue_trace.cpp)
    target_include_directories(window_input_queue_trace PRIVATE src)
    opendrip_compile_options(window_input_queue_trace)
    opendrip_register_test(NAME window_input_queue_state COMMAND window_input_queue_trace)

    add_executable(world_glyph_sort_trace tests/visual/world_glyph_sort_trace.cpp)
    target_include_directories(world_glyph_sort_trace PRIVATE src)
    opendrip_compile_options(world_glyph_sort_trace)

    add_executable(hud_fireball_warning_trace tests/visual/fireballs_warning_trace.cpp src/modules/visual/fireballs_warning.cpp)
    target_include_directories(hud_fireball_warning_trace PRIVATE include src ${JNI_INCLUDE_DIRS})
    opendrip_compile_options(hud_fireball_warning_trace)

    add_executable(hud_notice_queue_trace tests/visual/notifications_queue_trace.cpp src/modules/visual/notifications_queue.cpp)
    target_include_directories(hud_notice_queue_trace PRIVATE include src)
    opendrip_compile_options(hud_notice_queue_trace)

    add_executable(hud_inventory_hint_trace tests/utility/refill_inventory_hint_trace.cpp src/modules/utility/refill_inventory_hint.cpp)
    target_include_directories(hud_inventory_hint_trace PRIVATE src)
    opendrip_compile_options(hud_inventory_hint_trace)

    add_executable(refill_warning_state tests/utility/refill_warning_state.cpp)
    target_include_directories(refill_warning_state PRIVATE src)
    opendrip_compile_options(refill_warning_state)
    opendrip_register_test(NAME refill_warning_state COMMAND refill_warning_state)

    add_executable(hud_panel_composer_trace tests/visual/chat_panel_composer_trace.cpp
        src/modules/visual/chat_panel_composer.cpp src/modules/visual/chat_panel_outbox.cpp
        src/modules/visual/chat_panel_records.cpp)
    target_include_directories(hud_panel_composer_trace PRIVATE src)
    opendrip_compile_options(hud_panel_composer_trace)
    opendrip_register_test(NAME hud_panel_composer_state COMMAND hud_panel_composer_trace)

    add_executable(hud_panel_count_trace tests/visual/chat_panel_count_trace.cpp src/modules/visual/chat_panel_count.cpp)
    target_include_directories(hud_panel_count_trace PRIVATE include src)
    opendrip_compile_options(hud_panel_count_trace)

    add_executable(hud_panel_records_trace tests/visual/chat_panel_records_trace.cpp
        src/modules/visual/chat_panel_records.cpp src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(hud_panel_records_trace PRIVATE include src ${JNI_INCLUDE_DIRS})
    opendrip_compile_options(hud_panel_records_trace)

    add_executable(hud_panel_wrap_trace tests/visual/chat_panel_wrap_trace.cpp
        src/modules/visual/chat_panel_wrap.cpp src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(hud_panel_wrap_trace PRIVATE src)
    opendrip_compile_options(hud_panel_wrap_trace)

    add_executable(hud_radar_trace tests/visual/radar_trace.cpp src/modules/visual/radar.cpp)
    target_include_directories(hud_radar_trace PRIVATE include src ${JNI_INCLUDE_DIRS})
    opendrip_compile_options(hud_radar_trace)

    add_executable(hud_radar_roster_trace tests/settings/friends_roster_trace.cpp src/modules/settings/friends_roster.cpp)
    target_include_directories(hud_radar_roster_trace PRIVATE src)
    opendrip_compile_options(hud_radar_roster_trace)
    opendrip_register_test(NAME hud_radar_roster_state COMMAND hud_radar_roster_trace --check)

    add_executable(hud_player_exclusions_trace tests/utility/anti_bot_trace.cpp
        src/modules/utility/anti_bot.cpp)
    target_include_directories(hud_player_exclusions_trace PRIVATE src)
    opendrip_compile_options(hud_player_exclusions_trace)
    opendrip_register_test(NAME hud_player_exclusions_state COMMAND hud_player_exclusions_trace --check)

    add_executable(hud_trajectory_trace tests/visual/trajectories_trace.cpp src/modules/visual/trajectories.cpp)
    add_executable(hud_trajectory_replay_trace tests/visual/trajectories_replay_trace.cpp
        src/modules/visual/trajectories.cpp src/modules/visual/trajectories_replay.cpp)
    target_include_directories(hud_trajectory_replay_trace PRIVATE src)
    opendrip_compile_options(hud_trajectory_replay_trace)
    target_include_directories(hud_trajectory_trace PRIVATE src)
    opendrip_compile_options(hud_trajectory_trace)
    opendrip_register_test(NAME hud_trajectory_state COMMAND hud_trajectory_trace --check)

    add_executable(hud_trajectory_color_trace tests/visual/trajectories_color_trace.cpp src/modules/visual/trajectories_color.cpp)
    target_include_directories(hud_trajectory_color_trace PRIVATE src)
    opendrip_compile_options(hud_trajectory_color_trace)

    add_executable(hud_associated_marker_trace tests/visual/target_indicator_trace.cpp src/modules/visual/target_indicator.cpp)
    target_include_directories(hud_associated_marker_trace PRIVATE src)
    opendrip_compile_options(hud_associated_marker_trace)

    add_executable(target_indicator_wgl tests/visual/target_indicator_wgl.cpp src/render/visual/target_indicator_gl.cpp
        src/render/world_depth_gl.cpp)
    target_include_directories(target_indicator_wgl PRIVATE include ${JNI_INCLUDE_DIRS})
    target_link_libraries(target_indicator_wgl PRIVATE opengl32 gdi32 user32)
    opendrip_compile_options(target_indicator_wgl)
    opendrip_register_test(NAME target_indicator_wgl COMMAND target_indicator_wgl)
    opendrip_set_test_properties(target_indicator_wgl PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(tracked_association_trace tests/combat/aim_assist_trace.cpp src/modules/combat/aim_assist.cpp)
    target_include_directories(tracked_association_trace PRIVATE src)
    opendrip_compile_options(tracked_association_trace)

    add_executable(secondary_association_selection_trace tests/combat/triggerbot_selection_trace.cpp
        src/modules/combat/triggerbot_selection.cpp)
    target_include_directories(secondary_association_selection_trace PRIVATE src)
    opendrip_compile_options(secondary_association_selection_trace)

    add_executable(secondary_association_actions_trace tests/combat/triggerbot_actions_trace.cpp
        src/modules/combat/triggerbot.cpp src/modules/shared/scheduled_window_events.cpp)
    target_include_directories(secondary_association_actions_trace PRIVATE src)
    target_link_libraries(secondary_association_actions_trace PRIVATE user32)
    opendrip_compile_options(secondary_association_actions_trace)
    opendrip_register_test(NAME secondary_association_actions COMMAND secondary_association_actions_trace)

    add_executable(secondary_activity_trace tests/combat/secondary_activity_trace.cpp)
    target_include_directories(secondary_activity_trace PRIVATE src)
    opendrip_compile_options(secondary_activity_trace)
    opendrip_register_test(NAME secondary_activity_state COMMAND secondary_activity_trace)

    add_executable(reach_range_trace tests/combat/reach_range_trace.cpp src/modules/combat/reach_range.cpp)
    target_include_directories(reach_range_trace PRIVATE src)
    opendrip_compile_options(reach_range_trace)

    add_executable(reach_history_trace tests/combat/reach_history_trace.cpp src/modules/combat/reach_history.cpp
        src/modules/combat/reach_history_layout.cpp)
    target_include_directories(reach_history_trace PRIVATE src)
    opendrip_compile_options(reach_history_trace)

    add_executable(reach_require_chase_trace tests/combat/reach_require_chase_trace.cpp
        src/modules/combat/reach_history.cpp)
    target_include_directories(reach_require_chase_trace PRIVATE src)
    opendrip_compile_options(reach_require_chase_trace)
    opendrip_register_test(NAME reach_require_chase_state COMMAND reach_require_chase_trace)

    add_executable(reach_hit_trace tests/combat/reach_hit_trace.cpp src/modules/combat/reach_hit.cpp src/modules/combat/reach_history.cpp)
    target_include_directories(reach_hit_trace PRIVATE src)
    opendrip_compile_options(reach_hit_trace)

    add_executable(blocking_axe_trace tests/utility/auto_item_trace.cpp src/modules/utility/auto_item.cpp)
    target_include_directories(blocking_axe_trace PRIVATE src)
    opendrip_compile_options(blocking_axe_trace)

    add_executable(player_skeleton_trace tests/visual/player_esp_skeleton_trace.cpp src/modules/visual/player_esp_skeleton.cpp)
    target_include_directories(player_skeleton_trace PRIVATE src)
    opendrip_compile_options(player_skeleton_trace)

    add_executable(player_boxes_trace tests/visual/player_esp_boxes_trace.cpp src/modules/visual/player_esp_boxes.cpp)
    target_include_directories(player_boxes_trace PRIVATE src)
    opendrip_compile_options(player_boxes_trace)

    add_executable(player_model_trace tests/visual/outlines_trace.cpp src/modules/visual/outlines.cpp
        src/modules/visual/player_esp_boxes.cpp)
    target_include_directories(player_model_trace PRIVATE src)
    opendrip_compile_options(player_model_trace)

    add_executable(player_tags_trace tests/visual/name_tags_trace.cpp src/modules/visual/name_tags.cpp)
    target_include_directories(player_tags_trace PRIVATE src)
    opendrip_compile_options(player_tags_trace)

    add_executable(player_tag_background_trace tests/visual/name_tags_background_trace.cpp
        src/modules/visual/name_tags_background.cpp src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(player_tag_background_trace PRIVATE src)
    opendrip_compile_options(player_tag_background_trace)

    add_executable(player_tag_background_wgl tests/visual/name_tags_background_wgl.cpp)
    target_link_libraries(player_tag_background_wgl PRIVATE opengl32 gdi32 user32)
    opendrip_compile_options(player_tag_background_wgl)

    add_executable(player_tag_cpu_background_wgl tests/visual/name_tags_cpu_background_wgl.cpp
        src/render/visual/item_esp_labels_gl.cpp src/render/visual/world_glyph_batch.cpp src/render/world_depth_gl.cpp
        src/modules/visual/hud_font_metrics.cpp src/modules/visual/name_tags_equipment.cpp)
    target_include_directories(player_tag_cpu_background_wgl PRIVATE include ${JNI_INCLUDE_DIRS})
    target_link_libraries(player_tag_cpu_background_wgl PRIVATE opengl32 gdi32 user32)
    opendrip_compile_options(player_tag_cpu_background_wgl)
    opendrip_register_test(NAME player_tag_cpu_background_wgl COMMAND player_tag_cpu_background_wgl)
    opendrip_set_test_properties(player_tag_cpu_background_wgl PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(world_glyph_gpu_wgl tests/visual/world_glyph_gpu_wgl.cpp)
    target_link_libraries(world_glyph_gpu_wgl PRIVATE opengl32 gdi32 user32)
    opendrip_compile_options(world_glyph_gpu_wgl)

    add_executable(hud_glyph_gpu_wgl tests/visual/hud_glyph_gpu_wgl.cpp)
    target_link_libraries(hud_glyph_gpu_wgl PRIVATE opengl32 gdi32 user32)
    opendrip_compile_options(hud_glyph_gpu_wgl)

    add_executable(gl_blur_work_wgl
        tests/visual/gl_blur_work_wgl.cpp tests/visual/block_bloom_wgl.cpp src/render/gl_blur_work.cpp
        src/render/world_depth_gl.cpp src/render/world_box_gl.cpp src/render/visual/player_esp_skeleton_gpu.cpp
        src/render/visual/item_esp_labels_gl.cpp src/render/visual/world_glyph_batch.cpp src/render/visual/trajectories_gl.cpp
        src/render/visual/bed_plates.cpp src/modules/visual/bed_plates.cpp src/modules/visual/bed_plates_layout.cpp
        src/modules/visual/name_tags_equipment.cpp
        src/render/visual/hud_gl.cpp src/render/visual/hud_frame.cpp src/render/visual/chat_panel.cpp
        src/render/visual/radar.cpp src/render/rectangles.cpp
        src/modules/visual/hud_font_metrics.cpp src/modules/visual/hud_mask.cpp src/modules/visual/block_esp_mesh.cpp
        src/modules/visual/chat_panel_composer.cpp src/modules/visual/chat_panel_count.cpp
        src/modules/visual/chat_panel_outbox.cpp src/modules/visual/chat_panel_records.cpp src/modules/visual/chat_panel_wrap.cpp
        src/modules/visual/item_esp_boxes.cpp src/modules/visual/name_tags_background.cpp src/modules/visual/outlines.cpp
        src/modules/visual/player_esp_boxes.cpp src/modules/visual/player_esp_skeleton.cpp src/modules/visual/radar.cpp)
    target_include_directories(gl_blur_work_wgl PRIVATE include ${JNI_INCLUDE_DIRS})
    if(MSVC)
        target_compile_options(gl_blur_work_wgl PRIVATE "/FI${CMAKE_CURRENT_SOURCE_DIR}/tests/visual/gl_blur_work_dispatch.hpp")
    else()
        target_compile_options(gl_blur_work_wgl PRIVATE -include "${CMAKE_CURRENT_SOURCE_DIR}/tests/visual/gl_blur_work_dispatch.hpp")
    endif()
    target_link_libraries(gl_blur_work_wgl PRIVATE opengl32 gdi32 user32)
    opendrip_compile_options(gl_blur_work_wgl)
    opendrip_register_test(NAME gl_blur_work_wgl COMMAND gl_blur_work_wgl)
    opendrip_register_test(NAME chat_history_atlas_immediate COMMAND gl_blur_work_wgl --chat-history-immediate)
    opendrip_set_test_properties(gl_blur_work_wgl chat_history_atlas_immediate PROPERTIES
        SKIP_RETURN_CODE 77 ENVIRONMENT "OPENDRIP_FONT_DIR=")
    opendrip_register_test(NAME chat_history_external_atlas COMMAND gl_blur_work_wgl --external-atlases)
    opendrip_register_test(NAME chat_history_external_atlas_immediate
        COMMAND gl_blur_work_wgl --chat-history-immediate --external-atlases)
    opendrip_set_test_properties(chat_history_external_atlas chat_history_external_atlas_immediate PROPERTIES
        SKIP_RETURN_CODE 77 ENVIRONMENT "OPENDRIP_FONT_DIR=${CMAKE_CURRENT_SOURCE_DIR}/resources/optional-fonts")

    add_executable(world_glyph_fragment_wgl tests/visual/world_glyph_fragment_wgl.cpp)
    target_link_libraries(world_glyph_fragment_wgl PRIVATE opengl32 gdi32 user32)
    opendrip_compile_options(world_glyph_fragment_wgl)

    add_executable(player_tag_equipment_trace tests/visual/name_tags_equipment_trace.cpp
        src/modules/visual/name_tags_equipment.cpp src/modules/visual/hud_font_metrics.cpp)
    target_include_directories(player_tag_equipment_trace PRIVATE src)
    opendrip_compile_options(player_tag_equipment_trace)

    add_executable(player_screen_equipment_trace tests/visual/player_screen_equipment_trace.cpp
        src/modules/visual/player_screen_equipment.cpp src/modules/visual/player_esp_boxes.cpp
        src/modules/visual/hud_font_metrics.cpp src/render/rectangles.cpp)
    target_include_directories(player_screen_equipment_trace PRIVATE include src ${JNI_INCLUDE_DIRS})
    opendrip_compile_options(player_screen_equipment_trace)

    add_executable(player_tag_held_item_trace tests/visual/name_tags_held_item_trace.cpp src/modules/visual/name_tags_held_item.cpp)
    target_include_directories(player_tag_held_item_trace PRIVATE src)
    opendrip_compile_options(player_tag_held_item_trace)

    add_executable(module39_interlock_trace tests/utility/block_in_interlock_trace.cpp src/modules/utility/block_in_interlock.cpp)
    target_include_directories(module39_interlock_trace PRIVATE src)
    opendrip_compile_options(module39_interlock_trace)

    add_executable(module39_actions_trace tests/utility/block_in_actions_trace.cpp src/modules/utility/block_in_actions.cpp)
    target_include_directories(module39_actions_trace PRIVATE src/modules/utility)
    opendrip_compile_options(module39_actions_trace)

    add_executable(module39_inventory_trace tests/utility/block_in_inventory_trace.cpp src/modules/utility/block_in_inventory.cpp)
    target_include_directories(module39_inventory_trace PRIVATE src/modules/utility)
    opendrip_compile_options(module39_inventory_trace)

    add_executable(module39_targets_trace tests/utility/block_in_targets_trace.cpp src/modules/utility/block_in_targets.cpp)
    target_include_directories(module39_targets_trace PRIVATE src/modules/utility)
    opendrip_compile_options(module39_targets_trace)

    add_executable(module39_notice_trace tests/utility/block_in_notice_trace.cpp src/modules/utility/block_in.cpp
        src/modules/utility/block_in_actions.cpp src/modules/utility/block_in_interlock.cpp src/modules/utility/block_in_inventory.cpp
        src/modules/utility/block_in_targets.cpp src/modules/visual/notifications_queue.cpp)
    target_include_directories(module39_notice_trace PRIVATE include)
    opendrip_compile_options(module39_notice_trace)

    add_executable(blocking_axe_buckets_trace tests/utility/auto_item_buckets_trace.cpp src/modules/utility/auto_item_buckets.cpp)
    target_include_directories(blocking_axe_buckets_trace PRIVATE src/modules/utility)
    opendrip_compile_options(blocking_axe_buckets_trace)

    add_executable(blocking_axe_hold_trace tests/utility/auto_item_hold_trace.cpp src/modules/utility/auto_item_hold.cpp)
    target_include_directories(blocking_axe_hold_trace PRIVATE src/modules/utility)
    opendrip_compile_options(blocking_axe_hold_trace)

    add_executable(blocking_axe_selection_trace tests/utility/auto_item_selection_trace.cpp
        src/modules/utility/auto_item.cpp src/modules/utility/auto_item_selection.cpp)
    target_include_directories(blocking_axe_selection_trace PRIVATE src/modules/utility)
    opendrip_compile_options(blocking_axe_selection_trace)

    add_executable(mushroom_stew_trace tests/utility/auto_soup_trace.cpp src/modules/utility/auto_soup.cpp)
    target_include_directories(mushroom_stew_trace PRIVATE src/modules/utility)
    opendrip_compile_options(mushroom_stew_trace)

    add_executable(offhand_totem_trace tests/utility/auto_totem_trace.cpp src/modules/utility/auto_totem.cpp)
    target_include_directories(offhand_totem_trace PRIVATE src/modules/utility)
    opendrip_compile_options(offhand_totem_trace)

    add_executable(scheduled_bindings_trace tests/shared/scheduled_bindings_trace.cpp src/modules/shared/scheduled_bindings.cpp)
    target_include_directories(scheduled_bindings_trace PRIVATE src/modules/shared)
    opendrip_compile_options(scheduled_bindings_trace)

    add_executable(scheduled_window_events_trace tests/shared/scheduled_window_events_trace.cpp
        src/modules/shared/scheduled_window_events.cpp)
    target_include_directories(scheduled_window_events_trace PRIVATE src/modules/shared)
    opendrip_compile_options(scheduled_window_events_trace)

    add_executable(window_modal_filter_trace tests/shared/window_modal_filter_trace.cpp)
    target_include_directories(window_modal_filter_trace PRIVATE src)
    opendrip_compile_options(window_modal_filter_trace)

    add_executable(player_skeleton_gpu_trace tests/visual/player_esp_skeleton_gpu_trace.cpp)
    target_link_libraries(player_skeleton_gpu_trace PRIVATE opengl32 gdi32 user32)
    opendrip_compile_options(player_skeleton_gpu_trace)

    add_executable(position_trail_trace tests/movement/fake_lag_trace.cpp src/modules/movement/fake_lag.cpp)
    target_include_directories(position_trail_trace PRIVATE src)
    opendrip_compile_options(position_trail_trace)

    add_executable(native_write_trace tests/shared/native_write_trace.cpp src/jvm/native_write_queue.cpp)
    target_include_directories(native_write_trace PRIVATE src ${JNI_INCLUDE_DIRS})
    opendrip_compile_options(native_write_trace)

    add_executable(native_io_integration tests/shared/native_io_integration.cpp
        src/jvm/native_read_dispatch.cpp src/jvm/native_write_queue.cpp src/jvm/nio_thread_filter.cpp
        src/modules/combat/backtrack.cpp src/modules/combat/backtrack_selection.cpp
        src/modules/movement/fake_lag.cpp src/modules/combat/lag_range.cpp)
    target_include_directories(native_io_integration PRIVATE src ${JNI_INCLUDE_DIRS})
    opendrip_compile_options(native_io_integration)
    opendrip_register_test(NAME native_io_integration COMMAND native_io_integration)

    add_executable(native_read_gate_trace tests/combat/backtrack_trace.cpp src/modules/combat/backtrack.cpp
        src/modules/combat/backtrack_selection.cpp)
    target_include_directories(native_read_gate_trace PRIVATE src)
    opendrip_compile_options(native_read_gate_trace)

    add_executable(native_read_dispatch_trace tests/shared/native_read_dispatch_trace.cpp src/jvm/native_read_dispatch.cpp)
    target_include_directories(native_read_dispatch_trace PRIVATE src)
    opendrip_compile_options(native_read_dispatch_trace)

    add_executable(interaction_delays_trace tests/utility/fast_break_fast_place_trace.cpp src/modules/utility/fast_break_fast_place.cpp)
    target_include_directories(interaction_delays_trace PRIVATE src)
    opendrip_compile_options(interaction_delays_trace)

    add_executable(module38_trace tests/combat/velocity_trace.cpp src/modules/combat/velocity.cpp)
    target_include_directories(module38_trace PRIVATE src)
    opendrip_compile_options(module38_trace)

    add_executable(module13_trace tests/movement/bridge_assist_trace.cpp src/modules/movement/bridge_assist.cpp)
    target_include_directories(module13_trace PRIVATE src)
    opendrip_compile_options(module13_trace)
    opendrip_register_test(NAME module13_window_cleanup COMMAND module13_trace --window-cleanup)

    add_executable(module26_trace tests/utility/macros_trace.cpp src/modules/utility/macros.cpp)
    target_include_directories(module26_trace PRIVATE src)
    opendrip_compile_options(module26_trace)

    add_executable(module35_trace tests/movement/sprint_trace.cpp src/modules/movement/sprint.cpp)
    target_include_directories(module35_trace PRIVATE src)
    opendrip_compile_options(module35_trace)

    add_executable(module1_trace tests/combat/sprint_reset_trace.cpp src/modules/combat/sprint_reset.cpp src/modules/movement/sprint.cpp)
    target_include_directories(module1_trace PRIVATE src)
    opendrip_compile_options(module1_trace)

    add_executable(module3_arrows_trace tests/visual/tracers_arrows_trace.cpp src/modules/visual/tracers_arrows.cpp)
    target_include_directories(module3_arrows_trace PRIVATE src include ${JNI_INCLUDE_DIRS})
    opendrip_compile_options(module3_arrows_trace)
    add_executable(module3_tracers_trace tests/visual/tracers_tracers_trace.cpp src/modules/visual/tracers.cpp)
    target_include_directories(module3_tracers_trace PRIVATE src include ${JNI_INCLUDE_DIRS})
    opendrip_compile_options(module3_tracers_trace)
    add_executable(module28_inputs_trace tests/settings/options_inputs_trace.cpp src/modules/settings/options.cpp)
    target_include_directories(module28_inputs_trace PRIVATE src)
    opendrip_compile_options(module28_inputs_trace)

    add_executable(module7_cadence_trace tests/combat/auto_clicker_cadence_trace.cpp src/modules/combat/auto_clicker_cadence.cpp)
    target_include_directories(module7_cadence_trace PRIVATE src)
    opendrip_compile_options(module7_cadence_trace)

    add_executable(module7_phase_one_trace tests/combat/auto_clicker_phase_one_trace.cpp src/modules/combat/auto_clicker_phase_one.cpp)
    target_include_directories(module7_phase_one_trace PRIVATE src)
    opendrip_compile_options(module7_phase_one_trace)

    add_executable(module7_phase_five_trace tests/combat/auto_clicker_phase_five_trace.cpp src/modules/combat/auto_clicker.cpp
        src/modules/combat/auto_clicker_cadence.cpp src/modules/combat/auto_clicker_phase_one.cpp)
    target_include_directories(module7_phase_five_trace PRIVATE src)
    opendrip_compile_options(module7_phase_five_trace)

    add_executable(module7_sampling_trace tests/combat/auto_clicker_sampling_trace.cpp src/modules/combat/auto_clicker_sampling.cpp)
    target_include_directories(module7_sampling_trace PRIVATE src)
    opendrip_compile_options(module7_sampling_trace)

    add_executable(module14_render_trace tests/visual/chams_render_trace.cpp src/modules/visual/chams_render.cpp)
    target_include_directories(module14_render_trace PRIVATE src)
    opendrip_compile_options(module14_render_trace)

    add_executable(module15_plan_trace tests/utility/chest_stealer_plan_trace.cpp src/modules/utility/chest_stealer_plan.cpp)
    target_include_directories(module15_plan_trace PRIVATE src)
    opendrip_compile_options(module15_plan_trace)

    add_executable(module15_transfer_trace tests/utility/chest_stealer_transfer_trace.cpp
        src/modules/utility/chest_stealer_transfer.cpp src/modules/utility/chest_stealer_plan.cpp)
    target_include_directories(module15_transfer_trace PRIVATE src)
    opendrip_compile_options(module15_transfer_trace)

    add_executable(module33_refill_trace tests/utility/refill_trace.cpp src/modules/utility/refill.cpp)
    target_include_directories(module33_refill_trace PRIVATE src)
    opendrip_compile_options(module33_refill_trace)

    add_executable(module34_trace tests/utility/right_clicker_trace.cpp src/modules/utility/right_clicker.cpp src/modules/combat/auto_clicker_sampling.cpp)
    target_include_directories(module34_trace PRIVATE src)
    opendrip_compile_options(module34_trace)

    add_executable(module36_trace tests/movement/strafe_trace.cpp src/modules/movement/strafe.cpp)
    target_include_directories(module36_trace PRIVATE src)
    opendrip_compile_options(module36_trace)

    add_executable(module36_geometry_trace tests/movement/strafe_geometry_trace.cpp src/modules/movement/strafe_geometry.cpp)
    target_include_directories(module36_geometry_trace PRIVATE src)
    opendrip_compile_options(module36_geometry_trace)

    add_executable(module37_trace tests/movement/timer_trace.cpp src/modules/movement/timer.cpp)
    target_include_directories(module37_trace PRIVATE src)
    opendrip_compile_options(module37_trace)

    add_executable(module44_trace tests/combat/hit_select_trace.cpp src/modules/combat/hit_select.cpp)
    target_include_directories(module44_trace PRIVATE src)
    opendrip_compile_options(module44_trace)

    add_executable(write_delay_trace tests/combat/lag_range_trace.cpp src/modules/combat/lag_range.cpp)
    target_include_directories(write_delay_trace PRIVATE src)
    opendrip_compile_options(write_delay_trace)

    add_executable(view_override_distance_trace tests/visual/freelook_distance_trace.cpp
        src/modules/visual/freelook_distance.cpp)
    target_include_directories(view_override_distance_trace PRIVATE src)
    opendrip_compile_options(view_override_distance_trace)

    add_executable(view_override_transform_trace tests/visual/freelook_transform_trace.cpp
        src/modules/visual/freelook.cpp src/modules/visual/freelook_transform.cpp)
    target_include_directories(view_override_transform_trace PRIVATE src)
    opendrip_compile_options(view_override_transform_trace)

    add_executable(hud_unread_trace tests/visual/chat_unread_trace.cpp src/modules/visual/chat_unread.cpp)
    target_include_directories(hud_unread_trace PRIVATE include src)
    opendrip_compile_options(hud_unread_trace)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        foreach(fixture IN ITEMS lwjgl64 lwjgl glfw lwjgl_opengl)
            add_library(fixture_${fixture} SHARED tests/jvm/native_fixture.cpp)
            target_compile_definitions(fixture_${fixture} PRIVATE FIXTURE_${fixture})
            target_include_directories(fixture_${fixture} PRIVATE include ${JNI_INCLUDE_DIRS})
            set_target_properties(fixture_${fixture} PROPERTIES PREFIX "" OUTPUT_NAME ${fixture}
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/jvm-fixture")
            opendrip_compile_options(fixture_${fixture})
        endforeach()
        target_link_libraries(fixture_lwjgl64 PRIVATE opengl32 gdi32 user32 imm32)
        target_link_libraries(fixture_lwjgl PRIVATE opengl32 gdi32 user32 imm32)
        target_link_libraries(fixture_lwjgl_opengl PRIVATE opengl32)
        add_library(dropped_item_inputs_probe SHARED
            tests/jvm/visual/item_esp_inputs_probe.cpp src/jvm/visual/item_esp_inputs.cpp src/modules/visual/item_esp.cpp)
        target_include_directories(dropped_item_inputs_probe PRIVATE include src ${JNI_INCLUDE_DIRS})
        opendrip_compile_options(dropped_item_inputs_probe)
        add_library(radar_yaw_probe SHARED
            tests/jvm/visual/radar_yaw_probe.cpp src/jvm/visual/radar.cpp src/jvm/visual/radar_colors.cpp
            src/jvm/visual/trajectories_inputs.cpp src/jvm/player_inventory.cpp src/jvm/splash_effects.cpp
            src/jvm/visual/fireballs_camera.cpp
            src/jvm/utility/anti_bot.cpp src/modules/utility/anti_bot.cpp src/modules/settings/friends_roster.cpp)
        target_include_directories(radar_yaw_probe PRIVATE include src ${JNI_INCLUDE_DIRS})
        target_link_libraries(radar_yaw_probe PRIVATE opengl32)
        opendrip_compile_options(radar_yaw_probe)
        add_library(module39_probe SHARED
            tests/jvm/utility/block_in_probe.cpp tests/jvm/combat/aim_assist_turn_probe.cpp
            src/jvm/mouse_controls.cpp src/jvm/utility/block_in_host.cpp src/jvm/utility/block_in_keys.cpp
            src/jvm/combat/aim_assist_inputs.cpp
            src/jvm/utility/block_in_runtime.cpp src/jvm/visual/fireballs_camera.cpp src/modules/visual/freelook.cpp
            src/jvm/player_inventory.cpp src/jvm/splash_effects.cpp src/jvm/utility/refill_inventory.cpp
            src/jvm/visual/bed_plates_world.cpp
            src/jvm/visual/trajectories_inputs.cpp src/jvm/visual/trajectories_collision.cpp
            src/jvm/visual/radar_colors.cpp src/jvm/settings/friends_target.cpp src/jvm/utility/anti_bot.cpp
            src/jvm/movement/fake_lag_inputs.cpp src/modules/movement/fake_lag.cpp
            src/modules/utility/block_in.cpp src/modules/utility/block_in_actions.cpp src/modules/utility/block_in_interlock.cpp
            src/modules/utility/block_in_inventory.cpp src/modules/utility/block_in_targets.cpp src/modules/shared/scheduled_bindings.cpp
            src/modules/visual/bed_plates.cpp src/modules/visual/trajectories.cpp src/modules/settings/friends_roster.cpp
            src/modules/utility/anti_bot.cpp src/modules/combat/aim_assist.cpp)
        target_include_directories(module39_probe PRIVATE include src ${JNI_INCLUDE_DIRS})
        target_link_libraries(module39_probe PRIVATE user32 opengl32)
        opendrip_compile_options(module39_probe)
        add_library(module35_probe SHARED tests/jvm/movement/sprint_probe.cpp
            src/jvm/movement/sprint_inputs.cpp src/jvm/utility/block_in_keys.cpp src/modules/movement/sprint.cpp)
        target_include_directories(module35_probe PRIVATE include src ${JNI_INCLUDE_DIRS})
        target_link_libraries(module35_probe PRIVATE user32)
        opendrip_compile_options(module35_probe)
        add_library(module34_probe SHARED tests/jvm/utility/right_clicker_probe.cpp
            src/jvm/utility/right_clicker_inputs.cpp src/jvm/utility/fast_break_fast_place_inputs.cpp src/jvm/utility/auto_item_bucket_inputs.cpp
            src/jvm/visual/bed_plates_world.cpp src/jvm/settings/friends_target.cpp
            src/modules/visual/bed_plates.cpp src/modules/utility/right_clicker.cpp src/modules/utility/block_in_inventory.cpp)
        target_include_directories(module34_probe PRIVATE include src ${JNI_INCLUDE_DIRS})
        opendrip_compile_options(module34_probe)
        add_library(module28_probe SHARED tests/jvm/settings/options_probe.cpp
            src/jvm/settings/options_inputs.cpp src/jvm/utility/fast_break_fast_place_inputs.cpp src/jvm/utility/auto_item_bucket_inputs.cpp
            src/jvm/visual/bed_plates_world.cpp src/jvm/settings/friends_target.cpp
            src/modules/visual/bed_plates.cpp src/modules/settings/options.cpp)
        target_include_directories(module28_probe PRIVATE include src ${JNI_INCLUDE_DIRS})
        opendrip_compile_options(module28_probe)
        add_library(blocking_axe_buckets_probe SHARED tests/jvm/utility/auto_item_buckets_probe.cpp
            src/jvm/utility/auto_item_bucket_inputs.cpp src/jvm/utility/auto_item_inputs.cpp
            src/jvm/visual/radar_colors.cpp src/jvm/utility/anti_bot.cpp src/jvm/settings/friends_target.cpp
            src/modules/settings/friends_roster.cpp src/modules/utility/anti_bot.cpp
            src/modules/utility/auto_item.cpp src/modules/utility/auto_item_buckets.cpp src/modules/shared/scheduled_window_events.cpp)
        target_include_directories(blocking_axe_buckets_probe PRIVATE include src ${JNI_INCLUDE_DIRS})
        target_link_libraries(blocking_axe_buckets_probe PRIVATE user32)
        opendrip_compile_options(blocking_axe_buckets_probe)
        add_library(blocking_axe_hold_probe SHARED tests/jvm/utility/auto_item_hold_probe.cpp
            src/jvm/utility/auto_item_hold_inputs.cpp src/jvm/utility/auto_item_bucket_inputs.cpp
            src/jvm/settings/friends_target.cpp src/modules/utility/auto_item_hold.cpp)
        target_include_directories(blocking_axe_hold_probe PRIVATE include src ${JNI_INCLUDE_DIRS})
        opendrip_compile_options(blocking_axe_hold_probe)
        add_library(blocking_axe_selection_probe SHARED tests/jvm/utility/auto_item_selection_probe.cpp
            src/jvm/utility/auto_item_selection_inputs.cpp src/jvm/utility/auto_item_bucket_inputs.cpp src/jvm/utility/auto_item_inputs.cpp
            src/jvm/enchantment_level.cpp src/jvm/settings/friends_target.cpp
            src/jvm/visual/radar_colors.cpp src/jvm/utility/anti_bot.cpp src/modules/settings/friends_roster.cpp
            src/modules/utility/anti_bot.cpp src/modules/utility/auto_item.cpp src/modules/utility/auto_item_selection.cpp)
        target_include_directories(blocking_axe_selection_probe PRIVATE include src ${JNI_INCLUDE_DIRS})
        opendrip_compile_options(blocking_axe_selection_probe)
        foreach(probe IN ITEMS module34_probe module28_probe blocking_axe_hold_probe blocking_axe_selection_probe)
            target_sources(${probe} PRIVATE src/modules/utility/auto_item_buckets.cpp)
        endforeach()
        foreach(probe IN ITEMS dropped_item_inputs_probe radar_yaw_probe module39_probe module35_probe
                module34_probe module28_probe blocking_axe_buckets_probe blocking_axe_hold_probe
                blocking_axe_selection_probe)
            target_sources(${probe} PRIVATE $<TARGET_OBJECTS:opendrip_host_mapping>)
        endforeach()
        get_filename_component(opendrip_jdk "${JAVA_INCLUDE_PATH}" DIRECTORY)
        opendrip_register_test(NAME jvm_blocking_axe_hold_inputs COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/utility/auto_item_hold_host.py" "${opendrip_jdk}"
            "$<TARGET_FILE:blocking_axe_hold_probe>")
        opendrip_set_test_properties(jvm_blocking_axe_hold_inputs PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_blocking_axe_selection_inputs COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/utility/auto_item_selection_host.py" "${opendrip_jdk}"
            "$<TARGET_FILE:blocking_axe_selection_probe>")
        opendrip_set_test_properties(jvm_blocking_axe_selection_inputs PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_blocking_axe_buckets_inputs COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/utility/auto_item_buckets_host.py" "${opendrip_jdk}"
            "$<TARGET_FILE:blocking_axe_buckets_probe>")
        opendrip_set_test_properties(jvm_blocking_axe_buckets_inputs PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_module39_host COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/utility/block_in_host.py" "${opendrip_jdk}" "$<TARGET_FILE:module39_probe>")
        opendrip_set_test_properties(jvm_module39_host PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_tracked_association_turn_host COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/combat/aim_assist_turn_host.py" "${opendrip_jdk}"
            "$<TARGET_FILE:module39_probe>")
        opendrip_set_test_properties(jvm_tracked_association_turn_host PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_module35_host COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/movement/sprint_host.py" "${opendrip_jdk}" "$<TARGET_FILE:module35_probe>")
        opendrip_set_test_properties(jvm_module35_host PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_module34_host COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/utility/right_clicker_host.py" "${opendrip_jdk}" "$<TARGET_FILE:module34_probe>")
        opendrip_set_test_properties(jvm_module34_host PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_module28_host COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/settings/options_host.py" "${opendrip_jdk}" "$<TARGET_FILE:module28_probe>")
        opendrip_set_test_properties(jvm_module28_host PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_dropped_item_inputs COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/visual/item_esp_inputs_host.py" "${opendrip_jdk}"
            "$<TARGET_FILE:dropped_item_inputs_probe>")
        opendrip_set_test_properties(jvm_dropped_item_inputs PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_radar_yaw COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/visual/radar_yaw_host.py" "${opendrip_jdk}"
            "$<TARGET_FILE:radar_yaw_probe>")
        opendrip_set_test_properties(jvm_radar_yaw PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_native_load COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>")
        opendrip_register_test(NAME jvm_host_profiles COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/compat/host_profiles.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>")
        opendrip_register_test(NAME jvm_bootstrap_load COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --bootstrap)
        opendrip_set_test_properties(jvm_bootstrap_load PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture)
        opendrip_register_test(NAME jvm_nio_binding COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --nio)
        opendrip_set_test_properties(jvm_nio_binding PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture)
        opendrip_register_test(NAME jvm_nio_delay COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --nio-delay)
        opendrip_set_test_properties(jvm_nio_delay PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture)
        opendrip_register_test(NAME jvm_nio_scope COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --nio-scope)
        opendrip_set_test_properties(jvm_nio_scope PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture)
        opendrip_register_test(NAME jvm_nio_filter COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --nio-filter)
        opendrip_set_test_properties(jvm_nio_filter PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture)
        opendrip_register_test(NAME jvm_nio_pump COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --nio-pump)
        opendrip_set_test_properties(jvm_nio_pump PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture)
        opendrip_register_test(NAME jvm_self_status COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --self-status)
        opendrip_set_test_properties(jvm_self_status PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture)
        opendrip_register_test(NAME jvm_self_status_rows COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --self-status-rows)
        opendrip_set_test_properties(jvm_self_status_rows PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture)
        opendrip_register_test(NAME jvm_local_controls COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --local-controls)
        opendrip_set_test_properties(jvm_local_controls PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture SKIP_RETURN_CODE 77)
        opendrip_register_test(NAME jvm_module_controls COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module-controls)
        opendrip_set_test_properties(jvm_module_controls PROPERTIES TIMEOUT 120 RESOURCE_LOCK jvm_fixture)
        opendrip_register_test(NAME local_console_launcher COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/shared/local_console_launcher.py" "$<TARGET_FILE:opendrip_injector>")
        opendrip_set_test_properties(local_console_launcher PROPERTIES TIMEOUT 30)
        opendrip_register_test(NAME jvm_module_notices COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module-notices)
        opendrip_register_test(NAME jvm_hud_list_live COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --hud-list-live)
        opendrip_register_test(NAME jvm_hud_clear_cache COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --hud-clear-cache)
        opendrip_set_test_properties(jvm_hud_clear_cache PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture SKIP_RETURN_CODE 77)
        opendrip_register_test(NAME jvm_native_delays COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --native-delays)
        opendrip_register_test(NAME jvm_panel_window COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --panel-window)
        opendrip_register_test(NAME jvm_panel_inbox COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --panel-inbox)
        opendrip_register_test(NAME jvm_panel_outbound COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --panel-outbound)
        opendrip_set_test_properties(jvm_panel_outbound PROPERTIES TIMEOUT 30 RESOURCE_LOCK jvm_fixture)
        opendrip_register_test(NAME jvm_tracked_association COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --tracked-association)
        opendrip_register_test(NAME jvm_view_override COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --view-override)
        opendrip_register_test(NAME jvm_secondary_association COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --secondary-association)
        opendrip_register_test(NAME jvm_bed_labels COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --bed-labels)
        opendrip_register_test(NAME jvm_bed_labels_core COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --bed-labels-core)
        opendrip_register_test(NAME jvm_trajectory COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --trajectory)
        opendrip_register_test(NAME jvm_dropped_items COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --dropped-items)
        opendrip_register_test(NAME jvm_block_highlights COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --block-highlights)
        opendrip_register_test(NAME jvm_reach_range COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --reach-range)
        opendrip_register_test(NAME jvm_interaction_delays COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --interaction-delays)
        opendrip_register_test(NAME jvm_module38 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module38)
        opendrip_register_test(NAME jvm_module13 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module13)
        opendrip_register_test(NAME jvm_module26 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module26)
        opendrip_register_test(NAME jvm_module35 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module35)
        opendrip_register_test(NAME jvm_module36 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module36)
        opendrip_register_test(NAME jvm_module37 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module37)
        opendrip_register_test(NAME jvm_module44 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module44)
        opendrip_register_test(NAME jvm_module1 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module1)
        opendrip_register_test(NAME jvm_module7 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module7)
        opendrip_register_test(NAME jvm_module15 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module15)
        opendrip_register_test(NAME jvm_module14 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module14)
        opendrip_register_test(NAME jvm_module3 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module3)
        opendrip_register_test(NAME jvm_module33 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module33)
        opendrip_register_test(NAME jvm_module34 COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module34)
        opendrip_register_test(NAME jvm_blocking_axe COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --blocking-axe)
        opendrip_register_test(NAME jvm_blocking_axe_hold_window COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --blocking-axe-hold)
        opendrip_register_test(NAME jvm_blocking_axe_buckets_window COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --blocking-axe-buckets)
        opendrip_register_test(NAME jvm_blocking_axe_selection_window COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --blocking-axe-selection)
        opendrip_register_test(NAME jvm_mushroom_stew_window COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --mushroom-stew)
        opendrip_register_test(NAME jvm_offhand_totem_window COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --offhand-totem)
        opendrip_register_test(NAME jvm_module39_window COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --module39)
        opendrip_register_test(NAME jvm_player_skeleton COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --player-skeleton)
        opendrip_register_test(NAME jvm_player_boxes COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --player-boxes)
        opendrip_register_test(NAME jvm_player_model COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --player-model)
        opendrip_register_test(NAME jvm_player_tags COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --player-tags)
        opendrip_register_test(NAME jvm_player_screen_equipment COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --player-screen-equipment)
        opendrip_register_test(NAME jvm_position_trail COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/jvm/native_load.py" "${opendrip_jdk}"
            "$<TARGET_FILE:libdrip_lite>" "$<TARGET_FILE_DIR:fixture_lwjgl64>" --position-trail)
        opendrip_set_test_properties(jvm_module_notices jvm_hud_list_live jvm_native_delays jvm_panel_window jvm_panel_inbox jvm_tracked_association jvm_view_override
            jvm_secondary_association jvm_bed_labels jvm_bed_labels_core jvm_trajectory jvm_dropped_items jvm_block_highlights jvm_reach_range
            jvm_interaction_delays jvm_module1 jvm_module7 jvm_module13 jvm_module26 jvm_module35 jvm_module36
            jvm_module3 jvm_module14 jvm_module15 jvm_module33 jvm_module34 jvm_module37 jvm_module38 jvm_module44
            jvm_blocking_axe jvm_blocking_axe_hold_window jvm_blocking_axe_buckets_window
            jvm_blocking_axe_selection_window jvm_mushroom_stew_window jvm_offhand_totem_window jvm_module39_window
            jvm_player_skeleton jvm_player_boxes
            jvm_player_model jvm_player_tags jvm_player_screen_equipment jvm_position_trail
            PROPERTIES TIMEOUT 60 RESOURCE_LOCK jvm_fixture)
        opendrip_set_test_properties(jvm_native_load PROPERTIES TIMEOUT 120 RESOURCE_LOCK jvm_fixture)
        opendrip_set_test_properties(jvm_host_profiles PROPERTIES TIMEOUT 120 RESOURCE_LOCK jvm_fixture)
        opendrip_set_test_properties(jvm_module_notices jvm_hud_list_live jvm_native_delays jvm_panel_window jvm_panel_inbox jvm_tracked_association jvm_view_override
            jvm_secondary_association
            jvm_bed_labels_core jvm_dropped_items jvm_block_highlights jvm_reach_range jvm_blocking_axe jvm_blocking_axe_hold_window
            jvm_blocking_axe_buckets_window
            jvm_blocking_axe_selection_window jvm_mushroom_stew_window jvm_offhand_totem_window
            jvm_module1 jvm_module7 jvm_module13 jvm_module26 jvm_module35 jvm_module36 jvm_module38
            jvm_module3 jvm_module14 jvm_module15 jvm_module33 jvm_module34 jvm_module39_window jvm_module44
            jvm_player_skeleton jvm_player_boxes jvm_player_model jvm_player_tags jvm_player_screen_equipment jvm_position_trail
            PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

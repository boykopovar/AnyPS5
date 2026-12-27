add_test_executable(agc_driver_pm4_tests EXCLUDE_FROM_ALL
        tests/Pm4.cpp
)

target_include_directories(agc_driver_pm4_tests PRIVATE
        ${LIBS_INCLUDE_DIR}
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
)

target_link_libraries(agc_driver_pm4_tests PRIVATE
        libSceAgc
        libSceAgcDriver
        shader_recompiler_agc_driver
        libc
        libkernel
)

set_target_properties(agc_driver_pm4_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_driver_pm4_tests)

add_test_executable(agc_driver_graphics_tests EXCLUDE_FROM_ALL
        tests/Graphics.cpp
        tests/ColorTargetLayout.cpp
        tests/BdaResources.cpp
        tests/GuestAllocations.cpp
        tests/LiveStack.cpp
        tests/TextureFormat.cpp
        tests/TextureTiling.cpp
        tests/GuestTextureResource.cpp
        tests/GuestSamplerResource.cpp
        tests/TextureDetiler.cpp
        tests/DepthSurfaceReuse.cpp
        tests/LastRecordIndices.cpp
)

target_include_directories(agc_driver_graphics_tests PRIVATE
        ${LIBS_INCLUDE_DIR}
        $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>
        ${agcTextureDetileGeneratedRoot}
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler/IntermediateRepresentation/include
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler/ControlFlow/include
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler/RdnaDecoder/include
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
        ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
)

target_link_libraries(agc_driver_graphics_tests PRIVATE
        libSceAgcDriver
        libc
        libkernel
)

if(BUILD_TESTING AND MINGW)
    target_compile_definitions(agc_driver_graphics_tests PRIVATE APS5_AGC_ALLOCATION_COUNT=1)
endif()

if(BUILD_TESTING)
    add_test(NAME agc_driver_graphics_traced_stages COMMAND agc_driver_graphics_tests --traced-stages)
    set_tests_properties(agc_driver_graphics_traced_stages PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(agc_driver_graphics_traced_stages PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    foreach(mode IN ITEMS stencil-baseline stencil-retry depth-replacement)
        string(REPLACE "-" "_" name "${mode}")
        add_test(NAME agc_driver_unwatched_${name} COMMAND agc_driver_graphics_tests --depth-surface-refresh ${mode})
        set_tests_properties(agc_driver_unwatched_${name} PROPERTIES TIMEOUT 60)
        if(WIN32)
            set_tests_properties(agc_driver_unwatched_${name} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test(NAME agc_driver_stencil_ref_export_push_budget COMMAND agc_driver_graphics_tests --stencil-ref-export)
    set_tests_properties(agc_driver_stencil_ref_export_push_budget PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_stencil_ref_export_push_budget PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_command_batch_fence_failure COMMAND agc_driver_graphics_tests --command-batch-fence-failure)
    set_tests_properties(agc_command_batch_fence_failure PROPERTIES TIMEOUT 20)
    add_test(NAME agc_texture_tiling COMMAND agc_driver_graphics_tests --texture-tiling)
    set_tests_properties(agc_texture_tiling PROPERTIES TIMEOUT 120)
    add_test(NAME agc_graphics_profile_draw COMMAND agc_driver_graphics_tests)
    set_tests_properties(agc_graphics_profile_draw PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PROFILE_DRAW=1"
        SKIP_RETURN_CODE 77 TIMEOUT 300 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_push_constant_assembly COMMAND agc_driver_graphics_tests --push-constant-assembly)
    set_tests_properties(agc_driver_push_constant_assembly PROPERTIES TIMEOUT 60)
    if(MINGW)
        add_test(NAME agc_sampled_format_message_free COMMAND agc_driver_graphics_tests --sampled-format-message-free)
        set_tests_properties(agc_sampled_format_message_free PROPERTIES TIMEOUT 60)
        set_tests_properties(agc_sampled_format_message_free PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_sampler_border_color_message_free COMMAND agc_driver_graphics_tests --sampler-border-color-message-free)
        set_tests_properties(agc_sampler_border_color_message_free PROPERTIES TIMEOUT 60)
        set_tests_properties(agc_sampler_border_color_message_free PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_texture_descriptor_message_free COMMAND agc_driver_graphics_tests --texture-descriptor-message-free)
        set_tests_properties(agc_texture_descriptor_message_free PROPERTIES TIMEOUT 60)
        set_tests_properties(agc_texture_descriptor_message_free PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_state_decode_message_free COMMAND agc_driver_graphics_tests --state-decode-message-free)
        set_tests_properties(agc_state_decode_message_free PROPERTIES TIMEOUT 60)
        set_tests_properties(agc_state_decode_message_free PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_mesh_limits_message_free COMMAND agc_driver_graphics_tests --mesh-limits-message-free)
        set_tests_properties(agc_mesh_limits_message_free PROPERTIES TIMEOUT 60)
        set_tests_properties(agc_mesh_limits_message_free PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_texture_tiling_message_free COMMAND agc_driver_graphics_tests --texture-tiling-message-free)
        set_tests_properties(agc_texture_tiling_message_free PROPERTIES TIMEOUT 60)
        set_tests_properties(agc_texture_tiling_message_free PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    if(WIN32)
        set_tests_properties(agc_command_batch_fence_failure agc_texture_tiling agc_graphics_profile_draw agc_driver_push_constant_assembly PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

set_target_properties(agc_driver_graphics_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_driver_graphics_tests)

if(BUILD_TESTING)
    add_test(NAME agc_driver_undithered_alpha_to_coverage_state COMMAND agc_driver_graphics_tests --undithered-alpha-to-coverage-state)
    add_test(NAME agc_driver_depth_bounds_state COMMAND agc_driver_graphics_tests --depth-bounds-state)
    add_test(NAME agc_driver_vertex_control_state COMMAND agc_driver_graphics_tests --vertex-control-state)
    add_test(NAME agc_driver_linear_volume_nonresident COMMAND agc_driver_graphics_tests --linear-volume-nonresident)
    set_tests_properties(agc_driver_linear_volume_nonresident PROPERTIES ENVIRONMENT "APS5_NO_RESIDENT_LINEAR=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_linear_volume_nonresident PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_table_vram_summary COMMAND agc_driver_graphics_tests --table-vram-summary)
    set_tests_properties(agc_driver_table_vram_summary PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_table_vram_summary PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_msaa_dcc_state COMMAND agc_driver_graphics_tests --multisample-dcc-state)
    add_test(NAME agc_driver_unused_viewport_depth COMMAND agc_driver_graphics_tests --unused-viewport-depth)
    set_tests_properties(agc_driver_unused_viewport_depth PROPERTIES TIMEOUT 30)
    set_tests_properties(agc_driver_undithered_alpha_to_coverage_state agc_driver_depth_bounds_state agc_driver_vertex_control_state PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_alpha_to_coverage_state COMMAND agc_driver_graphics_tests --alpha-to-coverage-state)
    set_tests_properties(agc_driver_alpha_to_coverage_state PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_alpha_to_coverage_state agc_driver_undithered_alpha_to_coverage_state agc_driver_depth_bounds_state agc_driver_vertex_control_state agc_driver_msaa_dcc_state agc_driver_unused_viewport_depth PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    agc_add_default_test(agc_driver_pm4_tests)
    add_test(NAME agc_driver_pm4_context_reg_rmw COMMAND agc_driver_pm4_tests context-reg-rmw)
    set_tests_properties(agc_driver_pm4_context_reg_rmw PROPERTIES TIMEOUT 30)
    add_test(NAME agc_driver_pm4_draw_cache_shared_pages COMMAND agc_driver_pm4_tests draw-cache-shared-pages)
    set_tests_properties(agc_driver_pm4_draw_cache_shared_pages PROPERTIES TIMEOUT 60)
    set_property(TEST agc_driver_pm4_draw_cache_shared_pages APPEND PROPERTY ENVIRONMENT "APS5_DRAW_CACHE_BYTES=2097152")
    set_property(TEST agc_driver_pm4_draw_cache_shared_pages APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_NO_DRAW_CACHE_SHARED_PAGES=unset:")
    add_test(NAME agc_driver_pm4_dispatch_cache_shared_pages COMMAND agc_driver_pm4_tests dispatch-cache-shared-pages)
    set_tests_properties(agc_driver_pm4_dispatch_cache_shared_pages PROPERTIES TIMEOUT 60)
    set_property(TEST agc_driver_pm4_dispatch_cache_shared_pages APPEND PROPERTY ENVIRONMENT "APS5_DISPATCH_CACHE_BYTES=2097152")
    set_property(TEST agc_driver_pm4_dispatch_cache_shared_pages APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_NO_DISPATCH_CACHE_SHARED_PAGES=unset:" "APS5_DISPATCH_STAMP_VALIDATE=unset:")
    if(WIN32)
        set_property(TEST agc_driver_pm4_draw_cache_shared_pages agc_driver_pm4_dispatch_cache_shared_pages APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    if(WIN32)
        set_tests_properties(agc_driver_pm4_context_reg_rmw PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    agc_add_default_test(agc_driver_graphics_tests)
    add_test(NAME agc_sparse_buffer_holes COMMAND agc_driver_graphics_tests --sparse-buffer-holes)
    add_test(NAME agc_sparse_buffer_holes_compared_uploads COMMAND agc_driver_graphics_tests --sparse-buffer-holes)
    set_tests_properties(agc_sparse_buffer_holes_compared_uploads PROPERTIES ENVIRONMENT "APS5_COMPARE_SPARSE_UPLOADS=1")
    add_test(NAME agc_command_state COMMAND agc_driver_graphics_tests --command-state)
    set_tests_properties(agc_command_state PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_command_state PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_copy_input_failure_lifetime COMMAND agc_driver_graphics_tests --copy-input-failure-lifetime)
    set_tests_properties(agc_copy_input_failure_lifetime PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_CAPTURE_TRACE=1;APS5_CAPTURE_GPU_COPIES=1" WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_copy_input_failure_lifetime PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_copy_input_kept_bytes COMMAND agc_driver_graphics_tests --copy-input-kept-bytes)
    add_test(NAME agc_depth_copy_kept_bytes COMMAND agc_driver_graphics_tests --depth-copy-kept-bytes)
    set_tests_properties(agc_copy_input_kept_bytes agc_depth_copy_kept_bytes PROPERTIES
            TIMEOUT 30 ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1"
            ENVIRONMENT_MODIFICATION "APS5_CPU_COPIES=unset:;APS5_GPU_COPY_MAX_KIB=unset:;APS5_CAPTURE_GPU_COPIES=unset:;APS5_BUFFER_POOL_SLOTS=unset:;APS5_BUFFER_POOL_SHARED=unset:;APS5_NO_BUFFER_CLASSES=unset:;APS5_STAGING_POOL_MIB=unset:")
    if(WIN32)
        set_property(TEST agc_copy_input_kept_bytes APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_property(TEST agc_depth_copy_kept_bytes APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    set_tests_properties(agc_sparse_buffer_holes agc_sparse_buffer_holes_compared_uploads PROPERTIES TIMEOUT 30)
    add_test(NAME agc_pipeline_journal COMMAND agc_driver_graphics_tests --pipeline-journal)
    add_test(NAME agc_pipeline_journal_private_graphics COMMAND agc_driver_graphics_tests --pipeline-journal-private-graphics)
    set_tests_properties(agc_pipeline_journal_private_graphics PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "APS5_NO_PIPELINE_CACHE=1")
    foreach(case IN ITEMS negative overflow)
        set(test agc_pipeline_journal_size_${case})
        add_test(NAME ${test} COMMAND agc_driver_graphics_tests --pipeline-journal)
        set_tests_properties(${test} PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            ENVIRONMENT_MODIFICATION "APS5_NO_PIPELINE_JOURNAL=set:0"
            PASS_REGULAR_EXPRESSION "APS5_PIPELINE_JOURNAL_MAX_MIB must be between 0 and 17592186044415")
        if(WIN32)
            set_property(TEST ${test} APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    set_tests_properties(agc_pipeline_journal_size_negative PROPERTIES ENVIRONMENT "APS5_PIPELINE_JOURNAL_MAX_MIB=-1")
    set_tests_properties(agc_pipeline_journal_size_overflow PROPERTIES ENVIRONMENT "APS5_PIPELINE_JOURNAL_MAX_MIB=17592186044416")
    add_test(NAME agc_pipeline_journal_long_paths COMMAND agc_driver_graphics_tests --pipeline-journal-long-paths)
    set_tests_properties(agc_pipeline_journal_long_paths PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_pipeline_library_clear_waits_for_build COMMAND agc_driver_graphics_tests --pipeline-library-clear-waits-for-build)
    add_test(NAME agc_pipeline_journal_deleted_file COMMAND agc_driver_graphics_tests --pipeline-journal-deleted-file)
    set_tests_properties(agc_pipeline_journal_deleted_file PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "APS5_COMPILE_RESERVE_MB=0")
    if(WIN32)
        set_tests_properties(agc_pipeline_journal_deleted_file PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_pipeline_cache_compile_lock COMMAND agc_driver_graphics_tests --pipeline-cache-compile-lock)
    set_tests_properties(agc_pipeline_cache_compile_lock PROPERTIES ENVIRONMENT "APS5_NO_PIPELINE_JOURNAL=1" TIMEOUT 15)
    add_test(NAME agc_pipeline_library_compile_memory COMMAND agc_driver_graphics_tests --pipeline-library-compile-memory)
    set_tests_properties(agc_pipeline_library_compile_memory PROPERTIES ENVIRONMENT "APS5_NO_PIPELINE_JOURNAL=1" TIMEOUT 15)
    add_test(NAME agc_pipeline_library_narrow_keys COMMAND agc_driver_graphics_tests --pipeline-library-narrow-keys)
    set_tests_properties(agc_pipeline_library_narrow_keys PROPERTIES TIMEOUT 30)
    add_test(NAME agc_pipeline_store_lazy_buffer_pool COMMAND agc_driver_graphics_tests --pipeline-store-lazy-buffer-pool)
    add_test(NAME agc_pipeline_build_progress COMMAND agc_driver_graphics_tests --pipeline-build-progress)
    set_tests_properties(agc_pipeline_build_progress PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_pipeline_build_progress PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_deferred_past_pass_barriers COMMAND agc_driver_graphics_tests --deferred-past-pass-barriers)
    add_test(NAME agc_deferred_past_pass_barriers_async COMMAND agc_driver_graphics_tests --deferred-past-pass-barriers)
    add_test(NAME agc_deferred_past_pass_submit COMMAND agc_driver_graphics_tests --deferred-past-pass-submit)
    add_test(NAME agc_deferred_past_pass_submit_async COMMAND agc_driver_graphics_tests --deferred-past-pass-submit)
    set(agcDeferredPastPassTests agc_deferred_past_pass_barriers agc_deferred_past_pass_barriers_async agc_deferred_past_pass_submit agc_deferred_past_pass_submit_async)
    set_tests_properties(${agcDeferredPastPassTests} PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_deferred_past_pass_barriers_async agc_deferred_past_pass_submit_async PROPERTIES ENVIRONMENT "APS5_ASYNC_SUBMIT=1")
    if(WIN32)
        set_tests_properties(${agcDeferredPastPassTests} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_pipeline_store_touch COMMAND agc_driver_graphics_tests --pipeline-store-touch)
    add_test(NAME agc_pipeline_identity_clamp COMMAND ${CMAKE_COMMAND}
            -DFIXTURE=$<TARGET_FILE:agc_driver_graphics_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/pipeline-identity-tests
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/PipelineIdentityClamp.cmake)
    set_tests_properties(agc_pipeline_identity_clamp PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_pipeline_identity_deferred_clamp COMMAND ${CMAKE_COMMAND}
            -DFIXTURE=$<TARGET_FILE:agc_driver_graphics_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/pipeline-identity-tests
            -DMODE=deferred
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/PipelineIdentityClamp.cmake)
    set_tests_properties(agc_pipeline_identity_deferred_clamp PROPERTIES TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "APS5_ASYNC_PIPELINE_WORDS=1")
    add_test(NAME agc_pipeline_identity_replay_wait COMMAND ${CMAKE_COMMAND}
            -DFIXTURE=$<TARGET_FILE:agc_driver_graphics_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/pipeline-identity-tests
            -DMODE=replay-wait
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/PipelineIdentityClamp.cmake)
    set_tests_properties(agc_pipeline_identity_replay_wait PROPERTIES TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_pipeline_identity_handover COMMAND ${CMAKE_COMMAND}
            -DFIXTURE=$<TARGET_FILE:agc_driver_graphics_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/pipeline-identity-tests
            -DMODE=handover
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/PipelineIdentityClamp.cmake)
    set_tests_properties(agc_pipeline_identity_handover PROPERTIES TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_pipeline_deferred_build COMMAND agc_driver_graphics_tests --pipeline-deferred-build)
    set_tests_properties(agc_pipeline_deferred_build PROPERTIES TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "APS5_ASYNC_PIPELINE_WORDS=1")
    if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME agc_pipeline_deferred_build_reserve COMMAND agc_driver_graphics_tests --pipeline-deferred-build-reserve)
        set_tests_properties(agc_pipeline_deferred_build_reserve PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            ENVIRONMENT "APS5_ASYNC_PIPELINE_WORDS=1;APS5_COMPILE_RESERVE_MB=4294967295;APS5_NO_PIPELINE_JOURNAL=1")
    endif()
    add_test(NAME agc_pipeline_deferred_build_memory COMMAND agc_driver_graphics_tests --pipeline-deferred-build-memory)
    set_tests_properties(agc_pipeline_deferred_build_memory PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "APS5_ASYNC_PIPELINE_WORDS=1;APS5_NO_PIPELINE_JOURNAL=1")
    add_test(NAME agc_pipeline_library_relink_stop COMMAND agc_driver_graphics_tests --pipeline-library-relink-stop)
    set_tests_properties(agc_pipeline_library_relink_stop PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "APS5_NO_PIPELINE_JOURNAL=1")
    add_test(NAME agc_pipeline_deferred_build_cache_off COMMAND agc_driver_graphics_tests --pipeline-deferred-build-cache-off)
    set_tests_properties(agc_pipeline_deferred_build_cache_off PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "APS5_ASYNC_PIPELINE_WORDS=1;APS5_NO_PIPELINE_CACHE=1")
    add_test(NAME agc_pipeline_handover_requests COMMAND agc_driver_graphics_tests --pipeline-handover-requests)
    set_tests_properties(agc_pipeline_handover_requests PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_pipeline_handover_join COMMAND agc_driver_graphics_tests --pipeline-handover-join)
    set_tests_properties(agc_pipeline_handover_join PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_pipeline_handover_admission COMMAND agc_driver_graphics_tests --pipeline-handover-admission)
    set_tests_properties(agc_pipeline_handover_admission PROPERTIES TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT "APS5_NO_PIPELINE_JOURNAL=1")
    add_test(NAME agc_pipeline_library_path_failure COMMAND agc_driver_graphics_tests --pipeline-library-path-failure)
    add_test(NAME agc_pipeline_library_deferred_relink_after_clear COMMAND agc_driver_graphics_tests --pipeline-library-deferred-relink-after-clear)
    set_tests_properties(agc_pipeline_library_deferred_relink_after_clear PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_pipeline_library_path_failure PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_pipeline_store_growth COMMAND agc_driver_graphics_tests --pipeline-store-growth)
    add_test(NAME agc_pipeline_store_fixed_bound COMMAND agc_driver_graphics_tests --pipeline-store-growth)
    add_test(NAME agc_pipeline_store_replay_growth COMMAND agc_driver_graphics_tests --pipeline-store-replay-growth)
    if(WIN32 OR APPLE)
        add_test(NAME agc_pipeline_journal_replay_priority COMMAND agc_driver_graphics_tests --pipeline-journal-replay-priority)
        set_tests_properties(agc_pipeline_journal_replay_priority PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
    set_tests_properties(agc_pipeline_store_growth agc_pipeline_store_fixed_bound agc_pipeline_store_replay_growth PROPERTIES TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_pipeline_store_fixed_bound PROPERTIES ENVIRONMENT "APS5_PIPELINE_STORE_ENTRIES=1024")
    set_property(TEST agc_pipeline_journal agc_pipeline_store_replay_growth agc_pipeline_library_deferred_relink_after_clear agc_pipeline_journal_private_graphics agc_pipeline_identity_deferred_clamp agc_pipeline_identity_replay_wait agc_pipeline_identity_handover agc_pipeline_handover_requests agc_pipeline_handover_join APPEND PROPERTY ENVIRONMENT "APS5_COMPILE_RESERVE_MB=0")
    if(WIN32 OR APPLE)
        set_property(TEST agc_pipeline_journal_replay_priority APPEND PROPERTY ENVIRONMENT "APS5_COMPILE_RESERVE_MB=0")
    endif()
    set_tests_properties(agc_pipeline_journal PROPERTIES TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_pipeline_library_clear_waits_for_build PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_pipeline_store_lazy_buffer_pool agc_pipeline_store_touch PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        add_test(NAME agc_pipeline_journal_extended_paths COMMAND agc_driver_graphics_tests --pipeline-journal-extended-paths)
        set_tests_properties(agc_pipeline_journal_extended_paths PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(agc_pipeline_journal_long_paths agc_pipeline_journal_extended_paths PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(agc_pipeline_journal agc_pipeline_library_clear_waits_for_build agc_pipeline_library_deferred_relink_after_clear agc_pipeline_cache_compile_lock agc_pipeline_library_compile_memory agc_pipeline_library_narrow_keys agc_pipeline_store_lazy_buffer_pool agc_pipeline_store_touch agc_pipeline_deferred_build agc_pipeline_deferred_build_cache_off agc_pipeline_library_path_failure agc_pipeline_store_growth agc_pipeline_store_fixed_bound agc_pipeline_store_replay_growth agc_pipeline_journal_replay_priority agc_pipeline_journal_private_graphics agc_pipeline_identity_clamp agc_pipeline_identity_deferred_clamp agc_pipeline_identity_replay_wait agc_pipeline_identity_handover agc_pipeline_handover_requests agc_pipeline_handover_join agc_pipeline_handover_admission PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    set_property(TEST agc_pipeline_library_deferred_relink_after_clear APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_NO_PIPELINE_JOURNAL=set:0" "APS5_NO_PIPELINE_CACHE=unset:" "APS5_NO_PIPELINE_LTO=unset:" "APS5_PIPELINE_JOURNAL_ENTRIES=set:1" "APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES=set:1")
    if(WIN32)
        set_tests_properties(agc_sparse_buffer_holes agc_sparse_buffer_holes_compared_uploads PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    set_property(TEST agc_pipeline_cache_compile_lock APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_NO_PIPELINE_CACHE=unset:")
    add_test(NAME agc_heap_mirror_unwatch COMMAND agc_driver_graphics_tests --heap-mirror-unwatch)
    add_test(NAME agc_heap_mirror_unwatch_no_space_cache COMMAND agc_driver_graphics_tests --heap-mirror-unwatch)
    add_test(NAME agc_sparse_heap_mirror_unwatch COMMAND agc_driver_graphics_tests --sparse-heap-mirror-unwatch)
    add_test(NAME agc_sparse_heap_mirror_unwatch_no_space_cache COMMAND agc_driver_graphics_tests --sparse-heap-mirror-unwatch)
    add_test(NAME agc_sparse_heap_mirror_budget COMMAND agc_driver_graphics_tests --sparse-heap-mirror-budget)
    add_test(NAME agc_heap_mirror_reference_size COMMAND agc_driver_graphics_tests --heap-mirror-reference-size)
    set_tests_properties(agc_heap_mirror_reference_size PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_heap_mirror_reference_size PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_heap_mirror_run_unwatch COMMAND agc_driver_graphics_tests --heap-mirror-run-unwatch)
    add_test(NAME agc_heap_mirror_run_unwatch_no_space_cache COMMAND agc_driver_graphics_tests --heap-mirror-run-unwatch)
    set_tests_properties(agc_heap_mirror_unwatch_no_space_cache agc_sparse_heap_mirror_unwatch_no_space_cache agc_heap_mirror_run_unwatch_no_space_cache PROPERTIES ENVIRONMENT "APS5_NO_ADDRESS_SPACE_CACHE=1")
    set_tests_properties(agc_heap_mirror_unwatch agc_heap_mirror_unwatch_no_space_cache agc_sparse_heap_mirror_unwatch agc_sparse_heap_mirror_unwatch_no_space_cache agc_heap_mirror_run_unwatch agc_heap_mirror_run_unwatch_no_space_cache agc_sparse_heap_mirror_budget PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_heap_mirror_unwatch agc_heap_mirror_unwatch_no_space_cache agc_sparse_heap_mirror_unwatch agc_sparse_heap_mirror_unwatch_no_space_cache agc_heap_mirror_run_unwatch agc_heap_mirror_run_unwatch_no_space_cache agc_sparse_heap_mirror_budget PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    else()
        add_test(NAME agc_heap_mirror_unwatched_import COMMAND agc_driver_graphics_tests --heap-mirror-unwatched-import)
        set_tests_properties(agc_heap_mirror_unwatched_import PROPERTIES TIMEOUT 30)
    endif()

    add_test(NAME agc_host_import_validity COMMAND agc_driver_graphics_tests --host-import-validity)
    add_test(NAME agc_host_import_idle_release COMMAND agc_driver_graphics_tests --host-import-idle)
    set_tests_properties(agc_host_import_validity agc_host_import_idle_release PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_host_import_validity agc_host_import_idle_release PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test(NAME agc_address_copy_cap COMMAND agc_driver_graphics_tests --address-copy-cap)
    add_test(NAME agc_address_copy_cap_remembered COMMAND agc_driver_graphics_tests --address-copy-cap-remembered)
    add_test(NAME agc_address_copy_cap_mirror COMMAND agc_driver_graphics_tests --address-copy-cap-mirror)
    add_test(NAME agc_address_copy_last_resort COMMAND agc_driver_graphics_tests --address-copy-last-resort)
    add_test(NAME agc_address_space_unwatched_mirror_import COMMAND agc_driver_graphics_tests --unwatched-mirror-import)
    set_tests_properties(agc_address_copy_cap agc_address_copy_cap_remembered agc_address_copy_cap_mirror agc_address_copy_last_resort agc_address_space_unwatched_mirror_import PROPERTIES TIMEOUT 30)
    set_tests_properties(agc_address_copy_last_resort PROPERTIES SKIP_RETURN_CODE 77)
    if(WIN32)
        set_tests_properties(agc_address_copy_cap agc_address_copy_cap_remembered agc_address_copy_cap_mirror agc_address_copy_last_resort agc_address_space_unwatched_mirror_import PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME agc_driver_graphics_maps_fallback COMMAND agc_driver_graphics_tests)
        set_tests_properties(agc_driver_graphics_maps_fallback PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_PROCMAP_QUERY=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
    add_test(NAME agc_driver_misaligned_shader_data_moves COMMAND agc_driver_graphics_tests --misaligned-shader-data-moves)
    add_test(NAME agc_driver_misaligned_shader_data_moves_unrecorded COMMAND agc_driver_graphics_tests --misaligned-shader-data-moves)
    set_tests_properties(agc_driver_misaligned_shader_data_moves_unrecorded PROPERTIES ENVIRONMENT "APS5_NO_TEMPLATE_DATA_REFRESH=1")
    set_tests_properties(agc_driver_misaligned_shader_data_moves agc_driver_misaligned_shader_data_moves_unrecorded PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_misaligned_shader_data_moves agc_driver_misaligned_shader_data_moves_unrecorded PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_fault_only_template_records COMMAND agc_driver_graphics_tests --fault-only-template-records)
    add_test(NAME agc_driver_fault_only_template_records_kept COMMAND agc_driver_graphics_tests --fault-only-template-records)
    add_test(NAME agc_driver_fault_only_template_records_loop_guard COMMAND agc_driver_graphics_tests --fault-only-template-records)
    add_test(NAME agc_driver_fault_only_template_records_loop_guard_kept COMMAND agc_driver_graphics_tests --fault-only-template-records)
    set_tests_properties(agc_driver_fault_only_template_records PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1")
    set_tests_properties(agc_driver_fault_only_template_records_kept PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_KEEP_TEMPLATE_RECORDS=1")
    set_tests_properties(agc_driver_fault_only_template_records_loop_guard PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_LOOP_GUARD=1")
    set_tests_properties(agc_driver_fault_only_template_records_loop_guard_kept PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_LOOP_GUARD=1;APS5_KEEP_TEMPLATE_RECORDS=1")
    set_tests_properties(agc_driver_fault_only_template_records agc_driver_fault_only_template_records_kept agc_driver_fault_only_template_records_loop_guard agc_driver_fault_only_template_records_loop_guard_kept PROPERTIES SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 60)
    if(WIN32)
        set_tests_properties(agc_driver_fault_only_template_records agc_driver_fault_only_template_records_kept agc_driver_fault_only_template_records_loop_guard agc_driver_fault_only_template_records_loop_guard_kept PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_pm4_failure COMMAND agc_driver_pm4_tests failure)
    set_tests_properties(agc_driver_pm4_failure PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30)
    set(pm4RingCases "ring|APS5_PM4_RING=4" "ring-dump-record|APS5_PM4_RING=64" "ring-empty|APS5_PM4_RING=16" "ring-disabled|APS5_PM4_RING=0" "ring-invalid|APS5_PM4_RING=4x" "ring-report|APS5_PM4_RING=2" "stall-watchdog|APS5_STALL_WATCHDOG_SECS=1"
            "stall-watchdog-invalid|APS5_STALL_WATCHDOG_SECS=1x" "stall-watchdog-rewind|APS5_STALL_WATCHDOG_SECS=1" "stall-watchdog-order|APS5_STALL_WATCHDOG_SECS=1" "stall-clock|APS5_STALL_WATCHDOG_SECS=1" "stall-stale|APS5_STALL_WATCHDOG_SECS=1"
            "ring-words|APS5_PM4_RING=4,APS5_PM4_RING_WORDS=3" "ring-words-invalid|APS5_PM4_RING_WORDS=0" "ring-oversized|APS5_PM4_RING=4096,APS5_PM4_RING_WORDS=2048"
            "stall-prompt-invalid|ANYPS5_STALL_PROMPT=2" "stall-prompt-off|APS5_STALL_WATCHDOG_SECS=1" "stall-prompt-zero|APS5_STALL_WATCHDOG_SECS=1,ANYPS5_STALL_PROMPT=0" "stall-prompt-rearm|APS5_STALL_WATCHDOG_SECS=1,ANYPS5_STALL_PROMPT=1" "stall-prompt-real|APS5_STALL_WATCHDOG_SECS=1,ANYPS5_STALL_PROMPT=1" "stall-prompt-reentry|APS5_STALL_WATCHDOG_SECS=1,ANYPS5_STALL_PROMPT=1" "stall-prompt-quit|APS5_STALL_WATCHDOG_SECS=1,ANYPS5_STALL_PROMPT=1"
            "stall-prompt-lock|APS5_STALL_WATCHDOG_SECS=1,ANYPS5_STALL_PROMPT=1" "stall-prompt-lock-unavailable|APS5_STALL_WATCHDOG_SECS=1,ANYPS5_STALL_PROMPT=1"
            "order-signal|APS5_ORDER_HOLD_WAIT_US=50000" "order-hold-wait-invalid|APS5_ORDER_HOLD_WAIT_US=50x" "order-hold-wait-zero|APS5_ORDER_HOLD_WAIT_US=0")
    if(WIN32)
        list(APPEND pm4RingCases "ring-report-heap|APS5_PM4_RING=2")
    endif()
    foreach(pm4RingCase IN LISTS pm4RingCases)
        string(REPLACE "|" ";" pm4RingCase "${pm4RingCase}")
        list(GET pm4RingCase 0 pm4RingMode)
        list(GET pm4RingCase 1 pm4RingEnvironment)
        string(REPLACE "," ";" pm4RingEnvironment "${pm4RingEnvironment}")
        string(REPLACE "-" "_" pm4RingTest "agc_driver_pm4_${pm4RingMode}")
        if(pm4RingMode MATCHES "^stall-prompt-(quit|lock)$")
            add_test(NAME ${pm4RingTest} COMMAND ${CMAKE_COMMAND} -DTEST=$<TARGET_FILE:agc_driver_pm4_tests> -DMODE=${pm4RingMode} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/Pm4StallQuit.cmake -- $<TARGET_FILE:agc_driver_pm4_tests>)
        else()
            add_test(NAME ${pm4RingTest} COMMAND agc_driver_pm4_tests ${pm4RingMode})
        endif()
        set_tests_properties(${pm4RingTest} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;${pm4RingEnvironment}" SKIP_RETURN_CODE 77 TIMEOUT 30)
        if(WIN32)
            set_tests_properties(${pm4RingTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    set_tests_properties(agc_driver_pm4_order_signal PROPERTIES RUN_SERIAL TRUE)
    add_test(NAME agc_descriptor_pool_reset_failure COMMAND agc_driver_graphics_tests --descriptor-pool-reset-failure)
    add_test(NAME agc_descriptor_cache COMMAND agc_driver_graphics_tests --descriptor-cache)
    add_test(NAME agc_descriptor_kept_limit COMMAND agc_driver_graphics_tests --descriptor-kept-limit)
    set_tests_properties(agc_descriptor_kept_limit PROPERTIES ENVIRONMENT "APS5_KEPT_DESCRIPTOR_SETS=1000000" TIMEOUT 20)
    add_test(NAME agc_descriptor_recycle COMMAND agc_driver_graphics_tests --descriptor-recycle)
    set_tests_properties(agc_descriptor_recycle PROPERTIES ENVIRONMENT "APS5_KEPT_DESCRIPTOR_SETS=8;APS5_DESCRIPTOR_RECYCLE_SETS=4096")
    add_test(NAME agc_registered_readable_retiring COMMAND agc_driver_graphics_tests --registered-readable-retiring)
    set_tests_properties(agc_registered_readable_retiring PROPERTIES TIMEOUT 30)
    set(leaseBlockTests agc_lease_blocks agc_lease_blocks_verify agc_lease_blocks_off)
    foreach(leaseBlockTest ${leaseBlockTests})
        add_test(NAME ${leaseBlockTest} COMMAND agc_driver_graphics_tests --lease-blocks)
        set_tests_properties(${leaseBlockTest} PROPERTIES TIMEOUT 30)
        if(WIN32)
            set_property(TEST ${leaseBlockTest} APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    set_property(TEST agc_lease_blocks APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_NO_LEASE_BLOCKS=unset:" "APS5_VERIFY_LEASE_BLOCKS=unset:")
    set_property(TEST agc_lease_blocks_verify APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_NO_LEASE_BLOCKS=unset:" "APS5_VERIFY_LEASE_BLOCKS=set:1")
    set_property(TEST agc_lease_blocks_off APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_NO_LEASE_BLOCKS=set:1" "APS5_VERIFY_LEASE_BLOCKS=unset:")
    add_test(NAME agc_driver_address_space_teardown COMMAND agc_driver_graphics_tests --address-space-teardown)
    set_tests_properties(agc_driver_address_space_teardown PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    foreach(pm4RewindMode rewind-copy rewind-call rewind-size)
        string(REPLACE "-" "_" pm4RewindTest "agc_driver_pm4_${pm4RewindMode}")
        add_test(NAME ${pm4RewindTest} COMMAND agc_driver_pm4_tests ${pm4RewindMode})
        set_tests_properties(${pm4RewindTest} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30)
        if(WIN32)
            set_property(TEST ${pm4RewindTest} APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test(NAME agc_driver_pm4_rewind_trace COMMAND agc_driver_pm4_tests rewind-trace)
    set_tests_properties(agc_driver_pm4_rewind_trace PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIPELINED_DRAWS=8;APS5_TRACE_FRAMES=0:1;APS5_TRACE_DIR=${CMAKE_CURRENT_BINARY_DIR}/pm4-rewind-trace" TIMEOUT 30)
    set_property(TEST agc_driver_pm4_rewind_trace APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "APS5_TRACE_SECONDS=unset:" "APS5_TRACE_SUMMARY_EVERY=unset:")
    if(WIN32)
        set_property(TEST agc_driver_pm4_rewind_trace APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_pm4_failure_inline COMMAND agc_driver_pm4_tests failure)
    set_tests_properties(agc_driver_pm4_failure_inline PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIPELINED_DRAWS=0" SKIP_RETURN_CODE 77)
    if(WIN32)
        set_tests_properties(agc_driver_pm4_failure agc_driver_pm4_failure_inline agc_descriptor_pool_reset_failure agc_descriptor_cache agc_descriptor_recycle agc_descriptor_kept_limit agc_registered_readable_retiring agc_driver_address_space_teardown PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME agc_driver_pm4_priority_refused COMMAND agc_driver_pm4_tests priority-refused)
        set_tests_properties(agc_driver_pm4_priority_refused PROPERTIES ENVIRONMENT
            "ANYPS5_NO_SHADER_CACHE=1;APS5_THREAD_PRIORITY=high;DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent/aps5-no-rtkit" SKIP_RETURN_CODE 77)
    endif()
endif()

if(BUILD_TESTING)
    add_test(NAME agc_compute_descriptor_layout_flags COMMAND agc_driver_graphics_tests --descriptor-layout-flags)
    set_tests_properties(agc_compute_descriptor_layout_flags PROPERTIES TIMEOUT 30)
    add_test(NAME agc_driver_covered_centroid_state COMMAND agc_driver_graphics_tests --covered-centroid-state)
    set_tests_properties(agc_driver_covered_centroid_state PROPERTIES TIMEOUT 30)
    add_test(NAME agc_driver_sample_location_grid_fallback COMMAND agc_driver_graphics_tests --sample-location-grid-fallback)
    set_tests_properties(agc_driver_sample_location_grid_fallback PROPERTIES TIMEOUT 30)
    add_test(NAME agc_driver_dual_source_blend_state COMMAND agc_driver_graphics_tests --dual-source-blend-state)
    set_tests_properties(agc_driver_dual_source_blend_state PROPERTIES TIMEOUT 30)
    add_test(NAME agc_driver_unobserved_provoking_vertex COMMAND agc_driver_graphics_tests --unobserved-provoking-vertex)
    set_tests_properties(agc_driver_unobserved_provoking_vertex PROPERTIES TIMEOUT 30)
    add_test(NAME agc_driver_sample_order_planning COMMAND agc_driver_graphics_tests --sample-order)
    set_tests_properties(agc_driver_sample_order_planning PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_compute_descriptor_layout_flags PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(agc_driver_covered_centroid_state PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(agc_driver_sample_location_grid_fallback PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(agc_driver_dual_source_blend_state PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(agc_driver_unobserved_provoking_vertex PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(agc_driver_sample_order_planning PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    add_test(NAME agc_driver_single_sample_dither_state COMMAND agc_driver_graphics_tests --single-sample-dither-state)
    set_tests_properties(agc_driver_single_sample_dither_state PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_single_sample_dither_state PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING AND MINGW)
    add_test(NAME agc_shader_validation_message_free COMMAND agc_driver_graphics_tests --shader-validation-message-free)
    set_tests_properties(agc_shader_validation_message_free PROPERTIES TIMEOUT 60)
    set_tests_properties(agc_shader_validation_message_free PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

if(BUILD_TESTING)
    add_test(NAME agc_driver_recorded_draw_retention COMMAND agc_driver_graphics_tests --recorded-draw-retention)
    set_tests_properties(agc_driver_recorded_draw_retention PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_recorded_draw_retention PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    add_test(NAME agc_driver_buffer_read_extents COMMAND agc_driver_graphics_tests --buffer-read-extents)
    add_test(NAME agc_driver_buffer_read_extents_all_written COMMAND agc_driver_graphics_tests --buffer-read-extents-all-written)
    set_tests_properties(agc_driver_buffer_read_extents agc_driver_buffer_read_extents_all_written PROPERTIES TIMEOUT 30)
    set_tests_properties(agc_driver_buffer_read_extents_all_written PROPERTIES ENVIRONMENT "APS5_ALL_BUFFERS_WRITTEN=1")
    if(WIN32)
        set_tests_properties(agc_driver_buffer_read_extents agc_driver_buffer_read_extents_all_written PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

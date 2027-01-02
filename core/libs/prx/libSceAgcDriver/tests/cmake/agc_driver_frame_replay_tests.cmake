if(BUILD_TESTING)
    if(WIN32 OR APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test_executable(agc_driver_frame_replay_tests tests/FrameReplay.cpp tools/FrameCaptureFilter.cpp tools/PassStream.cpp Execution/src/FrameCapture.cpp)
        target_include_directories(agc_driver_frame_replay_tests PRIVATE
                ${LIBS_INCLUDE_DIR}
                ${CMAKE_SOURCE_DIR}/core/shader/recompiler
                ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
                ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
                $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>
        )
        target_link_libraries(agc_driver_frame_replay_tests PRIVATE libSceAgc libSceAgcDriver libkernel libc libzstd_static)
        set_target_properties(agc_driver_frame_replay_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(agc_driver_frame_replay_tests)
        add_dependencies(agc_driver_frame_replay_tests agc_frame_replay)
        if(APPLE)
            target_link_options(agc_driver_frame_replay_tests PRIVATE LINKER:-no_pie LINKER:-image_base,0x500000000000)
        endif()
        add_test(NAME agc_driver_frame_replay COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay>)
        set_tests_properties(agc_driver_frame_replay PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame replay capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=2;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_replay_direct_memory_aliases COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> direct_memory_aliases)
        set_tests_properties(agc_driver_frame_replay_direct_memory_aliases PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-direct-memory-aliases;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_direct_memory_aliases PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_replay_subpage COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> subpage)
        set_tests_properties(agc_driver_frame_replay_subpage PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame replay subpage capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=2;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_subpage PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_replay_cold_pipelines COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> pipelines)
        set_tests_properties(agc_driver_frame_replay_cold_pipelines PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=0;APS5_HEADLESS_PIPELINE_CACHE=1;ANYPS5_SHADER_CACHE_DIR=${CMAKE_CURRENT_BINARY_DIR}/frame replay pipeline cache;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame replay cold capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=2;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 30 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_cold_pipelines PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        set_property(TEST agc_driver_frame_replay agc_driver_frame_replay_cold_pipelines APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "APS5_PROFILE_DRAW=unset:" "APS5_PROFILE_GPU=unset:" "APS5_TRACE_FRAMES=unset:" "APS5_TRACE_SECONDS=unset:"
                "APS5_TRACE_TRIGGER_FILE=unset:" "APS5_TRACE_SUMMARY_EVERY=unset:" "APS5_TRACE_BENCH=unset:")
        add_test(NAME agc_driver_frame_replay_reservation_error COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> reservation_error)
        set_tests_properties(agc_driver_frame_replay_reservation_error PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame replay reservation error;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 30 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_reservation_error PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_replay_resumed_without_start COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> resumed_without_start)
        set_tests_properties(agc_driver_frame_replay_resumed_without_start PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame replay resumed without start;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 30 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_resumed_without_start PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_replay_concurrent COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> concurrent)
        set_tests_properties(agc_driver_frame_replay_concurrent PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-concurrent-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=8;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120 SKIP_RETURN_CODE 77)
        add_test(NAME agc_driver_frame_replay_multisample_depth COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> multisample_depth)
        add_test(NAME agc_driver_frame_replay_multisample_depth_faults COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> multisample_depth_faults)
        set_tests_properties(agc_driver_frame_replay_multisample_depth PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-multisample-depth-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 30 SKIP_RETURN_CODE 77)
        set_tests_properties(agc_driver_frame_replay_multisample_depth_faults PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-multisample-depth-faults-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 30 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_multisample_depth agc_driver_frame_replay_multisample_depth_faults PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_replay_single_sample_depth_parallel_atlas COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> single_sample_depth)
        set_tests_properties(agc_driver_frame_replay_single_sample_depth_parallel_atlas PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_PIPELINE_JOURNAL=1;APS5_PARALLEL_ATLAS=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-single-sample-depth-parallel-atlas-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 30 SKIP_RETURN_CODE 77)
        add_test(NAME agc_driver_frame_replay_single_sample_depth COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> single_sample_depth)
        set_tests_properties(agc_driver_frame_replay_single_sample_depth PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-single-sample-depth-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 30 SKIP_RETURN_CODE 77)
        foreach(depth IN ITEMS depth depth_unobserved_stencil depth16 depth16_stored depth16_unobserved depth16_rebound depth16_redrawn depth16_late depth16_late_unobserved depth16_cleared depth16_cleared_first depth16_seeded depth16_unwatched depth16_taken depth_slice depth16_slice depth_unswizzled_stencil depth_disk_low)
            set(free 0)
            if(depth STREQUAL "depth_disk_low")
                set(free 1125899906842624000)
            endif()
            add_test(NAME agc_driver_frame_replay_${depth}_before_capture COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> ${depth}_before_capture)
            set_tests_properties(agc_driver_frame_replay_${depth}_before_capture PROPERTIES
                    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-${depth}-before-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=${free}"
                    TIMEOUT 30 SKIP_RETURN_CODE 77)
            if(WIN32)
                set_tests_properties(agc_driver_frame_replay_${depth}_before_capture PROPERTIES ENVIRONMENT_MODIFICATION
                        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_single_sample_depth agc_driver_frame_replay_single_sample_depth_parallel_atlas PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_replay_rewind COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> rewind)
        set_tests_properties(agc_driver_frame_replay_rewind PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-rewind-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_concurrent agc_driver_frame_replay_rewind PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_replay_rewind_reuse COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> rewind_reuse)
        set_tests_properties(agc_driver_frame_replay_rewind_reuse PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-rewind-reuse-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=2;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_rewind_reuse PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        foreach(mode IN ITEMS rewind_shared_tail rewind_settled_tail)
            add_test(NAME agc_driver_frame_replay_${mode} COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> ${mode})
            set_tests_properties(agc_driver_frame_replay_${mode} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 SKIP_RETURN_CODE 77)
            if(WIN32)
                set_tests_properties(agc_driver_frame_replay_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
        foreach(mode IN ITEMS rewind_chained rewind_page_start rewind_zero_control rewind_zero_control_parked rewind_in_order rewind_kept_words)
            add_test(NAME agc_driver_frame_replay_${mode} COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> ${mode})
            set_tests_properties(agc_driver_frame_replay_${mode} PROPERTIES
                    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-${mode}-capture;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                    TIMEOUT 120 SKIP_RETURN_CODE 77)
            if(WIN32)
                set_tests_properties(agc_driver_frame_replay_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
        foreach(mode IN ITEMS direct_memory_alias_labels rewind_store store_idle store_idle_rewind store_idle_unwatched store_second_wait rewind_copy rewind_copy_held rewind_compute rewind_release rewind_fill rewind_split wait_label gpu_store gpu_store_half gpu_fill gpu_fill_half gpu_restore_cached unwatched_start unwatched_late unwatched_shared section_once partly_watched_once gpu_cleared fence_reuse busy_queue held_label_byte held_shared_byte held_unrestored_bytes rewind_page allocation_ranges gpu_only rewind_release_gpu_store passes)
            add_test(NAME agc_driver_frame_replay_${mode} COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> ${mode})
            set_tests_properties(agc_driver_frame_replay_${mode} PROPERTIES
                    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-${mode}-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=2;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                    SKIP_RETURN_CODE 77 TIMEOUT 120)
            if(WIN32)
                set_tests_properties(agc_driver_frame_replay_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
        add_test(NAME agc_driver_frame_replay_rewind_after_last_call COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> rewind_after_last_call)
        set_tests_properties(agc_driver_frame_replay_rewind_after_last_call PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-rewind_after_last_call-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=2;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                SKIP_RETURN_CODE 77 TIMEOUT 30)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_rewind_after_last_call PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_replay_busy_start COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> busy_start)
        set_tests_properties(agc_driver_frame_replay_busy_start PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-busy_start-capture;APS5_FRAME_CAPTURE_AT_FLIP=2;APS5_FRAME_CAPTURE_FRAMES=2;APS5_FRAME_CAPTURE_BUSY_START_MS=5000;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                SKIP_RETURN_CODE 77 TIMEOUT 120)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_busy_start PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        foreach(depth IN ITEMS depth depth_unobserved_stencil depth16_cleared depth16_seeded depth_refused)
            add_test(NAME agc_driver_frame_replay_${depth}_before_busy_start COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> ${depth}_before_capture)
            set_tests_properties(agc_driver_frame_replay_${depth}_before_busy_start PROPERTIES
                    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-${depth}-before-busy-start;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_BUSY_START_MS=5000;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                    TIMEOUT 30 SKIP_RETURN_CODE 77)
            if(WIN32)
                set_tests_properties(agc_driver_frame_replay_${depth}_before_busy_start PROPERTIES ENVIRONMENT_MODIFICATION
                        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
        add_test(NAME agc_driver_frame_replay_unfinished_exit COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> unfinished_exit)
        set_tests_properties(agc_driver_frame_replay_unfinished_exit PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-unfinished-exit-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=2;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 30 SKIP_RETURN_CODE 77)
        if(WIN32)
            set_tests_properties(agc_driver_frame_replay_unfinished_exit PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        foreach(mode IN ITEMS capture_driver_failure capture_terminated capture_multiline_failure capture_long_failure)
            add_test(NAME agc_driver_frame_replay_${mode} COMMAND agc_driver_frame_replay_tests $<TARGET_FILE:agc_frame_replay> ${mode})
            set_tests_properties(agc_driver_frame_replay_${mode} PROPERTIES
                    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-replay-${mode}-capture;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=2;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                    TIMEOUT 30 SKIP_RETURN_CODE 77)
            if(WIN32)
                set_tests_properties(agc_driver_frame_replay_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
    endif()
endif()

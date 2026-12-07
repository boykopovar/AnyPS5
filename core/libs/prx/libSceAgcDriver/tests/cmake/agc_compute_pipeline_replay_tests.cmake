if(BUILD_TESTING AND ANYPS5_ENABLE_SPIRV_TOOLS)
    add_test_executable(agc_compute_pipeline_replay_tests tests/ComputePipelineReplay.cpp)
    target_include_directories(agc_compute_pipeline_replay_tests PRIVATE
            ${LIBS_INCLUDE_DIR}
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler
            ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
    )
    target_link_libraries(agc_compute_pipeline_replay_tests PRIVATE libSceAgcDriver libc)
    set_target_properties(agc_compute_pipeline_replay_tests PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(agc_compute_pipeline_replay_tests)
    add_test(NAME agc_compute_pipeline_replay COMMAND agc_compute_pipeline_replay_tests)
    set_tests_properties(agc_compute_pipeline_replay PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_test(NAME agc_compute_pipeline_bindless_capture COMMAND ${CMAKE_COMMAND}
            "-DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/capture-tests"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/ComputePipelineCaptureRun.cmake"
            --bindless $<TARGET_FILE:agc_driver_image_table_tests> $<TARGET_FILE:agc_compute_pipeline_replay_tests>)
    set_tests_properties(agc_compute_pipeline_bindless_capture PROPERTIES TIMEOUT 100
            SKIP_REGULAR_EXPRESSION "skipped, (no usable Vulkan device|the device lacks the descriptor indexing features for the bindless descriptor heap|this build leaves the test out with ANYPS5_AGC_EXECUTION_TESTS)"
            FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-|was not found but was requested by env var VK_INSTANCE_LAYERS")
    if(WIN32)
        set_tests_properties(agc_compute_pipeline_bindless_capture PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_dependencies(agc_compute_pipeline_replay_tests
            agc_compute_pipeline_replay
            agc_driver_branch_past_endpgm_tests
            agc_driver_image_table_tests)
endif()

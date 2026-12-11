target_include_directories(agc_driver_packed_unorm4444_partial_write_tests PRIVATE $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>)
if(BUILD_TESTING)
    add_test(NAME agc_driver_packed_unorm4444_partial_write_no_gpu_counter COMMAND agc_driver_packed_unorm4444_partial_write_tests no-gpu-counter)
    set_tests_properties(agc_driver_packed_unorm4444_partial_write_no_gpu_counter PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30)
    add_test(NAME agc_driver_packed_unorm4444_partial_write_discarded_start COMMAND agc_driver_packed_unorm4444_partial_write_tests discarded-start)
    set_tests_properties(agc_driver_packed_unorm4444_partial_write_discarded_start PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30)
    add_test(NAME agc_driver_packed_unorm4444_partial_write_multisampled_kill COMMAND agc_driver_packed_unorm4444_partial_write_tests multisampled-kill)
    set_tests_properties(agc_driver_packed_unorm4444_partial_write_multisampled_kill PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30)
    add_test(NAME agc_driver_packed_unorm4444_partial_write_coverage_kill COMMAND agc_driver_packed_unorm4444_partial_write_tests coverage-kill)
    set_tests_properties(agc_driver_packed_unorm4444_partial_write_coverage_kill PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30)
    add_test(NAME agc_driver_packed_unorm4444_partial_write_sample_mask_kill COMMAND agc_driver_packed_unorm4444_partial_write_tests sample-mask-kill)
    set_tests_properties(agc_driver_packed_unorm4444_partial_write_sample_mask_kill PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_packed_unorm4444_partial_write_no_gpu_counter agc_driver_packed_unorm4444_partial_write_discarded_start agc_driver_packed_unorm4444_partial_write_multisampled_kill agc_driver_packed_unorm4444_partial_write_coverage_kill agc_driver_packed_unorm4444_partial_write_sample_mask_kill PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_dependencies(agc_driver_packed_unorm4444_partial_write_tests agc_pipeline_warm)
    add_test(NAME agc_driver_pipeline_retranslate_counted_replay COMMAND ${CMAKE_COMMAND}
        "-DTEST=$<TARGET_FILE:agc_driver_packed_unorm4444_partial_write_tests>"
        "-DWARM=$<TARGET_FILE:agc_pipeline_warm>"
        "-DTEST_ROOT=$<TARGET_FILE_DIR:agc_driver_packed_unorm4444_partial_write_tests>"
        -DKIND=counted
        -P "${CMAKE_CURRENT_LIST_DIR}/../PipelineRetranslate.cmake")
    set_tests_properties(agc_driver_pipeline_retranslate_counted_replay PROPERTIES TIMEOUT 30
        SKIP_REGULAR_EXPRESSION "pipeline retranslation fixture requires Vulkan"
        FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-|was not found but was requested by env var VK_INSTANCE_LAYERS")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_retranslate_counted_replay PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

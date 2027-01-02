target_include_directories(agc_driver_pipeline_journal_tests PRIVATE $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>)
target_link_libraries(agc_driver_pipeline_journal_tests PRIVATE ${CMAKE_DL_LIBS} libkernel)
if(BUILD_TESTING)
    set_tests_properties(agc_driver_pipeline_journal PROPERTIES TIMEOUT 240)
    add_test(NAME agc_driver_pipeline_journal_recipe_codec COMMAND agc_driver_pipeline_journal_tests --recipe-codec)
    set_tests_properties(agc_driver_pipeline_journal_recipe_codec PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_pipeline_journal_compute_input COMMAND agc_driver_pipeline_journal_tests --compute-input)
    add_test(NAME agc_driver_pipeline_journal_compute_input_recover_header COMMAND agc_driver_pipeline_journal_tests --compute-input-recover-header)
    add_test(NAME agc_driver_pipeline_journal_graphics_input COMMAND agc_driver_pipeline_journal_tests --graphics-input)
    add_test(NAME agc_driver_pipeline_journal_graphics_input_admission COMMAND agc_driver_pipeline_journal_tests --graphics-input-admission)
    add_test(NAME agc_driver_pipeline_journal_graphics_input_stage_retry COMMAND agc_driver_pipeline_journal_tests --graphics-input-stage-retry)
    add_test(NAME agc_driver_pipeline_journal_graphics_input_store_change COMMAND agc_driver_pipeline_journal_tests --graphics-input-store-change)
    set_tests_properties(agc_driver_pipeline_journal_compute_input agc_driver_pipeline_journal_compute_input_recover_header agc_driver_pipeline_journal_graphics_input agc_driver_pipeline_journal_graphics_input_admission agc_driver_pipeline_journal_graphics_input_stage_retry agc_driver_pipeline_journal_graphics_input_store_change PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
    add_test(NAME agc_driver_pipeline_journal_fingerprint COMMAND agc_driver_pipeline_journal_tests --fingerprint)
    set_tests_properties(agc_driver_pipeline_journal_fingerprint PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_pipeline_journal_undecodable_module COMMAND agc_driver_pipeline_journal_tests --undecodable-module)
    add_test(NAME agc_driver_pipeline_replay_clock COMMAND agc_driver_pipeline_journal_tests --replay-clock)
    set_tests_properties(agc_driver_pipeline_replay_clock PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PAUSE_CLOCK_FOR_PIPELINES=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_pipeline_guest_clock COMMAND agc_driver_pipeline_journal_tests --pipeline-clock)
    set_tests_properties(agc_driver_pipeline_guest_clock PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_PIPELINE_JOURNAL=1;APS5_PAUSE_CLOCK_FOR_PIPELINES=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_pipeline_journal_compile_only COMMAND agc_driver_pipeline_journal_tests --compile-only)
    add_test(NAME agc_driver_pipeline_journal_compile_only_descriptor_limits COMMAND agc_driver_pipeline_journal_tests --compile-only)
    if(APPLE AND (NOT ANYPS5_AGC_EXECUTION_TESTS OR "PipelineJournal" IN_LIST ANYPS5_AGC_EXECUTION_TESTS))
        add_dependencies(agc_driver_pipeline_journal_tests agc_pipeline_warm)
        add_test(NAME agc_pipeline_warm_macos_memory_cap
            COMMAND agc_driver_pipeline_journal_tests --warm-memory-cap $<TARGET_FILE:agc_pipeline_warm>)
        set_tests_properties(agc_pipeline_warm_macos_memory_cap PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
    endif()
    if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME agc_driver_compute_pipeline_host_reserve COMMAND agc_driver_pipeline_journal_tests --compile-reserve)
        set_tests_properties(agc_driver_compute_pipeline_host_reserve PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COMPILE_RESERVE_MB=17592186044415"
            SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        if(WIN32)
            set_tests_properties(agc_driver_compute_pipeline_host_reserve PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
    add_test(NAME agc_driver_compute_pipeline_background_fallback COMMAND agc_driver_pipeline_journal_tests --background-fallback)
    set_tests_properties(agc_driver_compute_pipeline_background_fallback PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_PIPELINE_JOURNAL=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_pipeline_journal_undecodable_module PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_pipeline_journal_compile_only_descriptor_limits PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RUNTIME_DESCRIPTOR_FIELDS=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_pipeline_journal_compute_bench COMMAND agc_driver_pipeline_journal_tests --compute-bench)
    set_tests_properties(agc_driver_pipeline_journal_compute_bench PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_pipeline_journal_compile_only PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_journal_undecodable_module agc_driver_pipeline_journal_compute_bench agc_driver_pipeline_journal_compute_input agc_driver_pipeline_journal_compute_input_recover_header agc_driver_pipeline_journal_graphics_input agc_driver_pipeline_journal_graphics_input_admission agc_driver_pipeline_journal_graphics_input_stage_retry agc_driver_pipeline_journal_graphics_input_store_change agc_driver_compute_pipeline_background_fallback agc_driver_pipeline_journal_recipe_codec agc_driver_pipeline_journal_compile_only agc_driver_pipeline_journal_compile_only_descriptor_limits agc_driver_pipeline_replay_clock agc_driver_pipeline_guest_clock PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_pipeline_journal_bindless_switch COMMAND agc_driver_pipeline_journal_tests --bindless-switch)
    set_tests_properties(agc_driver_pipeline_journal_bindless_switch PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-|was not found but was requested by env var VK_INSTANCE_LAYERS")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_journal_bindless_switch PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_pipeline_journal_shared_start COMMAND agc_driver_pipeline_journal_tests --shared-start)
    add_test(NAME agc_driver_pipeline_journal_foreign_start COMMAND agc_driver_pipeline_journal_tests --foreign-start)
    set_tests_properties(agc_driver_pipeline_journal_shared_start agc_driver_pipeline_journal_foreign_start PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_journal_shared_start agc_driver_pipeline_journal_foreign_start PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_pipeline_journal_cache_switches COMMAND agc_driver_pipeline_journal_tests --cache-switches)
    set_tests_properties(agc_driver_pipeline_journal_cache_switches PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_journal_cache_switches PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_pipeline_journal_identity_log COMMAND ${CMAKE_COMMAND}
            -DFIXTURE=$<TARGET_FILE:agc_driver_pipeline_journal_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/pipeline-identity-tests
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/PipelineIdentityLog.cmake)
    set_tests_properties(agc_driver_pipeline_journal_identity_log PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" SKIP_REGULAR_EXPRESSION "pipeline identity log: skipped, no usable Vulkan device")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_journal_identity_log PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    set_property(TEST agc_driver_pipeline_journal agc_driver_pipeline_journal_compile_only agc_driver_pipeline_journal_compute_bench agc_driver_pipeline_journal_bindless_switch agc_driver_pipeline_journal_cache_switches agc_driver_pipeline_journal_identity_log agc_driver_pipeline_journal_compile_only_descriptor_limits agc_driver_pipeline_journal_shared_start agc_driver_pipeline_journal_foreign_start APPEND PROPERTY ENVIRONMENT "APS5_COMPILE_RESERVE_MB=0")
endif()

if(BUILD_TESTING AND (NOT ANYPS5_AGC_EXECUTION_TESTS OR "PipelineJournal" IN_LIST ANYPS5_AGC_EXECUTION_TESTS))
    target_sources(agc_driver_pipeline_journal_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/PipelineInputsCheck.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/PipelineRetranslate.cpp")
    add_test(NAME agc_driver_pipeline_journal_compute_inputs COMMAND agc_driver_pipeline_journal_tests --verify-compute-inputs)
    set_tests_properties(agc_driver_pipeline_journal_compute_inputs PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_journal_compute_inputs PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_dependencies(agc_driver_pipeline_journal_tests agc_pipeline_warm)
    add_test(NAME agc_driver_pipeline_retranslate_compute COMMAND ${CMAKE_COMMAND}
        "-DTEST=$<TARGET_FILE:agc_driver_pipeline_journal_tests>"
        "-DWARM=$<TARGET_FILE:agc_pipeline_warm>"
        "-DTEST_ROOT=$<TARGET_FILE_DIR:agc_driver_pipeline_journal_tests>"
        -P "${CMAKE_CURRENT_LIST_DIR}/../PipelineRetranslate.cmake")
    add_test(NAME agc_driver_pipeline_retranslate_graphics COMMAND ${CMAKE_COMMAND}
        "-DTEST=$<TARGET_FILE:agc_driver_pipeline_journal_tests>"
        "-DWARM=$<TARGET_FILE:agc_pipeline_warm>"
        "-DTEST_ROOT=$<TARGET_FILE_DIR:agc_driver_pipeline_journal_tests>"
        -DKIND=graphics
        -P "${CMAKE_CURRENT_LIST_DIR}/../PipelineRetranslate.cmake")
    add_test(NAME agc_driver_pipeline_retranslate_unclamped_mask COMMAND ${CMAKE_COMMAND}
        "-DTEST=$<TARGET_FILE:agc_driver_pipeline_journal_tests>"
        "-DWARM=$<TARGET_FILE:agc_pipeline_warm>"
        "-DTEST_ROOT=$<TARGET_FILE_DIR:agc_driver_pipeline_journal_tests>"
        -DKIND=unclamped-mask
        -P "${CMAKE_CURRENT_LIST_DIR}/../PipelineRetranslate.cmake")
    set_tests_properties(agc_driver_pipeline_retranslate_compute agc_driver_pipeline_retranslate_graphics agc_driver_pipeline_retranslate_unclamped_mask PROPERTIES TIMEOUT 30
        SKIP_REGULAR_EXPRESSION "pipeline retranslation fixture requires Vulkan"
        FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-|was not found but was requested by env var VK_INSTANCE_LAYERS")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_retranslate_compute agc_driver_pipeline_retranslate_graphics agc_driver_pipeline_retranslate_unclamped_mask PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    if(NOT ANYPS5_AGC_EXECUTION_TESTS OR "ImageTableCacheBounds" IN_LIST ANYPS5_AGC_EXECUTION_TESTS)
        add_dependencies(agc_driver_pipeline_journal_tests agc_driver_image_table_cache_bounds_tests)
        add_test(NAME agc_driver_pipeline_retranslate_bindless COMMAND ${CMAKE_COMMAND}
            "-DTEST=$<TARGET_FILE:agc_driver_pipeline_journal_tests>"
            "-DWARM=$<TARGET_FILE:agc_pipeline_warm>"
            "-DTEST_ROOT=$<TARGET_FILE_DIR:agc_driver_pipeline_journal_tests>"
            "-DHEAP_SEED=$<TARGET_FILE:agc_driver_image_table_cache_bounds_tests>"
            -P "${CMAKE_CURRENT_LIST_DIR}/../PipelineRetranslate.cmake")
        set_tests_properties(agc_driver_pipeline_retranslate_bindless PROPERTIES TIMEOUT 30
            SKIP_REGULAR_EXPRESSION "pipeline retranslation fixture requires Vulkan"
            FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-|was not found but was requested by env var VK_INSTANCE_LAYERS")
        if(WIN32)
            set_tests_properties(agc_driver_pipeline_retranslate_bindless PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
endif()

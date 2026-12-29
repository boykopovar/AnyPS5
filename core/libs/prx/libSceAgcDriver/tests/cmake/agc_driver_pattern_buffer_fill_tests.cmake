if(BUILD_TESTING)
    add_test(NAME agc_driver_pattern_buffer_fill_over_limit COMMAND agc_driver_pattern_buffer_fill_tests --over-limit)
    set_tests_properties(agc_driver_pattern_buffer_fill_over_limit PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_PIPELINE_JOURNAL=1;APS5_CHECK_GPU_INDIRECT=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        PASS_REGULAR_EXPRESSION "over-limit indirect fill threw: .*workgroup count [0-9]+x1x1 read on the CPU from the indirect arguments at 0x[0-9a-f]+ \\(program 0x[0-9a-f]+, queue 0x[0-9a-f]+, serial [0-9]+, arguments [0-9]+x1x1\\) exceeds device limits"
        FAIL_REGULAR_EXPRESSION "over-limit indirect fill ran")
    if(WIN32)
        set_tests_properties(agc_driver_pattern_buffer_fill_over_limit PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

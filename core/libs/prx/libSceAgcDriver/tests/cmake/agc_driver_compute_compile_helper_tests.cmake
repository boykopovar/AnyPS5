if(BUILD_TESTING)
    add_dependencies(agc_driver_compute_compile_helper_tests agc_compute_pipeline_replay)
    set_tests_properties(agc_driver_compute_compile_helper PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COMPUTE_COMPILE_HELPER=$<TARGET_FILE:agc_compute_pipeline_replay>;APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0;APS5_COMPUTE_COMPILE_HELPER_JOBS=2"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_auto COMMAND agc_driver_compute_compile_helper_tests)
    set_tests_properties(agc_driver_compute_compile_helper_auto PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0;APS5_COMPUTE_COMPILE_HELPER_JOBS=2"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_off COMMAND agc_driver_compute_compile_helper_tests)
    set_tests_properties(agc_driver_compute_compile_helper_off PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COMPUTE_COMPILE_HELPER=0;APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_statistics COMMAND agc_driver_compute_compile_helper_tests)
    set_tests_properties(agc_driver_compute_compile_helper_statistics PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIPELINE_STATS=1;APS5_COMPUTE_COMPILE_HELPER=$<TARGET_FILE:agc_compute_pipeline_replay>;APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0;APS5_COMPUTE_COMPILE_HELPER_JOBS=2"
        FAIL_REGULAR_EXPRESSION "falling back to in-process compile"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_failure_reason COMMAND agc_driver_compute_compile_helper_tests --failing-helper)
    set_tests_properties(agc_driver_compute_compile_helper_failure_reason PROPERTIES TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_once_more COMMAND agc_driver_compute_compile_helper_tests --silent-helper)
    set_tests_properties(agc_driver_compute_compile_helper_once_more PROPERTIES TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_stops COMMAND agc_driver_compute_compile_helper_tests --stops)
    set_tests_properties(agc_driver_compute_compile_helper_stops PROPERTIES TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_private_directory COMMAND agc_driver_compute_compile_helper_tests --private-directory)
    set_tests_properties(agc_driver_compute_compile_helper_private_directory PROPERTIES TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_scheduler COMMAND agc_driver_compute_compile_helper_tests --scheduler)
    set_tests_properties(agc_driver_compute_compile_helper_scheduler PROPERTIES TIMEOUT 60)
    set(agcComputeCompileHelperTests agc_driver_compute_compile_helper agc_driver_compute_compile_helper_auto agc_driver_compute_compile_helper_off agc_driver_compute_compile_helper_statistics agc_driver_compute_compile_helper_failure_reason agc_driver_compute_compile_helper_once_more agc_driver_compute_compile_helper_stops agc_driver_compute_compile_helper_private_directory agc_driver_compute_compile_helper_scheduler)
    if(WIN32)
        add_test(NAME agc_driver_compute_compile_helper_inherit COMMAND agc_driver_compute_compile_helper_tests --inherit)
        set_tests_properties(agc_driver_compute_compile_helper_inherit PROPERTIES TIMEOUT 60)
        list(APPEND agcComputeCompileHelperTests agc_driver_compute_compile_helper_inherit)
        set_property(TEST ${agcComputeCompileHelperTests} APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    set_property(TEST agc_driver_compute_compile_helper_auto APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_COMPUTE_COMPILE_HELPER=unset:")
    set_property(TEST agc_driver_compute_compile_helper agc_driver_compute_compile_helper_auto agc_driver_compute_compile_helper_off APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_PIPELINE_STATS=unset:")
endif()

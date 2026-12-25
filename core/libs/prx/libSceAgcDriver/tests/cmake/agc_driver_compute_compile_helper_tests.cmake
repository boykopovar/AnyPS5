if(BUILD_TESTING)
    add_dependencies(agc_driver_compute_compile_helper_tests agc_compute_pipeline_replay)
    set_tests_properties(agc_driver_compute_compile_helper PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COMPUTE_COMPILE_HELPER=$<TARGET_FILE:agc_compute_pipeline_replay>;APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0;APS5_COMPUTE_COMPILE_HELPER_JOBS=2;APS5_COMPUTE_COMPILE_HELPER_RESERVE_MIB=0"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_auto COMMAND agc_driver_compute_compile_helper_tests)
    set_tests_properties(agc_driver_compute_compile_helper_auto PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0;APS5_COMPUTE_COMPILE_HELPER_JOBS=2;APS5_COMPUTE_COMPILE_HELPER_RESERVE_MIB=0"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_off COMMAND agc_driver_compute_compile_helper_tests)
    set_tests_properties(agc_driver_compute_compile_helper_off PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COMPUTE_COMPILE_HELPER=0;APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_statistics COMMAND agc_driver_compute_compile_helper_tests)
    set_tests_properties(agc_driver_compute_compile_helper_statistics PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIPELINE_STATS=1;APS5_COMPUTE_COMPILE_HELPER=$<TARGET_FILE:agc_compute_pipeline_replay>;APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0;APS5_COMPUTE_COMPILE_HELPER_JOBS=2;APS5_COMPUTE_COMPILE_HELPER_RESERVE_MIB=0"
        FAIL_REGULAR_EXPRESSION "falling back to in-process compile"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_failure_reason COMMAND agc_driver_compute_compile_helper_tests --failing-helper)
    set_tests_properties(agc_driver_compute_compile_helper_failure_reason PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_once_more COMMAND agc_driver_compute_compile_helper_tests --silent-helper)
    set_tests_properties(agc_driver_compute_compile_helper_once_more PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_stops COMMAND agc_driver_compute_compile_helper_tests --stops)
    set_tests_properties(agc_driver_compute_compile_helper_stops PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_private_directory COMMAND agc_driver_compute_compile_helper_tests --private-directory)
    set_tests_properties(agc_driver_compute_compile_helper_private_directory PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_scheduler COMMAND agc_driver_compute_compile_helper_tests --scheduler)
    set_tests_properties(agc_driver_compute_compile_helper_scheduler PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_inherit COMMAND agc_driver_compute_compile_helper_tests --inherit)
    set_tests_properties(agc_driver_compute_compile_helper_inherit PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_device_switches COMMAND agc_driver_compute_compile_helper_tests --device-switches)
    set_tests_properties(agc_driver_compute_compile_helper_device_switches PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_reaper COMMAND agc_driver_compute_compile_helper_tests --reaper)
    set_tests_properties(agc_driver_compute_compile_helper_reaper PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_cancelled_after_exit COMMAND agc_driver_compute_compile_helper_tests --cancelled-after-exit)
    set_tests_properties(agc_driver_compute_compile_helper_cancelled_after_exit PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_cache_users COMMAND agc_driver_compute_compile_helper_tests --cache-users)
    set_tests_properties(agc_driver_compute_compile_helper_cache_users PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_capture_failure COMMAND agc_driver_compute_compile_helper_tests --capture-failure)
    set_tests_properties(agc_driver_compute_compile_helper_capture_failure PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COMPUTE_COMPILE_HELPER=$<TARGET_FILE:agc_compute_pipeline_replay>;APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0;APS5_COMPUTE_COMPILE_HELPER_JOBS=1"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_other_device COMMAND agc_driver_compute_compile_helper_tests --other-device)
    set_tests_properties(agc_driver_compute_compile_helper_other_device PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COMPUTE_COMPILE_HELPER=$<TARGET_FILE:agc_compute_pipeline_replay>"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_compute_compile_helper_unstartable COMMAND agc_driver_compute_compile_helper_tests --unstartable)
    set_tests_properties(agc_driver_compute_compile_helper_unstartable PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_unstartable_concurrent COMMAND agc_driver_compute_compile_helper_tests --unstartable-concurrent)
    set_tests_properties(agc_driver_compute_compile_helper_unstartable_concurrent PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_discovery COMMAND agc_driver_compute_compile_helper_tests --discovery)
    set_tests_properties(agc_driver_compute_compile_helper_discovery PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    add_test(NAME agc_driver_compute_compile_helper_unstartable_device COMMAND agc_driver_compute_compile_helper_tests --unstartable-device)
    set_tests_properties(agc_driver_compute_compile_helper_unstartable_device PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COMPUTE_COMPILE_HELPER=${CMAKE_CURRENT_BINARY_DIR}/agc_compute_compile_helper_missing/agc_compute_pipeline_replay${CMAKE_EXECUTABLE_SUFFIX};APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set(agcComputeCompileHelperTests agc_driver_compute_compile_helper_device_switches agc_driver_compute_compile_helper_unstartable agc_driver_compute_compile_helper_unstartable_concurrent agc_driver_compute_compile_helper_discovery agc_driver_compute_compile_helper_unstartable_device agc_driver_compute_compile_helper agc_driver_compute_compile_helper_auto agc_driver_compute_compile_helper_off agc_driver_compute_compile_helper_statistics agc_driver_compute_compile_helper_failure_reason agc_driver_compute_compile_helper_once_more agc_driver_compute_compile_helper_stops agc_driver_compute_compile_helper_private_directory agc_driver_compute_compile_helper_scheduler agc_driver_compute_compile_helper_inherit agc_driver_compute_compile_helper_reaper agc_driver_compute_compile_helper_cancelled_after_exit agc_driver_compute_compile_helper_cache_users agc_driver_compute_compile_helper_capture_failure agc_driver_compute_compile_helper_other_device)
    if(WIN32)
        set_property(TEST ${agcComputeCompileHelperTests} APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    set_property(TEST agc_driver_compute_compile_helper_auto APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_COMPUTE_COMPILE_HELPER=unset:")
    set_property(TEST agc_driver_compute_compile_helper agc_driver_compute_compile_helper_auto agc_driver_compute_compile_helper_off agc_driver_compute_compile_helper_capture_failure APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_PIPELINE_STATS=unset:")
    set_property(TEST agc_driver_compute_compile_helper agc_driver_compute_compile_helper_auto agc_driver_compute_compile_helper_off agc_driver_compute_compile_helper_statistics APPEND PROPERTY ENVIRONMENT "APS5_COMPILE_RESERVE_MB=0")
endif()

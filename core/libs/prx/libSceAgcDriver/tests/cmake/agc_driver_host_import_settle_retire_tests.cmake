if(BUILD_TESTING AND MINGW)
    target_compile_definitions(agc_driver_host_import_settle_retire_tests PRIVATE APS5_AGC_ALLOCATION_COUNT=1)
endif()

if(BUILD_TESTING)
    add_test(NAME agc_driver_host_import_settle_rewatch COMMAND agc_driver_host_import_settle_retire_tests rewatch)
    add_test(NAME agc_driver_host_import_settle_rewatch_first COMMAND agc_driver_host_import_settle_retire_tests rewatch_first)
    add_test(NAME agc_driver_host_import_rewatch_partial COMMAND agc_driver_host_import_settle_retire_tests partial)
    set(settle_rewatch_tests agc_driver_host_import_settle_rewatch agc_driver_host_import_settle_rewatch_first agc_driver_host_import_rewatch_partial)
    set_tests_properties(agc_driver_host_import_settle_retire ${settle_rewatch_tests} PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RELEASE_ON_UNLOCK=1;APS5_SETTLE_FLOOR_KIB=1024"
        FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-"
        TIMEOUT 30)
    set_tests_properties(${settle_rewatch_tests} PROPERTIES SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(${settle_rewatch_tests} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

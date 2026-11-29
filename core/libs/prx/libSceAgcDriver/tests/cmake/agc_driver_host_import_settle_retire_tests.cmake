if(BUILD_TESTING AND MINGW)
    target_compile_definitions(agc_driver_host_import_settle_retire_tests PRIVATE APS5_AGC_ALLOCATION_COUNT=1)
endif()

if(BUILD_TESTING)
    add_test(NAME agc_driver_host_import_settle_rewatch COMMAND agc_driver_host_import_settle_retire_tests rewatch)
    set_tests_properties(agc_driver_host_import_settle_retire agc_driver_host_import_settle_rewatch PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RELEASE_ON_UNLOCK=1;APS5_SETTLE_FLOOR_KIB=1024"
        FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-"
        TIMEOUT 30)
    set_tests_properties(agc_driver_host_import_settle_rewatch PROPERTIES SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_host_import_settle_rewatch PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING AND TARGET agc_driver_pass_deferred_fill_tests)
    add_test(NAME agc_driver_pass_deferred_fill_on COMMAND agc_driver_pass_deferred_fill_tests)
    set_tests_properties(agc_driver_pass_deferred_fill_on PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PASS_DEFER_FILLS=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_pass_deferred_fill_on PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

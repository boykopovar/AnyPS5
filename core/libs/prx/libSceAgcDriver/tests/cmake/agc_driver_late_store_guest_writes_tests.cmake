if(BUILD_TESTING)
    add_test(NAME agc_driver_refresh_after_partial_store COMMAND agc_driver_late_store_guest_writes_tests --refresh)
    set_tests_properties(agc_driver_refresh_after_partial_store PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_read_after_rewrite COMMAND agc_driver_late_store_guest_writes_tests --rewrite)
    set_tests_properties(agc_driver_read_after_rewrite PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_refresh_after_partial_store agc_driver_read_after_rewrite PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

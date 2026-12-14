if(BUILD_TESTING)
    add_test(NAME agc_driver_indirect_dispatch_limit_reported COMMAND agc_driver_indirect_dispatch_limit_tests --report)
    set_tests_properties(agc_driver_indirect_dispatch_limit_reported PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_CHECK_GPU_INDIRECT=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_indirect_dispatch_limit_reported PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

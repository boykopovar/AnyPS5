if(BUILD_TESTING)
    set_tests_properties(agc_driver_registration_concurrency PROPERTIES TIMEOUT 30)
    set_property(TEST agc_driver_registration_concurrency APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "APS5_SYNC_SHADER_PREPARE=unset:" "APS5_LAZY_SHADER_PREPARE=unset:" "APS5_REGISTRATION_PREPARE_COMMIT_GB=unset:")
    add_test(NAME agc_driver_registration_concurrency_sync COMMAND agc_driver_registration_concurrency_tests)
    set_tests_properties(agc_driver_registration_concurrency_sync PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SYNC_SHADER_PREPARE=1"
            SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30)
    set_property(TEST agc_driver_registration_concurrency_sync APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "APS5_LAZY_SHADER_PREPARE=unset:" "APS5_REGISTRATION_PREPARE_COMMIT_GB=unset:")
    if(WIN32)
        set_property(TEST agc_driver_registration_concurrency_sync APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

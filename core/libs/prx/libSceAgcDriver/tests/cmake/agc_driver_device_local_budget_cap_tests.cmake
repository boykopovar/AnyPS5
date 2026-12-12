if(BUILD_TESTING)
    add_test(NAME agc_driver_device_local_budget_cap_7110 COMMAND agc_driver_device_local_budget_cap_tests)
    set_tests_properties(agc_driver_device_local_budget_cap_7110 PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DEVICE_LOCAL_BUDGET_MIB=7110" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_device_local_budget_cap PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_device_local_budget_cap_7110 PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

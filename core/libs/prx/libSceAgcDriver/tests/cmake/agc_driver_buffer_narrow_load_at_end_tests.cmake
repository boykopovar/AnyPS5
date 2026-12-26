if(BUILD_TESTING)
    foreach(agcSwitch IN ITEMS APS5_NO_RUNTIME_BUFFER_WORDS APS5_NO_EXACT_ROBUST_LOADS)
        string(TOLOWER "${agcSwitch}" agcSwitchTest)
        string(REPLACE "aps5_no_" "agc_driver_buffer_narrow_load_at_end_no_" agcSwitchTest "${agcSwitchTest}")
        add_test(NAME ${agcSwitchTest} COMMAND agc_driver_buffer_narrow_load_at_end_tests)
        set_tests_properties(${agcSwitchTest} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;${agcSwitch}=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        if(WIN32)
            set_tests_properties(${agcSwitchTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endif()

if(BUILD_TESTING)
    set_tests_properties(agc_driver_thin_draw_offsets PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_THIN_DRAW=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-")
    foreach(agcSwitch IN ITEMS APS5_NO_THIN_RUNAHEAD APS5_NO_THIN_DRAW)
        string(TOLOWER "${agcSwitch}" agcSwitchTest)
        string(REPLACE "aps5_" "agc_driver_thin_draw_offsets_" agcSwitchTest "${agcSwitchTest}")
        add_test(NAME ${agcSwitchTest} COMMAND agc_driver_thin_draw_offsets_tests)
        set_tests_properties(${agcSwitchTest} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_THIN_DRAW=1;${agcSwitch}=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-")
        if(WIN32)
            set_tests_properties(${agcSwitchTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endif()

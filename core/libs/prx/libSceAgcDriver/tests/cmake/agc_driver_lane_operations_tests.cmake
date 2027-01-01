if(BUILD_TESTING)
    add_test(NAME agc_driver_lane_operations_startup COMMAND agc_driver_lane_operations_tests)
    set_tests_properties(agc_driver_lane_operations_startup PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        PASS_REGULAR_EXPRESSION "\\[lane-operations\\] (0 of 40 lane operations return wrong results \\([0-9]+ ms\\)|not checked: subgroups of [0-9]+ lanes).*lane operation tests passed")
    if(WIN32)
        set_tests_properties(agc_driver_lane_operations_startup PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

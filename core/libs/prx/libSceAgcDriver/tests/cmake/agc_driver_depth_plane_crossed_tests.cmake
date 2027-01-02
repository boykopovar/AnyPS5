if(BUILD_TESTING)
    add_test(NAME agc_driver_depth_plane_crossed_unimported COMMAND agc_driver_depth_plane_crossed_tests)
    set_tests_properties(agc_driver_depth_plane_crossed_unimported PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1"
            SKIP_RETURN_CODE 77 TIMEOUT 120 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_depth_plane_crossed_whole COMMAND agc_driver_depth_plane_crossed_tests --whole-stores)
    set_tests_properties(agc_driver_depth_plane_crossed_whole PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_BLOCK_TRACKING=1"
            SKIP_RETURN_CODE 77 TIMEOUT 120 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_depth_plane_crossed_unimported agc_driver_depth_plane_crossed_whole PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

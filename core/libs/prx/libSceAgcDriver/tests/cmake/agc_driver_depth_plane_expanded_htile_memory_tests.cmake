if(BUILD_TESTING)
    add_test(NAME agc_driver_depth_plane_expanded_htile_memory_unimported COMMAND agc_driver_depth_plane_expanded_htile_memory_tests)
    set_tests_properties(agc_driver_depth_plane_expanded_htile_memory_unimported PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1"
            SKIP_RETURN_CODE 77 TIMEOUT 120 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_depth_plane_expanded_htile_memory_unimported PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    add_test(NAME agc_driver_depth_plane_buffer_memory_unimported COMMAND agc_driver_depth_plane_buffer_memory_tests)
    set_tests_properties(agc_driver_depth_plane_buffer_memory_unimported PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1"
            SKIP_RETURN_CODE 77 TIMEOUT 120 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_depth_plane_buffer_memory_queued_reads COMMAND agc_driver_depth_plane_buffer_memory_tests queued-reads)
    set_tests_properties(agc_driver_depth_plane_buffer_memory_queued_reads PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_WRITE_WATCH_IMPORTS=watch"
            SKIP_RETURN_CODE 77 TIMEOUT 120 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_depth_plane_buffer_memory_unimported agc_driver_depth_plane_buffer_memory_queued_reads PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

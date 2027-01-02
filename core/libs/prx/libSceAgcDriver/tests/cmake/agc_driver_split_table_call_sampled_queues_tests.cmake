if(BUILD_TESTING)
    add_test(NAME agc_driver_split_table_call_sampled_queues COMMAND agc_driver_split_table_call_driver_tests --sampled-queues)
    set_tests_properties(agc_driver_split_table_call_sampled_queues PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1"
        SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_split_table_call_sampled_queues PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

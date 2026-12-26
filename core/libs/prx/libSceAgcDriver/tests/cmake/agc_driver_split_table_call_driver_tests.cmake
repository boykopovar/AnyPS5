if(BUILD_TESTING)
    add_test(NAME agc_driver_split_table_call_held_background COMMAND agc_driver_split_table_call_driver_tests --held-background)
    set_tests_properties(agc_driver_split_table_call_held_background PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_BACKGROUND_COMPILE_BUILDS=1"
        SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_split_table_call_held_background PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_split_table_call_two_queues COMMAND agc_driver_split_table_call_driver_tests --two-queues)
    set_tests_properties(agc_driver_split_table_call_two_queues PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1"
        SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_split_table_call_two_queues PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

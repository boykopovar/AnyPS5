if(BUILD_TESTING)
    add_test(NAME agc_driver_split_table_call_held_background COMMAND agc_driver_split_table_call_driver_tests --held-background)
    set_tests_properties(agc_driver_split_table_call_held_background PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_BACKGROUND_COMPILE_BUILDS=1"
        SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_split_table_call_held_background PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_split_table_call_moved_callees COMMAND agc_driver_split_table_call_driver_tests --moved-callees)
    set_tests_properties(agc_driver_split_table_call_moved_callees PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_split_table_call_moved_callees PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_split_table_call_two_queues COMMAND agc_driver_split_table_call_driver_tests --two-queues)
    set_tests_properties(agc_driver_split_table_call_two_queues PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1"
        SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_split_table_call_two_queues PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_split_table_call_driver_short_parts COMMAND agc_driver_split_table_call_driver_tests --cpu-rounds --short-parts)
    set_tests_properties(agc_driver_split_table_call_driver_short_parts PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1"
        SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_split_table_call_driver_short_parts PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_split_table_call_driver_typed_gpu_rounds COMMAND agc_driver_split_table_call_driver_tests --typed-loads)
    add_test(NAME agc_driver_split_table_call_driver_typed_cpu_rounds COMMAND agc_driver_split_table_call_driver_tests --cpu-rounds --typed-loads)
    set_tests_properties(agc_driver_split_table_call_driver_typed_gpu_rounds agc_driver_split_table_call_driver_typed_cpu_rounds PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1"
        SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_split_table_call_driver_typed_gpu_rounds PROPERTIES PASS_REGULAR_EXPRESSION "a batch of [0-9]+ rounds ran [1-9][0-9]*.*split table call driver typed-load test passed")
    set_tests_properties(agc_driver_split_table_call_driver_typed_cpu_rounds PROPERTIES
        PASS_REGULAR_EXPRESSION "split table call driver typed-load test passed"
        FAIL_REGULAR_EXPRESSION "rounds selected on the GPU")
    if(WIN32)
        set_tests_properties(agc_driver_split_table_call_driver_typed_gpu_rounds agc_driver_split_table_call_driver_typed_cpu_rounds PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

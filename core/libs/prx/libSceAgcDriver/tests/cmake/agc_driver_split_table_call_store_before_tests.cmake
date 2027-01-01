if(BUILD_TESTING)
    add_test(NAME agc_driver_split_table_call_store_before_gpu_rounds COMMAND agc_driver_split_table_call_driver_tests --store-before)
    add_test(NAME agc_driver_split_table_call_store_before_cpu_rounds COMMAND agc_driver_split_table_call_driver_tests --store-before --cpu-rounds)
    add_test(NAME agc_driver_split_table_call_store_before_wave32 COMMAND agc_driver_split_table_call_driver_tests --store-before --wave32)
    add_test(NAME agc_driver_split_table_call_store_before_slices COMMAND agc_driver_split_table_call_driver_tests --store-before --wave32)
    set(splitTableCallStoreBefore agc_driver_split_table_call_store_before_gpu_rounds agc_driver_split_table_call_store_before_cpu_rounds agc_driver_split_table_call_store_before_wave32 agc_driver_split_table_call_store_before_slices)
    set_tests_properties(${splitTableCallStoreBefore} PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1"
        PASS_REGULAR_EXPRESSION "continues across dispatches from the loop.*split table call driver test passed"
        SKIP_RETURN_CODE 77 TIMEOUT 120 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_split_table_call_store_before_slices PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SPLIT_STATE_BYTES=100000")
    if(WIN32)
        set_tests_properties(${splitTableCallStoreBefore} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

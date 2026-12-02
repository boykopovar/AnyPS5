if(BUILD_TESTING)
    add_test(NAME agc_driver_heap_device_replacement_heap COMMAND agc_driver_heap_device_replacement_tests)
    set_tests_properties(agc_driver_heap_device_replacement_heap PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_PIPELINE_JOURNAL=1;APS5_BINDLESS_IMAGES=1"
            SKIP_RETURN_CODE 77 TIMEOUT 120 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_heap_device_replacement_heap PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

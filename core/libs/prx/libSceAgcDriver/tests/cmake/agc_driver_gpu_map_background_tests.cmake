if(BUILD_TESTING AND WIN32)
    foreach(case retire joined superseded budget shutdown prepared prepared_unmap prepared_protect prepared_budget)
        add_test(NAME agc_driver_gpu_map_background_${case} COMMAND agc_driver_gpu_map_background_tests --${case})
        set_tests_properties(agc_driver_gpu_map_background_${case} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endforeach()
    add_test(NAME agc_driver_gpu_map_background_synchronous COMMAND agc_driver_gpu_map_background_tests --synchronous)
    set_tests_properties(agc_driver_gpu_map_background_synchronous PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_MAP_IMPORT_THREAD=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

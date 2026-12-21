target_link_libraries(agc_driver_gpu_map_on_fiber_tests PRIVATE libSceFiber)

if(BUILD_TESTING AND WIN32)
    add_test(NAME agc_driver_gpu_map_on_fiber_synchronous COMMAND agc_driver_gpu_map_on_fiber_tests)
    set_tests_properties(agc_driver_gpu_map_on_fiber_synchronous PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_MAP_IMPORT_THREAD=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

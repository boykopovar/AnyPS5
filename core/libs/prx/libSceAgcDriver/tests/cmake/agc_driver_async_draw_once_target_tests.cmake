if(BUILD_TESTING)
    add_test(NAME agc_driver_async_draw_once_target_finisher COMMAND agc_driver_async_draw_once_target_tests)
    set_tests_properties(agc_driver_async_draw_once_target PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_ASYNC_DRAW_COMPILE=1" SKIP_RETURN_CODE 77 TIMEOUT 120 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_async_draw_once_target_finisher PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_ASYNC_DRAW_COMPILE=1;APS5_DRAW_PIPELINE=1" SKIP_RETURN_CODE 77 TIMEOUT 120 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_async_draw_once_target agc_driver_async_draw_once_target_finisher PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

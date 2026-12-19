if(BUILD_TESTING)
    add_test(NAME agc_driver_draw_key_patches_fixed COMMAND agc_driver_draw_key_patches_tests)
    set_tests_properties(agc_driver_draw_key_patches_fixed PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_MOVED_BUFFER_TEMPLATES=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_draw_key_patches_fixed PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    add_test(NAME agc_driver_commands_written_after_submit_inline COMMAND agc_driver_commands_written_after_submit_tests)
    set_tests_properties(agc_driver_commands_written_after_submit_inline PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIPELINED_DRAWS=0" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_commands_written_after_submit_inline PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

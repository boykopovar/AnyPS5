if(BUILD_TESTING)
    agc_add_draw_pipeline_test(agc_driver_settled_empty_indirect_skip)
    add_test(NAME agc_driver_settled_empty_indirect_skip_off COMMAND agc_driver_settled_empty_indirect_skip_tests --off)
    set_tests_properties(agc_driver_settled_empty_indirect_skip_off PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_EMPTY_INDIRECT_SKIP=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_settled_empty_indirect_skip_off PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

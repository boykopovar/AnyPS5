target_sources(agc_driver_draw_pipeline_allocation_failure_tests PRIVATE tests/AllocationFailure.cpp)
if(BUILD_TESTING)
    add_test(NAME agc_driver_draw_pipeline_allocation_failure_enqueue COMMAND agc_driver_draw_pipeline_allocation_failure_tests --enqueue)
    set_tests_properties(agc_driver_draw_pipeline_allocation_failure_enqueue PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIPELINED_DRAWS=32" TIMEOUT 60 SKIP_RETURN_CODE 77)
    if(WIN32)
        set_tests_properties(agc_driver_draw_pipeline_allocation_failure_enqueue PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

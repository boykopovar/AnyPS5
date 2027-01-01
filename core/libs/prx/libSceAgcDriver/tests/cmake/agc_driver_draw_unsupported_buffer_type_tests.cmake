if(BUILD_TESTING)
    add_test(NAME agc_driver_draw_unsupported_buffer_type_skip_refused COMMAND agc_driver_draw_unsupported_buffer_type_tests --skip-refused)
    set_tests_properties(agc_driver_draw_unsupported_buffer_type_skip_refused PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DRAWS=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_draw_unsupported_buffer_type_skip_refused_finisher COMMAND agc_driver_draw_unsupported_buffer_type_tests --skip-refused)
    set_tests_properties(agc_driver_draw_unsupported_buffer_type_skip_refused_finisher PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DRAWS=1;APS5_DRAW_PIPELINE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_draw_unsupported_buffer_type_skip_refused_draw_pipeline COMMAND agc_driver_draw_unsupported_buffer_type_tests --skip-refused)
    set_tests_properties(agc_driver_draw_unsupported_buffer_type_skip_refused_draw_pipeline PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DRAWS=1;APS5_DRAW_PIPELINE=1;APS5_PIPELINED_DRAWS=32;APS5_PIPELINE_DISPATCH=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_draw_unsupported_buffer_type_skip_shader COMMAND agc_driver_draw_unsupported_buffer_type_tests --skip-shader)
    set_tests_properties(agc_driver_draw_unsupported_buffer_type_skip_shader PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_draw_rejected_state COMMAND agc_driver_draw_unsupported_buffer_type_tests --rejected-state)
    set_tests_properties(agc_driver_draw_rejected_state PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_draw_rejected_state_skip_refused COMMAND agc_driver_draw_unsupported_buffer_type_tests --skip-rejected-state)
    set_tests_properties(agc_driver_draw_rejected_state_skip_refused PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DRAWS=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_draw_rejected_state_skip_refused_finisher COMMAND agc_driver_draw_unsupported_buffer_type_tests --skip-rejected-state)
    set_tests_properties(agc_driver_draw_rejected_state_skip_refused_finisher PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DRAWS=1;APS5_DRAW_PIPELINE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_draw_discarded_buffer_add_tid COMMAND agc_driver_draw_unsupported_buffer_type_tests --discarded-add-tid)
    set_tests_properties(agc_driver_draw_discarded_buffer_add_tid PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_draw_discarded_buffer_add_tid agc_driver_draw_rejected_state agc_driver_draw_rejected_state_skip_refused agc_driver_draw_rejected_state_skip_refused_finisher PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(agc_driver_draw_unsupported_buffer_type_skip_refused agc_driver_draw_unsupported_buffer_type_skip_refused_finisher agc_driver_draw_unsupported_buffer_type_skip_refused_draw_pipeline agc_driver_draw_unsupported_buffer_type_skip_shader PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    agc_add_draw_pipeline_test(agc_driver_draw_unsupported_buffer_type)
endif()

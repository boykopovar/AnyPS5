add_test(NAME agc_driver_graphics_pipeline_outside_gpu_mutex_inline COMMAND agc_driver_graphics_pipeline_outside_gpu_mutex_tests inline)
add_test(NAME agc_driver_graphics_pipeline_outside_gpu_mutex_inline_transitions COMMAND agc_driver_graphics_pipeline_outside_gpu_mutex_tests inline)
set_tests_properties(agc_driver_graphics_pipeline_outside_gpu_mutex_inline agc_driver_graphics_pipeline_outside_gpu_mutex_inline_transitions PROPERTIES
    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIPELINED_DRAWS=0"
    SKIP_RETURN_CODE 77
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
set_property(TEST agc_driver_graphics_pipeline_outside_gpu_mutex_inline_transitions APPEND PROPERTY ENVIRONMENT "APS5_DRAW_TRANSITIONS=1")
if(WIN32)
    set_tests_properties(agc_driver_graphics_pipeline_outside_gpu_mutex_inline agc_driver_graphics_pipeline_outside_gpu_mutex_inline_transitions PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()
if(BUILD_TESTING)
    add_test(NAME agc_driver_graphics_pipeline_outside_gpu_mutex_ahead COMMAND agc_driver_graphics_pipeline_outside_gpu_mutex_tests --ahead)
    set_tests_properties(agc_driver_graphics_pipeline_outside_gpu_mutex_ahead PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_PIPELINE=1;APS5_PIPELINED_DRAWS=32;APS5_PIPELINE_DISPATCH=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 60)
    add_test(NAME agc_driver_graphics_pipeline_outside_gpu_mutex_not_ahead COMMAND agc_driver_graphics_pipeline_outside_gpu_mutex_tests --not-ahead)
    set_tests_properties(agc_driver_graphics_pipeline_outside_gpu_mutex_not_ahead PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_PIPELINE=1;APS5_PIPELINED_DRAWS=32;APS5_PIPELINE_DISPATCH=1;APS5_NO_LIBRARIES_AHEAD=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 60)
    if(WIN32)
        set_tests_properties(agc_driver_graphics_pipeline_outside_gpu_mutex_ahead agc_driver_graphics_pipeline_outside_gpu_mutex_not_ahead PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test(NAME agc_driver_draw_fault_tokens_inline COMMAND agc_driver_draw_fault_tokens_tests)
set_tests_properties(agc_driver_draw_fault_tokens agc_driver_draw_fault_tokens_inline PROPERTIES
    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_GPU_CHECKPOINTS=1;APS5_PIPELINE_DISPATCH=1;APS5_PIPELINE_DISPATCH_MISSES=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
set_property(TEST agc_driver_draw_fault_tokens APPEND PROPERTY ENVIRONMENT "APS5_PIPELINED_DRAWS=8")
set_property(TEST agc_driver_draw_fault_tokens_inline APPEND PROPERTY ENVIRONMENT "APS5_PIPELINED_DRAWS=0")
if(WIN32)
    set_tests_properties(agc_driver_draw_fault_tokens_inline PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

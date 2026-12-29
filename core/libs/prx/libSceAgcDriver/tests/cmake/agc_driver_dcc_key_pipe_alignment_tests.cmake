agc_add_draw_pipeline_test(agc_driver_dcc_key_pipe_alignment)
add_test(NAME agc_driver_dcc_key_pipe_alignment_no_host_import COMMAND agc_driver_dcc_key_pipe_alignment_tests)
set_tests_properties(agc_driver_dcc_key_pipe_alignment_no_host_import PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
if(WIN32)
    set_tests_properties(agc_driver_dcc_key_pipe_alignment_no_host_import PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

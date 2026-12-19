add_test(NAME agc_driver_index_wait_resume COMMAND agc_driver_index_behind_writer_vertex_attributes_tests --wait-resume)
set_tests_properties(agc_driver_index_wait_resume PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
if(WIN32)
    set_tests_properties(agc_driver_index_wait_resume PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

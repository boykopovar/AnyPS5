if(BUILD_TESTING)
    add_test(NAME agc_driver_t1_dcc_fast_revalidate COMMAND agc_driver_t1_dcc_depth_fast_revalidate_tests t1_dcc)
    add_test(NAME agc_driver_t1_dcc_fast_revalidate_verify COMMAND agc_driver_t1_dcc_depth_fast_revalidate_tests t1_dcc)
    add_test(NAME agc_driver_depth_mismatch_fast_revalidate COMMAND agc_driver_t1_dcc_depth_fast_revalidate_tests depth_mismatch)
    add_test(NAME agc_driver_depth_mismatch_fast_revalidate_verify COMMAND agc_driver_t1_dcc_depth_fast_revalidate_tests depth_mismatch)
    set_tests_properties(agc_driver_t1_dcc_fast_revalidate agc_driver_depth_mismatch_fast_revalidate PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_t1_dcc_fast_revalidate_verify agc_driver_depth_mismatch_fast_revalidate_verify PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_VERIFY_PROOFS=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_t1_dcc_fast_revalidate agc_driver_t1_dcc_fast_revalidate_verify agc_driver_depth_mismatch_fast_revalidate agc_driver_depth_mismatch_fast_revalidate_verify PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

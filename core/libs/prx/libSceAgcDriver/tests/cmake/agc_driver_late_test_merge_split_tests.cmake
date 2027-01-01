if(BUILD_TESTING)
    add_test(NAME agc_driver_late_test_merge_split_counting_pixel COMMAND agc_driver_late_test_merge_split_tests --counting-pixel)
    add_test(NAME agc_driver_late_test_merge_split_counting_vertex COMMAND agc_driver_late_test_merge_split_tests --counting-vertex)
    add_test(NAME agc_driver_late_test_merge_split_depth_clear COMMAND agc_driver_late_test_merge_split_tests --depth-clear)
    add_test(NAME agc_driver_late_test_merge_split_equal_depth COMMAND agc_driver_late_test_merge_split_tests --equal-depth)
    add_test(NAME agc_driver_late_test_merge_split_narrow_merge COMMAND agc_driver_late_test_merge_split_tests --narrow-merge)
    add_test(NAME agc_driver_late_test_merge_split_mask_export COMMAND agc_driver_late_test_merge_split_tests --mask-export)
    add_test(NAME agc_driver_late_test_merge_split_quad_mask COMMAND agc_driver_late_test_merge_split_tests --quad-mask)
    add_test(NAME agc_driver_late_test_merge_split_counting_query COMMAND agc_driver_late_test_merge_split_tests --counting-query)
    add_test(NAME agc_driver_late_test_merge_split_pending_merge COMMAND agc_driver_late_test_merge_split_tests --pending-merge)
    add_test(NAME agc_driver_late_test_merge_split_direct_census COMMAND agc_driver_late_test_merge_split_tests --direct-census)
    add_test(NAME agc_driver_late_test_merge_split_skipped_shader COMMAND agc_driver_late_test_merge_split_tests --skipped-shader)
    set_tests_properties(agc_driver_late_test_merge_split_counting_pixel agc_driver_late_test_merge_split_counting_vertex agc_driver_late_test_merge_split_depth_clear agc_driver_late_test_merge_split_equal_depth agc_driver_late_test_merge_split_narrow_merge agc_driver_late_test_merge_split_skipped_shader PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_late_test_merge_split_mask_export agc_driver_late_test_merge_split_quad_mask agc_driver_late_test_merge_split_counting_query PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DRAWS=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_late_test_merge_split_pending_merge PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_ASYNC_DRAW_COMPILE=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_late_test_merge_split_direct_census PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        ENVIRONMENT_MODIFICATION "APS5_TRACE_FRAMES=unset:;APS5_TRACE_SECONDS=unset:;APS5_TRACE_TRIGGER_FILE=unset:;APS5_TRACE_SUMMARY_EVERY=unset:;APS5_TRACE_BENCH=unset:")
    if(WIN32)
        set_tests_properties(agc_driver_late_test_merge_split_counting_pixel agc_driver_late_test_merge_split_counting_vertex agc_driver_late_test_merge_split_depth_clear agc_driver_late_test_merge_split_equal_depth agc_driver_late_test_merge_split_narrow_merge agc_driver_late_test_merge_split_mask_export agc_driver_late_test_merge_split_quad_mask agc_driver_late_test_merge_split_counting_query agc_driver_late_test_merge_split_pending_merge agc_driver_late_test_merge_split_skipped_shader PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_property(TEST agc_driver_late_test_merge_split_direct_census APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

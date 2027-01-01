if(BUILD_TESTING)
    add_test(NAME agc_driver_runtime_graphics_draws_fit_check COMMAND agc_driver_runtime_graphics_draws_tests --fit-check)
    add_test(NAME agc_driver_runtime_graphics_draws_tessellation_geometry_fit COMMAND agc_driver_runtime_graphics_draws_tests --tessellation-geometry-fit)
    add_test(NAME agc_driver_runtime_graphics_draws_heap_fit COMMAND agc_driver_runtime_graphics_draws_tests --heap-fit)
    set(tests agc_driver_runtime_graphics_draws_fit_check agc_driver_runtime_graphics_draws_tessellation_geometry_fit agc_driver_runtime_graphics_draws_heap_fit)
    foreach(scene IN ITEMS indirect-records indirect-records-over-limit indirect-records-tightened indirect-records-forwarded warm-then-clamp second-color-target)
        string(REPLACE "-" "_" test_name "${scene}")
        set(test_name "agc_driver_runtime_graphics_draws_${test_name}")
        add_test(NAME ${test_name} COMMAND agc_driver_runtime_graphics_draws_tests --scene ${scene})
        list(APPEND tests ${test_name})
    endforeach()
    set_tests_properties(${tests} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RUNTIME_GRAPHICS_FIELDS=1;APS5_NO_GPL=1;APS5_NO_GPU_UNFOLDED_INDIRECT=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_property(TEST agc_driver_runtime_graphics_draws_indirect_records_forwarded APPEND PROPERTY ENVIRONMENT "APS5_DRAW_CACHE_PUSH_WORD=1")
    set_property(TEST agc_driver_runtime_graphics_draws_heap_fit APPEND PROPERTY ENVIRONMENT "APS5_BINDLESS_IMAGES=1")
    if(WIN32)
        set_tests_properties(${tests} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_runtime_graphics_recorded_inputs COMMAND agc_driver_runtime_graphics_draws_tests --scene indirect-records-vertex-selector)
    set_tests_properties(agc_driver_runtime_graphics_recorded_inputs PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=0;APS5_PIPELINE_INPUTS=1;APS5_RUNTIME_GRAPHICS_FIELDS=0;APS5_NO_GPL=1;APS5_NO_GPU_UNFOLDED_INDIRECT=1"
        SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    set_property(TEST agc_driver_runtime_graphics_recorded_inputs APPEND PROPERTY ENVIRONMENT_MODIFICATION
        "APS5_NO_PIPELINE_JOURNAL=set:0" "APS5_DRAW_CACHE_PUSH_WORD=unset:")
    if(WIN32)
        set_property(TEST agc_driver_runtime_graphics_recorded_inputs APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    foreach(scene IN ITEMS indirect-records indirect-records-over-limit indirect-records-tightened)
        string(REPLACE "-" "_" test_name "${scene}")
        set(test_name "agc_driver_runtime_graphics_recorded_${test_name}")
        add_test(NAME ${test_name} COMMAND agc_driver_runtime_graphics_draws_tests --scene ${scene})
        set_tests_properties(${test_name} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=0;APS5_PIPELINE_INPUTS=1;APS5_RUNTIME_GRAPHICS_FIELDS=1;APS5_NO_GPL=1;APS5_NO_GPU_UNFOLDED_INDIRECT=1"
            SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
        set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "APS5_NO_PIPELINE_JOURNAL=set:0" "APS5_DRAW_CACHE_PUSH_WORD=unset:")
        if(WIN32)
            set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endif()

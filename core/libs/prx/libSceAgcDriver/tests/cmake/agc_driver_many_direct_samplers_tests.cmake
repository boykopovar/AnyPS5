if(BUILD_TESTING)
    add_test(NAME agc_driver_many_direct_samplers_min_lod COMMAND agc_driver_many_direct_samplers_tests --min-lod)
    set_tests_properties(agc_driver_many_direct_samplers_min_lod PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_IMAGE_VIEW_MIN_LOD=1;APS5_NO_GPL=1"
            SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_many_direct_samplers_min_lod PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

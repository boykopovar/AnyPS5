if(BUILD_TESTING)
    set_tests_properties(agc_driver_pipeline_library_path PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_PIPELINE_JOURNAL=1" TIMEOUT 30
            FAIL_REGULAR_EXPRESSION "VUID-|was not found but was requested by env var VK_INSTANCE_LAYERS")
    set_property(TEST agc_driver_pipeline_library_path APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_BINDLESS_IMAGES=unset:")
    add_test(NAME agc_driver_pipeline_library_path_heap COMMAND agc_driver_pipeline_library_path_tests)
    set_tests_properties(agc_driver_pipeline_library_path_heap PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_PIPELINE_JOURNAL=1;APS5_BINDLESS_IMAGES=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            FAIL_REGULAR_EXPRESSION "VUID-|was not found but was requested by env var VK_INSTANCE_LAYERS")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_library_path_heap PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    set_property(TEST agc_driver_pipeline_library_path_heap APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_BINDLESS_LAZY=unset:")
endif()

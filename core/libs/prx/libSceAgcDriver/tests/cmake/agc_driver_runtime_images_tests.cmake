if(TARGET agc_driver_runtime_images_tests)
    add_test(NAME agc_driver_runtime_images_runtime_fields COMMAND agc_driver_runtime_images_tests)
    set_tests_properties(agc_driver_runtime_images_runtime_fields PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RUNTIME_DESCRIPTOR_FIELDS=1"
            SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_runtime_images_runtime_fields PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

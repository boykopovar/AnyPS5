if(BUILD_TESTING)
    add_test(NAME agc_shader_disk_cache_runtime_image_fields COMMAND agc_shader_disk_cache_tests --runtime-descriptor-fields)
    set_tests_properties(agc_shader_disk_cache_runtime_image_fields PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RUNTIME_DESCRIPTOR_FIELDS=1"
            SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_shader_disk_cache_runtime_image_fields PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    add_test(NAME agc_shader_disk_cache_runtime_image_fields COMMAND agc_shader_disk_cache_tests --runtime-descriptor-fields)
    add_test(NAME agc_driver_nested_image_table_runtime_fields COMMAND agc_driver_image_table_tests --nested)
    set_tests_properties(agc_shader_disk_cache_runtime_image_fields agc_driver_nested_image_table_runtime_fields PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RUNTIME_DESCRIPTOR_FIELDS=1"
            SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_shader_disk_cache_runtime_image_fields agc_driver_nested_image_table_runtime_fields PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    set_property(TEST agc_driver_nested_image_table_runtime_fields APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_BINDLESS_IMAGES=unset:")
endif()

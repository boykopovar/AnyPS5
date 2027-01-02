if(BUILD_TESTING)
    add_test(NAME agc_driver_buffer_format_frozen_formatted_buffer_format COMMAND agc_driver_buffer_format_tests)
    add_test(NAME agc_driver_buffer_format_every_format_1_38 COMMAND agc_driver_buffer_format_tests --every-format 1 38)
    add_test(NAME agc_driver_buffer_format_every_format_39_77 COMMAND agc_driver_buffer_format_tests --every-format 39 77)
    foreach(agcTest IN ITEMS agc_driver_buffer_format_frozen_formatted_buffer_format agc_driver_buffer_format_every_format_1_38 agc_driver_buffer_format_every_format_39_77)
        set_tests_properties(${agcTest} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        if(WIN32)
            set_tests_properties(${agcTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    set_property(TEST agc_driver_buffer_format_frozen_formatted_buffer_format APPEND PROPERTY ENVIRONMENT "APS5_NO_RUNTIME_FORMATTED_BUFFER_FORMAT=1")
endif()

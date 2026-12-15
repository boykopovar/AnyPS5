if(BUILD_TESTING)
    add_test(NAME agc_driver_resident_ranges_large COMMAND agc_driver_resident_ranges_tests --large)
    set_tests_properties(agc_driver_resident_ranges_large PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_resident_ranges_large PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

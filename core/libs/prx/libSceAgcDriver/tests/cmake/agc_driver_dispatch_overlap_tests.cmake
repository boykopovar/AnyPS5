if(BUILD_TESTING)
    foreach(entry "off;APS5_NO_DISPATCH_OVERLAP" "writes;APS5_OVERLAP_WRITES")
        list(GET entry 0 mode)
        list(GET entry 1 switch)
        add_test(NAME agc_driver_dispatch_overlap_${mode} COMMAND agc_driver_dispatch_overlap_tests --${mode})
        set_tests_properties(agc_driver_dispatch_overlap_${mode} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;${switch}=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        if(WIN32)
            set_tests_properties(agc_driver_dispatch_overlap_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test(NAME agc_driver_dispatch_overlap_barrier_validate COMMAND agc_driver_dispatch_overlap_tests)
    set_tests_properties(agc_driver_dispatch_overlap_barrier_validate PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_BARRIER_VALIDATE=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_dispatch_overlap_barrier_validate PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

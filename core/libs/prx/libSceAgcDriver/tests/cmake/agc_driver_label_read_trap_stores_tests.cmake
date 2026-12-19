if(WIN32)
    target_link_libraries(agc_driver_label_read_trap_stores_tests PRIVATE libkernel)
    if(BUILD_TESTING)
        add_test(NAME agc_driver_label_read_trap_stores_off COMMAND agc_driver_label_read_trap_stores_tests)
        set_tests_properties(agc_driver_label_read_trap_stores agc_driver_label_read_trap_stores_off PROPERTIES TIMEOUT 30)
        set_tests_properties(agc_driver_label_read_trap_stores_off PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_LABEL_READ_TRAP=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

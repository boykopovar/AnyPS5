if(BUILD_TESTING)
    if(WIN32)
        add_test(NAME agc_driver_small_color_import_watch COMMAND agc_driver_host_import_windows_tests --small-color-watch)
        set_tests_properties(agc_driver_small_color_import_watch PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_driver_host_import_alias_failure COMMAND agc_driver_host_import_windows_tests --alias-failure)
        set_tests_properties(agc_driver_host_import_alias_failure PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_driver_mixed_memory_import COMMAND agc_driver_host_import_windows_tests --mixed-memory)
        add_test(NAME agc_driver_mixed_memory_import_off COMMAND agc_driver_host_import_windows_tests --mixed-memory)
        set_tests_properties(agc_driver_mixed_memory_import agc_driver_mixed_memory_import_off PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_property(TEST agc_driver_mixed_memory_import_off APPEND PROPERTY ENVIRONMENT "APS5_NO_MIXED_IMPORT_SPLIT=1")
        add_test(NAME agc_driver_partial_resident_alias COMMAND agc_driver_host_import_windows_tests --partial-resident-alias)
        set_tests_properties(agc_driver_partial_resident_alias PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

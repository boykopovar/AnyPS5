target_include_directories(agc_driver_index_past_max_size_tests PRIVATE $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>)
if(BUILD_TESTING)
    add_test(NAME agc_driver_index_past_max_size_compacted COMMAND agc_driver_index_past_max_size_tests)
    set_tests_properties(agc_driver_index_past_max_size_compacted PROPERTIES ENVIRONMENT "APS5_NO_LIST_RESTART=1" SKIP_RETURN_CODE 77 TIMEOUT 60)
    if(WIN32)
        set_tests_properties(agc_driver_index_past_max_size_compacted PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

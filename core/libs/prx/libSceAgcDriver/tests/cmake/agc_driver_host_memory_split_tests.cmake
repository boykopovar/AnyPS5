if(WIN32)
    add_test_executable(agc_driver_host_memory_split_tests tests/HostMemorySplit.cpp Execution/src/HostMemorySplit.cpp)
    target_include_directories(agc_driver_host_memory_split_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(agc_driver_host_memory_split_tests PRIVATE libc)
    configure_windows_unwind(agc_driver_host_memory_split_tests)
    add_test(NAME agc_driver_host_memory_split COMMAND agc_driver_host_memory_split_tests)
    set_tests_properties(agc_driver_host_memory_split PROPERTIES TIMEOUT 30 ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

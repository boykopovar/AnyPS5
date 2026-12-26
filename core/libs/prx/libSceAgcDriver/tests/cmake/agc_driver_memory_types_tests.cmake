target_sources(agc_driver_memory_types_tests PRIVATE Execution/src/MemoryTypes.cpp tests/AllocationFailure.cpp)
target_link_libraries(agc_driver_memory_types_tests PRIVATE libkernel)
if(BUILD_TESTING AND WIN32)
    set_tests_properties(agc_driver_memory_types PROPERTIES TIMEOUT 30)
    add_test(NAME agc_driver_memory_types_hooks COMMAND agc_driver_memory_types_tests hooks)
    add_test(NAME agc_driver_memory_types_slice COMMAND agc_driver_memory_types_tests slice)
    set_tests_properties(agc_driver_memory_types_hooks agc_driver_memory_types_slice PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

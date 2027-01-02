if(BUILD_TESTING AND WIN32)
    add_test_executable(guest_recursive_mutex_heap_tests ${LIBS_INCLUDE_DIR}/tests/GuestRecursiveMutexHeap.cpp)
    target_include_directories(guest_recursive_mutex_heap_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_recursive_mutex_heap_tests PRIVATE libkernel libc)
    configure_windows_unwind(guest_recursive_mutex_heap_tests)
    add_test(NAME guest_recursive_mutex_heap COMMAND guest_recursive_mutex_heap_tests $<TARGET_FILE:guest_recursive_mutex_heap_tests>)
    set_tests_properties(guest_recursive_mutex_heap PROPERTIES TIMEOUT 60 ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
endif()

if(NOT BUILD_TESTING)
    return()
endif()

add_test_executable(guest_libcxx_filebuf_lifecycle_tests ${LIBS_INCLUDE_DIR}/tests/GuestLibcxxFilebufLifecycle.cpp)
target_include_directories(guest_libcxx_filebuf_lifecycle_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(guest_libcxx_filebuf_lifecycle_tests PRIVATE libc)
configure_windows_unwind(guest_libcxx_filebuf_lifecycle_tests)
add_test(NAME guest_libcxx_filebuf_ctor COMMAND guest_libcxx_filebuf_lifecycle_tests libcxx_filebuf_ctor.tmp)
set_tests_properties(guest_libcxx_filebuf_ctor PROPERTIES TIMEOUT 20)
if(WIN32)
    set_tests_properties(guest_libcxx_filebuf_ctor PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

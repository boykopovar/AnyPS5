if(NOT BUILD_TESTING)
    return()
endif()

add_test_executable(guest_libcxx_ofstream_vtables_tests ${LIBS_INCLUDE_DIR}/tests/GuestLibcxxOfstreamVtables.cpp)
target_include_directories(guest_libcxx_ofstream_vtables_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(guest_libcxx_ofstream_vtables_tests PRIVATE libc)
configure_windows_unwind(guest_libcxx_ofstream_vtables_tests)
add_test(NAME guest_libcxx_ofstream_vtables COMMAND guest_libcxx_ofstream_vtables_tests libcxx_ofstream_vtables.tmp)
set_tests_properties(guest_libcxx_ofstream_vtables PROPERTIES TIMEOUT 20)
if(WIN32)
    set_tests_properties(guest_libcxx_ofstream_vtables PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

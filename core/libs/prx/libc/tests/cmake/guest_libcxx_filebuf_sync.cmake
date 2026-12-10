if(NOT BUILD_TESTING)
    return()
endif()

add_test_executable(guest_libcxx_filebuf_sync_tests ${LIBS_INCLUDE_DIR}/tests/GuestLibcxxFilebufSync.cpp)
target_include_directories(guest_libcxx_filebuf_sync_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(guest_libcxx_filebuf_sync_tests PRIVATE libc)
configure_windows_unwind(guest_libcxx_filebuf_sync_tests)
add_test(NAME guest_libcxx_filebuf_sync COMMAND guest_libcxx_filebuf_sync_tests libcxx_filebuf_sync.tmp)
add_test(NAME guest_libcxx_filebuf_position COMMAND guest_libcxx_filebuf_sync_tests libcxx_filebuf_position.tmp --position)
add_test(NAME guest_libcxx_filebuf_underflow COMMAND guest_libcxx_filebuf_sync_tests libcxx_filebuf_underflow.tmp --underflow)
add_test(NAME guest_libcxx_filebuf_putback COMMAND guest_libcxx_filebuf_sync_tests libcxx_filebuf_putback.tmp --putback)
add_test(NAME guest_libcxx_filebuf_overflow COMMAND guest_libcxx_filebuf_sync_tests libcxx_filebuf_overflow.tmp --overflow)
add_test(NAME guest_libcxx_filebuf_unshift_progress COMMAND guest_libcxx_filebuf_sync_tests libcxx_filebuf_unshift_progress.tmp --progress-guard)
add_test(NAME guest_libcxx_filebuf_setbuf COMMAND guest_libcxx_filebuf_sync_tests --setbuf)
add_test(NAME guest_libcxx_filebuf_setbuf_ownership COMMAND guest_libcxx_filebuf_sync_tests --setbuf-ownership)
set(filebuf_tests guest_libcxx_filebuf_sync guest_libcxx_filebuf_position guest_libcxx_filebuf_underflow
    guest_libcxx_filebuf_putback guest_libcxx_filebuf_overflow guest_libcxx_filebuf_unshift_progress
    guest_libcxx_filebuf_setbuf guest_libcxx_filebuf_setbuf_ownership)
set_tests_properties(${filebuf_tests} PROPERTIES TIMEOUT 20)
if(WIN32)
    set_tests_properties(${filebuf_tests} PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

if(WIN32)
    add_test_executable(guest_initial_thread_exit_tests ${LIBS_INCLUDE_DIR}/tests/WindowsInitialThreadExit.cpp)
    target_include_directories(guest_initial_thread_exit_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_initial_thread_exit_tests PRIVATE libkernel libc)
    configure_windows_unwind(guest_initial_thread_exit_tests)
    add_test(NAME guest_initial_thread_exit COMMAND guest_initial_thread_exit_tests)
    set_tests_properties(guest_initial_thread_exit PROPERTIES TIMEOUT 20
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
endif()

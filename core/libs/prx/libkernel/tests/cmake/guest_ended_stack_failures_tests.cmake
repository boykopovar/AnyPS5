if(WIN32)
    add_test_executable(guest_ended_stack_failures_tests ${LIBS_INCLUDE_DIR}/tests/WindowsEndedStackFailures.cpp)
    target_include_directories(guest_ended_stack_failures_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ended_stack_failures_tests PRIVATE libkernel libc)
    configure_windows_unwind(guest_ended_stack_failures_tests)
    add_test(NAME guest_ended_stack_failures COMMAND guest_ended_stack_failures_tests)
    set_tests_properties(guest_ended_stack_failures PROPERTIES TIMEOUT 20
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
endif()

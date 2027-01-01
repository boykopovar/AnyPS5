if(WIN32)
    add_test_executable(guest_pthread_stack_until_join_tests ${LIBS_INCLUDE_DIR}/tests/GuestPthreadStackUntilJoin.cpp)
    target_include_directories(guest_pthread_stack_until_join_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_pthread_stack_until_join_tests PRIVATE libkernel libc)
    configure_windows_unwind(guest_pthread_stack_until_join_tests)
    add_test(NAME guest_pthread_stack_until_join COMMAND guest_pthread_stack_until_join_tests)
    set_tests_properties(guest_pthread_stack_until_join PROPERTIES TIMEOUT 20
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
endif()
